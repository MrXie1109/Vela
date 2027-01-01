/**
 * \file runtime/value.cpp
 */

#include "value.h"
#include "ioengine.h"
#include "../../include/vela.h"
#include "builtins.h"
#include <sstream>
#include <cstdio>
#include <charconv>
#include <cmath>
#include <algorithm>
#include <cstring>
#include <functional>
#include <unordered_map>

// ---- 持久化哈希 trie (HAMT) ----
//
// 每层看哈希的 5 位, 32 路。插入沿着路径复制, 所以 map.set 是 O(log32 n) ——
// 不再需要复制整张 entries。
struct HamtNode {
  bool   leaf = false;
  size_t hash = 0;
  std::vector<std::pair<VP, VP>>               bucket;
  std::vector<std::pair<unsigned char, HamtP>> kids;
};

namespace {
constexpr int    kHamtBits     = 5;
constexpr size_t kHamtMask     = (1u << kHamtBits) - 1;
constexpr int    kHamtMaxShift = (int)(sizeof(size_t) * 8);

HamtP mk_leaf(size_t h, std::vector<std::pair<VP, VP>> b) {
  auto n = std::make_shared<HamtNode>();
  n->leaf = true;
  n->hash = h;
  n->bucket = std::move(b);
  return n;
}

HamtP mk_branch(std::vector<std::pair<unsigned char, HamtP>> kids) {
  auto n = std::make_shared<HamtNode>();
  n->kids = std::move(kids);
  return n;
}

// 两个**不同哈希**的叶子合并: 一层层往下找它们分开的那 5 位。
HamtP merge_leaves(const HamtP& a, const HamtP& b, int shift) {
  if (shift >= kHamtMaxShift) {
    auto bucket = a->bucket;
    for (const auto& e : b->bucket) bucket.push_back(e);
    return mk_leaf(a->hash, std::move(bucket));
  }
  unsigned char ia = (unsigned char)((a->hash >> shift) & kHamtMask);
  unsigned char ib = (unsigned char)((b->hash >> shift) & kHamtMask);
  if (ia == ib) return mk_branch({{ia, merge_leaves(a, b, shift + kHamtBits)}});
  if (ia < ib) return mk_branch({{ia, a}, {ib, b}});
  return mk_branch({{ib, b}, {ia, a}});
}
}  // namespace

// mk_map 在文件靠前的地方, 这两个在 Map 段里 —— 先声明。
static bool  map_key_hash(const VP& k, size_t& out);
static HamtP hamt_insert(HamtP node, size_t hash, const VP& k, const VP& v,
                         int shift, bool& replaced);

std::atomic<long> g_live_values{0};
thread_local bool         g_dep_rec = false;
thread_local std::string* g_dep_cur = nullptr;
std::map<std::string, std::vector<std::string>> g_dep_graph;

std::string                  g_src_file;
thread_local int             g_src_line = 0;
thread_local const std::string* t_src_file = nullptr;

thread_local VelaWaitFn t_wait_hook = nullptr;

VP future_get(const std::shared_future<VP>& f) {
  VelaWaitFn hook = t_wait_hook;
  if (!hook) return f.get();
  return hook(f);
}

// ---------- 构造 ----------

VP mk_value() {
  return std::allocate_shared<Value>(vela::PoolAlloc<Value>());
}

VP mk_nil() { auto v = mk_value(); v->tag = Tag::Nil; return v; }

VP mk_pending(std::shared_future<VP> f) {
  auto v   = mk_value();
  v->tag   = Tag::Pending;
  v->pend  = std::make_shared<std::shared_future<VP>>(std::move(f));
  return v;
}

// 递归解到底: IO 操作也可能返回另一个 Pending。
VP force(const VP& v) {
  if (!v || v->tag != Tag::Pending || !v->pend) return v;
  VP r = future_get(*v->pend);
  return force(r);
}

VP mk_int(int64_t x) {
  auto v = mk_value(); v->tag = Tag::Int; v->i = x; return v;
}

VP mk_bigint(const BigInt& x) {
  // 落在 int64 范围内就**降级**成普通 Int。大数运算的结果常又变回小数字
  // (10^20 / 10^10), 不降级的话它会永远是大数, 每次运算都走字符串路径。
  if (x.fits_i64) return mk_int(x.small);
  auto v = mk_value();
  v->tag = Tag::BigInt;
  v->big = std::make_shared<BigInt>(x);
  return v;
}

VP mk_float(double x) {
  auto v = mk_value(); v->tag = Tag::Float; v->f = x; return v;
}

VP mk_bool(bool x) {
  auto v = mk_value(); v->tag = Tag::Bool; v->b = x; return v;
}

VP mk_str(const std::string& x) {
  auto v = mk_value(); v->tag = Tag::Str; v->s = x; return v;
}

VP mk_bytes(const std::string& x) {
  auto v = mk_value(); v->tag = Tag::Bytes; v->s = x; return v;
}

VP mk_list(std::vector<VP> xs) {
  auto v = mk_value(); v->tag = Tag::List; v->items = std::move(xs); return v;
}

VP mk_tuple(std::vector<VP> xs) {
  auto v = mk_value(); v->tag = Tag::Tuple; v->items = std::move(xs); return v;
}

VP mk_adt(const std::string& name, std::vector<VP> args) {
  auto v = mk_value();
  v->tag = Tag::Adt; v->s = name; v->items = std::move(args); return v;
}

VP mk_record(std::vector<std::pair<std::string, VP>> fs) {
  auto v = mk_value();
  v->tag = Tag::Record; v->fields = std::move(fs); return v;
}

VP retag_record(const VP& v, const std::string& tag) {
  if (!v || v->tag != Tag::Record || v->s == tag) return v;
  auto w = mk_value();
  w->tag = Tag::Record;
  w->fields = v->fields;
  w->s = tag;
  return w;
}

VP mk_map(std::vector<std::pair<VP, VP>> es) {
  auto v = mk_value();
  v->tag = Tag::Map;
  HamtP root;
  for (const auto& e : es) {
    size_t h = 0;
    map_key_hash(e.first, h);
    bool replaced = false;
    root = hamt_insert(std::move(root), h, e.first, e.second, 0, replaced);
  }
  v->hamt = std::move(root);
  // **不**把传进来的顺序当成迭代顺序: 字面量 `{b: 1, a: 2}` 和
  // `map.set` 一层层搭出来的同一张表必须长得一样, 否则"内容相同"就没法
  // 保证"输出相同"。第一次访问时从 trie 展开, 代价 O(n), 一次。
  return v;
}

VP mk_range(int64_t lo, int64_t hi) {
  auto v = mk_value();
  v->tag = Tag::Range;
  // items 存两个端点。区间不物化 —— 物化就退化成 List 了, 那正是 `[1..10]`
  // 和 `1..10` 的区别。
  v->items.push_back(mk_int(lo));
  v->items.push_back(mk_int(hi));
  return v;
}

VP type_default(const VP& tv) {
  if (!tv || tv->tag != Tag::TypeVal) return nullptr;
  const std::string& n = tv->s;
  if (n == "Int")   return mk_int(0);
  if (n == "Float") return mk_float(0.0);
  if (n == "Str")   return mk_str("");
  if (n == "Bool")  return mk_bool(false);
  if (n == "Nil")   return mk_nil();
  // 容器的零值就是空容器, 不用猜。
  if (n == "List")  return mk_list({});
  if (n == "Map")   return mk_map({});
  if (n == "Set")   return mk_set({});
  return nullptr;   // ADT / Record 没有公认的零值: 哪个构造器算零是用户的决定
}

VP mk_builtin(int id) {
  auto v = mk_value(); v->tag = Tag::Builtin; v->builtin_id = id; return v;
}

VP mk_typeval(const std::string& name) {
  auto v = mk_value();
  v->tag = Tag::TypeVal; v->s = name;
  return v;
}

// ---------- 取值 ----------

bool is_num(const VP& v) {
  return v && (v->tag == Tag::Int || v->tag == Tag::Float || v->tag == Tag::BigInt);
}

bool is_int(const VP& v) { return v && (v->tag == Tag::Int || v->tag == Tag::BigInt); }

int64_t as_int(const VP& v) {
  if (!v) fail("nil value");
  if (v->tag == Tag::Int) return v->i;
  if (v->tag == Tag::BigInt) {
    if (v->big && v->big->fits_i64) return v->big->small;
    fail("integer too large for int64: " + repr(v));
  }
  if (v->tag == Tag::Float) return (int64_t)v->f;
  if (v->tag == Tag::Bool) return v->b ? 1 : 0;
  fail("expected Int, got " + repr(v));
}

double as_float(const VP& v) {
  if (!v) fail("nil value");
  if (v->tag == Tag::Float) return v->f;
  if (v->tag == Tag::Int) return (double)v->i;
  if (v->tag == Tag::BigInt) return v->big ? big_to_double(*v->big) : 0.0;
  fail("expected a number, got " + repr(v));
}

const std::string& as_str(const VP& v) {
  if (!v || v->tag != Tag::Str) fail("expected Str, got " + (v ? repr(v) : "nil"));
  return v->s;
}

// ---------- 类型名 / 模块名 ----------

const char* tag_type_name(Tag t) {
  switch (t) {
    case Tag::Nil:     return "Nil";
    case Tag::Int:     return "Int";
    // 大整数在类型上仍然是 Int —— 用户看不见这个 tag
    case Tag::BigInt:  return "Int";
    case Tag::Float:   return "Float";
    case Tag::Bool:    return "Bool";
    case Tag::Str:     return "Str";
    case Tag::Bytes:   return "Bytes";
    case Tag::Set:     return "Set";
    case Tag::List:    return "List";
    case Tag::Tuple:   return "Tuple";
    case Tag::Adt:     return "Adt";
    case Tag::Record:  return "Record";
    case Tag::Map:     return "Map";
    case Tag::Fn:      return "Fn";
    case Tag::Builtin: return "Builtin";
    case Tag::TypeVal: return "Type";
    case Tag::Range:   return "Range";
    // 没 force 过的 future。正常路径上读值之前都会先 force(), 能走到这里
    // 说明有地方漏了 —— 名字照样要给, 否则报错文案里是空的。
    case Tag::Pending: return "Pending";
  }
  return "?";
}

bool is_builtin_type_name(const std::string& s) {
  return s == "Int" || s == "Float" || s == "Str" || s == "Bytes" || s == "Bool" || s == "Nil";
}

bool is_std_module(const std::string& m) { return m.rfind("std.", 0) == 0; }

std::string strip_std_prefix(const std::string& m) {
  return is_std_module(m) ? m.substr(4) : m;
}

bool truthy(const VP& v) {
  // 条件位置只接受 Bool。隐式真值(0 为假、非空为真)是 bug 温床:
  // `if x` 里 x 是 Int 时, 用户以为在判断"有值", 实际在判断"非零"。
  if (!v) fail("expected Bool, got nil");
  if (v->tag != Tag::Bool) fail(std::string("expected Bool, got ") + tag_type_name(v->tag));
  return v->b;
}

// ---------- 相等 ----------

bool equal(const VP& a, const VP& b) {
  if (!a || !b) return a == b;
  // **两个都是整数就先按整数比** —— 不走 double。
  // 超过 2^53 之后 double 表示不精确, 9223372036854775808 和
  // ...807 会转成同一个 double, 于是 != 判成相等。
  if (is_int(a) && is_int(b) &&
      (a->tag == Tag::BigInt || b->tag == Tag::BigInt)) {
    BigInt A = (a->tag == Tag::BigInt && a->big) ? *a->big : BigInt(a->i);
    BigInt B = (b->tag == Tag::BigInt && b->big) ? *b->big : BigInt(b->i);
    return A.cmp(B) == 0;
  }
  // **两个都是数值就先按数值比** —— 必须在 tag 比较之前。
  // Int 和 Float 是不同的 tag, 放在后面的话 0 == 0.0 会在 tag 那一步
  // 直接返回 false。规范 7.2 说 Int 是 Float 的子类型, 那它们就得能互相比较。
  if (is_num(a) && is_num(b)) return as_float(a) == as_float(b);
  // 类型值和同名字符串算相等: type(a) == "Int" 这种写法在 type() 出现之前
  // 就有, 兼容期不能让它突然变 false。两个方向都走这里。
  if (a->tag != b->tag) {
    // 类型值和同名字符串算相等: `type(a) == "Int"` 是 type() 出现之前的老写法,
    // 留着不让它突然变 false。
    if ((a->tag == Tag::TypeVal && b->tag == Tag::Str) ||
        (a->tag == Tag::Str && b->tag == Tag::TypeVal))
      return a->s == b->s;
    // 类型值和同名**构造子**算相等: type(Ok(1)) 给的是 TypeVal("Ok"), 而
    // 写出来的 `Ok` 是个零参构造子值(tag=Adt)。两者名字相同就是同一个东西
    // —— 否则 `type(x) == Ok` 和 `type(x) == Int` 会一个能过一个不能。
    if ((a->tag == Tag::TypeVal && b->tag == Tag::Adt) ||
        (a->tag == Tag::Adt && b->tag == Tag::TypeVal))
      return a->s == b->s;
    return false;
  }
  switch (a->tag) {
    case Tag::Nil:   return true;
    case Tag::Bool:  return a->b == b->b;
    case Tag::Str:   return a->s == b->s;
    case Tag::Bytes: return a->s == b->s;
    case Tag::TypeVal: return a->s == b->s;
    case Tag::Range:
      // 闭区间按两个端点比: 1..10 和 1..10 相等, 不管它们是怎么构造的。
      return a->items.size() == 2 && b->items.size() == 2 &&
             equal(a->items[0], b->items[0]) && equal(a->items[1], b->items[1]);
    case Tag::Adt:
      if (a->s != b->s) return false;
      // fallthrough
    case Tag::List:
    case Tag::Tuple: {
      if (a->items.size() != b->items.size()) return false;
      for (size_t k = 0; k < a->items.size(); ++k)
        if (!equal(a->items[k], b->items[k])) return false;
      return true;
    }
    case Tag::Record: {
      if (a->fields.size() != b->fields.size()) return false;
      for (size_t k = 0; k < a->fields.size(); ++k) {
        if (a->fields[k].first != b->fields[k].first) return false;
        if (!equal(a->fields[k].second, b->fields[k].second)) return false;
      }
      return true;
    }
    case Tag::Map: {
      if (map_entries(a).size() != map_entries(b).size()) return false;
      for (auto& e : map_entries(a)) {
        VP other = map_get(b, e.first);
        if (!other || !equal(e.second, other)) return false;
      }
      return true;
    }
    case Tag::Set: {
      if (map_entries(a).size() != map_entries(b).size()) return false;
      for (auto& e : map_entries(a))
        if (!set_has(b, e.first)) return false;
      return true;
    }
    default: return a.get() == b.get();
  }
}

static std::string fn_sig_text(const VP& v, const char* head) {
  std::string sig = head;
  sig += "(";
  if (v && v->fn) {
    for (size_t k = 0; k < v->fn->params.size(); ++k) {
      if (k) sig += ", ";
      sig += (k < v->fn->param_types.size() && !v->fn->param_types[k].empty())
                 ? v->fn->param_types[k] : std::string("Any");
    }
    sig += ") -> ";
    sig += v->fn->ret_type.empty() ? std::string("Any") : v->fn->ret_type;
  } else {
    sig += ") -> Any";
  }
  return sig;
}

std::string fn_value_sig(const VP& v) {
  if (!v || !v->fn) return "fn";
  return fn_sig_text(v, "fn");
}

VP type_value_of(const VP& v) {
  if (!v) return mk_typeval("Nil");
  switch (v->tag) {
    case Tag::Nil:     return mk_typeval("Nil");
    // 类型值是**一等值**: `type(0)` 和写在源码里的 `Int` 是同一个 TypeVal。
    // 可调用性由 TypeVal 本身决定 (bc_vm.cpp start_call), 不靠内建表。
    case Tag::Int:     return mk_typeval("Int");
    // 大整数在类型上就是 Int, 用户看不见这个 tag
    case Tag::BigInt:  return mk_typeval("Int");
    case Tag::Float:   return mk_typeval("Float");
    case Tag::Bool:    return mk_typeval("Bool");
    case Tag::Str:     return mk_typeval("Str");
    case Tag::Bytes:   return mk_typeval("Bytes");
    case Tag::Set:     return mk_typeval("Set");
    case Tag::List:    return mk_typeval("List");
    case Tag::Tuple:   return mk_typeval("Tuple");
    case Tag::Record:  return mk_typeval("Record");
    case Tag::Map:     return mk_typeval("Map");
    // ADT 给**构造子的名字**(Ok / Circle / Empty), 不是笼统的 "Adt"。
    //
    // "Adt" 对用户没用: 写 type(x) 想知道的就是"这是哪个变体"。规范 7.1 的
    // 类型表里 Adt 那一行的"内容"列写的也是"构造器名"。
    //
    // 代价是 type(Ok(1)) == Result 不成立 —— 运行时不记录"构造子属于哪个
    // 类型定义"。要那个得在编译期把 variant_of 表带进字节码, 而目前没有
    // 任何用例需要它。
    case Tag::Adt:
      return mk_typeval(v->s.empty() ? "Adt" : v->s);
    // 用户函数: 给**签名**, 不是笼统的 "Fn"。
    //
    // 和 ADT 给构造子名一个道理 —— 写 type(f) 的人想知道的是"这函数收什么、
    // 给什么", 而 "Fn" 一个字都没答。没标注的参数写 Any, 没标注的返回也是
    // Any: 那是事实, 不是缺省。
    case Tag::Fn: {
      if (!v->fn) return mk_typeval("Fn");
      return mk_typeval(fn_sig_text(v, "Fn"));
    }
    // 内建的签名没存(表里只有名字和 arity), 所以只能给 Fn。
    case Tag::Builtin: return mk_typeval("Fn");
    case Tag::TypeVal: return mk_typeval("Type");
    case Tag::Range:   return mk_typeval("Range");
    // 问的是"值是什么类型", 不是"还没算出来"这件事: 先算出来再答。
    case Tag::Pending: return type_value_of(force(v));
  }
  return mk_typeval("Any");
}

// ---------- 打印 ----------

static std::string fmt_double(double d) {
  // 用最短往返表示: str(0.1) 是 "0.1", 不是 "0.10000000000000001"。
  // 17 位有效数字能保证往返, 但那是"能读回来", 不是"人想看到的样子"。
  if (std::isnan(d)) return "nan";
  if (std::isinf(d)) return d < 0 ? "-inf" : "inf";
  char buf[64];
  auto res = std::to_chars(buf, buf + sizeof(buf), d);
  std::string s(buf, res.ptr);
  // 整数值补小数点, 让 1.0 和 1 看上去是两种类型
  if (s.find('.') == std::string::npos && s.find('e') == std::string::npos &&
      s.find("inf") == std::string::npos && s.find("nan") == std::string::npos)
    s += ".0";
  return s;
}

std::string utf8_char_at(const std::string& s, int64_t i) {
  if (i < 0) return std::string();
  size_t off = 0;
  int64_t idx = 0;
  while (off < s.size()) {
    unsigned char b = (unsigned char)s[off];
    size_t n = 1;
    if (b >= 0xF0) n = 4;
    else if (b >= 0xE0) n = 3;
    else if (b >= 0xC0) n = 2;
    if (off + n > s.size()) n = 1;          // 残缺序列按单字节处理
    if (idx == i) return s.substr(off, n);
    off += n;
    idx += 1;
  }
  return std::string();
}

std::string repr(const VP& v) {
  if (!v) return "Nil";
  // 展示/格式化需要读取值内容: 未就绪值（包括容器里的元素）必须先解析,
  // 不能让用户看见实现细节 <pending>。
  if (v->tag == Tag::Pending) return repr(force(v));
  switch (v->tag) {
    case Tag::Nil:   return "Nil";
    case Tag::Int:   return std::to_string(v->i);
    case Tag::BigInt: return v->big ? big_to_string(*v->big) : "0";
    case Tag::Float: return fmt_double(v->f);
    case Tag::Bool:  return v->b ? "true" : "false";
    case Tag::Bytes: {
      std::string out = "b\"";
      for (unsigned char ch : v->s) {
        if (ch == '\\') out += "\\\\";
        else if (ch == '"') out += "\\\"";
        else if (ch == '\n') out += "\\n";
        else if (ch == '\t') out += "\\t";
        else if (ch == '\r') out += "\\r";
        else if (ch >= 0x20 && ch < 0x7f) out += (char)ch;
        else {
          char hex[8];
          std::snprintf(hex, sizeof hex, "\\x%02x", ch);
          out += hex;
        }
      }
      return out + "\"";
    }
    case Tag::Str: {
      std::string out = "\"";
      for (char c : v->s) {
        if (c == '"') out += "\\\"";
        else if (c == '\\') out += "\\\\";
        else if (c == '\n') out += "\\n";
        else out += c;
      }
      return out + "\"";
    }
    case Tag::List: {
      std::string out = "[";
      for (size_t k = 0; k < v->items.size(); ++k) {
        if (k) out += ", ";
        out += repr(v->items[k]);
      }
      return out + "]";
    }
    case Tag::Tuple: {
      std::string out = "(";
      for (size_t k = 0; k < v->items.size(); ++k) {
        if (k) out += ", ";
        out += repr(v->items[k]);
      }
      return out + ")";
    }
    case Tag::Adt: {
      if (v->items.empty()) return v->s;
      std::string out = v->s + "(";
      for (size_t k = 0; k < v->items.size(); ++k) {
        if (k) out += ", ";
        out += repr(v->items[k]);
      }
      return out + ")";
    }
    case Tag::Record: {
      // record 的写法是 `( x: 1 )`, 回显跟着走 —— 打印出来的东西应该能
      // 原样粘回 REPL。Map 用花括号, 两种值在显示上就分得开。
      if (v->fields.empty()) return "()";
      std::string out = "(";
      for (size_t k = 0; k < v->fields.size(); ++k) {
        if (k) out += ", ";
        out += v->fields[k].first + ": " + repr(v->fields[k].second);
      }
      return out + ")";
    }
    case Tag::Map: {
      std::string out = "{";
      for (size_t k = 0; k < map_entries(v).size(); ++k) {
        if (k) out += ", ";
        out += repr(map_entries(v)[k].first) + ": " + repr(map_entries(v)[k].second);
      }
      return out + "}";
    }
    case Tag::Set: {
      const auto& es = map_entries(v);
      if (es.empty()) return "{/}";
      std::string out = "{";
      for (size_t k = 0; k < es.size(); ++k) {
        if (k) out += ", ";
        out += repr(es[k].first);
      }
      return out + "}";
    }
    case Tag::Fn:      return "<fn>";
    case Tag::Builtin: return "<builtin>";
    // 类型值按名字裸出: print(type(1)) 是 Int, 和"字符串要有引号"的规则分开,
    // 因为类型值不是字符串。
    case Tag::TypeVal: return v->s;
    case Tag::Range:
      if (v->items.size() != 2) return "?..?";
      return repr(v->items[0]) + ".." + repr(v->items[1]);
    // 不该被看见: repr 的调用方都先 force。真看见了也别崩, 给个能认出来的
    // 占位符, 比返回 "?" 强 —— "?" 在别处是"认不出的类型", 这里得区分开。
    case Tag::Pending: return "<pending>";
  }
  return "?";
}

VP field_of(const VP& rec, const std::string& name) {
  if (!rec || rec->tag != Tag::Record) return nullptr;
  for (auto& f : rec->fields)
    if (f.first == name) return f.second;
  return nullptr;
}

// ---------- Map ----------

static HamtP hamt_insert(HamtP node, size_t hash, const VP& k, const VP& v,
                         int shift, bool& replaced) {
  if (!node) return mk_leaf(hash, {{k, v}});
  if (node->leaf) {
    if (node->hash == hash) {
      auto b = node->bucket;
      for (auto& e : b) {
        if (equal(e.first, k)) {
          e.second = v;
          replaced = true;
          return mk_leaf(hash, std::move(b));
        }
      }
      b.push_back({k, v});
      return mk_leaf(hash, std::move(b));
    }
    return merge_leaves(node, mk_leaf(hash, {{k, v}}), shift);
  }
  unsigned char idx = (unsigned char)((hash >> shift) & kHamtMask);
  auto kids = node->kids;
  for (auto& kid : kids) {
    if (kid.first != idx) continue;
    kid.second = hamt_insert(kid.second, hash, k, v, shift + kHamtBits, replaced);
    return mk_branch(std::move(kids));
  }
  kids.push_back({idx, mk_leaf(hash, {{k, v}})});
  std::sort(kids.begin(), kids.end(),
            [](const auto& x, const auto& y) { return x.first < y.first; });
  return mk_branch(std::move(kids));
}

static VP hamt_get(const HamtP& node, size_t hash, const VP& k, int shift) {
  if (!node) return nullptr;
  if (node->leaf) {
    if (node->hash != hash) return nullptr;
    for (const auto& e : node->bucket)
      if (equal(e.first, k)) return e.second;
    return nullptr;
  }
  unsigned char idx = (unsigned char)((hash >> shift) & kHamtMask);
  for (const auto& kid : node->kids)
    if (kid.first == idx) return hamt_get(kid.second, hash, k, shift + kHamtBits);
  return nullptr;
}

// 键的哈希。只认三类可哈希的标量; 别的类型返回 false, 整个 Map 就退回线性。
// 之所以不硬算 Float 和容器: 它们的相等语义(1 和 1.0 不相等、结构相等)
// 要保证"相等就一定同哈希", 代价和收益不成比例。
static bool map_key_hash(const VP& k, size_t& out) {
  if (!k) return false;
  // 结构哈希: 和 equal 对齐。移位 + 异或混合元素哈希, 不依赖容器地址。
  auto fold = [](uint64_t h, uint64_t v) -> uint64_t {
    h ^= v + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2);
    return (h << 13) | (h >> 51);
  };
  auto hash_items = [&](uint64_t seed, const std::vector<VP>& xs, uint64_t& h) -> bool {
    h = fold(seed, xs.size());
    for (const VP& x : xs) {
      size_t eh = 0;
      if (!map_key_hash(x, eh)) return false;
      h = fold(h, (uint64_t)eh);
    }
    return true;
  };
  uint64_t h = 0;
  switch (k->tag) {
    case Tag::Int:
      out = std::hash<int64_t>()(k->i);
      return true;
    case Tag::Bool:
      out = k->b ? 0x9e37u : 0x85ebu;
      return true;
    case Tag::Str:
      // 保持原来的字符串哈希，已有 Map 的迭代顺序（哈希顺序）不漂移。
      out = std::hash<std::string>()(k->s);
      return true;
    case Tag::Bytes:
      // Bytes 比 Str 还直接：内容直接进哈希（与 Str 同哈希不冲突，桶内按标签再比）。
      out = std::hash<std::string>()(k->s);
      return true;
    case Tag::Tuple:
    case Tag::List: {
      if (!hash_items(k->tag == Tag::Tuple ? 0x243f6a8885a308d3ULL
                                           : 0x13198a2e03707344ULL,
                      k->items, h))
        return false;
      out = (size_t)h;
      return true;
    }
    case Tag::Adt: {
      h = fold(0x9e3779b97f4a7c15ULL, std::hash<std::string>()(k->s));
      if (!hash_items(h, k->items, h)) return false;
      out = (size_t)h;
      return true;
    }
    case Tag::Record: {
      h = 0x452821e638d01377ULL;
      for (const auto& f : k->fields) {
        size_t vh = 0;
        if (!map_key_hash(f.second, vh)) return false;
        h = fold(h, std::hash<std::string>()(f.first));
        h = fold(h, (uint64_t)vh);
      }
      out = (size_t)h;
      return true;
    }
    case Tag::Set: {
      // 集合无序: 元素哈希异或(再混入每个元素的混合值), 和 equal 无关顺序一致。
      uint64_t acc = 0;
      for (const auto& e : map_entries(k)) {
        size_t eh = 0;
        if (!map_key_hash(e.first, eh)) return false;
        acc ^= fold(0x517cc1b727220a95ULL, (uint64_t)eh);
      }
      out = (size_t)fold(acc, map_entries(k).size());
      return true;
    }
    case Tag::Range: {
      if (k->items.size() != 2) return false;
      size_t a = 0, b = 0;
      if (!map_key_hash(k->items[0], a) || !map_key_hash(k->items[1], b))
        return false;
      out = (size_t)fold(fold(0x6c62272e07bb0142ULL, a), b);
      return true;
    }
    default:
      return false;
  }
}

// 线性建索引。任何一个键哈希不了就返回 nullptr —— 半张索引比没有更危险,
// 查不到的键会被当成"不存在"。
// 把 trie 展开成序列, 按哈希顺序。第一次访问时做, 之后缓存。
static void hamt_walk(const HamtP& node, std::vector<std::pair<VP, VP>>& out) {
  if (!node) return;
  if (node->leaf) {
    for (const auto& e : node->bucket) out.push_back(e);
    return;
  }
  for (const auto& kid : node->kids) hamt_walk(kid.second, out);
}

VP mk_set(std::vector<VP> keys) {
  auto v = mk_value();
  v->tag = Tag::Set;
  HamtP root;
  VP nil = mk_nil();
  for (const VP& k : keys) {
    size_t h = 0;
    map_key_hash(k, h);
    bool replaced = false;
    root = hamt_insert(std::move(root), h, k, nil, 0, replaced);
  }
  v->hamt = std::move(root);
  return v;
}

const std::vector<std::pair<VP, VP>>& map_entries(const VP& v) {
  static const std::vector<std::pair<VP, VP>> kEmpty;
  if (!v || (v->tag != Tag::Map && v->tag != Tag::Set)) return kEmpty;
  if (!v->entries_ready) {
    v->entries.clear();
    hamt_walk(v->hamt, v->entries);
    v->entries_ready = true;
  }
  return v->entries;
}

VP map_get(const VP& m, const VP& k) {
  if (!m || (m->tag != Tag::Map && m->tag != Tag::Set)) return nullptr;
  size_t h = 0;
  map_key_hash(k, h);
  return hamt_get(m->hamt, h, k, 0);
}

bool map_has(const VP& m, const VP& k) { return map_get(m, k) != nullptr; }

bool set_has(const VP& s, const VP& k) {
  if (!s || s->tag != Tag::Set) return false;
  return map_has(s, k);
}

VP map_set(const VP& m, const VP& k, const VP& v) {
  HamtP root;
  if (m && m->tag == Tag::Map) root = m->hamt;
  size_t h = 0;
  map_key_hash(k, h);
  bool replaced = false;
  root = hamt_insert(std::move(root), h, k, v, 0, replaced);
  auto out = mk_value();
  out->tag = Tag::Map;
  out->hamt = std::move(root);
  return out;
}

VP map_remove(const VP& m, const VP& k) {
  std::vector<std::pair<VP, VP>> es;
  if (m && m->tag == Tag::Map) {
    for (auto& e : map_entries(m))
      if (!equal(e.first, k)) es.push_back(e);
  }
  return mk_map(std::move(es));
}

VP set_add(const VP& s, const VP& k) {
  HamtP root;
  if (s && s->tag == Tag::Set) root = s->hamt;
  size_t h = 0;
  map_key_hash(k, h);
  bool replaced = false;
  root = hamt_insert(std::move(root), h, k, mk_nil(), 0, replaced);
  auto out = mk_value();
  out->tag = Tag::Set;
  out->hamt = std::move(root);
  return out;
}

VP set_remove(const VP& s, const VP& k) {
  std::vector<VP> ks;
  if (s && s->tag == Tag::Set) {
    for (auto& e : map_entries(s))
      if (!equal(e.first, k)) ks.push_back(e.first);
  }
  return mk_set(std::move(ks));
}

// ---------- 环境 ----------

EnvP env_extend(const EnvP& parent, const std::string& n, VP v) {
  auto e = std::allocate_shared<Env>(vela::PoolAlloc<Env>());
  e->parent = parent;
  e->name = n;
  e->val = std::move(v);
  return e;
}

EnvP env_extend_fut(const EnvP& parent, const std::string& n,
                    std::shared_future<VP> f) {
  auto e = std::allocate_shared<Env>(vela::PoolAlloc<Env>());
  e->parent = parent;
  e->name = n;
  e->fut = std::make_shared<std::shared_future<VP>>(std::move(f));
  return e;
}

VP env_lookup(const EnvP& env, const std::string& name) {
  // 记依赖: 求值当前绑定时读到的每个名字。
  if (g_dep_rec && g_dep_cur) {
    auto& v = g_dep_graph[*g_dep_cur];
    if (std::find(v.begin(), v.end(), name) == v.end()) v.push_back(name);
  }
  for (EnvP e = env; e; e = e->parent) {
    if (e->name == name) {
      if (e->fut) return future_get(*e->fut);
      return e->val;
    }
  }
  return nullptr;
}

void fail(const std::string& msg) {
  // 位置取**当前执行帧**的文件: 标准库出错时该指向 lib/std/xxx.vela, 而不是
  // 停在用户那句调用上。g_src_file 只在没有帧信息时兜底。
  const std::string& f = (t_src_file && !t_src_file->empty()) ? *t_src_file : g_src_file;
  if (!f.empty() && g_src_line > 0)
    throw VelaError(f + ":" + std::to_string(g_src_line) + ": " + msg);
  throw VelaError("vela: " + msg);
}

void fail_contract(const std::string& msg) {
  const std::string& f = (t_src_file && !t_src_file->empty()) ? *t_src_file : g_src_file;
  if (!f.empty() && g_src_line > 0)
    throw VelaError(f + ":" + std::to_string(g_src_line) + ": " + msg, "contract");
  throw VelaError("vela: " + msg, "contract");
}

// ---------------- 迭代协议 ----------------
//
// 全部知识都在这里: 哪些形态能被 for 遍历、遍历时每个元素长什么样。
// VM 那边只管调这个函数, 不自己判 tag。

bool as_iterable(const VP& v, std::vector<VP>& out, std::string& why) {
  out.clear();
  why.clear();
  if (!v) {
    why = "Nil is not iterable";
    return false;
  }
  switch (v->tag) {
    case Tag::Tuple:
      // 异构的: (1, "a", 2.5) 迭代出来是三个不同类型的值。Tuple 本来就是
      // 有序的, 迭代它和"按下标取"是同一件事, 没有理由不让。
      out = v->items;
      return true;
    case Tag::List:
      out = v->items;
      return true;
    case Tag::Range: {
      // 惰性区间在这里展开一次 —— for 的驱动器拿到的是同一份序列, 但它
      // 本来就要逐个元素跑, 所以展开不浪费。
      if (v->items.size() != 2) return false;
      int64_t lo = as_int(v->items[0]);
      int64_t hi = as_int(v->items[1]);
      if (lo > hi) return true;   // 空区间
      if ((uint64_t)(hi - lo) > 50000000ull) {
        why = "range is too large to materialize (" + std::to_string(hi - lo + 1) +
              " elements)";
        return false;
      }
      out.reserve((size_t)(hi - lo + 1));
      for (int64_t i = lo; i <= hi; ++i) out.push_back(mk_int(i));
      return true;
    }
    case Tag::Map:
      out.reserve(map_entries(v).size());
      for (auto& e : map_entries(v))
        out.push_back(mk_tuple(std::vector<VP>{e.first, e.second}));
      return true;
    case Tag::Set:
      out.reserve(map_entries(v).size());
      for (auto& e : map_entries(v)) out.push_back(e.first);
      return true;
    case Tag::Bytes: {
      out.reserve(v->s.size());
      for (unsigned char ch : v->s) out.push_back(mk_int((int64_t)ch));
      return true;
    }
    case Tag::Str: {
      // 按码点拆。中文的 "中" 是一个元素, 不是三个字节。
      const std::string& t = v->s;
      out.reserve(t.size());
      for (size_t i = 0; i < t.size();) {
        unsigned char c = (unsigned char)t[i];
        size_t n = 1;
        if ((c & 0xE0) == 0xC0) n = 2;
        else if ((c & 0xF0) == 0xE0) n = 3;
        else if ((c & 0xF8) == 0xF0) n = 4;
        if (i + n > t.size()) n = 1;
        out.push_back(mk_str(t.substr(i, n)));
        i += n;
      }
      return true;
    }
    default:
      // why 只放**类型名**, 整句由调用方拼 —— 这里塞整句的话, VM 那边再套
      // 一层模板就会读出 "for cannot iterate over Adt is not iterable"。
      //
      // ADT 给构造子名(和 type() 一致): 用户写的是 `T(1)`, 他认识的是 T。
      why = (v->tag == Tag::Adt && !v->s.empty()) ? v->s
                                                  : std::string(tag_type_name(v->tag));
      return false;
  }
}

// ===========================================================================
// C ABI for external functions — the implementation behind include/vela.h.
//
// 外部库不链接本程序: 它把 include/vela.h 里的 `vela_api_table` 留空, Vela
// 在 dlopen 之后把自己的函数表写进去。所以这里编出来的是**被注入**的那一份。
//
// vela_value 是不透明句柄, 内部就是 VP (shared_ptr<Value>):
//   借用 (参数 / at / field) 传 &vp, 调用期间有效;
//   新建 (mk_*) 返回 new VP(...), 所有权交给调用方, 由它 delete。
// ===========================================================================
namespace {
inline const VP* as_vp(const vela_value* v) { return reinterpret_cast<const VP*>(v); }
inline vela_value* borrow(const VP* p) {
  return reinterpret_cast<vela_value*>(const_cast<VP*>(p));
}
}  // namespace

extern "C" {

static thread_local std::string g_ffi_err;

static vela_tag api_tag_of(const vela_value* v) {
  const VP* p = as_vp(v);
  if (!p || !*p) return VELA_TAG_NIL;
  switch ((*p)->tag) {
    case Tag::Int:     return VELA_TAG_INT;
    case Tag::BigInt:  return VELA_TAG_BIGINT;
    case Tag::Float:   return VELA_TAG_FLOAT;
    case Tag::Bool:    return VELA_TAG_BOOL;
    case Tag::Str:     return VELA_TAG_STR;
    case Tag::Bytes:   return VELA_TAG_BYTES;
    case Tag::Set:     return VELA_TAG_SET;
    case Tag::List:    return VELA_TAG_LIST;
    case Tag::Tuple:   return VELA_TAG_TUPLE;
    case Tag::Adt:     return VELA_TAG_ADT;
    case Tag::Record:  return VELA_TAG_RECORD;
    case Tag::Map:     return VELA_TAG_MAP;
    case Tag::Range:   return VELA_TAG_RANGE;
    case Tag::Fn:      return VELA_TAG_FN;
    case Tag::Builtin: return VELA_TAG_BUILTIN;
    case Tag::TypeVal: return VELA_TAG_TYPE;
    default:           return VELA_TAG_NIL;
  }
}

static const char* api_type_name(const vela_value* v) {
  const VP* p = as_vp(v);
  return (p && *p) ? tag_type_name((*p)->tag) : "Nil";
}

static int api_is_int(const vela_value* v) {
  const VP* p = as_vp(v);
  return p && *p && ((*p)->tag == Tag::Int || (*p)->tag == Tag::BigInt);
}

static int api_int_fits(const vela_value* v, int64_t* out) {
  const VP* p = as_vp(v);
  if (!p || !*p || (*p)->tag != Tag::Int) return 0;
  if (out) *out = (*p)->i;
  return 1;
}

static int64_t api_as_int(const vela_value* v) {
  const VP* p = as_vp(v);
  if (!p || !*p) { g_ffi_err = "value is not an integer"; return 0; }
  if ((*p)->tag == Tag::Int) return (*p)->i;
  if ((*p)->tag == Tag::BigInt) {
    g_ffi_err = "integer does not fit in int64; use vela_int_digits";
    return 0;
  }
  g_ffi_err = "value is not an integer";
  return 0;
}

static char* api_int_digits(const vela_value* v) {
  const VP* p = as_vp(v);
  if (!p || !*p) return nullptr;
  std::string s;
  if ((*p)->tag == Tag::Int) s = std::to_string((*p)->i);
  else if ((*p)->tag == Tag::BigInt) s = big_to_string(*(*p)->big);
  else return nullptr;
  char* out = (char*)std::malloc(s.size() + 1);
  if (!out) return nullptr;
  ::memcpy(out, s.c_str(), s.size() + 1);
  return out;
}

static double api_as_float(const vela_value* v) {
  const VP* p = as_vp(v);
  if (!p || !*p) { g_ffi_err = "value is not a float"; return 0.0; }
  if ((*p)->tag == Tag::Float) return (*p)->f;
  if ((*p)->tag == Tag::Int) return (double)(*p)->i;
  g_ffi_err = "value is not a float";
  return 0.0;
}

static int api_as_bool(const vela_value* v) {
  const VP* p = as_vp(v);
  if (p && *p && (*p)->tag == Tag::Bool) return (*p)->b ? 1 : 0;
  g_ffi_err = "value is not a bool";
  return 0;
}

static const char* api_as_str(const vela_value* v) {
  const VP* p = as_vp(v);
  if (p && *p && (*p)->tag == Tag::Str) return (*p)->s.c_str();
  g_ffi_err = "value is not a string";
  return "";
}

static size_t api_str_len(const vela_value* v) {
  const VP* p = as_vp(v);
  return (p && *p && (*p)->tag == Tag::Str) ? (*p)->s.size() : 0;
}

static size_t api_len(const vela_value* v) {
  const VP* p = as_vp(v);
  if (!p || !*p) return 0;
  const Value& x = **p;
  if (x.tag == Tag::Str || x.tag == Tag::Bytes) return x.s.size();
  if (x.tag == Tag::Record) return x.fields.size();
  if (x.tag == Tag::Map || x.tag == Tag::Set) return map_entries(*p).size();
  return x.items.size();
}

static const vela_value* api_at(const vela_value* v, size_t i) {
  const VP* p = as_vp(v);
  if (!p || !*p) return nullptr;
  const Value& x = **p;
  if (x.tag != Tag::List && x.tag != Tag::Tuple && x.tag != Tag::Adt) return nullptr;
  if (i >= x.items.size()) return nullptr;
  return borrow(&x.items[i]);
}

static const vela_value* api_field(const vela_value* v, const char* name) {
  const VP* p = as_vp(v);
  if (!p || !*p || !name) return nullptr;
  const Value& x = **p;
  if (x.tag != Tag::Record) return nullptr;
  for (const auto& f : x.fields)
    if (f.first == name) return borrow(&f.second);
  return nullptr;
}

static const vela_value* api_field_at(const vela_value* v, size_t i,
                                      const char** name) {
  const VP* p = as_vp(v);
  if (!p || !*p) return nullptr;
  const Value& x = **p;
  if (x.tag != Tag::Record || i >= x.fields.size()) return nullptr;
  if (name) *name = x.fields[i].first.c_str();
  return borrow(&x.fields[i].second);
}

static const vela_value* api_map_entry(const vela_value* v, size_t i,
                                       const vela_value** key) {
  const VP* p = as_vp(v);
  if (!p || !*p || (*p)->tag != Tag::Map) return nullptr;
  auto es = map_entries(*p);
  if (i >= es.size()) return nullptr;
  /* The temporary entry vector dies on return, so both borrowed handles must
   * stay alive in thread-local storage until the next map_entry call. */
  static thread_local VP s_key, s_val;
  s_key = es[i].first;
  s_val = es[i].second;
  if (key) *key = reinterpret_cast<const vela_value*>(&s_key);
  return reinterpret_cast<const vela_value*>(&s_val);
}

static const vela_value* api_map_get(const vela_value* v, const vela_value* key) {
  const VP* p = as_vp(v);
  const VP* k = as_vp(key);
  if (!p || !*p || !k || !*k) return nullptr;
  if ((*p)->tag != Tag::Map) return nullptr;
  for (const auto& e : map_entries(*p))
    if (equal(e.first, *k)) return borrow(&e.second);
  return nullptr;
}

static const vela_value* api_arg(const vela_value** argv, size_t argc, size_t i) {
  if (!argv || i >= argc) {
    g_ffi_err = "missing argument " + std::to_string(i);
    return nullptr;
  }
  return argv[i];
}

static vela_value* api_mk_nil(void) { return reinterpret_cast<vela_value*>(new VP(mk_nil())); }
static vela_value* api_mk_int(int64_t i) { return reinterpret_cast<vela_value*>(new VP(mk_int(i))); }
static vela_value* api_mk_float(double f) { return reinterpret_cast<vela_value*>(new VP(mk_float(f))); }
static vela_value* api_mk_bool(int b) { return reinterpret_cast<vela_value*>(new VP(mk_bool(b != 0))); }

static vela_value* api_mk_int_digits(const char* dec) {
  if (!dec) return nullptr;
  BigInt bi;
  if (!big_parse(dec, bi)) { g_ffi_err = "malformed integer"; return nullptr; }
  return reinterpret_cast<vela_value*>(new VP(mk_bigint(bi)));
}

static vela_value* api_mk_str(const char* s) {
  return reinterpret_cast<vela_value*>(new VP(mk_str(s ? std::string(s) : std::string())));
}
static vela_value* api_mk_str_n(const char* s, size_t n) {
  return reinterpret_cast<vela_value*>(new VP(mk_str(s ? std::string(s, n) : std::string())));
}
static vela_value* api_mk_str_own(char* s, size_t n) {
  if (!s) return nullptr;
  VP out = mk_str(std::string(s, n));
  std::free(s);
  return reinterpret_cast<vela_value*>(new VP(std::move(out)));
}
static vela_value* api_mk_tuple(const vela_value** items, size_t n) {
  std::vector<VP> xs;
  xs.reserve(n);
  for (size_t i = 0; i < n; ++i) {
    const VP* it = as_vp(items[i]);
    xs.push_back(it && *it ? *it : mk_nil());
  }
  return reinterpret_cast<vela_value*>(new VP(mk_tuple(std::move(xs))));
}

static vela_value* api_mk_adt(const char* ctor, const vela_value** args, size_t n) {
  if (!ctor) { g_ffi_err = "mk_adt: null constructor name"; return nullptr; }
  std::vector<VP> xs;
  xs.reserve(n);
  const vela_value** a = args;
  for (size_t i = 0; i < n && a; ++i) {
    const VP* it = as_vp(a[i]);
    xs.push_back(it && *it ? *it : mk_nil());
  }
  return reinterpret_cast<vela_value*>(new VP(mk_adt(ctor, std::move(xs))));
}

static vela_value* api_mk_record(const char* const* names, const vela_value** vals,
                                 size_t n) {
  std::vector<std::pair<std::string, VP>> fs;
  fs.reserve(n);
  for (size_t i = 0; i < n; ++i) {
    const VP* it = as_vp(vals[i]);
    fs.emplace_back(names[i], it && *it ? *it : mk_nil());
  }
  return reinterpret_cast<vela_value*>(new VP(mk_record(std::move(fs))));
}

static vela_value* api_copy(const vela_value* v) {
  const VP* p = as_vp(v);
  if (!p || !*p) return reinterpret_cast<vela_value*>(new VP(mk_nil()));
  return reinterpret_cast<vela_value*>(new VP(*p));
}

static vela_value* api_mk_list(const vela_value** items, size_t n) {
  std::vector<VP> xs;
  xs.reserve(n);
  for (size_t i = 0; i < n; ++i) {
    const VP* it = as_vp(items[i]);
    xs.push_back(it && *it ? *it : mk_nil());
  }
  return reinterpret_cast<vela_value*>(new VP(mk_list(std::move(xs))));
}

// 排空宿主队列。C 侧 os.exit 在退出前调它 —— 队列里还有 print 的话, 那些行
// 会跟着进程一起消失, 而"exit 之前的 print 必须落地"是用例明写着的。
static void api_flush_all(void) { io_drain(); }

// 时间片原语。真正干活的是 VM —— 它才知道这一片还剩多少、队列里有没有别人。
// 这两个壳子只是把 extern "C" 的函数表接到那上面。
static void api_yield_slice(void) { ffi_yield_slice(); }
static int  api_should_yield(void) { return ffi_should_yield(); }

static void api_set_error(const char* msg) { g_ffi_err = msg ? msg : ""; }
static const char* api_last_error(void) {
  return g_ffi_err.empty() ? nullptr : g_ffi_err.c_str();
}
static void api_str_free(char* s) { std::free(s); }

static void api_drop(vela_value* v) { delete reinterpret_cast<VP*>(v); }

static size_t api_bytes_len(const vela_value* v) {
  const VP* p = as_vp(v);
  return (p && *p && (*p)->tag == Tag::Bytes) ? (*p)->s.size() : 0;
}
static const char* api_bytes_data(const vela_value* v) {
  const VP* p = as_vp(v);
  return (p && *p && (*p)->tag == Tag::Bytes) ? (*p)->s.data() : nullptr;
}
static vela_value* api_mk_bytes(const char* data, size_t n) {
  return reinterpret_cast<vela_value*>(new VP(mk_bytes(std::string(data ? data : "", n))));
}
static vela_value* api_mk_map(const vela_value** keys, const vela_value** vals,
                              size_t n) {
  std::vector<std::pair<VP, VP>> es;
  es.reserve(n);
  for (size_t i = 0; i < n; ++i) {
    const VP* k = as_vp(keys[i]);
    const VP* v = as_vp(vals[i]);
    es.emplace_back(k && *k ? *k : mk_nil(), v && *v ? *v : mk_nil());
  }
  return reinterpret_cast<vela_value*>(new VP(mk_map(std::move(es))));
}

static const vela_api kApiTable = {
    api_tag_of,     api_type_name,   api_is_int,   api_int_fits,
    api_as_int,     api_int_digits,  api_as_float, api_as_bool,
    api_as_str,     api_str_len,     api_len,      api_at,
    api_field,      api_field_at,    api_map_entry, api_map_get, api_arg, api_mk_nil,
    api_mk_int,     api_mk_int_digits, api_mk_float, api_mk_bool,
    api_mk_str,     api_mk_str_n,    api_mk_str_own, api_mk_list,
    api_copy,       api_mk_tuple,    api_mk_adt,      api_mk_record,
    api_flush_all,
    api_yield_slice, api_should_yield,
    api_set_error,  api_last_error,  api_str_free, api_drop,
    api_bytes_len, api_bytes_data, api_mk_bytes, api_mk_map};

}  // extern "C"

// VM 要拿这张表填进外部库的 vela_api_table。放在 extern "C" 外面, 它只是
// 内部的取表函数, 不是给外部库看的接口。
const vela_api* ffi_api_table() { return &kApiTable; }

// 外部函数失败时设的那条消息。和 g_ffi_err 是同一份 —— 库调 vela_set_error,
// 这里取出来当诊断文案。
const char* ffi_last_error() { return api_last_error(); }
