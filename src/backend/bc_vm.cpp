/**
 * \file backend/bc_vm.cpp
 * \brief Vela 栈式虚拟机的执行侧 + 源码模块加载。
 * 分工: 编译器在 bc_compile.cpp, 进程级运行时 (代码库/线程池/内建表/调度统计/
 * run 入口) 在 bc_rt.cpp, 这里只管执行 —— 值栈、帧栈、指令分派, 以及把源码
 * 模块编译好绑进环境的加载器。栈机形态、闭包表示、match 的线性比较、尾调用
 * 怎么编译这些设计决定写在 bc.h 顶部, 不在这里重复。
 * 依赖方向是单向的: 本文件看得见编译产物的结构 (BcFn / Instr / BcModule),
 * 能通过 bc_compile_into() 让加载器把导入的模块编进共享代码库, 也能从
 * bc_rt.cpp 拿池和内建表。反过来编译器不认识这里的任何东西; rt 只通过
 * reset_loader() / bc_exec_module() 两个回调进来, 不碰 VM 的内部类型。
 */

#include "bc_internal.h"
#include "../../include/vela.h"
#include "diag.h"
#include "ioengine.h"
#include "pkg/env.h"
#include "pkg/error.h"
#include "pkg/fsutil.h"
#include "pkg/manifest.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#if defined(_WIN32)
#include <windows.h>
#include <mmsystem.h>
#endif
#include <cstdio>
#include <cstdlib>
#include <condition_variable>
#include <exception>
#include <fstream>
#include <functional>
#include <future>
#include <iostream>
#include <map>
#include <set>
#include <memory>
#include <mutex>
#include <sstream>
#include <thread>
#include <vector>

#include "bc_cache.h"
#include "builtins.h"
#include "checker.h"
#include "config.h"
#include "lexer.h"
#include "loader.h"
#include "parser.h"
#include "pattern.h"

namespace {

std::string type_name_s(const VP& v);

// ---------------- 具名 record 的运行时身份与方法表 ----------------
//
// 具名 record 类型（type Point = (...)) 的值身上带一个 tag:
// "<源文件>::<类型名>"。匿名 record 的 tag 为空。方法表按 (方法名, tag)
// 登记；成员调用先按值的 tag 查，匿名 record 则按字段形状找唯一匹配后
// 转换（打 tag）。
struct RecordKindR {
  std::string name;
  std::string file;
  std::vector<std::string> fields;
};
struct MethodEntryR {
  std::string tag;
  std::string method;
  std::vector<std::string> fields;
  std::shared_ptr<Fn> fn;
  int code = -1;
};
std::mutex g_rec_mu;
std::map<std::string, RecordKindR> g_record_kinds;
std::map<std::string, std::map<std::string, MethodEntryR>> g_methods;

static std::string record_tag_for(const std::string& file, const std::string& name) {
  return file + "::" + name;
}
static std::string ann_trim(const std::string& s) {
  size_t a = 0, b = s.size();
  while (a < b && std::isspace((unsigned char)s[a])) ++a;
  while (b > a && std::isspace((unsigned char)s[b - 1])) --b;
  return s.substr(a, b - a);
}
// 标注字符串("Point" / "Point(Int)" / "( x: Int )")里的具名 record 名字。
static std::string record_ann_base(const std::string& ann) {
  std::string t = ann_trim(ann);
  if (t.empty() || t[0] == '(') return "";
  size_t cut = t.find('(');
  if (cut != std::string::npos) t = ann_trim(t.substr(0, cut));
  return t;
}
static std::vector<std::string> sorted_field_names(
    const std::vector<std::pair<std::string, VP>>& fs) {
  std::vector<std::string> out;
  out.reserve(fs.size());
  for (auto& kv : fs) out.push_back(kv.first);
  std::sort(out.begin(), out.end());
  return out;
}
static void register_record_kind(const std::string& file, const BcModule::RecordInfo& ri) {
  std::lock_guard<std::mutex> lk(g_rec_mu);
  RecordKindR k;
  k.name = ri.name;
  k.file = file;
  k.fields = ri.fields;
  std::sort(k.fields.begin(), k.fields.end());
  g_record_kinds[record_tag_for(file, ri.name)] = std::move(k);
}
static bool find_record_kind(const std::string& tag, RecordKindR* out) {
  std::lock_guard<std::mutex> lk(g_rec_mu);
  auto it = g_record_kinds.find(tag);
  if (it == g_record_kinds.end()) return false;
  if (out) *out = it->second;
  return true;
}
static std::string record_tag_for_ann(const std::string& file, const std::string& ann) {
  std::string base = record_ann_base(ann);
  if (base.empty()) return "";
  std::string tag = record_tag_for(file, base);
  return find_record_kind(tag, nullptr) ? tag : std::string();
}
static VP convert_record_tag(VP v, const std::string& tag) {
  if (!v || v->tag != Tag::Record || !v->s.empty() || tag.empty()) return v;
  RecordKindR k;
  if (!find_record_kind(tag, &k)) return v;
  if (sorted_field_names(v->fields) != k.fields) return v;
  return retag_record(v, tag);
}
static VP convert_param_record(VP v, const std::string& ann, const std::string& file) {
  if (!v || v->tag != Tag::Record || !v->s.empty()) return v;
  return convert_record_tag(std::move(v), record_tag_for_ann(file, ann));
}
static VP convert_return_record(VP v, const std::string& ann, const std::string& file) {
  if (!v || v->tag != Tag::Record || !v->s.empty()) return v;
  return convert_record_tag(std::move(v), record_tag_for_ann(file, ann));
}
static const char* type_short_name(const std::string& tag) {
  size_t p = tag.rfind("::");
  return p == std::string::npos ? tag.c_str() : tag.c_str() + p + 2;
}
// 把某个具体实现的 Fn 包成值, 清掉重载集 —— 方法分派已经按 tag 选中了实现。
static VP method_fn_value(const std::shared_ptr<Fn>& src) {
  auto f = std::make_shared<Fn>(*src);
  f->overloads.clear();
  auto v = mk_value();
  v->tag = Tag::Fn;
  v->fn = f;
  v->builtin_id = f->code;
  return v;
}
static void register_method(const std::string& tag, const std::string& method,
                            const std::vector<std::string>& fields,
                            const std::shared_ptr<Fn>& fn, int code) {
  std::lock_guard<std::mutex> lk(g_rec_mu);
  auto& by_tag = g_methods[method];
  auto it = by_tag.find(tag);
  if (it != by_tag.end()) {
    if (it->second.code == code) return;   // 同一模块被绑两次
    fail("duplicate method `" + method + "` for record " + type_short_name(tag));
  }
  MethodEntryR e;
  e.tag = tag;
  e.method = method;
  e.fields = fields;
  std::sort(e.fields.begin(), e.fields.end());
  e.fn = fn;
  e.code = code;
  by_tag.emplace(tag, std::move(e));
}
// 返回 true 并给出方法；失败时 *why 写原因。
static bool lookup_method(const std::string& name, const VP& recv, VP* out_fn,
                          VP* out_recv, std::string* out_tag, std::string* why) {
  if (!recv || recv->tag != Tag::Record) {
    if (why) *why = "cannot call member `." + name + "` from " + type_name_s(recv);
    return false;
  }
  std::lock_guard<std::mutex> lk(g_rec_mu);
  auto it = g_methods.find(name);
  if (it == g_methods.end()) {
    if (why) *why = "record has no field or method `" + name + "`";
    return false;
  }
  if (!recv->s.empty()) {
    auto jt = it->second.find(recv->s);
    if (jt == it->second.end()) {
      if (why) *why = std::string("record type ") + type_short_name(recv->s) +
                      " has no method `" + name + "`";
      return false;
    }
    *out_fn = method_fn_value(jt->second.fn);
    *out_recv = recv;
    *out_tag = jt->second.tag;
    return true;
  }
  // 匿名 record: 按字段形状找唯一匹配，转换后调用。
  std::vector<const MethodEntryR*> cands;
  for (auto& kv : it->second)
    if (sorted_field_names(recv->fields) == kv.second.fields) cands.push_back(&kv.second);
  if (cands.empty()) {
    if (why) *why = "anonymous record has no method `" + name + "`";
    return false;
  }
  if (cands.size() > 1) {
    if (why) *why = "ambiguous method `" + name +
                    "` for anonymous record: more than one named record type has this shape";
    return false;
  }
  const MethodEntryR& e = *cands[0];
  *out_fn = method_fn_value(e.fn);
  *out_recv = retag_record(recv, e.tag);
  *out_tag = e.tag;
  return true;
}


// 编辑距离(插入/删除/替换)。名字都很短, O(nm) 无所谓 —— 这条路径只在
// 一次失败的字段访问上走一次。
static int edit_distance(const std::string& a, const std::string& b) {
  const size_t n = a.size(), m = b.size();
  std::vector<int> prev(m + 1), cur(m + 1);
  for (size_t j = 0; j <= m; ++j) prev[j] = (int)j;
  for (size_t i = 1; i <= n; ++i) {
    cur[0] = (int)i;
    for (size_t j = 1; j <= m; ++j) {
      int sub = prev[j - 1] + (a[i - 1] == b[j - 1] ? 0 : 1);
      int del = prev[j] + 1;
      int ins = cur[j - 1] + 1;
      cur[j] = std::min(sub, std::min(del, ins));
    }
    prev = cur;
  }
  return prev[m];
}

// ---------------- 小工具 ----------------

const char* type_name_v(const VP& v) {
  if (!v) return "nil";
  switch (v->tag) {
    case Tag::Nil:     return "Nil";
    case Tag::Int:     return "Int";
    // 大整数在类型上就是 Int —— 用户看不见这个 tag, 报错文案里当然也
    // 不该出现 "BigInt"。
    case Tag::BigInt:  return "Int";
    case Tag::Float:   return "Float";
    case Tag::Bool:    return "Bool";
    case Tag::Str:     return "Str";
    case Tag::Bytes:   return "Bytes";
    case Tag::List:    return "List";
    case Tag::Tuple:   return "Tuple";
    case Tag::Adt:     return "<adt>";
    case Tag::Record:  return "Record";
    case Tag::Map:     return "Map";
    case Tag::Set:     return "Set";
    case Tag::Fn:      return "Fn";
    case Tag::Builtin: return "Builtin";
    case Tag::TypeVal: return "Type";
    case Tag::Range:   return "Range";
    case Tag::Pending: return "Pending";
  }
  return "?";
}

// ADT 的类型名要点名打印, 所以这个版本返回 std::string。
std::string type_name_s(const VP& v) {
  if (!v) return "nil";
  if (v->tag == Tag::Adt) return v->s;
  return type_name_v(v);
}

// 从树遍历引擎的 eval_bin 逐条搬过来的 (那份实现已删), 连报错文案都一样。
// 按位异或。Int 和 BigInt 都走这里 —— 两个都是"整数", 行为该一致。
VP bit_xor(const VP& l, const VP& r) {
  const bool big = (l->tag == Tag::BigInt) || (r->tag == Tag::BigInt);
  if (!big) return mk_int((int64_t)(as_int(l) ^ as_int(r)));
  BigInt a = (l->tag == Tag::BigInt) ? *l->big : BigInt(as_int(l));
  BigInt b = (r->tag == Tag::BigInt) ? *r->big : BigInt(as_int(r));
  if (a.dec.size() && a.dec[0] == '-')
    fail("operator ^ (xor) needs non-negative integers, got a negative");
  if (b.dec.size() && b.dec[0] == '-')
    fail("operator ^ (xor) needs non-negative integers, got a negative");
  return mk_bigint(big_xor(a, b));
}


// ---------------- 特殊方法（dunder）注册表 ----------------
//
// 名字形如 __add__ / __len__ / __str__ / __iter__ ... 的顶层函数，第一参数
// 名为 this、标注是同一文件声明的具名 record 或 ADT 类型时，登记为该类型的
// 特殊方法。它们隐式由运算符 / 内建 / for 调用，返回值就是运算结果（不像
// 普通成员方法那样必须返回二元组）。
struct SpecialEntryR {
  std::string key;
  std::string name;
  std::vector<std::string> fields;   // 具名 record 的字段（匿名匹配用）
  std::shared_ptr<Fn> fn;
  int code = -1;
};
std::map<std::string, std::map<std::string, SpecialEntryR>> g_special;
std::map<std::string, std::vector<std::string>> g_adt_keys;  // file::Type -> 构造子 keys

static bool is_special_name(const std::string& n) {
  return n.size() > 4 && n[0] == '_' && n[1] == '_' &&
         n[n.size() - 2] == '_' && n[n.size() - 1] == '_';
}
static void register_special(const std::string& name, const std::string& key,
                             const std::vector<std::string>& fields,
                             const std::shared_ptr<Fn>& fn, int code) {
  std::lock_guard<std::mutex> lk(g_rec_mu);
  auto& by_key = g_special[name];
  auto it = by_key.find(key);
  if (it != by_key.end()) {
    if (it->second.code == code) return;
    fail("duplicate special method `" + name + "` for type " + type_short_name(key));
  }
  SpecialEntryR e;
  e.key = key;
  e.name = name;
  e.fields = fields;
  std::sort(e.fields.begin(), e.fields.end());
  e.fn = fn;
  e.code = code;
  by_key.emplace(key, std::move(e));
}
// 给一个值找特殊方法；找到时 out_recv 是（必要时打了 tag 的）接收者。
static bool lookup_special(const std::string& name, const VP& v, VP* out_fn,
                           VP* out_recv, std::string* why = nullptr) {
  if (!v || !out_fn || !out_recv) return false;
  std::string key;
  VP recv = v;
  if (v->tag == Tag::Record) {
    if (!v->s.empty()) key = v->s;
  } else if (v->tag == Tag::Adt && !v->s.empty()) {
    key = "#adt:" + v->s;
  } else {
    return false;
  }
  std::lock_guard<std::mutex> lk(g_rec_mu);
  auto it = g_special.find(name);
  if (it == g_special.end()) return false;
  if (!key.empty()) {
    auto jt = it->second.find(key);
    if (jt == it->second.end()) return false;
    *out_fn = method_fn_value(jt->second.fn);
    *out_recv = recv;
    return true;
  }
  // 匿名 record：按字段形状找唯一登记了该特殊方法的具名 record。
  const auto names = sorted_field_names(v->fields);
  std::vector<const SpecialEntryR*> cands;
  for (auto& kv : it->second) {
    if (kv.second.fields.empty()) continue;
    if (g_record_kinds.find(kv.first) == g_record_kinds.end()) continue;
    if (kv.second.fields == names) cands.push_back(&kv.second);
  }
  if (cands.size() == 1) {
    *out_fn = method_fn_value(cands[0]->fn);
    *out_recv = retag_record(v, cands[0]->key);
    return true;
  }
  if (cands.size() > 1 && why)
    *why = "ambiguous special method `" + name + "` for anonymous record";
  return false;
}
// 调用一个特殊方法：所有成员函数（包括特殊方法）都返回
// (新对象/新状态, 返回值) 二元组。这里拆开: out_new 收第一项, 返回第二项。
static VP call_special_pair(const VP& recv, const std::string& name,
                            const std::vector<VP>& extra, bool* found,
                            std::string* why, VP* out_new) {
  VP fn, rv;
  bool ok = lookup_special(name, recv, &fn, &rv, why);
  if (found) *found = ok;
  if (!ok) return nullptr;
  std::vector<VP> args;
  args.reserve(extra.size() + 1);
  args.push_back(rv);
  for (const VP& x : extra) args.push_back(x);
  VP raw = force(bc_call_value(fn, args));
  if (!raw || raw->tag != Tag::Tuple || raw->items.size() != 2)
    fail("special method `" + name + "` must return a 2-tuple (new object, value)");
  if (out_new) *out_new = raw->items[0];
  return raw->items[1];
}
static VP call_special(const VP& recv, const std::string& name,
                       const std::vector<VP>& extra, bool* found = nullptr,
                       std::string* why = nullptr) {
  return call_special_pair(recv, name, extra, found, why, nullptr);
}

// `Str(x)` / `print(x)` / `__str__` 共用: 用户类型定义了 __str__ / __repr__
// 时用它，否则返回 nullptr 走普通的文本表示。
static VP special_str_value(const VP& v) {
  bool found = false;
  std::string why;
  VP s = call_special(v, "__str__", {}, &found, &why);
  if (!found) s = call_special(v, "__repr__", {}, &found);
  if (!found) return nullptr;
  s = force(s);
  if (!s || s->tag != Tag::Str)
    fail("__str__/__repr__ must return Str, got " + type_name_s(s));
  return s;
}

VP bin_op(const std::string& op, const VP& l, const VP& r, int line) {
  g_src_line = line;

  if (op == "==") return mk_bool(equal(l, r));
  if (op == "!=") return mk_bool(!equal(l, r));

  if (op == "<" || op == ">" || op == "<=" || op == ">=") {
    bool res = false;
    // 两边都是**整数**时用整数比较, 不走 double —— 超过 2^53 之后 double
    // 表示不精确, 会让 9223372036854775808 > 9223372036854775807 判成 false。
    if (is_int(l) && is_int(r) &&
        (l->tag == Tag::BigInt || r->tag == Tag::BigInt)) {
      BigInt A = (l->tag == Tag::BigInt && l->big) ? *l->big : BigInt(l->i);
      BigInt B = (r->tag == Tag::BigInt && r->big) ? *r->big : BigInt(r->i);
      int c = A.cmp(B);
      if (op == "<") res = c < 0;
      else if (op == ">") res = c > 0;
      else if (op == "<=") res = c <= 0;
      else res = c >= 0;
      return mk_bool(res);
    }
    if (is_num(l) && is_num(r)) {
      double a = as_float(l), b = as_float(r);
      if (op == "<") res = a < b;
      else if (op == ">") res = a > b;
      else if (op == "<=") res = a <= b;
      else res = a >= b;
    } else if (l && r && l->tag == Tag::Str && r->tag == Tag::Str) {
      if (op == "<") res = l->s < r->s;
      else if (op == ">") res = l->s > r->s;
      else if (op == "<=") res = l->s <= r->s;
      else res = l->s >= r->s;
    } else {
      fail("comparison needs two numbers or two strings, got " + type_name_s(l) + " and " +
           type_name_s(r));
    }
    return mk_bool(res);
  }

  if (op == "+" && l && r && l->tag == Tag::Str && r->tag == Tag::Str)
    return mk_str(l->s + r->s);

  if (op == "+" && l && r && l->tag == Tag::List && r->tag == Tag::List) {
    std::vector<VP> out = l->items;
    out.insert(out.end(), r->items.begin(), r->items.end());
    return mk_list(std::move(out));
  }

  // 异或在 is_num 检查**之前**判: 它是整数的位运算, 浮点不参与,
  // 但报错消息该说的是"异或要两个整数", 不是"operator ^ expected a number"。
  if (op == "^") {
    if (!is_int(l) || !is_int(r))
      fail("operator ^ (xor) expects two integers, got " + type_name_s(l) + " and " +
           type_name_s(r));
    return bit_xor(l, r);
  }

  // 位与 / 位或 / 移位。和异或同一条规矩: 非负整数才有定义, 负数直接报错,
  // 不按补码猜一个结果出来。
  if (op == "&" || op == "|" || op == "<<" || op == ">>") {
    if (!is_int(l) || !is_int(r))
      fail("operator " + op + " expects two integers, got " + type_name_s(l) +
           " and " + type_name_s(r));
    const bool bigv = (l->tag == Tag::BigInt) || (r->tag == Tag::BigInt);
    if (!bigv) {
      long long x = as_int(l);
      if (op == "&" || op == "|") {
        long long y = as_int(r);
        if (x < 0 || y < 0) fail("operator " + op + " needs non-negative integers");
        return mk_int(op == "&" ? (int64_t)(x & y) : (int64_t)(x | y));
      }
      long long n = as_int(r);
      if (n < 0) fail("shift count must be non-negative");
      if (x < 0) fail("operator " + op + " needs a non-negative integer");
      if (op == ">>") return mk_int((int64_t)((unsigned long long)x >> (n > 62 ? 62 : n)));
      // 左移溢出了就交给大整数, 别静默截断
      if (n <= 62 && x <= (long long)(INT64_MAX >> n))
        return mk_int((int64_t)((unsigned long long)x << n));
    }
    BigInt a = (l->tag == Tag::BigInt) ? *l->big : BigInt(as_int(l));
    BigInt b = (r->tag == Tag::BigInt) ? *r->big : BigInt(as_int(r));
    if (a.dec.size() && a.dec[0] == '-')
      fail("operator " + op + " needs non-negative integers, got a negative");
    if (b.dec.size() && b.dec[0] == '-')
      fail("operator " + op + " needs non-negative integers, got a negative");
    if (op == "&") return mk_bigint(big_and(a, b));
    if (op == "|") return mk_bigint(big_or(a, b));
    if (!b.fits_i64) fail("shift count must fit in Int");
    size_t n = (size_t)b.small;
    if (n > 1000000) fail("shift count is too large");
    return mk_bigint(op == "<<" ? big_shl(a, n) : big_shr(a, n));
  }

  if (!is_num(l) || !is_num(r))
    fail("operator " + op + " expected a number, got " + type_name_s(l) + " and " +
         type_name_s(r));

  bool fl = (l->tag == Tag::Float) || (r->tag == Tag::Float);

  if (op == "**") {
    double v = std::pow(as_float(l), as_float(r));
    return fl ? mk_float(v) : mk_int((int64_t)v);
  }

  if (fl) {
    double a = as_float(l), b = as_float(r);
    if (op == "+") return mk_float(a + b);
    if (op == "-") return mk_float(a - b);
    if (op == "*") return mk_float(a * b);
    if (op == "/") {
      // 浮点除零走 IEEE: 1.0/0.0 是 inf, 0.0/0.0 是 NaN。这不是错误,
      // 是浮点数的定义。整型除零才是错误(没有 inf 可以表示)。
      return mk_float(a / b);
    }
    fail("`%` only accepts integers");
  }

  // 任意一边已经是大数, 整个运算就走大数路径
  if ((l && l->tag == Tag::BigInt) || (r && r->tag == Tag::BigInt)) {
    BigInt A = (l->tag == Tag::BigInt && l->big) ? *l->big : BigInt(as_int(l));
    BigInt B = (r->tag == Tag::BigInt && r->big) ? *r->big : BigInt(as_int(r));
    if (op == "+") return mk_bigint(big_add(A, B));
    if (op == "-") return mk_bigint(big_sub(A, B));
    if (op == "*") return mk_bigint(big_mul(A, B));
    if (op == "/") {
      if (B.is_zero()) fail("division by zero");
      BigInt q, r;
      if (!big_divmod(A, B, q, r)) fail("division by zero");
      return mk_bigint(q);
    }
    if (op == "%") {
      if (B.is_zero()) fail("modulo by zero");
      BigInt q, r;
      if (!big_divmod(A, B, q, r)) fail("modulo by zero");
      return mk_bigint(r);
    }
    fail("unknown operator " + op);
  }

  int64_t a = as_int(l), b = as_int(r);
  // 溢出**不是错误** —— 换成大整数继续算。用户看到的一直是 Int, 只是内部
  // 表示变了。回绕才是错的(9223372036854775807 + 1 变负数), 所以这里既不能
  // 回绕也不能报错。
  {
    int64_t r2 = 0;
    if (op == "+") {
      if (__builtin_add_overflow(a, b, &r2))
        return mk_bigint(big_add(BigInt(a), BigInt(b)));
      return mk_int(r2);
    }
    if (op == "-") {
      if (__builtin_sub_overflow(a, b, &r2))
        return mk_bigint(big_sub(BigInt(a), BigInt(b)));
      return mk_int(r2);
    }
    if (op == "*") {
      if (__builtin_mul_overflow(a, b, &r2))
        return mk_bigint(big_mul(BigInt(a), BigInt(b)));
      return mk_int(r2);
    }
  }
  if (op == "/") {
    if (b == 0) fail("division by zero");
    return mk_int(a / b);
  }
  if (op == "%") {
    if (b == 0) fail("modulo by zero");
    return mk_int(a % b);
  }
  fail("unknown operator " + op);
}

// 模块路径归一化 (和 loader.cpp 的规则一致, 那边是匿名的, 这里自己来一份)。
std::string norm_path(const std::string& p) {
  std::string s = p;
  for (size_t k = 0; k < s.size(); ++k)
    if (s[k] == '\\') s[k] = '/';

  std::string drive;
  bool abs = false;
  if (s.size() >= 2 && std::isalpha((unsigned char)s[0]) && s[1] == ':') {
    drive = s.substr(0, 2);
    s = s.substr(2);
    abs = true;
  }
  if (!s.empty() && s[0] == '/') abs = true;

  std::vector<std::string> parts;
  size_t i = 0;
  while (i <= s.size()) {
    size_t j = s.find('/', i);
    std::string seg = s.substr(i, j == std::string::npos ? std::string::npos : j - i);
    i = (j == std::string::npos) ? s.size() + 1 : j + 1;
    if (seg.empty() || seg == ".") continue;
    if (seg == "..") {
      if (!parts.empty() && parts.back() != "..") parts.pop_back();
      else if (!abs) parts.push_back("..");
      continue;
    }
    parts.push_back(seg);
  }

  std::string out = drive;
  if (abs) out += "/";
  for (size_t k = 0; k < parts.size(); ++k) {
    if (k) out += "/";
    out += parts[k];
  }
  if (out.empty()) out = ".";
  return out;
}

bool is_abs_path(const std::string& p) {
  if (!p.empty() && p[0] == '/') return true;
  return p.size() >= 2 && std::isalpha((unsigned char)p[0]) && p[1] == ':';
}

std::string with_vela_ext(const std::string& spec) {
  std::string s = spec;
  for (size_t k = 0; k < s.size(); ++k)
    if (s[k] == '\\') s[k] = '/';
  size_t slash = s.rfind('/');
  std::string last = (slash == std::string::npos) ? s : s.substr(slash + 1);
  if (last.find('.') != std::string::npos) return s;
  return s + ".vela";
}

bool file_exists(const std::string& p) {
  std::ifstream in(p.c_str(), std::ios::binary);
  return static_cast<bool>(in);
}

std::string trim_ws(const std::string& s) {
  size_t b = 0, e = s.size();
  while (b < e && std::isspace((unsigned char)s[b])) ++b;
  while (e > b && std::isspace((unsigned char)s[e - 1])) --e;
  return s.substr(b, e - b);
}

// 从 t0 到现在的毫秒数。整套调度只认这一个度量: 5ms 是唯一的"快/慢"判据,
// 没有静态代价表。
double slice_ms(const std::chrono::steady_clock::time_point& t0) {
  return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0)
      .count();
}

// 切片长度 (毫秒)。0 = 不抢占 —— 只在调参/对照实验里用, 见 vela::kNavisSliceMs。
// 环境变量 VELA_SLICE_MS 覆盖, 负数或没设就用常量。理由: 5ms 这个数只有拿
// "有抢占 / 没抢占"、"1 个 nauta / 8 个 nauta"对比才说得清, 而对比要能在一个
// 二进制上做, 不然差出来的只是构建差异。
int slice_ms_budget() {
  static const int v = [] {
    const char* s = std::getenv("VELA_SLICE_MS");
    if (!s || !*s) return vela::kNavisSliceMs;
    int n = std::atoi(s);
    return n < 0 ? vela::kNavisSliceMs : n;
  }();
  return v;
}

// 关掉时间片 (VELA_NO_PREEMPT=1): navis 一跑到底, 不再按 5ms 换人。
// 只用来做对照 —— "有抢占 / 没抢占" 得能在一个二进制上比, 否则差出来的只是
// 构建差异。注意它只关**换人**, 不关 fork: 试跑 (trial_run) 的 5ms 预算照旧。
bool no_preempt() {
  static const bool v = [] {
    const char* s = std::getenv("VELA_NO_PREEMPT");
    return s && *s && *s != '0';
  }();
  return v;
}

// 这个可调用值是不是"可能长时间阻塞"的内建 (sleep / 文件 / 网络)。
//
// 判据是 builtin_table 里的 cost == Slow。这不是对用户代码做快慢推断 —— 它是
// "这个函数的实现会不会把线程攥在手里"这个事实, 和 arity、有没有副作用一样
// 只能写在表里。唯一用途是: 试跑时撞上它就先把这一段交出去, 别让一次 sleep
// 把 5ms 预算架成一个笑话。
bool callee_blocks(const VP& fn) {
  if (!fn || fn->tag != Tag::Builtin) return false;
  const auto& tab = builtin_table();
  if (fn->builtin_id < 0 || (size_t)fn->builtin_id >= tab.size()) return false;
  return tab[(size_t)fn->builtin_id].cost == Cost::Slow;
}

}  // namespace

// ---------------- 虚拟机 ----------------

namespace {

// 子执行返回后要接着干的收尾动作。压在被调帧上, 帧返回时按它分派 ——
// "等子表达式算完再干活"因此变成一次 switch, 不需要一层 C++ 调用栈。
enum class Hook : uint8_t {
  Push,      // 普通调用 / 块: 返回值留在操作数栈顶
  Discard,   // 裸表达式语句: 求值完丢掉
  Bind,      // 同步/汇合绑定: hook_a=名字下标, hook_b=是否 `<-`
  PatBind,   // 模式绑定: hook_a=模式下标
  ForGuard,  // for 守卫: 真才继续跑体
  ForBody,   // for 体: 收进结果, 推进到下一项
  MethodDone, // 成员调用回来: 拆 (新对象, 返回值), 重绑定接收者, 留返回值
};

// 一段执行的结局。Done = 请求的那几帧都退干净了; Suspended = 被 5ms 预算
// 打断, 状态原样留在 (stack, frames) 里, 等着被搬走。
enum class Slice : uint8_t { Done, Suspended };

// navis: 一个可挂起、可恢复的执行体。定义在 VM 之后 —— 它整个装着一台 VM。
struct Navis;
unsigned nauta_count();
void navis_push(Navis* n);
bool navis_idle();
bool navis_queued();

// for 的驱动器状态。体和守卫都是子帧, 它们返回时驱动器要接着往下走, 所以这份
// 状态必须活过 step() —— 挂在发起 for 的那一帧上, 不放 C 栈。
// 放堆上 (unique_ptr) 是为了 frames 扩容搬家时这层状态不跟着动。
struct ForCtx {
  const ForDesc*  d = nullptr;
  VP              src;          // = srcs[0], 分片路径只认这一个
  std::vector<VP> srcs;         // 多 `in` 子句(zip); 单源时和 src 相同
  size_t          n_items = 0;  // zip 长度 = 各源最短
  size_t          k = 0;        // 下一个待处理元素
  VP              acc;          // from 形态的累积值
  EnvP            base_env;
  EnvP            e2;           // 本轮匹配出来的环境, 守卫和体共用
  std::vector<VP> part;         // map 形态每轮的结果
  bool            map_form = false;
  bool            effect = false;  // 纯副作用 for: 不收集 part / 不构造 List

  // ---- 惰性迭代器路径 (__iter__ 返回迭代器 + __next__ 推进) ----
  // 多源 zip 时有些源是内建 List(按下标取), 有些是自定义迭代器。
  bool             lazy = false;
  bool             lazy_have = false;  // lazy_vals 里有一轮待处理的元素
  bool             lazy_done = false;
  std::vector<char> src_lazy;          // 每个源是不是自定义迭代器
  std::vector<VP>   lazy_iters;        // 自定义迭代器的当前状态
  std::vector<VP>   lazy_vals;         // 本轮各源的元素

  // ---- 分片探针 ----
  // 分片不再由编译期的代价表决定, 只由 5ms 实测决定: 先按 chunks 均分, 让当前
  // nauta 把第 0 片 (就是头 probe_k 个元素) 跑完, 掐表; 超过 kForProbeMs 才把
  // 剩下的拆开派给别的 nauta —— 跑得快的话探针那段不是白跑, 本来就是真活。
  size_t   chunks  = 0;
  size_t   probe_k = 0;
  bool     decided = false;
  std::chrono::steady_clock::time_point t0;
};

struct Frame {
  int      code = -1;
  size_t   ip = 0;
  // 这一帧属于哪个文件。出错定位和调用栈都靠它 —— 函数表是全进程共享的,
  // g_src_file 只知道"最近一次从外面设的是谁"。
  const std::string* file = nullptr;
  // 这一帧的体里执行了 break(1) 或 continue(2)。for 的结果只收"正常跑完"的
  // 轮次, 这一轮的值不该进去 —— 尤其是 break 那一轮, 它连值都没有。
  int ctl = 0;
  EnvP     env;
  EnvP     pat_env;
  std::vector<EnvP> saved;
  // 进入这一帧时的操作数栈高度。RET 要回到这个高度 —— 尾调用路径下
  // 分支体直接 RET, 编译期发在它后面的清理指令不会执行, 留在栈上的中间值
  // (比如 match 的 scrutinee) 只能靠这里收掉。
  size_t   sp_base = 0;
  // while 的循环变量表。嵌套 while 各占一层, 内层结束弹掉, 外层照旧。
  std::vector<std::map<std::string, VP>> loops;

  // ---- 平坦化新加的字段 ----
  // 本帧返回后上层要做的动作。尾调用复用帧时**不清**它: 复用换掉的是
  // 代码/环境/ip, "返回给谁、回来干什么"属于外层, 不能跟着换。
  Hook     hook = Hook::Push;
  int      hook_a = 0;
  int      hook_b = 0;
  std::string hook_tag;   // MethodDone: 期望的 record 类型 tag
  bool     is_block = false;  // 词法块帧: 方法调用的接收者重绑定落在这里
  // 真正的用户函数帧（含 lambda/方法）。`?` 必须返回到这一帧的调用者，
  // 不能停在参数求值/块/绑定这些合成帧上。
  bool     is_fn_frame = false;
  // --explain 依赖图的现场。子帧跑的时候 g_dep_* 被换成本帧的绑定名, 返回时
  // 按这里存的现场还原 —— 递归版是靠 bind_sync 自己栈上的局部变量存这两个值。
  // dep_name 放堆上 (shared_ptr): g_dep_cur 是个裸指针, 它必须活过 frames 扩容。
  bool         dep_saved = false;
  bool         dep_rec_prev = false;
  std::string* dep_cur_prev = nullptr;
  std::shared_ptr<std::string> dep_name;
  // 本帧发起的 for 驱动器的状态栈 (同一帧里嵌套 for 只有最里面那层是活的)。
  std::vector<std::unique_ptr<ForCtx>> fors;
};


// ---------------- 特殊方法：运算符分派 ----------------
static const char* bin_special_name(const std::string& op) {
  if (op == "+")  return "__add__";
  if (op == "-")  return "__sub__";
  if (op == "*")  return "__mul__";
  if (op == "/")  return "__truediv__";
  if (op == "%")  return "__mod__";
  if (op == "**") return "__pow__";
  if (op == "&")  return "__and__";
  if (op == "|")  return "__or__";
  if (op == "^")  return "__xor__";
  if (op == "<<") return "__lshift__";
  if (op == ">>") return "__rshift__";
  return nullptr;
}
static const char* bin_reflected_name(const std::string& op) {
  if (op == "+")  return "__radd__";
  if (op == "-")  return "__rsub__";
  if (op == "*")  return "__rmul__";
  if (op == "/")  return "__rtruediv__";
  if (op == "%")  return "__rmod__";
  if (op == "**") return "__rpow__";
  if (op == "&")  return "__rand__";
  if (op == "|")  return "__ror__";
  if (op == "^")  return "__rxor__";
  if (op == "<<") return "__rlshift__";
  if (op == ">>") return "__rrshift__";
  return nullptr;
}
static VP call_cmp_special(const VP& l, const VP& r, const char* name,
                           bool* found, VP* out_new = nullptr) {
  VP nw;
  VP out = call_special_pair(l, name, std::vector<VP>{r}, found, nullptr, &nw);
  if (!found || !*found) return nullptr;
  if (out_new) *out_new = nw;
  out = force(out);
  if (!out || out->tag != Tag::Bool)
    fail(std::string(name) + " must return Bool, got " + type_name_s(out));
  return out;
}
// 运算符入口：先试特殊方法，再回落到内建运算。
// out_new/which: which=1 表示左侧接收者返回了新对象, =2 表示右侧(反射)接收者。
static VP bin_op_dispatch(const std::string& op, const VP& l, const VP& r, int line,
                          VP* out_new = nullptr, int* which = nullptr) {
  if (which) *which = 0;
  if (op == "==" || op == "!=") {
    bool found = false;
    VP nw;
    VP res = call_cmp_special(l, r, "__eq__", &found, &nw);
    if (found) {
      if (out_new) *out_new = nw;
      if (which) *which = 1;
    } else {
      res = call_cmp_special(r, l, "__eq__", &found, &nw);
      if (found) {
        if (out_new) *out_new = nw;
        if (which) *which = 2;
      }
    }
    if (found) {
      bool b = res->b;
      if (op == "!=") {
        // __ne__ 优先；没有就用 __eq__ 取反。
        bool nf = false;
        VP nn;
        VP ne = call_special_pair(l, "__ne__", std::vector<VP>{r}, &nf, nullptr, &nn);
        if (nf) {
          if (out_new) *out_new = nn;
          if (which) *which = 1;
          ne = force(ne);
          if (!ne || ne->tag != Tag::Bool) fail("__ne__ must return Bool");
          return ne;
        }
        b = !b;
      }
      return mk_bool(b);
    }
    if (op == "!=") {
      // 两边都没 __eq__：也许只有 __ne__。
      bool nf = false;
      VP nn;
      VP ne = call_special_pair(l, "__ne__", std::vector<VP>{r}, &nf, nullptr, &nn);
      if (nf) {
        if (out_new) *out_new = nn;
        if (which) *which = 1;
        ne = force(ne);
        if (!ne || ne->tag != Tag::Bool) fail("__ne__ must return Bool");
        return ne;
      }
    }
  } else if (op == "<" || op == "<=" || op == ">" || op == ">=") {
    const char* nm = op == "<" ? "__lt__" : op == "<=" ? "__le__"
                  : op == ">" ? "__gt__" : "__ge__";
    const char* rnm = op == "<" ? "__gt__" : op == "<=" ? "__ge__"
                    : op == ">" ? "__lt__" : "__le__";
    bool found = false;
    VP nw;
    VP res = call_cmp_special(l, r, nm, &found, &nw);
    if (found) {
      if (out_new) *out_new = nw;
      if (which) *which = 1;
      return res;
    }
    res = call_cmp_special(r, l, rnm, &found, &nw);
    if (found) {
      if (out_new) *out_new = nw;
      if (which) *which = 2;
      return res;
    }
  } else if (const char* nm = bin_special_name(op)) {
    bool found = false;
    VP nw;
    VP out = call_special_pair(l, nm, std::vector<VP>{r}, &found, nullptr, &nw);
    if (found) {
      if (out_new) *out_new = nw;
      if (which) *which = 1;
      return out;
    }
    if (const char* rnm = bin_reflected_name(op)) {
      out = call_special_pair(r, rnm, std::vector<VP>{l}, &found, nullptr, &nw);
      if (found) {
        if (out_new) *out_new = nw;
        if (which) *which = 2;
        return out;
      }
    }
  }
  return bin_op(op, l, r, line);
}

// 特殊方法返回二元组的首项: 接收者是变量名时绑回去(和 p.foo() 完全一致)。
static void bind_back(std::vector<Frame>& frames, const std::string& name, const VP& v) {
  for (size_t fi = frames.size(); fi-- > 0;) {
    if (!frames[fi].is_block) continue;
    frames[fi].env = env_extend(frames[fi].env, name, v);
    return;
  }
}

// 一台 VM = 一个执行体的全部状态: 值栈 + 帧栈。两个都在堆上, 所以"挂起一个
// 执行体"就是原样留着这两个 vector —— 这也是平坦化唯一的目的。
//
// 执行核心是 run() 里那一个 while: fetch -> decode -> execute。任何"要等子
// 表达式算完"的地方都压一帧然后 return, 由 Frame::hook 记着回来该干什么,
// 绝不回头调 step()。全文件仅剩两处会长 C 栈, 都是有意留的:
//   (1) 内建回调用户闭包 —— bc_call_value 起新 VM, 因为内建的签名里没有 VM;
//   (2) 分片 —— 每片一个新 VM, 每片自己是一个可挂起的执行体。
//
// ---- navis 的 5ms 抢占 ----
//
// run() 现在是**一段**而不是"跑到底": 顶层循环每 vela::kNavisCheckInstrs 条
// 指令看一次钟, 超过 deadline 就带着完整的 (stack, frames) 返回 Suspended。
// 那段状态被整个搬进一个 Navis, 换个 nauta 接着跑 —— 这就是挂起/恢复。
// 用指令计数器而不是每条都看钟: steady_clock::now() 是几十 ns, 百万条/秒的
// 执行率全花在时钟上就没得算了。
struct VM {
  const BcModule::Base* b = nullptr;
  std::vector<VP>    stack;
  std::vector<Frame> frames;

  // ---- 5ms 抢占状态 ----
  // preempt: 这一段允许被打断 (只有 navis 自己的切片为真; exec/call_top 这种
  //          "跑到底"的入口为假, 否则内建回调和分片会被半路截断)。
  // preempt_now: 下一条指令就是阻塞内建, 立刻让出。见 step() 的 Call 分支。
  // budget: 距下次看钟的指令数。
  bool   preempt = false;
  bool   preempt_now = false;
  // yield 说过"这一片我不要了"。和 preempt_now 分开: 那个是"这条指令重跑",
  // 这个是"下一条接着跑"。混用会让 yield 变成死循环。
  bool   yield_now = false;
  bool   trial = false;          // 正在试跑一个 fork 点
  // 撞上阻塞内建时先让出一次, 接手的那次老老实实做。理由见 step() 的 Call 分支:
  // 攥着一个 sleep 200ms 的 navis 不放, 队列里别的 navis 就只能干等。
  bool   yielded_block = false;
  long   budget = vela::kNavisCheckInstrs;
  std::chrono::steady_clock::time_point deadline =
      std::chrono::steady_clock::time_point::max();

  // 入口: 压帧 + 跑到底。给 bc_call_value / bc_eval_chunk / 加载器 / 分片用,
  // 执行核心内部不出现。
  VP   exec(int cid, EnvP env);
  VP   call_top(VP fn, std::vector<VP> args);
  Slice run(size_t fb);
  void step();
  void unwind_to(size_t fb);
  /// 把当前帧栈拍成诊断用的调用栈。异常往上抛之前调一次。
  void snap_stack();

  void push_code(int cid, EnvP env, size_t sp_base, Hook hk, int ha, int hb, bool timed);
  void push_bind(int name_idx, int code, bool is_join);
  void start_call(VP fn, std::vector<VP> args, bool tail,
                  std::vector<std::pair<std::string, VP>> kw = {},
                  Hook hk = Hook::Push, int ha = 0, int hb = 0,
                  std::string htag = {});
  void call_kw_op(const Instr& in);
  void do_return(VP v);
  VP   call_extern(const Fn& f, const std::vector<VP>& args, bool worker = false);
  void apply_bind(int name_idx, bool is_join, VP v);
  void apply_patbind(int pat_idx, VP v);
  void start_for(int desc_idx, bool map_form, std::vector<VP> srcs, VP acc);
  ForCtx& cur_for();
  void push_body();
  void for_advance();
  void finish_for();

  // ---- fork 点 ----
  bool   trial_run(size_t fb);
  Navis* detach(size_t fb, size_t sb, std::shared_ptr<std::promise<VP>> prom);
  void   async_fork(int name_idx, int code);
  void   arg_fork(int code);
  void   for_shard_rest(ForCtx& c);
  bool   block_should_yield(const VP& callee);
};

void VM::push_code(int cid, EnvP env, size_t sp_base, Hook hk, int ha, int hb,
                   bool timed) {
  Frame fr;
  fr.code = cid;
  fr.ip = 0;
  fr.env = std::move(env);
  fr.sp_base = sp_base;
  fr.hook = hk;
  fr.hook_a = ha;
  fr.hook_b = hb;
  (void)timed;   // 运行时调用采样随静态代价表一起删了, 这个参数留着只是为了
                 // 让调用点仍然能写"这是不是一个具名函数的帧"
  if (b && cid >= 0 && (size_t)cid < b->funcs.size())
    fr.file = &b->funcs[(size_t)cid].file;
  frames.push_back(std::move(fr));
  // 进帧就切, 出帧再还原。一步一设太贵, 只在边界上做。
  t_src_file = frames.back().file;
}

void VM::unwind_to(size_t fb) {
  while (frames.size() > fb) {
    Frame& f = frames.back();
    if (f.dep_saved) {
      g_dep_rec = f.dep_rec_prev;
      g_dep_cur = f.dep_cur_prev;
    }
    frames.pop_back();
  }
  t_src_file = frames.empty() ? nullptr : frames.back().file;
}

void VM::snap_stack() {
  if (!b || diag_has_stack()) return;
  std::vector<DiagFrame> fs;
  fs.reserve(frames.size());
  size_t idx = 0;
  for (const Frame& fr : frames) {
    const size_t at = idx++;
    if (fr.code < 0 || (size_t)fr.code >= b->funcs.size()) continue;
    const BcFn& fc = b->funcs[(size_t)fr.code];
    // 编译器为了"有绑定的块"和 for 的体合成了一批没有名字、也没有形参的
    // 代码对象。它们不是用户写的函数, 出现在栈里只会让人以为调用链多了
    // 一层, 跳过。
    //
    // 第 0 帧例外: 那是顶层代码 (REPL 的裸表达式、批处理的 main 之前那段)。
    // 它同样没有名字, 但它回答的是"这次执行从哪儿开始", Python 管它叫
    // <module>。丢了它, 栈就少了一层。
    const bool synthetic = fc.name.empty() && fc.params.empty();
    if (synthetic && at != 0) continue;
    DiagFrame   d;
    d.fn   = !fc.name.empty() ? fc.name
                              : std::string(at == 0 ? "<module>" : "<lambda>");
    d.file = fc.file;
    // 停在"当前这条指令"的行上 —— 往下一层调用的那一行, 不是函数定义行。
    size_t ip = fr.ip;
    if (ip > 0 && ip <= fc.code.size()) d.line = fc.code[ip - 1].line;
    if (d.line <= 0) d.line = fc.line;
    fs.push_back(std::move(d));
  }
  diag_set_stack(std::move(fs));
}

Slice VM::run(size_t fb) {
  const int slice_ms = slice_ms_budget();
  try {
    while (frames.size() > fb) {
      // yield 在 preempt 判断**外面**: 它是语言层的让出请求, 和"要不要按
      // 时间抢占"无关。放进那个 if 里的话, 单线程 (preempt 关掉) 时它会
      // 跟着一起失效, 表现就是 yield 之后整段消失。
      if (yield_now) {
        yield_now = false;
        /* 只有一支在跑时挂起等于空转一圈再回来 —— 每次要重做一遍
         * ctx_install、重算 deadline、过一遍队列, 实测每次约 1ms; 700 次的
         * 循环要 0.7s, 2000 次直接卡住。没有别人可让, 就把剩下的时间片作废
         * 重开, 语义上仍然是「交出剩余部分」。
         *
         * 判据是**队列空不空**, 不是 navis_idle(): 后者数的是「还没跑完的
         * navis」, 而正在跑的这一支自己就在里面, 所以它永远返回假。 */
        if (!navis_queued()) {
          budget = vela::kNavisCheckInstrs;
          if (slice_ms > 0)
            deadline = std::chrono::steady_clock::now() +
                       std::chrono::milliseconds(slice_ms);
        } else {
          return Slice::Suspended;
        }
      }
      if (preempt) {
        // 阻塞内建: ip 已经倒回这条指令, 参数还压在栈上, 交给别的 nauta 去做。
        if (preempt_now) return Slice::Suspended;
        // 切片长度为 0 = 不按时间抢占 (VELA_SLICE_MS=0), 只留阻塞让出。
        if (slice_ms > 0 && --budget <= 0) {
          budget = vela::kNavisCheckInstrs;
          if (std::chrono::steady_clock::now() >= deadline) return Slice::Suspended;
        }
      }
      step();
    }
  } catch (...) {
    // 报错要带上"从哪儿到这儿", 而帧栈马上就要被拆掉 —— 先拍下来。
    // 只有在还没有栈的时候才拍: 内层 run() 先看见异常, 它拍到的是最完整的
    // 现场。
    snap_stack();
    // fail() 抛出来时帧栈不能留半截: 依赖记录的现场也要还原, 否则同一线程上
    // 接下来的求值会往别人的绑定名上记依赖。
    unwind_to(fb);
    throw;
  }
  return Slice::Done;
}

VP VM::exec(int cid, EnvP env) {
  const size_t fb = frames.size();
  const size_t sb = stack.size();
  push_code(cid, std::move(env), sb, Hook::Push, 0, 0, true);
  frames.back().is_block = true;
  // preempt 为假: exec 是"跑到底"的入口, 半路挂起会把内建回调和分片截断。
  run(fb);
  // 子代码**正常**会压一个结果。但如果它是尾调用, 帧被复用、值直接交给了
  // 外层, 栈上什么也没多 —— 这时候 pop 别人的值会把栈搞坏, 后面取实参就
  // 越界。所以按进入时的栈高判断, 不能盲信"一定多一个"。
  VP r = mk_nil();
  if (stack.size() > sb) {
    r = stack.back();
    stack.resize(sb);
  }
  return r;
}

VP VM::call_top(VP fn, std::vector<VP> args) {
  const size_t fb = frames.size();
  const size_t sb = stack.size();
  start_call(std::move(fn), std::move(args), false);
  run(fb);
  if (stack.size() != sb + 1) fail("vm internal: call stack unbalanced");
  VP r = stack.back();
  stack.pop_back();
  return r;
}

// 绑定: 先压一帧算右值, 回来时由 Hook::Bind 收尾。--explain 的依赖记录
// 从压帧起打开, 到子帧返回时在 do_return 里还原 —— 覆盖的区间和原来一样。
void VM::push_bind(int name_idx, int code, bool is_join) {
  const size_t sp = stack.size();
  EnvP e = frames.back().env;
  push_code(code, std::move(e), sp, Hook::Bind, name_idx, is_join ? 1 : 0, true);
  // 依赖图只在**不会被挂起**的 VM 上记。preempt 为真的都是 navis 的切片: 帧会
  // 在挂起时被整体搬到另一个线程, g_dep_cur (裸指针) 跟着搬过去, 指向的
  // std::string 却可能随帧一起先没了 —— 之后 env_lookup 拿它当 map 的键, 读到
  // 的是悬垂内存, 实测能把 g_dep_graph 撑到 bad_alloc。
  // 代价是 --explain 的 deps: 块几乎空了。依赖图本来就是"看一眼绑定来源"的
  // 调试信息, 而这个模型的绑定大半都在别的 nauta 上跑, 记不全比记错好。
  if (g_explain && !preempt) {
    Frame& f = frames.back();
    f.dep_saved = true;
    f.dep_rec_prev = g_dep_rec;
    f.dep_cur_prev = g_dep_cur;
    f.dep_name = std::make_shared<std::string>(b->names[(size_t)name_idx]);
    g_dep_rec = true;
    g_dep_cur = f.dep_name.get();
  }
}

// 调用分派: 内建当场算出结果, 闭包压一帧 —— 两条路都只往前推状态, 不递归。
// 尾位置的内建在这里直接 RET (do_return), 尾位置的闭包复用当前帧, 和原来一致。
// 把一个实参和一个类型标注对一对, 返回匹配分(越高越好)。
// 返回 -1 表示完全不匹配。
//
// 规则只有三条, 因为 Vela 是动态类型, 标注本来就是"期望"而不是"约束":
//   - 标注为空(没写)     -> 1 分, 任何值都收
//   - 标注 == 值的类型名 -> 2 分, 精确
//   - Any                -> 1 分, 和没写一样
// 其它 -> -1。不打算做隐式转换: 那需要一套"谁更接近"的排序, 而
// 现在这套够用且好解释。
int type_match_score(const VP& v, const std::string& want) {
  if (want.empty() || want == "Any") return 1;
  if (!want.empty() && want[0] == '\'') return 1;
  if (!v) return want == "Nil" ? 2 : -1;
  std::string got;
  if (v->tag == Tag::Adt && !v->s.empty()) got = v->s;
  else if (v->tag == Tag::Record && !v->s.empty()) got = type_short_name(v->s);
  else                                    got = tag_type_name(v->tag);
  if (got == want) return 2;
  // 带类型实参的标注: 具名 record ("Box(Int)") 和容器 ("Set(Int)", "List(...)"
  // 等) 在运行时只按顶层 tag 匹配 (类型实参不参与重载分辨)。
  if (v->tag == Tag::Record && !v->s.empty()) {
    std::string base = want;
    size_t cut = base.find('(');
    if (cut != std::string::npos) base = ann_trim(base.substr(0, cut));
    if (got == base) return 2;
  }
  if ((v->tag == Tag::List || v->tag == Tag::Map || v->tag == Tag::Set ||
       v->tag == Tag::Tuple) && want.find('(') != std::string::npos) {
    std::string base = want.substr(0, want.find('('));
    if (got == base) return 1;
  }
  // std.result 的构造子: Ok/Err 是 Result(T) 的运行时表示。
  if (v->tag == Tag::Adt && (v->s == "Ok" || v->s == "Err") &&
      want.rfind("Result(", 0) == 0)
    return 1;
  // 函数类型标注 (`Fn`, `Fn -> T`, `Fn(Int)`, `('T) -> 'U`) 在运行时只看
  // "它是不是函数"; 参数/返回的细化交给检查器。
  if (v->tag == Tag::Fn &&
      (want == "Fn" || want.find("->") != std::string::npos ||
       want.rfind("Fn(", 0) == 0))
    return 1;
  // 数字类型之间放宽: Int 的标注收 Float 也说得过去(反过来才是错的)
  if (want == "Float" && v->tag == Tag::Int) return 1;
  return -1;
}

// ---------------- 运行时模板参数 ----------------
//
// `'T` 在函数体里是本次调用推出来的 Type 值。类型实参不在调用 ABI 里单独传，
// 而是从实参和形参标注反推：`f(x: 'T)` 取 x 的运行期类型，`List('T)` 取首元素
// 的类型，Map/Set/Tuple/Record/Result 递归拆开。推不出来的（空容器、只出现在
// 返回标注里等）退成 `Any`，读到 `'T` 时不会变成未定义名字。

static std::vector<std::string> ann_split_top(const std::string& s, char sep) {
  std::vector<std::string> out;
  std::string cur;
  int depth = 0;
  for (char c : s) {
    if (c == '(') ++depth;
    else if (c == ')') --depth;
    if (c == sep && depth == 0) {
      out.push_back(ann_trim(cur));
      cur.clear();
    } else {
      cur += c;
    }
  }
  out.push_back(ann_trim(cur));
  return out;
}

static bool ann_has_top(const std::string& s, char op) {
  int depth = 0;
  for (char c : s) {
    if (c == '(') ++depth;
    else if (c == ')') --depth;
    else if (c == op && depth == 0) return true;
  }
  return false;
}

static size_t ann_top_pos(const std::string& s, char op) {
  int depth = 0;
  for (size_t i = 0; i < s.size(); ++i) {
    char c = s[i];
    if (c == '(') ++depth;
    else if (c == ')') --depth;
    else if (c == op && depth == 0) return i;
  }
  return std::string::npos;
}

static size_t ann_top_lparen(const std::string& s) {
  int depth = 0;
  for (size_t i = 0; i < s.size(); ++i) {
    if (s[i] == '(') {
      if (depth == 0) return i;
      ++depth;
    } else if (s[i] == ')') {
      --depth;
    }
  }
  return std::string::npos;
}

static size_t ann_matching_paren(const std::string& s, size_t open) {
  int depth = 0;
  for (size_t i = open; i < s.size(); ++i) {
    if (s[i] == '(') ++depth;
    else if (s[i] == ')') {
      if (--depth == 0) return i;
    }
  }
  return std::string::npos;
}

static bool ann_var_char(unsigned char c) {
  return c == '_' || std::isalnum(c) || c >= 0x80u;
}

static void ann_collect_vars(const std::string& s, std::set<std::string>& out) {
  for (size_t i = 0; i < s.size(); ++i) {
    if (s[i] != '\'') continue;
    size_t j = i + 1;
    while (j < s.size() && ann_var_char((unsigned char)s[j])) ++j;
    if (j > i + 1) out.insert(s.substr(i + 1, j - i - 1));
    i = j - 1;
  }
}

static bool ann_matches_value(const std::string& ann0, const VP& v) {
  std::string ann = ann_trim(ann0);
  if (ann.empty() || ann == "Any" || ann[0] == '\'') return true;
  if (ann[0] == '(') {
    if (ann_matching_paren(ann, 0) != ann.size() - 1) return false;
    std::string inner = ann.substr(1, ann.size() - 2);
    if (ann_has_top(inner, ':')) return v && v->tag == Tag::Record;
    return v && v->tag == Tag::Tuple;
  }
  size_t op = ann_top_lparen(ann);
  std::string head = ann_trim(op == std::string::npos ? ann : ann.substr(0, op));
  if (head == "List") return v && v->tag == Tag::List;
  if (head == "Map") return v && v->tag == Tag::Map;
  if (head == "Set") return v && v->tag == Tag::Set;
  if (head == "Tuple") return v && v->tag == Tag::Tuple;
  if (head == "Record") return v && v->tag == Tag::Record;
  if (head == "Range") return v && v->tag == Tag::Range;
  if (head == "Fn") return v && v->tag == Tag::Fn;
  if (head == "Result")
    return v && v->tag == Tag::Adt && (v->s == "Ok" || v->s == "Err");
  if (v && v->tag == Tag::Adt) return !v->s.empty() && v->s == head;
  if (v && v->tag == Tag::Record && !v->s.empty())
    return type_short_name(v->s) == head;
  return v && head == tag_type_name(v->tag);
}

static void bind_type_arg(std::map<std::string, std::string>& binds,
                          std::set<std::string>& conflicts,
                          const std::string& name, const VP& v) {
  if (conflicts.count(name)) return;
  VP tv = type_value_of(force(v));
  std::string tn = tv ? tv->s : "Any";
  auto it = binds.find(name);
  if (it == binds.end()) {
    binds[name] = tn;
  } else if (it->second != tn) {
    it->second = "Any";
    conflicts.insert(name);
  }
}

static void infer_type_args(const std::string& ann0, const VP& v,
                            std::map<std::string, std::string>& binds,
                            std::set<std::string>& conflicts) {
  if (!v) return;
  std::string ann = ann_trim(ann0);
  if (ann.empty() || ann == "Any") return;
  if (ann[0] == '\'') {
    bind_type_arg(binds, conflicts, ann.substr(1), v);
    return;
  }
  std::vector<std::string> branches = ann_split_top(ann, '|');
  if (branches.size() > 1) {
    for (const std::string& b : branches)
      if (ann_matches_value(b, v)) infer_type_args(b, v, binds, conflicts);
    return;
  }
  if (ann[0] == '(') {
    if (ann_matching_paren(ann, 0) != ann.size() - 1) return;
    std::string inner = ann_trim(ann.substr(1, ann.size() - 2));
    if (inner.empty()) return;
    std::vector<std::string> parts = ann_split_top(inner, ',');
    if (ann_has_top(inner, ':')) {
      if (v->tag != Tag::Record) return;
      for (const std::string& part : parts) {
        size_t colon = ann_top_pos(part, ':');
        if (colon == std::string::npos) continue;
        std::string fname = ann_trim(part.substr(0, colon));
        VP fv = field_of(v, fname);
        if (fv) infer_type_args(part.substr(colon + 1), fv, binds, conflicts);
      }
    } else if (v->tag == Tag::Tuple) {
      if (parts.size() != v->items.size()) return;
      for (size_t k = 0; k < parts.size(); ++k)
        infer_type_args(parts[k], v->items[k], binds, conflicts);
    } else if (parts.size() == 1) {
      infer_type_args(parts[0], v, binds, conflicts);
    }
    return;
  }
  size_t op = ann_top_lparen(ann);
  if (op == std::string::npos) return;
  size_t close = ann_matching_paren(ann, op);
  // `Fn('T) -> 'U` 这类有箭头/后缀的函数类型不在这里反推；'T 会退成 Any。
  if (close != ann.size() - 1) return;
  std::string name = ann_trim(ann.substr(0, op));
  std::string inside = ann.substr(op + 1, close - op - 1);
  std::vector<std::string> args;
  if (!ann_trim(inside).empty()) args = ann_split_top(inside, ',');
  if (name == "List") {
    if (v->tag == Tag::List && !v->items.empty() && !args.empty())
      infer_type_args(args[0], v->items[0], binds, conflicts);
  } else if (name == "Set") {
    if (v->tag == Tag::Set && !args.empty()) {
      const auto& es = map_entries(v);
      if (!es.empty()) infer_type_args(args[0], es[0].first, binds, conflicts);
    }
  } else if (name == "Map") {
    if (v->tag == Tag::Map && args.size() >= 2) {
      const auto& es = map_entries(v);
      if (!es.empty()) {
        infer_type_args(args[0], es[0].first, binds, conflicts);
        infer_type_args(args[1], es[0].second, binds, conflicts);
      }
    }
  } else if (name == "Result") {
    if (v->tag == Tag::Adt && v->s == "Ok" && !v->items.empty() && !args.empty())
      infer_type_args(args[0], v->items[0], binds, conflicts);
  }
}

// 进入函数时把 `'T` 绑定到环境里；没有模板参数的普通函数直接原样返回。
static EnvP bind_type_parameters(const Fn& f, EnvP env,
                                 const std::vector<char>* bound = nullptr) {
  bool has_var = f.ret_type.find('\'') != std::string::npos;
  for (const std::string& s : f.param_types)
    if (s.find('\'') != std::string::npos) has_var = true;
  if (!has_var) return env;

  std::set<std::string> all;
  for (const std::string& s : f.param_types) ann_collect_vars(s, all);
  ann_collect_vars(f.ret_type, all);
  if (all.empty()) return env;

  std::map<std::string, std::string> binds;
  std::set<std::string> conflicts;
  for (size_t k = 0; k < f.params.size() && k < f.param_types.size(); ++k) {
    if (bound && (k >= bound->size() || !(*bound)[k])) continue;
    VP v = env_lookup(env, f.params[k]);
    if (v) infer_type_args(f.param_types[k], v, binds, conflicts);
  }
  for (const std::string& name : all) {
    auto it = binds.find(name);
    if (it == binds.end()) binds[name] = "Any";
    else if (conflicts.count(name)) it->second = "Any";
  }
  for (const auto& kv : binds)
    env = env_extend(env, "'" + kv.first, mk_typeval(kv.second));
  return env;
}

// 从重载集里挑一个。挑不出来就报错, 消息里把候选的签名列出来 ——
// "no matching overload" 不带签名等于没说。
std::shared_ptr<Fn> pick_overload(const std::shared_ptr<Fn>& base,
                                  const std::vector<VP>& args) {
  std::vector<std::shared_ptr<Fn>> all = base->overloads;
  all.insert(all.begin(), base);
  std::shared_ptr<Fn> best;
  int best_score = -1;
  int ties = 0;
  for (auto& f : all) {
    if (!f || f->params.size() != args.size()) continue;
    int total = 0;
    bool ok = true;
    for (size_t k = 0; k < args.size(); ++k) {
      int sc = type_match_score(args[k],
                                k < f->param_types.size() ? f->param_types[k] : "");
      if (sc < 0) { ok = false; break; }
      total += sc;
    }
    if (!ok) continue;
    if (total > best_score) { best_score = total; best = f; ties = 1; }
    else if (total == best_score) { ++ties; }
  }
  if (!best) {
    std::string sig;
    for (auto& f : all) {
      if (!sig.empty()) sig += " | ";
      sig += f->name + "(";
      for (size_t k = 0; k < f->params.size(); ++k) {
        if (k) sig += ", ";
        sig += k < f->param_types.size() && !f->param_types[k].empty()
                   ? f->param_types[k] : "Any";
      }
      sig += ")";
    }
    std::string got;
    for (size_t k = 0; k < args.size(); ++k) {
      if (k) got += ", ";
      if (args[k] && args[k]->tag == Tag::Adt && !args[k]->s.empty()) got += args[k]->s;
      else if (args[k] && args[k]->tag == Tag::Record && !args[k]->s.empty())
        got += type_short_name(args[k]->s);
      else got += tag_type_name(args[k] ? args[k]->tag : Tag::Nil);
    }
    fail("no overload of `" + base->name + "` matches (" + got + "); candidates: " + sig);
  }
  if (ties > 1)
    fail("ambiguous call to `" + base->name + "`: " + std::to_string(ties) +
         " overloads match equally well");
  return best;
}


// ---------------- 外部函数 (extern "path") ----------------
//
// 协议见 include/vela.h: 每个库导出
//     vela_value* sym(const vela_value** argv, size_t argc);
// 以及一个 `vela_api_table` 指针。后者由这里在 dlopen 之后填进去 —— 库不能
// 链接本程序, 所以只能这样把函数表递过去。
//
// 句柄语义: 实参是借用 (传 &VP, 调用期间有效); 返回值是库 new 出来的
// 句柄, 这里取走值再 delete。

#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace {

using ExtFn = vela_value* (*)(const vela_value**, size_t);

struct ExtLib {
  void*                 handle = nullptr;
  std::map<std::string, ExtFn> syms;
};

std::map<std::string, ExtLib>& ext_libs() {
  static std::map<std::string, ExtLib> m;
  return m;
}

void* ext_open(const std::string& path) {
  if (path.empty()) return nullptr;
#ifdef _WIN32
  return (void*)LoadLibraryA(path.c_str());
#else
  // RTLD_LAZY: 用到哪个符号才解析哪个, 库里有没被调用的坏符号也不至于整库打不开
  return dlopen(path.c_str(), RTLD_LAZY | RTLD_LOCAL);
#endif
}

void* ext_sym(void* h, const char* name) {
  if (!h) return nullptr;
#ifdef _WIN32
  return (void*)GetProcAddress((HMODULE)h, name);
#else
  return dlsym(h, name);
#endif
}

std::string ext_error() {
#ifdef _WIN32
  return "?";
#else
  const char* e = dlerror();
  return e ? std::string(e) : std::string("?");
#endif
}

}  // namespace

// 取库, 第一次打开时把函数表写进去。失败抛诊断 —— 路径打错是配置问题,
// 不是运行时数据问题, 不该变成 Err 值。
// `vela:name` 是"可执行文件旁边那个库"。装在哪儿就找哪儿 —— 别让 extern
// 的路径依赖进程工作目录, 那样从别处启动就跑不起来了。
std::string vm_ext_resolve(const std::string& path) {
  static const std::string kTag = "vela:";
  std::string name, dir;
  if (path.compare(0, kTag.size(), kTag) != 0) return path;
  dir = executable_dir();
  name = path.substr(kTag.size());
  // 没写扩展名就按平台补: 同一个名字在三个平台上叫三个样, 但 Vela 源码里
  // 只该出现一个写法 —— `extern "vela:libvela"`。
  if (name.find('.') == std::string::npos) {
#if defined(_WIN32)
    name += ".dll";
#elif defined(__APPLE__)
    name += ".dylib";
#else
    name += ".so";
#endif
  }
  if (dir.empty()) return name;
  return dir + "/" + name;
}

ExtLib& vm_ext_lib(const std::string& raw_path) {
  const std::string path = vm_ext_resolve(raw_path);
  auto& m = ext_libs();
  auto it = m.find(path);
  if (it != m.end()) return it->second;
  ExtLib lib;
  lib.handle = ext_open(path);
  if (!lib.handle) fail("cannot open external library '" + path + "': " + ext_error());
  // 把我们的函数表递过去。库没留这个符号也不报错 —— 说明它不需要回调用。
  if (void* slot = ext_sym(lib.handle, "vela_api_table")) {
    *(const vela_api**)slot = ffi_api_table();
  }
  return m.emplace(path, std::move(lib)).first->second;
}

// 外部库调 vela_yield() / vela_should_yield() 落到这里。指向"这个线程上正在
// 跑的那台 VM"; C 代码没有 VM 可拿, 只能靠线程局部记一份。
thread_local VM* t_ffi_vm = nullptr;

std::string resolve_pkg_extern(const std::string& src_file);

VP VM::call_extern(const Fn& f, const std::vector<VP>& args, bool worker) {
  // `pkg:` 前缀在打开库之前展开成绝对路径; 其余的路径原样交给 vm_ext_lib。
  const std::string ext_path =
      f.extern_path.rfind("pkg:", 0) == 0 ? resolve_pkg_extern(f.src_file) : f.extern_path;
  ExtLib& lib = vm_ext_lib(ext_path);
  const std::string sym = f.extern_symbol.empty() ? f.name : f.extern_symbol;
  auto it = lib.syms.find(sym);
  if (it == lib.syms.end()) {
    void* p = ext_sym(lib.handle, sym.c_str());
    if (!p)
      fail("external symbol '" + sym + "' not found in " + ext_path +
           (ext_error() == "?" ? std::string() : " (" + ext_error() + ")"));
    it = lib.syms.emplace(sym, (ExtFn)p).first;
  }
  // 值位置的 extern (`take: T = extern "lib"`) 没有形参表, 参数个数交给
  // 库自己判断 —— 它比我们更清楚自己要几个。
  if (!f.params.empty() && f.params.size() != args.size())
    fail("external function '" + f.name + "' expects " +
         std::to_string(f.params.size()) + " arguments, got " +
         std::to_string(args.size()));

  // 借用: 实参的 shared_ptr 本身在一层 vector 里, 地址稳定到调用结束。
  std::vector<const vela_value*> argv;
  argv.reserve(args.size());
  // 取**元素本身**的地址。别写成 `for (const VP& a : args)` 再取 &a ——
  // 那是循环变量的地址, 下一轮就失效了, 库读到的是野指针。
  for (size_t i = 0; i < args.size(); ++i)
    argv.push_back(reinterpret_cast<const vela_value*>(&args[i]));

  // 库在这个调用期间可以问"这一片还剩多少、我该不该收尾"。slow 的那条路
  // 跑在 worker 线程上, 那儿没有执行体可以让 —— 挂空, 两个原语退化成空操作。
  VM* prev_ffi_vm = t_ffi_vm;
  t_ffi_vm = worker ? nullptr : this;
  vela_value* raw = it->second(argv.data(), argv.size());
  t_ffi_vm = prev_ffi_vm;
  if (!raw) {
    const char* msg = ffi_last_error();
    fail(msg ? std::string(msg) : ("external function '" + f.name + "' failed"));
  }
  VP* boxed = reinterpret_cast<VP*>(raw);
  VP out = *boxed;      // 取走值
  delete boxed;         // 句柄是库 new 的, 这里还给它
  if (!out) fail("external function '" + f.name + "' returned a null value");
  return out;
}

void VM::start_call(VP fn, std::vector<VP> args, bool tail,
                    std::vector<std::pair<std::string, VP>> kw,
                    Hook hk, int ha, int hb, std::string htag) {
  if (!fn) fail("called a nil value");
  // 具名 record / ADT 带 __call__: obj(args...) 调 __call__(obj, args...),
  // 取返回二元组的第二项（第一项是新对象）。
  if (fn->tag == Tag::Record || fn->tag == Tag::Adt) {
    VP sfn, rv;
    if (lookup_special("__call__", fn, &sfn, &rv)) {
      if (!kw.empty()) fail("__call__ does not accept keyword arguments");
      bool sfound = false;
      VP out = call_special_pair(fn, "__call__", args, &sfound, nullptr, nullptr);
      if (sfound) {
        if (tail) do_return(std::move(out));
        else stack.push_back(std::move(out));
        return;
      }
    }
  }
  // 类型值可调用: 零参给出该类型的零值, 单参时 Int/Float/Str/Bool 做转换。
  // 这些能力属于 Type 值本身, 不是 builtin_table 里的内建函数。
  if (fn->tag == Tag::TypeVal) {
    if (!kw.empty()) fail("type constructors do not accept keyword arguments");
    // 转换要读实参内容: 和普通内建一样, Pending 必须先 force。
    for (auto& x : args)
      if (x && x->tag == Tag::Pending) x = force(x);
    if (args.empty()) {
      if (VP z = type_default(fn)) {
        if (tail) do_return(std::move(z));
        else stack.push_back(std::move(z));
        return;
      }
      fail(fn->s + " is a type, not a function");
    }
    if (fn->s == "Str" && args.size() == 1) {
      if (VP s = special_str_value(args[0])) {
        if (tail) do_return(std::move(s));
        else stack.push_back(std::move(s));
        return;
      }
    }
    if (fn->s == "Int" || fn->s == "Float" || fn->s == "Str" || fn->s == "Bool") {
      VP r = type_construct(fn->s, args);
      if (tail) do_return(std::move(r));
      else stack.push_back(std::move(r));
      return;
    }
    fail(fn->s + " is a type, not a function");
  }
  // 外部函数: 体是 extern "path", 没有字节码可跑, 直接调过去。
  //
  // 这里**没有建帧**, 所以不能 do_return —— 那会弹掉调用者的帧, 整个调用链
  // 就从上面断掉, 后面的语句一条都不执行(表现是"没有输出, 退出码 0")。
  // 返回值直接压栈, 调用点的 Op::Call 接着往下走。
  if (!kw.empty() && !(fn->tag == Tag::Fn && fn->fn && !fn->fn->extern_path.empty() == false && false)) {
    // 关键字实参只对普通 Vela 函数有意义; 内建/外部函数/类型值一律拒绝。
    if (!(fn->tag == Tag::Fn && fn->fn && fn->fn->extern_path.empty()))
      fail("this function does not accept keyword arguments");
  }
  if (fn->tag == Tag::Fn && fn->fn && !fn->fn->extern_path.empty()) {
    if (!kw.empty()) fail("external function does not accept keyword arguments");
    const Fn* f = fn->fn.get();
    if (f->extern_slow) {
      // 标了 slow: 扔到 worker 线程, 立刻还一个 Pending。调度器看到 Pending
      // 就能切走 —— 不这么做, 一次 200ms 的外部调用会独占整个时间片, 隐式
      // 并行就没了 (两个 sleep 串行, 四支同时跑也只当一支)。
      VP fut = mk_pending(io_parallel([this, f, args]() -> VP {
        std::vector<VP> copy = args;
        for (auto& x : copy)
          if (x && x->tag == Tag::Pending) x = force(x);
        return call_extern(*f, copy, true);
      }));
      if (tail) { do_return(std::move(fut)); return; }
      stack.push_back(std::move(fut));
      return;
    }
    for (auto& x : args)
      if (x && x->tag == Tag::Pending) x = force(x);
    VP out = call_extern(*f, args);
    if (tail) { do_return(std::move(out)); return; }
    stack.push_back(std::move(out));
    return;
  }
  for (auto& x : args)
    if (x && x->tag == Tag::Pending) x = force(x);

  // 重载集: 按实参挑一个实现再走。
  if (fn->tag == Tag::Fn && fn->fn && !fn->fn->overloads.empty()) {
    auto chosen = pick_overload(fn->fn, args);
    VP w = mk_value();
    w->tag = Tag::Fn;
    w->fn = chosen;
    w->builtin_id = chosen->code;
    fn = std::move(w);
  }

  if (fn->tag == Tag::Builtin) {
    if (!kw.empty()) fail("builtin does not accept keyword arguments");
    const auto& tab = builtin_table();
    if (fn->builtin_id < 0 || (size_t)fn->builtin_id >= tab.size())
      fail("builtin id out of range");
    const auto& e = tab[(size_t)fn->builtin_id];
    if (e.arity >= 0 && (int)args.size() != e.arity)
      fail(std::string(e.name) + ": expected " + std::to_string(e.arity) +
           " arguments, got " + std::to_string(args.size()));
    VP r;
    const std::string bn = e.name;
    if (bn == "length" && args.size() == 1) {
      bool found = false;
      VP got = call_special(args[0], "__len__", {}, &found);
      if (found) {
        got = force(got);
        if (!got || got->tag != Tag::Int)
          fail("__len__ must return Int, got " + type_name_s(got));
        r = std::move(got);
      } else {
        r = e.fn(args);
      }
    } else if (bn == "print" && args.size() == 1) {
      if (VP s = special_str_value(args[0])) {
        args[0] = std::move(s);
        r = e.fn(args);
      } else {
        r = e.fn(args);
      }
    } else {
      r = e.fn(args);
    }
    if (tail) do_return(std::move(r));
    else stack.push_back(std::move(r));
    return;
  }

  if (fn->tag == Tag::Fn) {
    const std::shared_ptr<Fn>& f = fn->fn;
    if (!f) fail("function body is empty");
    SrcFileGuard src_guard(f->src_file);
    // builtin_id 在 tag==Fn 时是字节码下标。没有下标就是"没有体的闭包", 执行不了:
    // 造这种闭包的两条路 (求值器、树遍历模块加载) 都已经删了。
    int code = fn->builtin_id;
    if (code < 0)
      fail("internal: closure has no bytecode body" +
           (f->name.empty() ? std::string() : " (" + f->name + ")"));
    bool has_def = false;
    for (size_t k = 0; k < f->param_defaults.size(); ++k)
      if (f->param_defaults[k] >= 0) { has_def = true; break; }
    const bool simple = kw.empty() && !has_def && f->vararg.empty() &&
                        f->kwarg.empty();
    EnvP env;
    if (simple) {
      if (f->params.size() != args.size())
        fail("expected " + std::to_string(f->params.size()) + " arguments, got " +
             std::to_string(args.size()));
      if (!f->env)
        fail("function " + (f->name.empty() ? std::string("<lambda>") : f->name) +
             " is called by a value defined above it"
             " (move the function above that value)");
      env = f->env;
      if (!f->name.empty()) env = env_extend(env, f->name, fn);
      for (size_t k = 0; k < args.size(); ++k) {
        std::string ann = k < f->param_types.size() ? f->param_types[k] : "";
        VP av = convert_param_record(args[k], ann, f->src_file);
        env = env_extend(env, f->params[k], std::move(av));
      }
    } else {
      const size_t np = f->params.size();
      std::vector<VP> bound(np);
      std::vector<char> has(np, 0);
      const size_t npos = args.size() < np ? args.size() : np;
      for (size_t k = 0; k < npos; ++k) { bound[k] = args[k]; has[k] = 1; }
      std::vector<VP> rest;
      if (args.size() > np) {
        if (f->vararg.empty())
          fail("expected at most " + std::to_string(np) + " arguments, got " +
               std::to_string(args.size()));
        for (size_t k = np; k < args.size(); ++k) rest.push_back(args[k]);
      }
      std::vector<std::pair<VP, VP>> kw_extra;
      for (size_t q = 0; q < kw.size(); ++q) {
        int idx = -1;
        for (size_t k = 0; k < np; ++k)
          if (f->params[k] == kw[q].first) { idx = (int)k; break; }
        if (idx >= 0) {
          if (has[(size_t)idx])
            fail("multiple values for argument '" + kw[q].first + "'");
          bound[(size_t)idx] = kw[q].second;
          has[(size_t)idx] = 1;
        } else if (!f->kwarg.empty()) {
          kw_extra.push_back(std::make_pair(mk_str(kw[q].first), kw[q].second));
        } else {
          fail("unexpected keyword argument '" + kw[q].first + "'");
        }
      }
      if (!f->env)
        fail("function " + (f->name.empty() ? std::string("<lambda>") : f->name) +
             " is called by a value defined above it"
             " (move the function above that value)");
      env = f->env;
      if (!f->name.empty()) env = env_extend(env, f->name, fn);
      for (size_t k = 0; k < np; ++k) {
        if (!has[k]) continue;
        std::string ann = k < f->param_types.size() ? f->param_types[k] : "";
        VP av = convert_param_record(bound[k], ann, f->src_file);
        env = env_extend(env, f->params[k], std::move(av));
      }
      // 默认值里也可能读 `'T`（如 `f(x: 'T, t: Type = 'T)`）：先把已给实参
      // 推出来的类型参数绑好，再求值默认值。
      env = bind_type_parameters(*f, std::move(env), &has);
      for (size_t k = 0; k < np; ++k) {
        if (has[k]) continue;
        int d = k < f->param_defaults.size() ? f->param_defaults[k] : -1;
        if (d < 0)
          fail("missing argument '" + f->params[k] + "' for function " +
               (f->name.empty() ? std::string("<lambda>") : f->name));
        VM local;
        local.b = b;
        VP dv = local.exec(d, env);
        env = env_extend(env, f->params[k], std::move(dv));
      }
      if (!f->vararg.empty())
        env = env_extend(env, f->vararg, mk_list(std::move(rest)));
      if (!f->kwarg.empty())
        env = env_extend(env, f->kwarg, mk_map(std::move(kw_extra)));
    }

    // 模板参数在形参绑定之后、函数体/契约执行之前进入环境：`'T` 是本次
    // 调用从实参反推出来的 Type 值。
    env = bind_type_parameters(*f, std::move(env));

    if (tail) {
      // 真尾调用: 覆盖当前帧的代码/环境/ip, 栈不涨。hook / sp_base / fors
      // 属于外层, 原样留着 —— 复用的是"在跑什么", 不是"跑完返回给谁"。
      Frame& fr = frames.back();
      fr.code = code;
      fr.ip = 0;
      fr.env = std::move(env);
      fr.pat_env.reset();
      fr.saved.clear();
      fr.is_block = true;   // 尾调用复用帧后, 这一帧是新的函数体作用域
      fr.is_fn_frame = true;
      return;
    }
    push_code(code, std::move(env), stack.size(), hk, ha, hb, true);
    frames.back().is_block = true;
    frames.back().is_fn_frame = true;
    if (!htag.empty()) frames.back().hook_tag = std::move(htag);
    return;
  }

  fail("not callable: " + repr(fn));
}

void VM::call_kw_op(const Instr& in) {
  const bool is_const = (in.op == Op::CallConstKw || in.op == Op::TailCallConstKw);
  const bool tail = (in.op == Op::TailCallKw || in.op == Op::TailCallConstKw);
  const int npos = in.b;
  const int nkw = (int)(in.imm & 0xffffffffLL);
  const bool has_star = ((in.imm >> 32) & 1) != 0;
  const bool has_dstar = ((in.imm >> 33) & 1) != 0;
  auto pop = [&]() -> VP {
    VP v = stack.back();
    stack.pop_back();
    return v;
  };
  VP callee;
  if (!is_const) callee = pop();
  VP dmap;
  if (has_dstar) dmap = pop();
  std::vector<VP> kwvals((size_t)nkw);
  for (int k = nkw - 1; k >= 0; --k) kwvals[(size_t)k] = pop();
  VP starlist;
  if (has_star) starlist = pop();
  std::vector<VP> args((size_t)npos);
  for (int k = npos - 1; k >= 0; --k) args[(size_t)k] = pop();

  std::vector<std::pair<std::string, VP>> kw;
  if (nkw > 0) {
    if (in.c < 0 || (size_t)in.c >= b->names.size())
      fail("vm internal: bad keyword name table index");
    const std::string& names = b->names[(size_t)in.c];
    size_t pos = 0;
    for (int k = 0; k < nkw; ++k) {
      size_t comma = names.find(',', pos);
      std::string nm = names.substr(pos, comma == std::string::npos ? std::string::npos
                                                                     : comma - pos);
      pos = comma == std::string::npos ? names.size() : comma + 1;
      kw.emplace_back(std::move(nm), kwvals[(size_t)k]);
    }
  }
  // `...expr` 统一展开: List 进位置实参, Map 进关键字实参。
  auto spread = [&](const VP& v) {
    if (!v || (v->tag != Tag::List && v->tag != Tag::Map))
      fail("... spread argument must be a List (positional) or Map (keyword), got " +
           (v ? tag_type_name(v->tag) : std::string("nil")));
    if (v->tag == Tag::List) {
      for (size_t k = 0; k < v->items.size(); ++k) args.push_back(v->items[k]);
      return;
    }
    for (auto& e : map_entries(v)) {
      if (!e.first || e.first->tag != Tag::Str)
        fail("... spread Map keys must be Str");
      kw.emplace_back(e.first->s, e.second);
    }
  };
  if (has_star) spread(starlist);
  if (has_dstar) spread(dmap);
  if (is_const) {
    const std::string& nm = b->names[(size_t)in.a];
    bool bound_ = env_lookup(frames.back().env, nm) != nullptr ||
                  g_globals.find(nm) != g_globals.end();
    if (!bound_ && !nm.empty() && std::isupper((unsigned char)nm[0])) {
      if (!kw.empty()) fail("constructor does not accept keyword arguments");
      VP v = mk_adt(nm, std::move(args));
      if (tail) do_return(std::move(v));
      else stack.push_back(std::move(v));
      return;
    }
    callee = env_lookup(frames.back().env, nm);
    if (!callee) {
      auto it = g_globals.find(nm);
      if (it != g_globals.end()) callee = it->second;
    }
    if (!callee) fail("undefined name: " + nm);
  }
  start_call(std::move(callee), std::move(args), tail, std::move(kw));
}

// 唯一的弹帧出口。时序统计、栈回收、依赖现场还原都在这里做完, 然后按 hook
// 分派收尾动作。分派可能再压帧 (for 的下一轮), 但不会调回 step()。
void VM::do_return(VP v) {
  if (frames.empty()) {
    stack.push_back(std::move(v));
    return;
  }
  Frame& f = frames.back();
  const size_t base = f.sp_base;
  const Hook   hk = f.hook;
  const int    ha = f.hook_a;
  const int    hb = f.hook_b;
  const std::string htag = f.hook_tag;
  if (b && f.code >= 0 && (size_t)f.code < b->funcs.size()) {
    const BcFn& rfn = b->funcs[(size_t)f.code];
    v = convert_return_record(std::move(v), rfn.ret_type, rfn.file);
  }
  const bool   dep_saved = f.dep_saved;
  const bool   dep_rec = f.dep_rec_prev;
  std::string* dep_cur = f.dep_cur_prev;
  const int    ctl = f.ctl;
  frames.pop_back();
  t_src_file = frames.empty() ? nullptr : frames.back().file;
  if (dep_saved) {
    g_dep_rec = dep_rec;
    g_dep_cur = dep_cur;
  }
  // 丢掉这一帧里没被清理的中间值, 只留返回值
  if (stack.size() > base) stack.resize(base);

  switch (hk) {
    case Hook::Push:
      stack.push_back(std::move(v));
      break;
    case Hook::Discard:
      break;
    case Hook::Bind:
      apply_bind(ha, hb != 0, std::move(v));
      break;
    case Hook::PatBind:
      apply_patbind(ha, std::move(v));
      break;
    case Hook::ForGuard:
      if (truthy(v)) {
        push_body();
      } else {
        ForCtx& c = cur_for();
        if (c.lazy) { c.lazy_have = false; c.k++; }
        else c.k++;
        for_advance();
      }
      break;
    case Hook::ForBody: {
      ForCtx& c = cur_for();
      if (ctl == 1) {              // break: 这一轮不收, 直接结束
        if (c.lazy) { c.lazy_done = true; c.lazy_have = false; }
        else c.k = c.src ? c.src->items.size() : c.n_items;
        for_advance();
        break;
      }
      if (ctl == 2) {              // continue: 这一轮不收, 下一轮
        if (c.lazy) { c.lazy_have = false; c.k++; }
        else c.k++;
        for_advance();
        break;
      }
      if (c.map_form) {
        if (!c.effect) c.part.push_back(std::move(v));
      } else {
        c.acc = std::move(v);
      }
      if (c.lazy) { c.lazy_have = false; c.k++; }
      else c.k++;
      for_advance();
      break;
    }
    case Hook::MethodDone: {
      VP tup = force(v);
      const std::string mname = (hb >= 0 && (size_t)hb < b->names.size())
                                    ? b->names[(size_t)hb] : std::string("?");
      if (!tup || tup->tag != Tag::Tuple || tup->items.size() != 2)
        fail("method `" + mname + "` must return a 2-tuple (new object, value)");
      VP obj = tup->items[0];
      VP ret = tup->items[1];
      if (!obj || obj->tag != Tag::Record)
        fail("method `" + mname + "` must return a record as the first tuple element, got " +
             type_name_s(obj));
      if (!htag.empty()) {
        if (obj->s.empty()) obj = retag_record(obj, htag);
        else if (obj->s != htag)
          fail("method `" + mname + "` must return an object of the same record type");
      }
      if (ha >= 0 && (size_t)ha < b->names.size()) {
        const std::string& vname = b->names[(size_t)ha];
        for (size_t fi = frames.size(); fi-- > 0;) {
          if (!frames[fi].is_block) continue;
          frames[fi].env = env_extend(frames[fi].env, vname, obj);
          break;
        }
      }
      stack.push_back(std::move(ret));
      break;
    }
  }
}

void VM::apply_bind(int name_idx, bool is_join, VP v) {
  const std::string& name = b->names[(size_t)name_idx];
  // `<-` 的语义就是等它完成, 未就绪值在这里解析
  if (is_join) v = force(v);
  if (is_join && v && v->tag == Tag::Adt) {
    if (v->s == "Ok" && v->items.size() == 1) {
      v = v->items[0];
    } else if (v->s == "Err") {
      fail("`<-` produced " + repr(v) +
           (v->items.empty() ? "" : ": " + repr(v->items[0])));
    }
  }
  EnvP& env = frames.back().env;
  env = env_extend(env, name, std::move(v));
}

void VM::apply_patbind(int pat_idx, VP v) {
  // `_ <- x` 和 `a, b <- pair` 都是 `<-`, 同样要等
  v = force(v);
  EnvP tmp = frames.back().env;
  if (!match_pattern(b->pats[(size_t)pat_idx], v, tmp))
    fail("pattern did not match: " + repr(v));
  frames.back().env = tmp;
}

// ---------------- for 的平坦驱动 ----------------
//
// 老实现是 eval_for_map / eval_for_from 里一个 C++ for 循环, 每轮 exec 一次
// 守卫和体。现在把循环状态搬进 ForCtx, 每轮压一帧, 由 Hook::ForBody 收结果、
// Hook::ForGuard 决定跑不跑体。串行形态因此也在同一台 VM 的帧栈上 —— 这是
// 「能挂起」的必要条件: 挂起时 for 的进度必须能从结构里读出来。

void VM::start_for(int desc_idx, bool map_form, std::vector<VP> srcs, VP acc) {
  const ForDesc& d = b->fordescs[(size_t)desc_idx];
  if (srcs.empty()) fail("for requires a source");
  size_t nmin = (size_t)-1;
  bool lazy = false;
  std::vector<char> src_lazy(srcs.size(), 0);
  std::vector<VP> lazy_iters(srcs.size());
  for (size_t si = 0; si < srcs.size(); ++si) {
    VP& sv = srcs[si];
    std::vector<VP> items;
    std::string why;
    if (!as_iterable(sv, items, why)) {
      // 内建不认识: 调 __iter__(this) -> (this, 迭代器), 走惰性路径。
      std::string swhy;
      bool sfound = false;
      VP new_src;
      VP it = call_special_pair(sv, "__iter__", {}, &sfound, &swhy, &new_src);
      (void)new_src;
      if (!sfound)
        fail("for cannot iterate over a value of type " + why +
             (swhy.empty() ? std::string() : "; " + swhy) +
             "; define `__iter__(this: Type) -> (Type, Iter)` to make it iterable");
      lazy = true;
      src_lazy[si] = 1;
      lazy_iters[si] = it;
      continue;
    }
    sv = mk_list(std::move(items));
    if (sv->items.size() < nmin) nmin = sv->items.size();
  }
  auto c = std::make_unique<ForCtx>();
  c->d = &d;
  c->src = srcs[0];
  c->srcs = std::move(srcs);
  c->n_items = nmin;
  c->acc = std::move(acc);
  c->base_env = frames.back().env;
  c->map_form = map_form;
  c->effect = d.effect;
  if (lazy) {
    c->lazy = true;
    c->src_lazy = std::move(src_lazy);
    c->lazy_iters = std::move(lazy_iters);
    c->lazy_vals.resize(c->srcs.size());
  }
  if (map_form && !lazy && !c->effect) c->part.reserve(c->src->items.size());
  if (map_form && !lazy) {
    // 分片探针的均分方案。片 0 由当前 nauta 跑, 也是它负责掐表。
    const size_t n = c->src->items.size();
    size_t hw = nauta_count();
    // 探针片必须**接近** 5ms 预算, 否则永远测不出"慢": 早先按 hw*8 分,
    // 20000 元素下一片只有 312 个、约 1ms, 每次都不够阈值, 于是整个 for
    // 一律判"快"走串行 —— qsort 里那两趟 O(n) 就是这么从不分片的。
    //
    // 现在片数取 hw*2: 8 核 -> 16 片, 每片约 1250 个元素、约 4ms, 落在
    // 阈值附近, 判定才有分辨力; 真要分片时每片的粒度也足够大, 摊得开
    // 交接的固定成本。
    c->chunks = std::min<size_t>(n, (size_t)hw * 2);
    const size_t per = c->chunks ? n / c->chunks : 0;
    const size_t extra = c->chunks ? n % c->chunks : 0;
    c->probe_k = per + (extra > 0 ? 1 : 0);
    c->t0 = std::chrono::steady_clock::now();
  }
  frames.back().fors.push_back(std::move(c));
  for_advance();
}

// 当前 for 驱动器的状态。子帧返回时驱动器一定是栈顶, 状态一定还在 ——
// 不满足就是内部契约坏了, 报错总比越界好。
ForCtx& VM::cur_for() {
  if (frames.empty() || frames.back().fors.empty())
    fail("vm internal: for state lost on return");
  return *frames.back().fors.back();
}

void VM::push_body() {
  ForCtx& c = cur_for();
  EnvP e2 = c.e2;
  // from 形态: 累积变量在守卫之后才进环境, 和原来的顺序一致
  if (!c.map_form) e2 = env_extend(e2, c.d->from_name, c.acc);
  push_code(c.d->body, std::move(e2), stack.size(), Hook::ForBody, 0, 0, true);
}

void VM::for_advance() {
  ForCtx& c = cur_for();
  const ForDesc& d = *c.d;

  // ---- 惰性迭代器路径: 每轮从每个源各取一个元素(zip), 有的源是 List ----
  if (c.lazy) {
    for (;;) {
      if (!c.lazy_have) {
        if (c.lazy_done) { finish_for(); return; }
        for (size_t si = 0; si < c.srcs.size(); ++si) {
          if (c.src_lazy[si]) {
            bool sfound = false;
            std::string why;
            VP next_it;
            VP res = call_special_pair(c.lazy_iters[si], "__next__", {}, &sfound,
                                       &why, &next_it);
            if (!sfound)
              fail(std::string("iterator has no `__next__` method") +
                   (why.empty() ? std::string() : ": " + why));
            c.lazy_iters[si] = next_it;
            res = force(res);
            if (res && res->tag == Tag::Adt && res->s == "Ok" &&
                res->items.size() == 1) {
              c.lazy_vals[si] = res->items[0];
            } else if (res && res->tag == Tag::Adt && res->s == "Err") {
              c.lazy_done = true;
              finish_for();
              return;
            } else {
              fail("__next__ must return (iterator, Ok(value) | Err(...)), got " +
                   (res ? repr(res) : std::string("nil")));
            }
          } else {
            if (c.k >= c.srcs[si]->items.size()) {
              c.lazy_done = true;
              finish_for();
              return;
            }
            c.lazy_vals[si] = c.srcs[si]->items[c.k];
          }
        }
        c.lazy_have = true;
      }
      EnvP e2 = c.base_env;
      bool ok_all = true;
      for (size_t si = 0; si < c.srcs.size(); ++si) {
        const int pid = si == 0 ? d.pat : d.extra_pats[si - 1];
        if (!match_pattern(b->pats[(size_t)pid], c.lazy_vals[si], e2)) {
          ok_all = false;
          break;
        }
      }
      if (!ok_all) {
        c.lazy_have = false;
        c.k++;
        continue;
      }
      c.e2 = e2;
      if (d.guard >= 0) {
        push_code(d.guard, c.e2, stack.size(), Hook::ForGuard, 0, 0, true);
        return;
      }
      push_body();
      return;
    }
  }

  // ---- 分片探针: 只判一次, 只由 5ms 实测决定 ----
  // 第 0 片 (头 probe_k 个元素) 由当前 nauta 跑, 跑完掐表:
  //   快 -> 整个循环就地串行跑完 (探针那段本来就是真活, 没有白跑);
  //   慢 -> 剩下的 [k, n) 拆开派给别的 nauta, 当前这片的结果接在前面。
  // 顺序语义靠"按片号拼接", 不靠调度。
  if (c.map_form && !c.decided && c.k >= c.probe_k) {
    c.decided = true;
    const bool slow = slice_ms(c.t0) >= (double)vela::kForProbeMs;
    if (slow && c.chunks > 2 && c.k < c.src->items.size()) {
      note_for(true, (long)c.chunks);
      for_shard_rest(c);
      c.k = c.src->items.size();
      finish_for();
      return;
    }
    note_for(false, 0);
  }

  while (c.k < c.n_items) {
    // 快路径: 单源 + `Var` 模式 (`for x in xs ...`) 是绝大多数循环的形状。
    // 它的语义就是"在链头挂一个就绪值", 走通用 match_pattern 要跨 TU 调一次、
    // 过一遍 switch、再经 EnvP& 回填 —— 实测这一段吃 488 cyc/轮, 其中真正
    // 干活的部分只有一次 env_extend (157 cyc)。就地展开省掉的是纯开销。
    if (c.srcs.size() == 1) {
      const Pattern& p0 = b->pats[(size_t)d.pat];
      if (p0.k == Pattern::K::Var) {
        EnvP e2 = env_extend(c.base_env, p0.name, c.srcs[0]->items[c.k]);
        c.e2 = std::move(e2);
        if (d.guard >= 0) {
          push_code(d.guard, c.e2, stack.size(), Hook::ForGuard, 0, 0, true);
          return;
        }
        push_body();
        return;
      }
    }
    EnvP e2 = c.base_env;
    bool ok_all = true;
    for (size_t si = 0; si < c.srcs.size(); ++si) {
      const int pid = si == 0 ? d.pat : d.extra_pats[si - 1];
      if (!match_pattern(b->pats[(size_t)pid], c.srcs[si]->items[c.k], e2)) {
        ok_all = false;
        break;
      }
    }
    if (!ok_all) {
      c.k++;
      continue;
    }
    c.e2 = e2;
    if (d.guard >= 0) {
      push_code(d.guard, std::move(e2), stack.size(), Hook::ForGuard, 0, 0, true);
      return;
    }
    push_body();
    return;
  }
  finish_for();
}

void VM::finish_for() {
  if (frames.empty() || frames.back().fors.empty())
    fail("vm internal: for state lost on finish");
  Frame& fr = frames.back();
  std::unique_ptr<ForCtx> c = std::move(fr.fors.back());
  fr.fors.pop_back();
  // 探针没走到的循环 (元素全被模式过滤掉、或者一个元素都没有) 也要记一笔,
  // 否则 --explain 的 loops 数和实际对不上。
  if (c->map_form && !c->decided) note_for(false, 0);
  VP r;
  if (c->map_form) r = c->effect ? mk_nil() : mk_list(std::move(c->part));
  else r = c->acc;
  stack.push_back(std::move(r));
}

// ================= navis / nauta =================
//
// navis: 一个可挂起、可恢复的执行体 —— 一台 VM 的全部状态 (stack / frames 本来
//        就在堆上) 加上"算完了值交给谁"。
// nauta: 硬件线程, 真正干活。一个 nauta 同时只持有一个 navis。
//
// 交接只做一次指针操作: 挂起的 navis 进队列, 下一个 nauta 拿走。栈不拷贝 ——
// 它本来就在 navis 自己的 vector 里。
//
// 队列 = 无锁 MPSC, 侵入式链表 + head 原子指针:
//   push: 新链的尾巴指到当前 head, compare_exchange_weak 换上去。
//   pop : exchange(nullptr) 一把摘走整串, 再逐个取。
// 顺序是 LIFO。navis 之间本来就没有先后保证 (有保证的是绑定里的 future 和
// 有序 IO 通道), 所以栈还是队列对语义没影响, 只影响先跑谁。
//
// 没有锁, 也没有共享可变数据: 每个 navis 独占自己的 stack / frames。

struct Navis {
  VM     vm;                                  // 全部执行状态
  std::function<void()> job;                  // 非空 = 不透明工作 (分片), 不抢占
  std::shared_ptr<std::promise<VP>> prom;     // 算完把值交出去; root 用它等结果
  Navis* next = nullptr;

  // 线程局部现场。挂着的时候这些东西属于它, 换 nauta 必须跟着搬 ——
  // 否则错误行号、依赖记录会串到别人的绑定上。
  bool         dep_rec = false;
  std::string* dep_cur = nullptr;
  std::string  dep_name;                      // dep_cur 指向它, 所以要在堆上活够久
  int          src_line = 0;

  const char* kind = "bind";                  // --explain / 调试用
};

// 等待 future 时顺手跑的 navis 是**嵌套**在上一个 navis 的切片里的: 外层那一段
// 的墙钟把内层的时间也算了进去。不扣掉的话平均切片时长会平白变大 (实测能从
// 0.5ms 涨到 1.7ms), --explain 的数字就成了测量假象。
thread_local long t_nested_us = 0;
thread_local int  t_run_depth = 0;
   // 只为统计"同一时刻几个 nauta 在干活"

// 记下"此刻有 n 个 nauta 在跑 navis"的峰值。--explain 用它证明并行真的发生了:
// 峰值 1 就是串行, 峰值接近 nautas 就是摊开了。
void busy_enter() {
  if (t_run_depth++ != 0) return;
  const long n = g_stats.busy.fetch_add(1, std::memory_order_relaxed) + 1;
  long peak = g_stats.busy_peak.load(std::memory_order_relaxed);
  while (n > peak &&
         !g_stats.busy_peak.compare_exchange_weak(peak, n, std::memory_order_relaxed)) {
  }
}

void busy_leave() {
  if (--t_run_depth != 0) return;
  g_stats.busy.fetch_sub(1, std::memory_order_relaxed);
}

std::atomic<Navis*>     g_q_head{nullptr};
// 队列的"版本号"。每 push 一次 +1。
//
// 为什么要多这一个: Linux 的 futex 和 macOS 的 __ulock_wait 都只能等 **32 位**
// 的字, 而 g_q_head 是 64 位指针。所以在那些平台上等这个 epoch —— 它变了就
// 说明队列可能有了新东西。Windows 的 WaitOnAddress 能等任意大小的原子变量,
// 那边直接用 g_q_head, 不碰这个。
std::atomic<unsigned>   g_q_epoch{0};

std::atomic<long>       g_pending{0};         // 还没跑完的 navis 数
std::atomic<long>       g_syncwall_waiting{0}; // 正停在 syncwall 屏障上的 navis 数
std::atomic<bool>       g_navis_stop{false};
std::atomic<int>        g_idle{0};            // 正停在队列上空等的 nauta 数
std::atomic<unsigned>   g_done_seq{0};        // 兑现一次 promise 就 +1 (见 navis_finish)
std::atomic<int>        g_value_waiters{0};   // 正堵在"等一个值"上的线程数
std::vector<std::thread> g_nautas;
std::once_flag          g_nautas_once;

// ---------------- 等待 / 唤醒 ----------------
//
// 原来的做法是 yield() 自旋 (Windows 上就是 SwitchToThread): 每一次都是一个
// 系统调用。实测 qsort 8 nauta 的 sys 有 1.8~3.2s, 全是它。但把自旋砍短、
// 把睡眠加长都不行 —— 队列里平均每 264us 就冒出一个新 navis, 睡下去再被叫醒
// 要几百微秒, 正好错过一个交接窗口, 于是所有 "少轮询" 的尝试都是拿墙钟换 sys
// (实测 64 次 pause + 睡 1ms: sys 0.27s 但墙钟 10.2s)。
//
// 空转买的不是 CPU, 是交接延迟。所以第三条路是: 短自旋之后**真阻塞**, 由写入方
// 直接唤醒 —— 醒来到上手是微秒级, 不需要靠空转换响应。
//
// WaitOnAddress 的语义就是"内存里这个值没变就睡"。"变" 是原子的: 比较和
// WakeByAddress 是同一把锁下的同一件事, 所以只要记下读到的期望值再等, 就
// 不会丢唤醒 (写入方先改值后唤醒的话, 比较当场就失败, 立刻返回)。反过来
// 超时醒来一律当"可能什么都没发生", 调用方必须完整重试。
inline void cpu_relax() {
  // 自旋里用 pause 而不是空转: 让超线程兄弟核拿到流水线, 顺便省电。
#if defined(_MSC_VER)
  YieldProcessor();
#elif defined(__x86_64__) || defined(__i386__)
  __builtin_ia32_pause();
#else
  std::atomic_signal_fence(std::memory_order_seq_cst);
#endif
}

#if defined(_WIN32)
/// 阻塞到 p 的值不再是 expect, 或超时。返回值不承诺任何事 (超时、假唤醒都
/// 可能), 调用方醒来必须重新检查条件。
template <class T>
inline bool wait_on(std::atomic<T>* p, T expect, int ms) {
  return WaitOnAddress((PVOID)p, &expect, sizeof(T), (DWORD)ms) != 0;
}
template <class T>
inline void wake_one(std::atomic<T>* p) { WakeByAddressSingle((PVOID)p); }
template <class T>
inline void wake_all(std::atomic<T>* p) { WakeByAddressAll((PVOID)p); }
#elif defined(__linux__)
// Linux: futex。只能等 32 位的字, 所以调用方必须传 g_q_epoch / g_done_seq
// 这类 unsigned, 不能传指针。
#include <linux/futex.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <ctime>

template <class T>
inline bool wait_on(std::atomic<T>* p, T expect, int ms) {
  static_assert(sizeof(T) == 4, "futex only waits on 32-bit words");
  struct timespec ts;
  ts.tv_sec = ms / 1000;
  ts.tv_nsec = (long)(ms % 1000) * 1000000L;
  long rc = syscall(SYS_futex, reinterpret_cast<int*>(p), FUTEX_WAIT_PRIVATE,
                    (int)expect, &ts, nullptr, 0);
  return rc == 0;
}
template <class T>
inline void wake_one(std::atomic<T>* p) {
  static_assert(sizeof(T) == 4, "futex only wakes 32-bit words");
  syscall(SYS_futex, reinterpret_cast<int*>(p), FUTEX_WAKE_PRIVATE, 1,
          nullptr, nullptr, 0);
}
template <class T>
inline void wake_all(std::atomic<T>* p) {
  static_assert(sizeof(T) == 4, "futex only wakes 32-bit words");
  syscall(SYS_futex, reinterpret_cast<int*>(p), FUTEX_WAKE_PRIVATE,
          INT32_MAX, nullptr, nullptr, 0);
}

#elif defined(__APPLE__)
// macOS: ulock。同样只能等 32 位。
#include <sys/time.h>

extern "C" int __ulock_wait(uint32_t op, void* addr, uint64_t val,
                            uint32_t timeout_us);
extern "C" int __ulock_wake(uint32_t op, void* addr, uint64_t wake_addr);

constexpr uint32_t kUlockCompareAndWait = 1;
constexpr uint32_t kUlockWakeAll = 2;

template <class T>
inline bool wait_on(std::atomic<T>* p, T expect, int ms) {
  static_assert(sizeof(T) == 4, "ulock only waits on 32-bit words");
  return __ulock_wait(kUlockCompareAndWait, (void*)p, (uint64_t)(uint32_t)expect,
                      (uint32_t)(ms > 0 ? ms * 1000 : 1000)) == 0;
}
template <class T>
inline void wake_one(std::atomic<T>* p) { __ulock_wake(0, (void*)p, 0); }
template <class T>
inline void wake_all(std::atomic<T>* p) {
  __ulock_wake(kUlockWakeAll, (void*)p, 0);
}

#else
// 其它平台: 退回有界睡眠。能用, 但并行性能会明显下降。
template <class T>
inline bool wait_on(std::atomic<T>*, T, int ms) {
  std::this_thread::sleep_for(std::chrono::milliseconds(ms > 0 ? ms : 1));
  return false;
}
template <class T>
inline void wake_one(std::atomic<T>*) {}
template <class T>
inline void wake_all(std::atomic<T>*) {}
#endif

// 进程退出前把附 nauta 收掉。**声明顺序就是销毁顺序的反序**: 这个对象必须活在
// g_nautas 之后声明, 才能先于它们被销毁 —— 否则 ~thread 在可 join 状态下被
// 调用, 直接 std::terminate。
struct NautaJoiner {
  ~NautaJoiner() {
    g_navis_stop.store(true, std::memory_order_release);
    // 阻塞在队列上的 nauta 不会自己看见 stop: 推进 epoch 把它们叫醒去看一眼。
    g_q_epoch.fetch_add(1, std::memory_order_release);
    wake_all(&g_q_epoch);
    for (size_t k = 0; k < g_nautas.size(); ++k)
      if (g_nautas[k].joinable()) g_nautas[k].join();
  }
};
NautaJoiner g_nauta_joiner;

void navis_push(Navis* n) {
  if (!n) return;
  Navis* last = n;
  size_t len = 1;
  while (last->next) {
    last = last->next;
    ++len;
  }
  Navis* old = g_q_head.load(std::memory_order_relaxed);
  do {
    last->next = old;
  } while (!g_q_head.compare_exchange_weak(old, n, std::memory_order_release,
                                           std::memory_order_relaxed));
  // 队列变了: 推进 epoch, 唤醒等在它上面的 nauta。
  //
  // Windows 上 WaitOnAddress 能等 64 位的指针, 等 g_q_head 就够; 别的平台
  // (futex / ulock)只能等 32 位, 所以等这个 epoch。两边都要唤醒, 无所谓
  // 多叫 —— 醒来看见队列空会自己回去睡。
  g_q_epoch.fetch_add(1, std::memory_order_release);
  if (len > 1) { wake_all(&g_q_epoch); }
  else         { wake_one(&g_q_epoch); }
}

Navis* navis_take_all() { return g_q_head.exchange(nullptr, std::memory_order_acquire); }

// 取一个 navis 来跑。
//
// 整串摘下来之后**只留头, 其余立刻还回去**: 攥着一整串会让别的 nauta 空转 ——
// 一串 7 个"各睡 100ms"的活攥在一个 nauta 手里, 就是 700ms 之后别人才看得见
// 剩下的 6 个, 并行度直接掉到 1。还回去的每个都是一次 CAS, 相对跑一个 navis
// 的代价可以忽略。
//
// kMaxPublish 是给"一次摘到几万个"的极端形状留的后路: 那种情况下逐个 push 的
// 代价会盖过并行收益, 超出的部分就自己跑完 (接在这个节点后面)。
Navis* navis_pop_batch() {
  Navis* c = navis_take_all();
  if (!c || !c->next) return c;

  // 队列是 LIFO 的 (push 挂在队头)。刚被 5ms 抢占的那一个也是挂在队头, 所以
  // 直接取头就会让它一个人霸着 nauta 跑到底 —— 实测只有一个 nauta 时, 两个
  // navis 根本不会交错 (打印顺序是 A A B B 而不是 A B A B)。
  //
  // 所以: 短链**取尾巴** (FIFO), 长链照旧取头 (那种时候活多得是, 顺序无所谓,
  // 也不值得为它走长链)。把剩下的整链挂回去是一次 CAS —— 链尾就在手上的 prev。
  Navis* prev = nullptr;
  Navis* cur = c;
  size_t n = 1;
  while (cur->next && n < vela::kFifoWalk) {
    prev = cur;
    cur = cur->next;
    ++n;
  }
  if (cur->next || !prev) return c;      // 还长着, 或者只有一节: 取头

  prev->next = nullptr;
  Navis* old = g_q_head.load(std::memory_order_relaxed);
  do {
    prev->next = old;
  } while (!g_q_head.compare_exchange_weak(old, c, std::memory_order_release,
                                           std::memory_order_relaxed));
  g_q_epoch.fetch_add(1, std::memory_order_release);
  wake_all(&g_q_epoch);
  return cur;
}

// 线程局部现场: 换 navis 时整体保存/装上。
struct ThreadCtx {
  bool         dep_rec = false;
  std::string* dep_cur = nullptr;
  int          src_line = 0;
};

ThreadCtx ctx_capture() {
  ThreadCtx c;
  c.dep_rec = g_dep_rec;
  c.dep_cur = g_dep_cur;
  c.src_line = g_src_line;
  return c;
}

void ctx_install(const ThreadCtx& c) {
  g_dep_rec = c.dep_rec;
  g_dep_cur = c.dep_cur;
  g_src_line = c.src_line;
}

// 兑现一个 promise (有值或有错), 然后发一次完成事件。
//
// 顺序不能反: 先 set_value 再发事件。等值的一方醒来会先读 future, 读不到值就
// 回去睡 —— 事件先发的话它就白醒一趟, 而且下一次醒来要看超时。release 是为了
// 让 set_value 写的那些字节排在事件之前, 等待方的 acquire 才能看见。
void navis_publish() {
  g_done_seq.fetch_add(1, std::memory_order_release);
  if (g_value_waiters.load(std::memory_order_acquire) > 0) wake_all(&g_done_seq);
}

// 一个 navis 跑完了: 兑现 promise (root 也一样), 释放。
void navis_finish(Navis* n, VP v) {
  g_stats.navis_done.fetch_add(1, std::memory_order_relaxed);
  g_pending.fetch_sub(1, std::memory_order_release);
  std::shared_ptr<std::promise<VP>> prom = n->prom;
  n->prom.reset();
  delete n;
  if (prom) prom->set_value(std::move(v));
  navis_publish();
}

void navis_fail(Navis* n, std::exception_ptr e) {
  g_stats.navis_done.fetch_add(1, std::memory_order_relaxed);
  g_pending.fetch_sub(1, std::memory_order_release);
  std::shared_ptr<std::promise<VP>> prom = n->prom;
  n->prom.reset();
  delete n;
  // 没人等这个值的话 (比如一个从没被 force 的 `=` 绑定) 异常就随 future 一起
  // 消失 —— 和之前线程池里的 packaged_task 一个待遇。
  if (prom) {
    try {
      prom->set_exception(e);
    } catch (...) {
    }
  }
  navis_publish();
}

// 跑一个 navis 的一段 (最多 5ms)。返回这一段实际花了多少毫秒 —— 调用方靠它
// 判断"这一趟堵住了", 见 nauta_run_chain。
double navis_run_one(Navis* n) {
  const auto t0 = std::chrono::steady_clock::now();
  const long nested0 = t_nested_us;
  busy_enter();
  struct BusyGuard {
    ~BusyGuard() { busy_leave(); }
  } busy_guard;

  if (n->job) {
    // 不透明工作 (分片): 里面是它自己的 VM 和循环, 抢占不进去, 跑到底。
    std::function<void()> job = std::move(n->job);
    n->job = nullptr;
    double own = 0;
    try {
      job();
      own = slice_ms(t0) * 1000.0 - (double)(t_nested_us - nested0);
      navis_finish(n, mk_nil());
    } catch (...) {
      own = slice_ms(t0) * 1000.0 - (double)(t_nested_us - nested0);
      navis_fail(n, std::current_exception());
    }
    if (own < 0) own = 0;
    t_nested_us += (long)own;
    g_stats.slices.fetch_add(1, std::memory_order_relaxed);
    g_stats.slice_us.fetch_add((long)own, std::memory_order_relaxed);
    return own / 1000.0;
  }

  ThreadCtx outer = ctx_capture();
  ThreadCtx mine;
  // 依赖记录 (--explain 的依赖图) 不跨 navis 边界: g_dep_cur 是裸指针, 而帧
  // 会在挂起时被整体搬到另一个线程上的 navis 里 —— 裸指针跟着搬, 指向的
  // std::string 却可能已经随帧一起没了。实测在几万次绑定的负载上会读到悬垂
  // 键, 把 g_dep_graph 撑到 bad_alloc。所以 navis 里一律不记依赖; 依赖图现在
  // 只覆盖"就地"跑的那点顶层代码, 这不是损失 —— 边本来就是按绑定名去重的。
  mine.dep_rec = false;
  mine.dep_cur = nullptr;
  mine.src_line = n->src_line;
  ctx_install(mine);

  n->vm.preempt = !no_preempt();
  n->vm.preempt_now = false;
  n->vm.yield_now = false;
  n->vm.trial = false;
  n->vm.budget = vela::kNavisCheckInstrs;
  n->vm.deadline = slice_ms_budget() > 0
                       ? t0 + std::chrono::milliseconds(slice_ms_budget())
                       : std::chrono::steady_clock::time_point::max();

  Slice s = Slice::Done;
  std::exception_ptr err;
  try {
    s = n->vm.run(0);
  } catch (...) {
    err = std::current_exception();
  }

  double us = slice_ms(t0) * 1000.0 - (double)(t_nested_us - nested0);
  if (us < 0) us = 0;
  t_nested_us += (long)us;
  g_stats.slices.fetch_add(1, std::memory_order_relaxed);
  g_stats.slice_us.fetch_add((long)us, std::memory_order_relaxed);

  if (err) {
    ctx_install(outer);
    navis_fail(n, err);
    return us / 1000.0;
  }

  // 挂起前把这一段的现场存回去, 下次谁接手谁装上。
  {
    ThreadCtx now = ctx_capture();
    n->dep_rec = now.dep_rec;
    n->dep_cur = now.dep_cur;
    n->src_line = now.src_line;
  }
  ctx_install(outer);

  if (s == Slice::Done) {
    VP v = mk_nil();
    if (!n->vm.stack.empty()) v = n->vm.stack.back();
    navis_finish(n, std::move(v));
    return us / 1000.0;
  }

  g_stats.navis_suspended.fetch_add(1, std::memory_order_relaxed);
  navis_push(n);
  return us / 1000.0;
}

// 跑完一串。取到的是整串, 逐个跑 —— 每次交接都是一次指针操作。
//
// 但攥着一整串去睡觉是错的: 这一段要是堵住了 (sleep / 读盘 / 网络), 手里剩下
// 的那些 navis 在别人眼里就不存在, 只能等它睡醒。所以"这一趟超预算"就等于
// "我堵住了", 剩下的立刻逐个还回队列。这一条是 `a = f(); b = f()` 能真并行的
// 关键 —— 两个 f 都在同一个 nauta 手里等着的话, 谁也别想 overlap。
void nauta_run_chain(Navis* chain) {
  while (chain) {
    Navis* nx = chain->next;
    chain->next = nullptr;
    const double ms = navis_run_one(chain);
    if (nx && ms >= (double)slice_ms_budget()) {
      while (nx) {
        Navis* k = nx->next;
        nx->next = nullptr;
        navis_push(nx);
        nx = k;
      }
      return;
    }
    chain = nx;
  }
}

bool g_on_nauta_ = false;   // 已经起过附 nauta (主 nauta 是调用线程)

thread_local int  t_help_depth = 0;
thread_local bool t_on_nauta = false;


bool navis_idle() { return g_pending.load(std::memory_order_acquire) == 0; }

// 队列里还有没有活可以交给别人。yield 用它判断值不值得真挂起:
// 空队列时挂起只是把自己重新排队, 白跑一圈调度。
bool navis_queued() { return g_q_head.load(std::memory_order_acquire) != nullptr; }

// 等一个 future 的正经入口 (替换掉直接 get())。
//
// 干等是错的: 调度器手里往往还有别的 navis 排队, 而且"8 个 nauta 全卡在
// get() 上互等"是这套模型唯一的死锁口子 —— 让等的人顺手把队列里的活干了,
// 死锁就不成立。嵌套深度留个上限, 免得帮工帮出深递归。
VP navis_wait(const std::shared_future<VP>& f) {
  int spins = 0;
  for (;;) {
    if (f.wait_for(std::chrono::microseconds(0)) == std::future_status::ready) return f.get();
    if (!t_on_nauta || t_help_depth >= vela::kHelpDepth) return f.get();

    // 先短自旋几轮: 值可能就在下一微秒兑现, 用手接比睡一觉再被人叫醒快。
    // 这里用 pause 不用 yield —— yield 是一次系统调用, 一轮几十张就咳出几百
    // 微秒, 而它换来的只是"再看了一眼队列"。
    if (spins < vela::kHelpSpins) {
      ++spins;
      cpu_relax();
      continue;
    }

    // 有空闲 nauta 就先让给它们 —— 抢它们的活等于把它们白醒一趟, 而它们
    // 醒着本来能真并行。帮工是**死锁的补丁**, 不是主力: 只有当所有 nauta
    // 都在忙的时候, 等的人不动手就没有人动手了。
    if (g_idle.load(std::memory_order_acquire) == 0) {
      if (Navis* chain = navis_pop_batch()) {
        ++t_help_depth;
        spins = 0;
        nauta_run_chain(chain);
        --t_help_depth;
        continue;
      }
    }

    // 队列空、或者人手都在忙: 堵在"有值兑现"上。
    //
    // 等的是**完成事件**而不是队列头: 要等的东西是"自己那个 future 好了",
    // 队列头变了跟它没关系 (队列那头的变化由上面的帮工分支消费)。超时是兜底:
    // 万一某个兑现没能叫醒我们 (或者我们登记的时机太晚), 最多 kValueWaitMs
    // 之后自己看一眼。期望值在登记之前读、读完再检查一次 future, 所以睡下去
    // 的条件是"检查时确实没好"; 之后任何一次兑现都会把 seq 推过我们手里的值,
    // 唤醒不会丢。
    g_value_waiters.fetch_add(1, std::memory_order_acq_rel);
    const unsigned seq = g_done_seq.load(std::memory_order_acquire);
    if (f.wait_for(std::chrono::microseconds(0)) == std::future_status::ready) {
      g_value_waiters.fetch_sub(1, std::memory_order_acq_rel);
      continue;
    }
    wait_on(&g_done_seq, seq, vela::kValueWaitMs);
    g_value_waiters.fetch_sub(1, std::memory_order_acq_rel);
    spins = 0;                         // 醒来一律从头完整重试
  }
}

void nauta_main_loop() {
  t_on_nauta = true;
  t_wait_hook = &navis_wait;
  for (;;) {
    if (Navis* chain = navis_pop_batch()) {
      t_help_depth = 0;
      nauta_run_chain(chain);
      continue;
    }
    if (g_navis_stop.load(std::memory_order_acquire)) return;
    // 先短自旋再睡。自旋用 pause: 它抓的是"刚 push 上来、还在 L1"的那一份,
    // 也就是写入方还没来得及唤醒我们、或者唤醒已经在路上的那几百纳秒。
    // 旧实现在这里 yield 2000 次 —— 2000 次系统调用换一眼队列, 是 sys 的大头。
    bool got = false;
    for (int i = 0; i < vela::kParkSpins && !got; ++i) {
      if (g_navis_stop.load(std::memory_order_acquire)) return;
      if (Navis* chain = navis_pop_batch()) {
        t_help_depth = 0;
        nauta_run_chain(chain);
        got = true;
      } else {
        cpu_relax();
      }
    }
    if (got) continue;

    // 真阻塞。顺序是"读 -> 登记自己的空闲 -> 再读 -> 等":
    //   - push 在第一次读之前: 第二次读看见非空, 睡不下去;
    //   - push 在两次读之间: 第二次读照样看见非空 (或者 WaitOnAddress 的比较
    //     当场发现值变了, 立刻返回);
    //   - push 在 WaitOnAddress 之后: 写入方 WakeByAddress 把它叫醒。
    // 三条路都不丢唤醒。超时 kParkWaitMs 只是"万一"的兜底, 不是主路径。
    Navis* h = g_q_head.load(std::memory_order_acquire);
    if (h) continue;
    g_idle.fetch_add(1, std::memory_order_acq_rel);
    h = g_q_head.load(std::memory_order_acquire);
    if (!h) {
      unsigned ep = g_q_epoch.load(std::memory_order_acquire);
      // 再确认一次队列确实空 —— 读 epoch 和读队列之间可能刚有人 push 进来
      h = navis_take_all();
      if (!h) wait_on(&g_q_epoch, ep, vela::kParkWaitMs);
    }
    g_idle.fetch_sub(1, std::memory_order_acq_rel);
  }
}

#if defined(_WIN32)
// Windows 的默认定时器精度是 15.6ms: sleep_for(50ms) 实际睡 62ms,
// wait_for(200us) 实际睡 15ms。调度器按毫秒级预算工作, 这个精度不能接受 ——
// 它会让"5ms 切片"变成"15ms 一段", 也会让 shard 的 50ms 睡成 62ms。
// 进程内把精度提到 1ms (进程退出时系统自动恢复)。
struct TimerRes {
  TimerRes() { timeBeginPeriod(1); }
  ~TimerRes() { timeEndPeriod(1); }
};
#endif

unsigned nauta_count() {
  // VELA_NAUTA 覆盖: 1 就是"只有主 nauta", 拿来和真并行做对照 (同一个二进制,
  // 差出来的只有并行度, 没有构建差异)。
  if (const char* s = std::getenv("VELA_NAUTA")) {
    int k = std::atoi(s);
    if (k >= 1) return (unsigned)k;
  }
  unsigned n = std::thread::hardware_concurrency();
  if (n == 0) n = vela::kFallbackWorkers;
  if (n > vela::kWorkerCap) n = vela::kWorkerCap;
  return n;
}

// 起附 nauta。主 nauta 是调用 bc_exec_module 的那个线程, 它自己也会跑。
void nautas_start() {
  std::call_once(g_nautas_once, [] {
#if defined(_WIN32)
    static TimerRes timer_res;
    (void)timer_res;
#endif
    const unsigned n = nauta_count();
    g_stats.nautas = n;
    g_nautas.reserve(n > 0 ? n - 1 : 0);
    for (unsigned k = 1; k < n; ++k) g_nautas.emplace_back(nauta_main_loop);
    g_on_nauta_ = true;
  });
}

// 等所有 navis 跑干。收尾用: 统计和 live 要的是稳定值。
void navis_wait_all() {
  if (!g_on_nauta_) return;
  for (;;) {
    if (Navis* chain = navis_pop_batch()) {
      nauta_run_chain(chain);
      continue;
    }
    if (navis_idle()) return;
    // 还有没跑完的 navis 但队列是空的: 它们正在别的 nauta 手里。等队列头变化
    // (或者超时) 再看一眼, 不要 yield 空转。
    Navis* h = g_q_head.load(std::memory_order_acquire);
    if (!h) {
      // 等 epoch 而不是队列头: futex / ulock 只能等 32 位, 而队列头是指针。
      // 读 epoch 之后再确认一次队列, 免得刚 push 进来的活被漏掉。
      unsigned ep = g_q_epoch.load(std::memory_order_acquire);
      if (!navis_pop_batch()) wait_on(&g_q_epoch, ep, vela::kParkWaitMs);
    }
  }
}

// syncwall 屏障: 等所有其它 navis 要么跑完、要么也停在 syncwall 屏障上。
// 等待期间当前 nauta 必须顺手跑队列里的 navis, 否则单 nauta 会把要等的
// 任务永远压在队列里。越过屏障后再把所有已提交 IO/并行外部任务等完。
void navis_syncwall_wait() {
  if (!g_on_nauta_) {
    io_wait_all();
    return;
  }
  g_syncwall_waiting.fetch_add(1, std::memory_order_release);
  navis_publish();
  for (;;) {
    const long pending = g_pending.load(std::memory_order_acquire);
    const long waiting = g_syncwall_waiting.load(std::memory_order_acquire);
    if (pending - waiting <= 0) break;
    if (Navis* chain = navis_pop_batch()) {
      nauta_run_chain(chain);
      continue;
    }
    const unsigned seq = g_done_seq.load(std::memory_order_acquire);
    if (g_pending.load(std::memory_order_acquire) -
            g_syncwall_waiting.load(std::memory_order_acquire) <= 0)
      break;
    wait_on(&g_done_seq, seq, vela::kValueWaitMs);
  }
  g_syncwall_waiting.fetch_sub(1, std::memory_order_release);
  navis_publish();
  io_wait_all();
}

// 造一个 navis 交给队列。--explain 的 created 在这里加。
void navis_spawn(Navis* n, const char* kind) {
  n->kind = kind;
  g_stats.navis_created.fetch_add(1, std::memory_order_relaxed);
  g_pending.fetch_add(1, std::memory_order_release);
  navis_push(n);
}

// 从当前 VM 里摘出一段 (frames[fb:], stack[sb:]) 变成独立执行体。
//
// 这是"挂起"的全部实现: 平坦化把执行状态全放在这两个 vector 里, 所以摘出来
// 就是搬走两块内存。唯一要修的是 Frame::sp_base —— 它记的是**原栈**上的高度,
// 搬到新栈上要减去切口。Frame 里的 ForCtx / dep_name 都在堆上 (unique_ptr /
// shared_ptr), 搬 vector 不会动它们指的东西。
Navis* VM::detach(size_t fb, size_t sb, std::shared_ptr<std::promise<VP>> prom) {
  Navis* n = new Navis();
  n->vm.b = b;
  const size_t base = frames[fb].sp_base;
  n->vm.frames.reserve(frames.size() - fb);
  for (size_t k = fb; k < frames.size(); ++k)
    n->vm.frames.push_back(std::move(frames[k]));
  frames.resize(fb);
  n->vm.stack.reserve(stack.size() - sb);
  for (size_t k = sb; k < stack.size(); ++k)
    n->vm.stack.push_back(std::move(stack[k]));
  stack.resize(sb);
  for (size_t k = 0; k < n->vm.frames.size(); ++k) n->vm.frames[k].sp_base -= base;
  // 底帧不再"返回给谁" —— 它的返回值就是 navis 的结果。依赖现场由 navis 自己带。
  n->vm.frames.front().hook = Hook::Push;
  n->vm.frames.front().hook_a = 0;
  n->vm.frames.front().hook_b = 0;
  n->vm.frames.front().dep_saved = false;
  const ThreadCtx c = ctx_capture();
  n->dep_rec = c.dep_rec;
  n->dep_cur = c.dep_cur;
  n->src_line = c.src_line;
  n->prom = std::move(prom);
  return n;
}

// 试跑: 5ms 内跑完就返回 true (值已经按这一帧的 hook 落地, 和没 fork 过一样)。
// 超过预算就返回 false, 调用方负责把剩下的状态摘成 navis。
bool VM::trial_run(size_t fb) {
  const bool p0 = preempt;
  const bool pn0 = preempt_now;
  const bool t0 = trial;
  const long b0 = budget;
  const auto d0 = deadline;
  // 试跑**不再另外给 5ms**: 它花的是当前这一段剩下的预算。
  // 另给一份的话, 嵌套的 fork 点会一层层叠加 (实测平均切片 38ms, 而不是 5ms),
  // "一个 nauta 最多持有 5ms" 就成了空话。
  const auto dl = std::chrono::steady_clock::now() + std::chrono::milliseconds(slice_ms_budget());
  preempt = true;
  preempt_now = false;
  trial = true;
  // budget 也不重置: 指令计数器要跨嵌套一直数下去, 否则每进一层 fork 点就重新
  // 数 1000 条, 一次看钟被推到几十层之后 —— 那又变成"切片长度看运气"。
  if (slice_ms_budget() <= 0)
    deadline = std::chrono::steady_clock::time_point::max();
  else if (!p0)                       // 外层不抢占 (exec / call_top): 这一趟自己起算
    deadline = dl;
  else
    deadline = std::min(deadline, dl);
  const Slice s = run(fb);
  preempt = p0;
  preempt_now = pn0;
  trial = t0;
  (void)b0;
  deadline = d0;
  return s == Slice::Done;
}

// `name = expr`: 先自己跑 5ms, 跑完就地绑定 (一个 navis 都不用造); 跑不完才
// 摘成 navis, 父帧绑一个 future 继续往下走 —— 这就是"不等"。
void VM::async_fork(int name_idx, int code) {
  if (g_explain) g_stats.async_binds++;
  // 绑定完**马上**就被取用 (下一条指令就是读这个名字): 分开做没有任何收益 ——
  // 父帧下一句就得等它, 而分开做还多一次交接, 并且父帧会抱着 nauta 干等。
  // 就地跑, 5ms 抢占照旧生效 (那是父帧自己的切片)。
  // 这一条是"深递归里每个 `x = <慢>` 都挂一个 navis 然后立刻等待"的解药:
  // 那种形状下 fork 只是把并行度换成了等待。
  {
    const Frame& f = frames.back();
    const BcFn& fn = b->funcs[(size_t)f.code];
    if (f.ip < fn.code.size()) {
      const Instr& nx = fn.code[f.ip];
      if (nx.op == Op::Load && nx.a == name_idx) {
        push_bind(name_idx, code, false);
        return;
      }
    }
  }
  const size_t fb = frames.size();
  const size_t sb = stack.size();
  push_code(code, frames.back().env, sb, Hook::Bind, name_idx, 0, true);
  if (trial_run(fb)) return;   // 5ms 内跑完: 已经绑好了, 一个 navis 都没造
  auto prom = std::make_shared<std::promise<VP>>();
  std::shared_future<VP> fut = prom->get_future().share();
  Navis* n = detach(fb, sb, prom);
  // 挂出去的 navis 不继承依赖记录: g_dep_cur 是裸指针, 它指的那个 std::string
  // 得跟着 navis 一起活, 而 navis 会在别的线程上被跑、被释放 —— 让 --explain
  // 的依赖图跟着跨线程的裸指针走, 实测在几万次绑定的负载上会读到悬垂键, 把
  // g_dep_graph 撑到 bad_alloc。依赖图因此只记"就地"跑的那些帧。
  EnvP& penv = frames.back().env;
  penv = env_extend_fut(penv, b->names[(size_t)name_idx], fut);
  navis_spawn(n, "bind");
}

// 试跑 (trial) 撞上阻塞内建: 一定让出 —— 这一段还没开始长就跑, 交出去正好。
// 已经在跑的 navis 撞上它: 先让出一次, 让别的 nauta 接手, 自己脱身去取队列里
// 下一个。**第二次接手就直接做**, 否则一个 sleep 会在队列里来回弹, 谁也不肯做。
//
// 为什么要让: 攥着 sleep 200ms 的 navis 不放, 这个 nauta 就废了 200ms。让出去
// 之后, 同一时刻能有 nauta 数个 sleep 并行 —— `a = f(); b = f()` 那种形状要的
// 就是这一条。
bool VM::block_should_yield(const VP& callee) {
  if (!preempt) return false;          // 跑到底的入口 (exec / call_top) 不让
  if (!callee_blocks(callee)) return false;
  if (trial) return true;
  if (yielded_block) {
    yielded_block = false;
    return false;                      // 第二次: 就在这个 nauta 上做完
  }
  yielded_block = true;
  return true;                         // 第一次: 交给别人, 自己腾出来
}

// 一个实参的 fork 点。多实参调用的每个实参都从这里过: 快的当场算完 (和以前
// 一模一样, 一条 navis 都不造), 慢的挂起来, 位置留一个 Pending, 到 Call 的
// start_call 里才 force。qsort 的两个递归就是这么并行的。
void VM::arg_fork(int code) {
  const size_t fb = frames.size();
  const size_t sb = stack.size();
  push_code(code, frames.back().env, sb, Hook::Push, 0, 0, true);
  if (trial_run(fb)) return;
  auto prom = std::make_shared<std::promise<VP>>();
  std::shared_future<VP> fut = prom->get_future().share();
  Navis* n = detach(fb, sb, prom);
  stack.push_back(mk_pending(fut));
  navis_spawn(n, "arg");
}

// 把 for 剩下的 [k, n) 拆成分片派给 navis, 结果按片号接在 part 后面。
// 片内是它自己的 VM (独立执行体), 所以这里还是原来的那条"分片起新 VM"边界。
void VM::for_shard_rest(ForCtx& c) {
  const ForDesc& d = *c.d;
  const BcModule::Base* bb = b;
  const std::vector<VP>* items = &c.src->items;
  const size_t n = items->size();
  const size_t from = c.k;
  const size_t left = n - from;
  if (left == 0) return;

  size_t parts = c.chunks - 1;
  if (parts > left) parts = left;
  if (parts == 0) return;

  const size_t per = left / parts;
  const size_t extra = left % parts;
  auto lo_of = [per, extra, from](size_t i) {
    return from + i * per + std::min(i, extra);
  };
  auto hi_of = [per, extra, from](size_t i) {
    return from + (i + 1) * per + std::min(i + 1, extra);
  };

  struct ShardOut {
    std::vector<std::vector<VP>> parts;
    std::exception_ptr err;
    std::mutex mu;
  };
  auto out = std::make_shared<ShardOut>();
  out->parts.resize(parts);
  std::vector<std::shared_future<VP>> futs;
  futs.reserve(parts);

  for (size_t i = 0; i < parts; ++i) {
    const size_t lo = lo_of(i);
    const size_t hi = hi_of(i);
    auto prom = std::make_shared<std::promise<VP>>();
    futs.push_back(prom->get_future().share());
    const bool effect = c.effect;
    auto job = [bb, items, base = c.base_env, dd = &d, lo, hi, out, i, effect] {
      VM local;
      local.b = bb;
      std::vector<VP> part;
      if (!effect) part.reserve(hi - lo);
      try {
        for (size_t k = lo; k < hi; ++k) {
          EnvP e2 = base;
          if (!match_pattern(bb->pats[(size_t)dd->pat], (*items)[k], e2)) continue;
          if (dd->guard >= 0 && !truthy(local.exec(dd->guard, e2))) continue;
          VP rv = local.exec(dd->body, e2);
          if (!effect) part.push_back(std::move(rv));
        }
      } catch (...) {
        std::lock_guard<std::mutex> lk(out->mu);
        if (!out->err) out->err = std::current_exception();
      }
      out->parts[i] = std::move(part);
    };
    Navis* nn = new Navis();
    nn->job = job;
    nn->prom = prom;
    navis_spawn(nn, "shard");
  }

  for (size_t i = 0; i < futs.size(); ++i) future_get(futs[i]);
  if (out->err) std::rethrow_exception(out->err);

  size_t total = 0;
  for (size_t i = 0; i < out->parts.size(); ++i) total += out->parts[i].size();
  c.part.reserve(c.part.size() + total);
  for (size_t i = 0; i < out->parts.size(); ++i)
    for (size_t k = 0; k < out->parts[i].size(); ++k)
      c.part.push_back(std::move(out->parts[i][k]));
}


void VM::step() {
  const size_t fi = frames.size() - 1;
  Instr in;
  {
    const BcFn& fc = b->funcs[(size_t)frames[fi].code];
    in = fc.code[frames[fi].ip];
    frames[fi].ip++;
  }
  if (in.line > 0) g_src_line = in.line;   // 运行时错误定位到这一行

  switch (in.op) {
    case Op::Nil:
      stack.push_back(mk_nil());
      break;

    case Op::True:
      stack.push_back(mk_bool(true));
      break;

    case Op::False:
      stack.push_back(mk_bool(false));
      break;

    case Op::PushI:
      stack.push_back(mk_int(in.imm));
      break;

    case Op::PushF:
      stack.push_back(b->consts[(size_t)in.a]);
      break;

    case Op::PushS:
      stack.push_back(mk_str(b->names[(size_t)in.a]));
      break;

    case Op::Load: {
      const std::string& n = b->names[(size_t)in.a];
      VP v = env_lookup(frames[fi].env, n);
      if (!v) {
        auto it = g_globals.find(n);
        if (it != g_globals.end()) v = it->second;
      }
      if (!v) {
        if (!n.empty() && std::isupper((unsigned char)n[0])) v = mk_adt(n, {});
        else fail("undefined name: " + n);
      }
      stack.push_back(v);
      break;
    }

    case Op::Call: {
      const int argc = in.a;
      const size_t n = stack.size();
      if (n < (size_t)argc + 1)
        fail("vm internal: stack underflow at call (need " +
             std::to_string(argc + 1) + ", have " + std::to_string(n) + ")");
      // 栈上是 [实参..., 被调者] —— 编译器先求实参再求被调者, 和原来那台
      // 求值顺序一致。所以被调者是栈顶, 实参在它下面。
      VP callee = stack[n - 1];
      if (block_should_yield(callee)) {
        frames[fi].ip--;
        preempt_now = true;
        return;
      }
      // `Int()` / `Str()` 这种零参数调用直接给零值, 不用起帧。
      if (argc == 0 && callee && callee->tag == Tag::TypeVal) {
        if (VP z = type_default(callee)) {
          stack.resize(n - 1);
          stack.push_back(std::move(z));
          break;
        }
      }
      std::vector<VP> args(stack.end() - (long)(argc + 1), stack.end() - 1);
      stack.resize(n - 1 - (size_t)argc);
      start_call(std::move(callee), std::move(args), false);
      break;
    }

    case Op::TailCall: {
      const int argc = in.a;
      const size_t n = stack.size();
      if (n < (size_t)argc + 1)
        fail("vm internal: stack underflow at tailcall (need " +
             std::to_string(argc + 1) + ", have " + std::to_string(n) + ")");
      VP callee = stack[n - 1];
      if (block_should_yield(callee)) {
        frames[fi].ip--;
        preempt_now = true;
        return;
      }
      // 尾调用位置上的零参数类型调用也要接住: `zero(t: Type) -> t = t()`
      // 的体就是一条尾调用。
      if (argc == 0 && callee && callee->tag == Tag::TypeVal) {
        if (VP z = type_default(callee)) {
          stack.resize(n - 1);
          do_return(std::move(z));
          return;
        }
      }
      std::vector<VP> args(stack.end() - (long)(argc + 1), stack.end() - 1);
      stack.resize(n - 1 - (size_t)argc);
      start_call(std::move(callee), std::move(args), true);
      break;
    }

    case Op::CallConst:
    case Op::TailCallConst: {
      const bool tail = (in.op == Op::TailCallConst);
      const std::string& nm = b->names[(size_t)in.a];
      const int argc = in.b;
      const size_t n = stack.size();
      std::vector<VP> args(stack.begin() + (long)(n - (size_t)argc), stack.end());
      stack.resize(n - (size_t)argc);

      bool bound = env_lookup(frames[fi].env, nm) != nullptr ||
                   g_globals.find(nm) != g_globals.end();
      if (!bound && !nm.empty() && std::isupper((unsigned char)nm[0])) {
        VP v = mk_adt(nm, std::move(args));
        if (tail) do_return(std::move(v));
        else stack.push_back(std::move(v));
        break;
      }
      VP fn = env_lookup(frames[fi].env, nm);
      if (!fn) {
        auto it = g_globals.find(nm);
        if (it != g_globals.end()) fn = it->second;
      }
      if (!fn) fail("undefined name: " + nm);
      if (block_should_yield(fn)) {
        // CallConst 的栈布局只有实参 (被调者是名字), 原样推回去再重来。
        for (size_t k = 0; k < args.size(); ++k) stack.push_back(std::move(args[k]));
        frames[fi].ip--;
        preempt_now = true;
        return;
      }
      // 类型是一等对象: `t()` 里的 t 可能是个类型值 (见 zero(t: Type) -> t)。
      if (args.empty() && fn->tag == Tag::TypeVal) {
        if (VP z = type_default(fn)) {
          if (tail) do_return(std::move(z));
          else stack.push_back(std::move(z));
          break;
        }
      }
      start_call(std::move(fn), std::move(args), tail);
      break;
    }

    case Op::MethodCall: {
      const int argc = in.a;
      const size_t n = stack.size();
      if (n < (size_t)argc + 1)
        fail("vm internal: stack underflow at method call");
      const size_t base = n - (size_t)argc - 1;
      std::vector<VP> margs(stack.end() - argc, stack.end());
      VP recv = force(stack[base]);
      stack.resize(base);
      const std::string& mname = b->names[(size_t)in.b];
      if (recv && recv->tag == Tag::Record) {
        VP fld = field_of(recv, mname);
        if (fld) {
          if (block_should_yield(fld)) {
            stack.resize(base);
            stack.push_back(recv);
            for (size_t k = 0; k < margs.size(); ++k) stack.push_back(std::move(margs[k]));
            frames[fi].ip--;
            preempt_now = true;
            return;
          }
          start_call(std::move(fld), std::move(margs), false);
          break;
        }
        VP mfn, mrecv;
        std::string mtag, why;
        if (!lookup_method(mname, recv, &mfn, &mrecv, &mtag, &why)) fail(why);
        margs.insert(margs.begin(), std::move(mrecv));
        start_call(std::move(mfn), std::move(margs), false, {}, Hook::MethodDone,
                   in.c, in.b, mtag);
        break;
      }
      fail("cannot call member `." + mname + "` from " + type_name_s(recv));
    }

    case Op::CallKw:
    case Op::TailCallKw:
    case Op::CallConstKw:
    case Op::TailCallConstKw:
      call_kw_op(in);
      break;

    case Op::Bin: {
      if (stack.size() >= 2) {
        VP rr = stack.back();
        VP ll = stack[stack.size() - 2];
        if ((ll && ll->tag == Tag::Pending) || (rr && rr->tag == Tag::Pending)) {
          if (trial) {
            frames[fi].ip--;
            preempt_now = true;
            return;
          }
          if (ll && ll->tag == Tag::Pending) stack[stack.size() - 2] = force(ll);
          if (rr && rr->tag == Tag::Pending) stack[stack.size() - 1] = force(rr);
        }
      }
      VP r = stack.back();
      stack.pop_back();
      VP l = stack.back();
      stack.pop_back();
      VP nw;
      int which = 0;
      VP res = bin_op_dispatch(b->names[(size_t)in.a], l, r, in.b, &nw, &which);
      if (which == 1 && in.c >= 0 && (size_t)in.c < b->names.size())
        bind_back(frames, b->names[(size_t)in.c], nw);
      else if (which == 2 && in.imm >= 0 && (size_t)in.imm < b->names.size())
        bind_back(frames, b->names[(size_t)in.imm], nw);
      stack.push_back(std::move(res));
      break;
    }

    case Op::Un: {
      if (!stack.empty() && stack.back() && stack.back()->tag == Tag::Pending) {
        if (trial) {
          frames[fi].ip--;
          preempt_now = true;
          return;
        }
        stack.back() = force(stack.back());
      }
      VP v = stack.back();
      stack.pop_back();
      const std::string& op = b->names[(size_t)in.a];
      if (op == "-") {
        bool sfound = false;
        VP nw;
        VP sres = call_special_pair(v, "__neg__", {}, &sfound, nullptr, &nw);
        if (sfound) {
          if (in.c >= 0 && (size_t)in.c < b->names.size())
            bind_back(frames, b->names[(size_t)in.c], nw);
          stack.push_back(std::move(sres));
        } else if (v && v->tag == Tag::Float) {
          stack.push_back(mk_float(-v->f));
        } else if (v && v->tag == Tag::BigInt) {
          // 大数取负: 翻符号位。走 int64 会溢出(比如 -(-9223372036854775808))。
          BigInt b2 = v->big ? *v->big : BigInt(0);
          if (b2.dec != "0")
            b2.dec = b2.negative() ? b2.dec.substr(1) : "-" + b2.dec;
          big_normalize(b2);
          stack.push_back(mk_bigint(b2));
        } else if (v && v->tag == Tag::Int && v->i == INT64_MIN) {
          // -INT64_MIN 在 int64 里溢出, 直接给大数
          stack.push_back(mk_bigint(big_sub(BigInt(0), BigInt(v->i))));
        } else {
          stack.push_back(mk_int(-as_int(v)));
        }
      } else if (op == "!") {
        stack.push_back(mk_bool(!truthy(v)));
      } else if (op == "*") {
        // 前缀 * 是汇合, 对非未就绪值是 No-Op。语义见 bc.h 关于 Pending 的说明。
        stack.push_back(force(v));
      } else {
        fail("unknown unary operator " + op);
      }
      break;
    }

    case Op::Jmp:
      frames[fi].ip = (size_t)in.a;
      break;

    case Op::JmpF: {
      if (stack.back() && stack.back()->tag == Tag::Pending) {
        if (trial) { frames[fi].ip--; preempt_now = true; return; }
        stack.back() = force(stack.back());
      }
      VP v = stack.back();
      stack.pop_back();
      if (!truthy(v)) frames[fi].ip = (size_t)in.a;
      break;
    }

    case Op::JmpT: {
      if (stack.back() && stack.back()->tag == Tag::Pending) {
        if (trial) { frames[fi].ip--; preempt_now = true; return; }
        stack.back() = force(stack.back());
      }
      VP v = stack.back();
      stack.pop_back();
      if (truthy(v)) frames[fi].ip = (size_t)in.a;
      break;
    }

    case Op::ToTruth: {
      if (stack.back() && stack.back()->tag == Tag::Pending) {
        if (trial) { frames[fi].ip--; preempt_now = true; return; }
        stack.back() = force(stack.back());
      }
      VP v = stack.back();
      stack.pop_back();
      stack.push_back(mk_bool(truthy(v)));
      break;
    }

    case Op::MkList: {
      const size_t n = (size_t)in.a;
      std::vector<VP> xs(stack.end() - (long)n, stack.end());
      stack.resize(stack.size() - n);
      stack.push_back(mk_list(std::move(xs)));
      break;
    }

    case Op::MkTuple: {
      const size_t n = (size_t)in.a;
      std::vector<VP> xs(stack.end() - (long)n, stack.end());
      stack.resize(stack.size() - n);
      stack.push_back(mk_tuple(std::move(xs)));
      break;
    }

    // 值位置上的 extern: `take: (List('T), Int) -> List('T) = extern "lib"`.
    // 这不是函数定义 (is_fn 为假), 编译期没法记进 BcFn, 所以在这里现造一个
    // 外部函数值压栈 —— 它和 `f(x) = extern "lib"` 造出来的是同一种东西。
    case Op::LoadExtern: {
      auto f = std::make_shared<Fn>();
      f->name = b->names[(size_t)in.a];
      f->extern_symbol = b->names[(size_t)in.a];
      f->extern_path = b->names[(size_t)in.b];
      f->extern_slow = in.c != 0;
      auto v = mk_value();
      v->tag = Tag::Fn;
      v->fn = f;
      stack.push_back(v);
      break;
    }

    // 只设标志, 不弹栈、不动帧: 真正的挂起发生在下一轮循环开头。
    case Op::Yield:
      /* yield 是语句, 但语句块是个表达式块 —— 后面那条 Ret 要弹一个值。
       * 不压 Nil 的话, 恢复后 Ret 从空栈上弹, 直接段错误。 */
      stack.push_back(mk_nil());
      yield_now = true;
      break;

    case Op::SyncWall:
      stack.push_back(mk_nil());
      navis_syncwall_wait();
      break;

    case Op::TypeLit:
      stack.push_back(mk_typeval(b->names[(size_t)in.a]));
      break;

    case Op::ForceAt: {
      const size_t d = (size_t)in.a;
      if (d < stack.size()) {
        size_t idx = stack.size() - 1 - d;
        if (stack[idx] && stack[idx]->tag == Tag::Pending) {
          if (trial) {
            // 试跑阶段不在这里阻塞：倒回这条指令，让外层发射绑定挂成 navis。
            frames[fi].ip--;
            preempt_now = true;
            return;
          }
          stack[idx] = force(stack[idx]);
        }
      }
      break;
    }

    case Op::Drop:
      if (!stack.empty()) stack.pop_back();
      break;

    case Op::MkRangeObj: {
      int64_t hi = as_int(stack.back());
      stack.pop_back();
      int64_t lo = as_int(stack.back());
      stack.pop_back();
      stack.push_back(mk_range(lo, hi));
      break;
    }

    case Op::MkRange: {
      int64_t hi = as_int(stack.back());
      stack.pop_back();
      int64_t lo = as_int(stack.back());
      stack.pop_back();
      std::vector<VP> xs;
      // lo > hi 是空区间, 不是错误。直接减会下溢成 ~2^64, reserve 当场抛。
      if (lo > hi) {
        stack.push_back(mk_list(std::move(xs)));
        break;
      }
      int64_t cnt = hi - lo + 1;
      if (cnt > (int64_t)100000000)
        fail("range too large: " + std::to_string(cnt) + " elements");
      xs.reserve((size_t)cnt);
      for (int64_t k = lo; k <= hi; ++k) xs.push_back(mk_int(k));
      stack.push_back(mk_list(std::move(xs)));
      break;
    }

    case Op::MkMap0:
      stack.push_back(mk_map({}));
      break;

    case Op::MkMap: {
      // 栈上是 k1 v1 k2 v2 ...; 重复键后者胜
      const size_t n = (size_t)in.a;
      std::vector<std::pair<VP, VP>> es;
      es.reserve(n);
      size_t base = stack.size() - n * 2;
      for (size_t k = 0; k < n; ++k)
        es.emplace_back(stack[base + k * 2], stack[base + k * 2 + 1]);
      stack.resize(base);
      stack.push_back(mk_map(std::move(es)));
      break;
    }

    case Op::MkSet0:
      stack.push_back(mk_set({}));
      break;

    case Op::MkSet: {
      const size_t n = (size_t)in.a;
      std::vector<VP> ks(stack.end() - (long)n, stack.end());
      stack.resize(stack.size() - n);
      stack.push_back(mk_set(std::move(ks)));
      break;
    }

    case Op::MkRec: {
      const size_t n = (size_t)in.b;
      std::vector<std::pair<std::string, VP>> fs;
      fs.reserve(n);
      for (size_t k = 0; k < n; ++k)
        fs.push_back({b->fields[(size_t)in.a + k], stack[stack.size() - n + k]});
      stack.resize(stack.size() - n);
      stack.push_back(mk_record(std::move(fs)));
      break;
    }

    case Op::MkUpd: {
      const size_t n = (size_t)in.b;
      std::vector<VP> vals(stack.end() - (long)n, stack.end());
      stack.resize(stack.size() - n);
      VP base = stack.back();
      stack.pop_back();
      if (!base || base->tag != Tag::Record)
        fail("`with` only applies to records, got " + type_name_s(base));
      std::vector<std::pair<std::string, VP>> fs = base->fields;
      for (size_t k = 0; k < n; ++k) {
        const std::string& nm = b->fields[(size_t)in.a + k];
        bool hit = false;
        for (size_t j = 0; j < fs.size(); ++j)
          if (fs[j].first == nm) {
            fs[j].second = vals[k];
            hit = true;
            break;
          }
        // record 的形状是类型的一部分, `with` 只换值不加字段
        if (!hit) fail("`with` cannot add field " + nm + ": record has no such field");
      }
      {
        VP nr = mk_record(std::move(fs));
        nr->s = base->s;    // `with` 保留 record 的类型名 tag
        stack.push_back(std::move(nr));
      }
      break;
    }

    case Op::Field: {
      if (!stack.empty() && stack.back() && stack.back()->tag == Tag::Pending) {
        if (trial) {
          frames[fi].ip--;
          preempt_now = true;
          return;
        }
        stack.back() = force(stack.back());
      }
      VP obj = stack.back();
      stack.pop_back();
      const std::string& nm = b->names[(size_t)in.a];
      if (obj && obj->tag == Tag::Record) {
        VP f = field_of(obj, nm);
        if (!f) {
          // 模块在运行时就是一个 Record(导出表), 所以 `list.not_exists` 会
          // 走到这里。说"record"技术上没错但读起来莫名其妙 —— 用户看到的
          // 是"一个模块"或"一个值", 不是"record"。
          //
          // 顺便给个建议: 拼错一个字段名是最常见的原因。
          bool all_callable = !obj->fields.empty();
          for (auto& kv : obj->fields) {
            const VP& v = kv.second;
            if (!v || (v->tag != Tag::Fn && v->tag != Tag::Builtin)) {
              all_callable = false;
              break;
            }
          }
          const char* what = all_callable ? "module" : "record";
          std::string best;
          int bestd = 1 << 30;
          for (auto& kv : obj->fields) {
            int d = edit_distance(nm, kv.first);
            if (d < bestd) { bestd = d; best = kv.first; }
          }
          std::string hint;
          int limit = nm.size() <= 3 ? 1 : 3;
          if (!best.empty() && bestd <= limit)
            hint = " (did you mean `" + best + "`?)";
          fail(std::string("this ") + what + " has no member `" + nm + "`" + hint);
        }
        stack.push_back(f);
      } else {
        fail("cannot read member `." + nm + "` from " + type_name_s(obj));
      }
      break;
    }

    case Op::TryModField: {
      // a=模块名 b=字段名 c=拼接名 imm=命中后跳到的下一条
      const std::string& base = b->names[(size_t)in.a];
      if (!env_lookup(frames[fi].env, base)) {
        auto it = g_globals.find(b->names[(size_t)in.c]);
        if (it != g_globals.end()) {
          stack.push_back(it->second);
          frames[fi].ip = (size_t)in.imm;
        }
      }
      break;
    }

    case Op::Index: {
      if (stack.size() >= 2) {
        VP oo = stack[stack.size() - 2];
        VP ii = stack.back();
        if ((oo && oo->tag == Tag::Pending) || (ii && ii->tag == Tag::Pending)) {
          if (trial) {
            frames[fi].ip--;
            preempt_now = true;
            return;
          }
          if (oo && oo->tag == Tag::Pending) stack[stack.size() - 2] = force(oo);
          if (ii && ii->tag == Tag::Pending) stack[stack.size() - 1] = force(ii);
        }
      }
      VP idx = stack.back();
      stack.pop_back();
      VP obj = stack.back();
      stack.pop_back();
      if (obj && (obj->tag == Tag::Record || obj->tag == Tag::Adt)) {
        bool sfound = false;
        VP nw;
        VP sres = call_special_pair(obj, "__getitem__", std::vector<VP>{idx},
                                    &sfound, nullptr, &nw);
        if (sfound) {
          if (in.c >= 0 && (size_t)in.c < b->names.size())
            bind_back(frames, b->names[(size_t)in.c], nw);
          stack.push_back(std::move(sres));
          break;
        }
      }
      if (obj && obj->tag == Tag::List) {
        if (!idx || idx->tag != Tag::Int)
          fail("list index must be Int, got " + type_name_s(idx));
        int64_t k = as_int(idx);
        if (k < 0 || (size_t)k >= obj->items.size())
          fail("index " + std::to_string(k) + " out of range (length " +
               std::to_string(obj->items.size()) + ")");
        stack.push_back(obj->items[(size_t)k]);
        break;
      }
      if (obj && obj->tag == Tag::Bytes) {
        if (!idx || idx->tag != Tag::Int)
          fail("bytes index must be Int, got " + type_name_s(idx));
        int64_t k = as_int(idx);
        if (k < 0 || (size_t)k >= obj->s.size())
          fail("index " + std::to_string(k) + " out of range (length " +
               std::to_string(obj->s.size()) + ")");
        stack.push_back(mk_int((int64_t)(unsigned char)obj->s[(size_t)k]));
        break;
      }
      if (obj && obj->tag == Tag::Str) {
        // 8.5.3: 下标必须是 Int。Float/Bool 不能悄悄截断成 0/1。
        if (!idx || idx->tag != Tag::Int)
          fail("string index must be Int, got " + type_name_s(idx));
        int64_t k = as_int(idx);
        if (k < 0 || (size_t)k >= obj->s.size()) fail("string index out of range");
        stack.push_back(mk_str(utf8_char_at(obj->s, k)));
        break;
      }
      if (obj && obj->tag == Tag::Tuple) {
        // 和 List 一样的下标语义: Int 下标, 越界是诊断。
        if (!idx || idx->tag != Tag::Int)
          fail("tuple index must be Int, got " + type_name_s(idx));
        int64_t k = as_int(idx);
        if (k < 0 || (size_t)k >= obj->items.size())
          fail("index " + std::to_string(k) + " out of range (length " +
               std::to_string(obj->items.size()) + ")");
        stack.push_back(obj->items[(size_t)k]);
        break;
      }
      if (obj && obj->tag == Tag::Map) {
        VP got = map_get(obj, idx);
        if (!got) fail("key not found in Map");
        stack.push_back(got);
        break;
      }
      fail("cannot index into " + type_name_s(obj));
    }

    case Op::MakeFn: {
      const BcFn& fc = b->funcs[(size_t)in.a];
      auto f = std::make_shared<Fn>();
      f->name = fc.name;
      f->params = fc.params;
      f->param_defaults = fc.param_defaults;
      f->vararg = fc.vararg;
      f->kwarg = fc.kwarg;
      f->body = fc.ast;
      f->env = frames[fi].env;
      f->extern_path = fc.extern_path;
      f->extern_symbol = fc.extern_symbol;
      f->extern_slow = fc.extern_slow;
      f->src_file = fc.file;   // extern "pkg:..." 靠它定位包的根目录
      auto v = mk_value();
      v->tag = Tag::Fn;
      v->fn = f;
      v->builtin_id = in.a;
      stack.push_back(v);
      break;
    }

    case Op::RunBlk: {
      // 块的体是子帧: 压上去, 主循环接着跑, 返回值由 Hook::Push 留在栈顶。
      const size_t sp = stack.size();
      EnvP e = frames[fi].env;
      // 必须记栈基线: 忘了它 sp_base 就是 0, 块返回时会把整个操作数栈清空 ——
      // 外面 match 压着的 scrutinee 就这么没了。
      push_code(in.a, std::move(e), sp, Hook::Push, 0, 0, false);
      frames.back().is_block = true;
      break;
    }

    case Op::AsyncBind:
      // 发射: 自己先跑 5ms, 跑完就地绑定; 跑不完摘下这一段交给别的 nauta,
      // 父帧拿一个 future 继续走 —— "不等"的落地方式 (见 VM::async_fork)。
      async_fork(in.a, in.b);
      break;

    case Op::ArgFork:
      // 多实参调用里一个实参的试跑点。快就当场算 (和以前一样), 慢就挂起,
      // 位置留一个 Pending, 到 Call 里 force。
      arg_fork(in.a);
      break;

    case Op::SyncBind:
      if (g_explain) g_stats.sync_binds++;
      push_bind(in.a, in.b, false);
      break;

    case Op::JoinBind:
      if (g_explain) g_stats.sync_binds++;
      push_bind(in.a, in.b, true);
      break;

    case Op::PatBind: {
      // 右值是子帧; 回来时 Hook::PatBind 负责 force + 匹配 + 装环境。
      const size_t sp = stack.size();
      EnvP e = frames[fi].env;
      push_code(in.b, std::move(e), sp, Hook::PatBind, in.a, 0, true);
      break;
    }

    case Op::Discard:
      // 代码下标在 a, 不是 b —— bc.h 的契约, 编译器也是按 a 发的。
      // 值求出来就丢, 但子帧照压: 裸表达式本身也可能是个调用。
      push_code(in.a, frames[fi].env, stack.size(), Hook::Discard, 0, 0, true);
      break;

    case Op::TryMatch: {
      EnvP e2 = frames[fi].env;
      // 被匹配的值可能是 Pending(比如 net.get 的返回值)。匹配是**要看它的
      // 构造子**的, 所以这里必须等 —— 和 type() / Str() 一个道理。
      // 不 force 的话 `match net.get(url)` 会落到 ThrowMatch, 报
      // "no match arm matched ?", 那个问号就是"不知道是什么"。
      if (stack.back() && stack.back()->tag == Tag::Pending)
        stack.back() = force(stack.back());
      if (!match_pattern(b->pats[(size_t)in.a], stack.back(), e2)) {
        frames[fi].ip = (size_t)in.b;
      } else {
        frames[fi].pat_env = e2;
      }
      break;
    }

    case Op::SetPatEnv:
      frames[fi].env = frames[fi].pat_env;
      break;

    case Op::PushEnv:
      frames[fi].saved.push_back(frames[fi].env);
      break;

    case Op::PopEnv:
      if (!frames[fi].saved.empty()) {
        frames[fi].env = frames[fi].saved.back();
        frames[fi].saved.pop_back();
      }
      break;

    case Op::ThrowMatch:
      fail("no match arm matched " + repr(stack.back()));

    case Op::SwapDrop: {
      // 栈上应当是 [scrutinee, result]。只有一个说明分支体是把值交给了别人的
      // 形状(尾调用/绑定), scrutinee 已经不在了。
      if (stack.size() < 2)
        fail("vm internal: SwapDrop needs 2, have " + std::to_string(stack.size()));
      VP r = stack.back();
      stack.pop_back();
      stack.pop_back();
      stack.push_back(std::move(r));
      break;
    }

    case Op::ForMapP: {
      // for 也走平坦驱动: 守卫/体各压一帧, 循环进度挂在 ForCtx 上。
      // 分片不再是编译期决定: 第 0 片就地跑, 5ms 内跑完就整个串行 (见
      // for_advance 的探针)。
      // 编译器把所有 `in` 源按顺序压栈, 这里取回 n_srcs 个。
      const ForDesc& fd = b->fordescs[(size_t)in.a];
      std::vector<VP> srcs;
      srcs.reserve((size_t)fd.n_srcs);
      for (int k = 0; k < fd.n_srcs; ++k) {
        srcs.push_back(std::move(stack.back()));
        stack.pop_back();
      }
      std::reverse(srcs.begin(), srcs.end());   // 压栈顺序是正序, 取出反了
      start_for(in.a, true, std::move(srcs), nullptr);
      break;
    }

    case Op::ForMapI: {
      // from 形态: 串行累积, 没有分片
      const ForDesc& fd = b->fordescs[(size_t)in.a];
      VP acc = stack.back();
      stack.pop_back();
      std::vector<VP> srcs;
      srcs.reserve((size_t)fd.n_srcs);
      for (int k = 0; k < fd.n_srcs; ++k) {
        srcs.push_back(std::move(stack.back()));
        stack.pop_back();
      }
      std::reverse(srcs.begin(), srcs.end());
      start_for(in.a, false, std::move(srcs), std::move(acc));
      break;
    }

    case Op::Ret: {
      VP v = stack.back();
      stack.pop_back();
      do_return(std::move(v));
      break;
    }

    case Op::EnterLoop:
      frames[fi].loops.emplace_back();
      break;

    case Op::LeaveLoop:
      if (!frames[fi].loops.empty()) frames[fi].loops.pop_back();
      break;

    case Op::Rebind: {
      // 绑定, 并把值留在栈上 —— while 单行体 `j = j + 1` 的值就是这一轮的结果。
      // extend 的是当前帧的环境: while 的循环作用域由 PushEnv/PopEnv 圈定,
      // 所以这些绑定只活到跳出循环为止。
      const std::string& nm = b->names[(size_t)in.a];
      frames[fi].env = env_extend(frames[fi].env, nm, stack.back());
      break;
    }

    case Op::TypeOf: {
      // 先 force: 问的是值是什么类型, 不是"还没算出来"这件事。
      // 映射在 value.cpp 的 type_value_of 里, 两个引擎共用一份。
      stack.back() = type_value_of(force(stack.back()));
      break;
    }

    case Op::Break:
    case Op::Continue: {
      // 跳到最近的 for 体帧。中间那些块/绑定的帧不执行 hook —— 它们本该
      // 算完的中间值已经没有意义了。
      size_t target = frames.size();
      while (target > 0 && frames[target - 1].hook != Hook::ForBody) --target;
      if (target == 0)
        fail(in.op == Op::Break ? "`break` outside a for"
                                : "`continue` outside a for");
      while (frames.size() > target) {
        Frame& f = frames.back();
        if (f.dep_saved) { g_dep_rec = f.dep_rec_prev; g_dep_cur = f.dep_cur_prev; }
        frames.pop_back();
      }
      // 记在**体那一帧**上: do_return 弹掉它之后才知道这一轮是 break 还是
      // continue。ForBody 帧自己不带 for 状态(状态在发起 for 的那一帧),
      // 所以这里不能调 cur_for()。
      frames.back().ctl = (in.op == Op::Break) ? 1 : 2;
      stack.resize(frames.back().sp_base);
      do_return(mk_nil());
      return;
    }

    case Op::Try: {
      // `e?`: Ok(x) 取 x 继续; 其它值原样从**当前函数**返回 —— 这就是错误
      // 传播, 不用每层手写 match。
      VP v = force(stack.back());
      stack.pop_back();
      if (v && v->tag == Tag::Adt && v->s == "Ok" && v->items.size() == 1) {
        stack.push_back(v->items[0]);
        break;
      }
      // 要找的是**函数**那一帧, 不是最近的一帧: 绑定右值、块体和多实参
      // 调用的参数都可能编译成独立子帧, 在它里面 do_return 只会回到绑定/
      // ArgFork, 错误值就被当成普通实参传下去了。is_fn_frame 只在
      // start_call 的函数帧 (含 lambda/方法) 上为真。
      size_t target = frames.size();
      // 方法帧 (MethodDone) 不能直接返回 Err: 方法协议要求返回二元组。让 `?`
      // 穿过方法调用，从调用方函数返回 (与引入 is_fn_frame 之前一致)。
      while (target > 0 && (!frames[target - 1].is_fn_frame ||
                            frames[target - 1].hook == Hook::MethodDone))
        --target;
      if (target == 0) fail("`?` used outside a function body");
      while (frames.size() > target) {
        Frame& f = frames.back();
        if (f.dep_saved) { g_dep_rec = f.dep_rec_prev; g_dep_cur = f.dep_cur_prev; }
        frames.pop_back();
      }
      t_src_file = frames.empty() ? nullptr : frames.back().file;
      stack.resize(frames.back().sp_base);
      do_return(std::move(v));
      return;   // 帧没了, 这条指令之后不该再执行
    }

    case Op::PipeBranch: {
      // `?>`: 看左侧结果是 Ok / Err / 普通值，分别走绑定载荷、短路、原样传递。
      // a=Ok 载荷名下标, b=Err 目标, c=普通值目标。
      VP v = force(stack.back());
      stack.pop_back();
      if (v && v->tag == Tag::Adt && v->s == "Ok" && v->items.size() == 1) {
        frames[fi].env = env_extend(frames[fi].env, b->names[(size_t)in.a],
                                    v->items[0]);
      } else if (v && v->tag == Tag::Adt && (v->s == "Err" || v->s == "Ok")) {
        frames[fi].ip = (size_t)in.b;
      } else {
        frames[fi].ip = (size_t)in.c;
      }
      break;
    }

    case Op::Contract: {
      // 契约条件不成立: 以 ContractError 终止程序。位置取这条指令的行号,
      // 也就是 requires / ensures 子句那一行。
      VP v = stack.back();
      stack.pop_back();
      if (!truthy(v)) fail_contract(b->names[(size_t)in.a]);
      break;
    }
  }
}

}  // namespace

void ffi_yield_slice() {
  // 只设标志, 和 Op::Yield 走同一条路: 本片剩下的作废, 队列里有别人就让位。
  if (t_ffi_vm) t_ffi_vm->yield_now = true;
}

int ffi_should_yield() {
  if (!t_ffi_vm) return 0;
  // 关掉按时间抢占 (VELA_SLICE_MS=0) 时没有到期这回事, 长循环该跑完就跑完。
  if (slice_ms_budget() <= 0) return 0;
  return std::chrono::steady_clock::now() >= t_ffi_vm->deadline ? 1 : 0;
}


// rt 的回调: 等 navis 全部跑完 (runtime.h 的 navis_drain 转发到这里)。
void bc_navis_drain() { navis_wait_all(); }

// ---------------- 内建回调入口 ----------------

// 内建的签名是 VP(const std::vector<VP>&), 拿不到调用方的 VM。所以要一个不依赖
// 调用方的入口: 自己起一个 VM 实例, 把回调闭包当普通调用跑掉。
//
// 形态和 AsyncBind 的提交分支一致 —— 新建 VM, vm.b 指向进程级共享代码库, 然后
// exec/call_top。这里不需要闭包记住自己属于哪个模块: 代码库是进程内共享的,
// 函数下标全局唯一 (见 bc_internal.h 顶部), 所以值上那个下标在任何实例里都有效。
//
// 为什么另起实例, 而不是复用调用方那个: 内建是在 VM::step() 的 start_call 里被
// 调用的, 那一刻调用方的值栈正卡在"实参已弹、返回值还没压"的中间态。回调的帧要是
// 压在这半截状态上, 它返回时按 sp_base 截栈, 会把外层真实的中间值一起削掉。
// 新实例的栈和帧栈都从空开始, 两边的状态互不看见。
//
// 这也是平坦化之后唯一还会长 C 栈的地方之一 (另一处是分片): 代价是每层回调多一台
// VM, 换来的是"同一条调用路径不写第二份"。它和 for/绑定那些递归点性质不同 ——
// 这里跨的是内建边界, 内建的签名里没有 VM, 压帧没处可压。
//
// 因此重入是安全的: 同一线程上可以有任意多层的 "VM -> 内建 -> VM", 每层各有一份
// (stack, frames)。共享的只有线程局部量 t_in_task / g_src_line / g_dep_*, 它们的
// 语义本来就是"当前线程正在干什么", 内层用完外层下一步会覆盖回去。
VP bc_call_value(const VP& fn, const std::vector<VP>& args) {
  // 没有代码库说明这个进程里一行业节码都没有, 那就不可能有能被回调的用户闭包:
  // REPL 也走 bc_eval_chunk, 第一段就把代码库建起来了。这不是"回落到另一条执行
  // 路径"的场合 —— 树遍历那份已经随 eval.cpp 删了。
  if (!g_base) fail("internal: bytecode base missing for a builtin callback");

  VM vm;
  vm.b = g_base.get();
  // call_top 就是 Op::Call 的对外版本: 分派、参数个数检查、Pending 解析、
  // 类型值可调用 —— 全在 start_call 里, 和普通调用一条路径。
  return vm.call_top(fn, args);
}

// ---------------- 模块加载 (源码模块, 编译成字节码而非树遍历) ----------------

namespace {

struct ModExports {
  std::vector<std::string> names;
  std::vector<VP>          values;
};

struct LoaderState {
  std::vector<std::pair<std::string, std::string>> stack;  // abs, label
  std::map<std::string, ModExports>                done;
};

LoaderState& loader_state() {
  static LoaderState s;
  return s;
}

// 顶层定义的绑定。**函数**可以前向引用(写在后面的函数也能被前面的代码调用),
// **值**不行 —— 值在定义那一刻就要算出来, 那时后面的名字还不存在。
//
// 两遍:
//
//   第一遍 只把函数名放进环境(闭包先建, `f->env` 留空)。这一遍走完, 环境里
//          就有全部函数名了; 两个函数看到的是同一条链, 所以相互递归也顺带
//          可以工作(自递归仍然靠 start_call 里按 f->name 自注入, 不经环境)。
//   第二遍 按书写顺序: 函数把 `f->env` 补成"定义处的环境"(含在它之前定义的
//          值), 值照旧当场求值并扩展环境。
//
// 为什么不给 Env 加"可回写的间接槽": `Env::extend` 是不可变链(只增不改), 所以
// 第二遍没有任何办法覆盖第一遍绑的名字 —— 除非在 env_lookup 的热路径上多一层
// 解引用。闭包本身是 `shared_ptr<Fn>`, `Fn::env` 是个普通字段, 后补它不需要碰
// Env 的结构; 而且它只在 start_call 里被读, 绑定的那一刻没人看它。
//
// 由此带来的边界: 第二遍走到某个函数之前, 它的 `f->env` 还是空的。也就是
// 「顶层值定义里调用了写在它下面的函数」这一种写法 —— 调用点那里这个函数的
// 定义处环境确实还不存在(start_call 会报错, 见那里)。函数体内部的调用不受
// 影响, 因为函数体是等 main 跑起来才执行的, 那时第二遍早就走完了。
EnvP bind_defs(const std::shared_ptr<BcModule::Base>& base,
               const std::vector<BcModule::TopDef>& defs, EnvP env,
               const std::vector<BcModule::RecordInfo>& records = {},
               const std::string& file = std::string(),
               const std::vector<BcModule::TypeInfo>& types = {}) {
  // 先登记本模块的具名 record 类型（tag = 源文件::类型名）。
  std::map<std::string, std::string> rec_tag;
  std::map<std::string, std::vector<std::string>> rec_fields;
  for (const BcModule::RecordInfo& ri : records) {
    register_record_kind(file, ri);
    rec_tag[ri.name] = record_tag_for(file, ri.name);
    rec_fields[ri.name] = ri.fields;
  }
  std::map<std::string, std::vector<std::string>> adt_keys;
  for (const BcModule::TypeInfo& ti : types) {
    for (const std::string& v : ti.variants)
      if (!v.empty()) adt_keys[ti.name].push_back("#adt:" + v);
    g_adt_keys[file + "::" + ti.name] = adt_keys[ti.name];
  }
  // REPL 里类型声明和函数定义是两段: 本模块 records/types 可能为空, 退回
  // 全局登记表按同一源文件名找。
  auto lookup_rec_tag = [&](const std::string& rb) -> std::string {
    auto it = rec_tag.find(rb);
    if (it != rec_tag.end()) return it->second;
    std::string tag = record_tag_for(file, rb);
    return find_record_kind(tag, nullptr) ? tag : std::string();
  };
  auto lookup_rec_fields = [&](const std::string& rb) -> std::vector<std::string> {
    auto it = rec_fields.find(rb);
    if (it != rec_fields.end()) return it->second;
    RecordKindR k;
    if (find_record_kind(record_tag_for(file, rb), &k)) return k.fields;
    return {};
  };
  auto lookup_adt_keys = [&](const std::string& rb) -> std::vector<std::string> {
    auto it = adt_keys.find(rb);
    if (it != adt_keys.end()) return it->second;
    auto gt = g_adt_keys.find(file + "::" + rb);
    if (gt != g_adt_keys.end()) return gt->second;
    return {};
  };
  std::vector<VP> fns(defs.size());   // 下标对齐 defs, 非函数留在空里
  // 每个 def 对应**它自己那个** Fn。重载时 fns[k] 指向重载集的头(同一个 VP),
  // 但第二遍设 env 是逐定义设的 —— 每个实现的定义处环境不同, 所以不能都往
  // 头上写。这个数组和对齐的另一个用处就是这个。
  std::vector<std::shared_ptr<Fn>> own(defs.size());
  // 本模块**自己定义过**的名字。只有这些之间的同名才算重载 ——
  // import 进来的同名(整包导入会把每个导出也绑成裸名)不是重载, 该被覆盖。
  std::set<std::string> mine;
  for (size_t k = 0; k < defs.size(); ++k) {
    const BcModule::TopDef& td = defs[k];
    if (!td.is_fn) continue;
    const BcFn& fc = base->funcs[(size_t)td.func];
    auto f = std::make_shared<Fn>();
    f->name = td.name;
    f->params = fc.params;
    f->param_defaults = fc.param_defaults;
    f->vararg = fc.vararg;
    f->kwarg = fc.kwarg;
    f->param_types = fc.param_types;
    f->ret_type = fc.ret_type;
    f->body = fc.ast;
    f->extern_path = fc.extern_path;
    f->extern_symbol = fc.extern_symbol;
    f->extern_slow = fc.extern_slow;
    f->src_file = fc.file;
    auto self = mk_value();
    self->tag = Tag::Fn;
    self->fn = f;
    self->builtin_id = td.func;
    f->code = td.func;
    // 方法: 第一个参数名 this、标注是它所属模块的具名 record。
    if (!is_special_name(td.name) && f->params.size() >= 1 &&
        f->params[0] == "this" && !f->param_types.empty()) {
      std::string rb = record_ann_base(f->param_types[0]);
      std::string rtag = lookup_rec_tag(rb);
      if (!rtag.empty()) {
        std::vector<std::string> flds = lookup_rec_fields(rb);
        if (std::find(flds.begin(), flds.end(), td.name) != flds.end())
          fail("method `" + td.name + "` conflicts with field `" + td.name +
               "` of record " + rb);
        register_method(rtag, td.name, flds, f, td.func);
      }
    }
    // 特殊方法: 名字 __xxx__, 第一个参数 this, 标注是本模块的具名 record
    // 或 ADT 类型。返回值是运算结果本身, 不走二元组约定。
    if (is_special_name(td.name) && f->params.size() >= 1 &&
        f->params[0] == "this" && !f->param_types.empty()) {
      std::string rb = record_ann_base(f->param_types[0]);
      std::string rtag = lookup_rec_tag(rb);
      if (!rtag.empty())
        register_special(td.name, rtag, lookup_rec_fields(rb), f, td.func);
      for (const std::string& k : lookup_adt_keys(rb))
        register_special(td.name, k, {}, f, td.func);
    }
    own[k] = f;
    fns[k] = self;
    // 同名合并: 后者成为重载集的一员, 而不是把前者盖掉。
    //
    // **先查重**: 同一个模块被 bind_defs 跑两次时(导入图里两条路径都指向它),
    // 第二次会把第一个实现又"合并"一遍 —— 自己和自己成重载, 调用时报
    // "ambiguous"。判据是字节码下标: 同一个实现的下标必然相同。
    const bool first_time = mine.insert(td.name).second;
    VP prev = first_time ? VP() : env_lookup(env, td.name);
    if (prev && prev->tag == Tag::Fn && prev->fn && prev->fn->body) {
      auto& ov = prev->fn->overloads;
      // 签名相同就是同一个东西(或者同一个模块被编译了两次), 不合并 ——
      // 只有签名**不同**才算重载。判据是参数个数 + 参数类型标注。
      auto same_sig = [](const std::shared_ptr<Fn>& a, const std::shared_ptr<Fn>& b) {
        if (a->params.size() != b->params.size()) return false;
        return a->param_types == b->param_types;
      };
      bool dup = same_sig(prev->fn, f);
      for (auto& o : ov)
        if (o && same_sig(o, f)) { dup = true; break; }
      if (!dup) ov.push_back(f);
      fns[k] = prev;
      continue;
    }
    env = env_extend(env, td.name, std::move(self));
  }
  for (size_t k = 0; k < defs.size(); ++k) {
    const BcModule::TopDef& td = defs[k];
    if (!td.is_fn) {
      VM vm;
      vm.b = base.get();
      VP v = vm.exec(td.func, env);
      // 顶层裸表达式: 没有名字, 值算完就丢, 只为副作用。
      if (!td.name.empty()) env = env_extend(env, td.name, std::move(v));
      continue;
    }
    own[k]->env = env;         // 捕获定义处的环境, 不含自己
  }
  return env;
}

// 从 dir 往上找最近的 vela.json。找不到返回空 —— 调用方按"不在项目里"处理。
std::string find_project_root(const std::string& dir) {
  std::string cur = vela::pkg::normalize(vela::pkg::absolute(dir.empty() ? "." : dir));
  for (;;) {
    if (vela::pkg::is_file(vela::pkg::path_join(cur, "vela.json"))) return cur;
    const std::string up = vela::pkg::dir_name(cur);
    if (up.empty() || up == cur) return std::string();
    cur = vela::pkg::normalize(up);
  }
}

// 包目录本身在 vela_modules 下时, 包内导入不许跳出包根 (规范 §7.2)。
// 项目自己的文件不受这条约束: 那里没有"包边界"可言。
// 判据在**导入方**所在的包上, 不在被导入的文件上: 越界说的是"从这个包里
// 往外看", 目标本来就在包外, 从它自己那侧看当然看不出问题。
std::string package_root_of_dir(const std::string& dir) {
  const std::string root = find_project_root(dir);
  if (root.empty()) return std::string();
  if (vela::pkg::normalize(root).find("/vela_modules/") == std::string::npos)
    return std::string();
  return root;
}

void check_containment(const std::string& base_dir, const std::string& abs) {
  const std::string root = package_root_of_dir(base_dir);
  if (root.empty()) return;
  const std::string a = vela::pkg::normalize(abs);
  const std::string r = vela::pkg::normalize(root);
  if (a.size() >= r.size() && a.compare(0, r.size(), r) == 0) return;
  fail("import escapes the package root: " + a + " is outside " + r + " (spec 18.7.2)");
}

// 第三方包: spec 形如 host/owner/repo, 落到 <项目>/vela_modules/<spec>/<entry>。
// extern "pkg:名字": 指向**当前包**的本地产物。运行期没有求解结果, 只有安装
// 时写在包目录里的 .vela-pkg.json —— 往上找到第一个就是。
std::string resolve_pkg_extern(const std::string& src_file) {
  std::string dir = vela::pkg::normalize(vela::pkg::dir_name(vela::pkg::absolute(src_file)));
  for (;;) {
    const std::string meta = vela::pkg::path_join(dir, ".vela-pkg.json");
    if (vela::pkg::is_file(meta)) {
      const vela::pkg::Json j = vela::pkg::Json::parse(vela::pkg::read_file(meta), meta);
      const vela::pkg::Json* a = j.find("artifact");
      if (!a || !a->is_str() || a->as_str().empty())
        fail("package at " + dir + " has no native artifact (extern \"pkg:...\" needs a "
             "\"native\" section in vela.json)");
      return a->as_str();
    }
    const std::string up = vela::pkg::dir_name(dir);
    if (up.empty() || up == dir) break;
    dir = vela::pkg::normalize(up);
  }
  fail("extern \"pkg:...\" used outside an installed package: " + src_file);
}

std::string resolve_package(const std::string& spec, const std::string& base_dir) {
  const std::string root = find_project_root(base_dir);
  if (root.empty())
    fail("cannot load module '" + spec + "': no vela.json above " +
         std::string(trim_ws(base_dir).empty() ? "." : base_dir));
  const std::string dir = vela::pkg::path_join(vela::pkg::Env::get().modules_dir(root), spec);
  if (!vela::pkg::is_dir(dir))
    fail("cannot load module '" + spec + "': package is not installed (expected " + dir +
         "); run `vela install`");
  vela::pkg::Manifest m = vela::pkg::Manifest::load(vela::pkg::path_join(dir, "vela.json"));
  m.check_identity(spec);
  const std::string abs = vela::pkg::path_join(dir, m.entry);
  if (!vela::pkg::is_file(abs))
    fail("cannot load module '" + spec + "': entry \"" + m.entry + "\" is missing in " + dir);
  return abs;
}

std::string resolve_path(const std::string& base_dir, const std::string& spec) {
  std::string p = with_vela_ext(spec);
  std::string full;
  if (is_abs_path(p)) {
    full = norm_path(p);
  } else {
    std::string base = trim_ws(base_dir).empty() ? "." : base_dir;
    full = norm_path(base + "/" + p);
  }
  if (!file_exists(full)) return "";
  return full;
}

EnvP load_module_ex(const std::string& base_dir, const std::string& spec,
                    const std::string& alias, const std::vector<std::string>& only,
                    EnvP env, bool std_module = false);

ModExports load_module_file(const std::string& abs, const std::string& label) {
  LoaderState& st = loader_state();
  auto hit = st.done.find(abs);
  if (hit != st.done.end()) return hit->second;

  for (size_t k = 0; k < st.stack.size(); ++k) {
    if (st.stack[k].first != abs) continue;
    std::string msg = "circular import: ";
    for (size_t j = k; j < st.stack.size(); ++j) msg += st.stack[j].second + " -> ";
    msg += label;
    fail(msg);
  }

  st.stack.push_back({abs, label});

  ModExports out;
  try {
    std::ifstream in(abs.c_str(), std::ios::binary);
    if (!in) fail("cannot load module '" + label + "': cannot open file " + abs);
    std::ostringstream ss;
    ss << in.rdbuf();
    std::string src = ss.str();

    // 导入的模块也吃编译缓存: 键是 (绝对路径, 内容哈希), 命中就不 lex/parse,
    // 段直接并进共享代码库。未命中就照原路编一遍, 顺手落盘。
    BcCacheUnit unit;
    BcPoolMark mark = bc_pool_mark();
    if (!bc_cache_load_module(abs, src, &unit)) {
      std::vector<Token> toks;
      Program prog;
      try {
        toks = lex(src, abs);
        prog = parse(toks, abs);
      } catch (const std::exception& e) {
        fail(std::string("cannot load module '") + label + "': " + e.what());
      }
      BcCompiled c = bc_compile_into(prog, g_base);
      unit.types = c.types;
      unit.records = c.records;
      unit.defs = c.defs;
      unit.imports = prog.imports;
      unit.exports = prog.exports;
      bc_cache_store_module(abs, src, mark, unit);
    }

    EnvP menv = std::make_shared<Env>();
    std::string dir = module_dir_of(abs);
    for (size_t k = 0; k < unit.imports.size(); ++k) {
      const ImportDecl& imp = unit.imports[k];
      try {
        // std.X 也是先找文件再回落内建, 统一走 load_module_ex。
        menv = load_module_ex(dir, imp.module, imp.alias, imp.names, menv);
      } catch (const std::exception& e) {
        // 已经带了加载器前缀就直接抛, 否则嵌套导入的消息会层层套娃
        std::string why = e.what();
        std::string bare = (why.rfind("vela: ", 0) == 0) ? why.substr(6) : why;
        if (bare.rfind("cannot load module", 0) == 0 ||
            bare.rfind("circular import", 0) == 0)
          throw;
        fail(std::string("cannot load module '") + label + "': " + why);
      }
    }

    menv = bind_defs(g_base, unit.defs, menv, unit.records, abs, unit.types);

    for (size_t k = 0; k < unit.exports.size(); ++k) {
      VP v = env_lookup(menv, unit.exports[k]);
      if (!v) continue;
      out.names.push_back(unit.exports[k]);
      out.values.push_back(v);
    }
  } catch (...) {
    st.stack.pop_back();
    throw;
  }

  st.stack.pop_back();
  st.done[abs] = out;
  return out;
}

EnvP load_module_ex(const std::string& base_dir, const std::string& spec,
                    const std::string& alias, const std::vector<std::string>& only,
                    EnvP env, bool std_module) {
  if (trim_ws(spec).empty()) fail("cannot load module '': empty module name");
  // std.X: 先当普通模块在标准库目录里找文件, 找不到才回落到内建原语。
  // 和 loader.cpp 的那份逻辑必须一致 —— 两个引擎对同一个程序得给出同一结果。
  if (is_builtin_module(spec)) {
    std::string lib = stdlib_dir();
    if (lib.empty())
      fail("cannot load module '" + spec + "': standard library not found (set VELA_STDLIB)");
    std::string rel;
    for (size_t k = 0; k < spec.size(); ++k)
      rel += (spec[k] == '.') ? '/' : spec[k];
    if (resolve_path(lib, rel).empty())
      fail("cannot load module '" + spec + "': not found in standard library (" + lib + ")");
    return load_module_ex(lib, rel, alias, only, env, true);
  }

  std::string abs = resolve_path(base_dir, spec);
  if (abs.empty() && vela::pkg::valid_import_path(spec)) {
    // 包导入。放在相对路径之后: 项目里真有一个同名文件时, 那是写的人的本意。
    try {
      abs = resolve_package(spec, base_dir);
    } catch (const vela::pkg::PkgError& e) {
      fail(e.what());
    }
  }
  if (abs.empty())
    fail("cannot load module '" + spec + "': file not found (base dir " +
         std::string(trim_ws(base_dir).empty() ? "." : base_dir) + ")");
  check_containment(base_dir, abs);

  ModExports ex = load_module_file(abs, spec);

  std::vector<std::pair<std::string, VP>> picked;
  for (size_t k = 0; k < ex.names.size(); ++k) {
    if (!only.empty()) {
      bool want = false;
      for (size_t j = 0; j < only.size(); ++j)
        if (only[j] == ex.names[k]) {
          want = true;
          break;
        }
      if (!want) continue;
    }
    picked.push_back({ex.names[k], ex.values[k]});
  }

  if (!alias.empty()) return env_extend(env, alias, mk_record(std::move(picked)));

  // 点名导入: 只把点到的名字绑成裸名(覆盖已有绑定是有意的)。
  if (!only.empty()) {
    EnvP out = env;
    for (size_t k = 0; k < picked.size(); ++k)
      out = env_extend(out, picked[k].first, picked[k].second);
    return out;
  }

  auto module_name = [&]() -> std::string {
    std::string n = spec;
    size_t cut = n.find_last_of("./\\");
    if (cut != std::string::npos) n = n.substr(cut + 1);
    size_t dot = n.find_last_of('.');
    if (dot != std::string::npos && dot > 0) n = n.substr(0, dot);
    return n;
  };

  // std 模块的整模块导入只绑模块名: `import std.time` 之后只能写
  // `time.now_ns()`；导出名不在当前作用域，不进入补全/高亮，也不该被
  // 下一段的检查器当成裸名。要裸名就点名导入 `import std.time (now_ns)`。
  if (std_module) {
    std::string mod_name = module_name();
    if (mod_name.empty()) return env;
    return env_extend(env, mod_name, mk_record(std::move(picked)));
  }

  // 路径的平铺导入(11.2.4): 导出名直接进当前作用域，同时绑模块名。
  // 不覆盖已有名字（包括全局名），模块名本身照绑。
  EnvP out = env;
  for (size_t k = 0; k < picked.size(); ++k) {
    if (env_lookup(out, picked[k].first) ||
        g_globals.find(picked[k].first) != g_globals.end())
      continue;
    out = env_extend(out, picked[k].first, picked[k].second);
  }
  std::string mod_name = module_name();
  if (!mod_name.empty())
    out = env_extend(out, mod_name, mk_record(std::move(picked)));
  return out;
}

}  // namespace

// ---------------- 只编译不执行 (vela check) ----------------
//
// 走和加载器同一套路径解析 (相对文件 / 包导入 / std.* 的 .vela 文件)。
// 主文件 (命令行上点名的那个) 由 bc_check_file 做完整检查: lex/parse/类型
// 检查/编译; 导入闭包里的模块只做 lex/parse/编译 —— 这和运行时的加载器一致
// (运行时也只对主文件跑 checker), 所以"check 过了, 运行时加载到某个模块却
// 失败"不会发生。

namespace {

std::vector<std::string>& check_stack() {
  static thread_local std::vector<std::string> st;
  return st;
}

std::string check_key(const std::string& p) {
  return vela::pkg::normalize(vela::pkg::absolute(p));
}

void check_closure_file(const std::string& abs, const std::string& label,
                        std::vector<BcDiag>& diags, std::set<std::string>& seen, int& count);

void check_closure_imports(const std::string& from_file, const std::vector<ImportDecl>& imports,
                           std::vector<BcDiag>& diags, std::set<std::string>& seen, int& count) {
  const std::string base_dir = from_file.empty() ? std::string(".") : module_dir_of(from_file);
  for (size_t k = 0; k < imports.size(); ++k) {
    const ImportDecl& imp = imports[k];
    std::string abs;
    if (is_builtin_module(imp.module)) {
      const std::string lib = stdlib_dir();
      std::string rel;
      for (size_t i = 0; i < imp.module.size(); ++i)
        rel += (imp.module[i] == '.') ? '/' : imp.module[i];
      abs = lib.empty() ? std::string() : resolve_path(lib, rel);
      if (lib.empty() || abs.empty()) {
        BcDiag d;
        d.kind = "load";
        d.message = lib.empty()
            ? "cannot load module '" + imp.module + "': standard library not found (set VELA_STDLIB)"
            : "cannot load module '" + imp.module + "': not found in standard library (" + lib + ")";
        diags.push_back(d);
        continue;
      }
    } else {
      abs = resolve_path(base_dir, imp.module);
      if (abs.empty() && vela::pkg::valid_import_path(imp.module)) {
        try {
          abs = resolve_package(imp.module, base_dir);
        } catch (const vela::pkg::PkgError& e) {
          BcDiag d;
          d.kind = "load";
          d.message = e.what();
          diags.push_back(d);
          continue;
        }
      }
      if (abs.empty()) {
        BcDiag d;
        d.kind = "load";
        d.message = "cannot load module '" + imp.module + "': file not found (base dir " +
                    (trim_ws(base_dir).empty() ? std::string(".") : base_dir) + ")";
        diags.push_back(d);
        continue;
      }
      try {
        check_containment(base_dir, abs);
      } catch (const VelaError& e) {
        diags.push_back(bc_split_diag(e.what(), "load"));
        continue;
      }
    }

    const std::string key = check_key(abs);
    std::vector<std::string>& st = check_stack();
    bool on_stack = false;
    for (size_t i = 0; i < st.size(); ++i)
      if (st[i] == key) { on_stack = true; break; }
    if (on_stack) {
      // 和加载器同样的判定: 环是错误, 不是"看过就跳过"。
      std::string msg = "circular import: ";
      size_t from = 0;
      for (size_t i = 0; i < st.size(); ++i)
        if (st[i] == key) { from = i; break; }
      for (size_t i = from; i < st.size(); ++i) msg += st[i] + " -> ";
      msg += key;
      BcDiag d;
      d.kind = "load";
      d.message = msg;
      diags.push_back(d);
      continue;
    }
    if (!seen.insert(key).second) continue;
    ++count;
    check_closure_file(abs, imp.module, diags, seen, count);
  }
}

void check_closure_file(const std::string& abs, const std::string& label,
                        std::vector<BcDiag>& diags, std::set<std::string>& seen, int& count) {
  std::vector<std::string>& st = check_stack();
  st.push_back(check_key(abs));
  std::ifstream in(abs.c_str(), std::ios::binary);
  if (!in) {
    BcDiag d;
    d.kind = "io";
    d.message = "cannot load module '" + label + "': cannot open file " + abs;
    diags.push_back(d);
    st.pop_back();
    return;
  }
  std::ostringstream ss;
  ss << in.rdbuf();
  const std::string src = ss.str();

  std::vector<Token> toks;
  Program prog;
  try {
    toks = lex(src, abs);
    prog = parse(toks, abs);
  } catch (const VelaError& e) {
    diags.push_back(bc_split_diag(e.what(), "syntax"));
    st.pop_back();
    return;
  } catch (const std::exception& e) {
    BcDiag d;
    d.kind = "syntax";
    d.message = "cannot load module '" + label + "': " + e.what();
    diags.push_back(d);
    st.pop_back();
    return;
  }
  // 类型检查只对命令行上点名的文件做 (bc_check_file), 导入模块这里只走
  // 加载器同款的 parse + 编译。理由: 运行时加载器本来就不过 checker, 检查
  // 结论要和"加载会不会失败"一致; 另外 checker 目前在泛型高阶调用上会
  // 栈溢出 (flat_map 那种), 对整条 std 闭包跑它会把 vela check 整个带崩。
  try {
    if (!g_base) g_base = std::make_shared<BcModule::Base>();
    (void)bc_compile_into(prog, g_base);
  } catch (const VelaError& e) {
    diags.push_back(bc_split_diag(e.what(), "syntax"));
  }
  check_closure_imports(abs, prog.imports, diags, seen, count);
  st.pop_back();
}

}  // namespace

void bc_check_imports(const std::string& from_file, const std::vector<ImportDecl>& imports,
                      std::vector<BcDiag>& diags, std::set<std::string>& seen, int& count) {
  if (!g_base) g_base = std::make_shared<BcModule::Base>();
  // 最外层调用时把"正在检查的文件"压进环检测栈 —— 主文件自己不在自己的
  // import 列表里, 不压的话 A -> B -> A 这条环会被当成"已经看过"跳过。
  // 递归进来时栈非空 (check_closure_file 已经压了当前文件), 不再重复压。
  std::vector<std::string>& st = check_stack();
  const bool pushed = st.empty() && !from_file.empty();
  if (pushed) st.push_back(check_key(from_file));
  check_closure_imports(from_file, imports, diags, seen, count);
  if (pushed) st.pop_back();
}

// ---------------- 测试模块加载 (vela test) ----------------
//
// 测试文件当普通模块加载: 导入照跑、顶层定义按书写顺序绑定 (值此时求值),
// 只是**不跑 main**。然后把顶层 test_* 函数按定义顺序交出去, 由调用方逐个
// 调用并捕获失败。顶层裸表达式 (fixture 的副作用) 和正式运行一样会执行。

namespace {

// 测试与基准共用: 把 path 当模块加载, 收集顶层定义里以 prefix 开头的零参函数。
std::vector<BcTestCase> load_suite_functions(const std::string& path, const std::string& prefix) {
  bc_install_globals();
  reset_loader();

  std::ifstream in(path.c_str(), std::ios::binary);
  if (!in) fail("cannot open file " + path);
  std::ostringstream ss;
  ss << in.rdbuf();
  const std::string src = ss.str();

  const std::string abs = vela::pkg::normalize(vela::pkg::absolute(path));
  std::vector<Token> toks = lex(src, abs);
  Program prog = parse(toks, abs);
  auto type_errors = check_program(prog, abs);
  if (!type_errors.empty()) throw VelaError(type_errors.front(), "type");

  std::shared_ptr<BcModule> m = bc_compile(prog, abs);

  EnvP env = std::make_shared<Env>();
  {
    auto it = g_globals.find("__builtins");
    if (it != g_globals.end()) env = env_extend(env, "__builtins", it->second);
  }
  for (size_t k = 0; k < m->imports.size(); ++k) {
    const ImportDecl& imp = m->imports[k];
    env = load_module_ex(module_dir_of(abs), imp.module, imp.alias, imp.names, env);
  }
  env = bind_defs(m->base, m->defs, env, m->records, m->file, m->types);

  std::vector<BcTestCase> out;
  for (size_t k = 0; k < m->defs.size(); ++k) {
    const BcModule::TopDef& td = m->defs[k];
    if (!td.is_fn || td.name.rfind(prefix, 0) != 0) continue;
    VP fn = env_lookup(env, td.name);
    if (!fn) continue;
    BcTestCase tc;
    tc.name = td.name;
    tc.fn = fn;
    for (size_t i = 0; i < prog.defs.size(); ++i) {
      const Definition& d = prog.defs[i];
      if (d.is_fn && d.name == td.name) {
        tc.params = (int)d.params.size();
        break;
      }
    }
    out.push_back(tc);
  }
  return out;
}

}  // namespace

std::vector<BcTestCase> bc_load_test_suite(const std::string& path) {
  return load_suite_functions(path, "test_");
}

std::vector<BcTestCase> bc_load_bench_suite(const std::string& path) {
  return load_suite_functions(path, "bench_");
}

// ---------------- rt 的回调 ----------------

void reset_loader() {
  LoaderState& st = loader_state();
  st.stack.clear();
  st.done.clear();
}

VP bc_exec_module(const std::shared_ptr<BcModule>& m) {
  EnvP env = std::make_shared<Env>();
  // __builtins: 内建的嵌套 record。标准库的 .vela 文件用它认领实体
  // (read_file = __builtins.fs.read_file), 所以必须在最外层环境可见。
  {
    auto it = g_globals.find("__builtins");
    if (it != g_globals.end()) env = env_extend(env, "__builtins", it->second);
  }

  std::string base_dir = m->file.empty() ? std::string(".") : module_dir_of(m->file);
  for (size_t k = 0; k < m->imports.size(); ++k) {
    const ImportDecl& imp = m->imports[k];
    // std.X 可能是一份 .vela 文件(标准库), 也可能是纯内建原语(如 std.fs)。
    // load_module_ex 自己会先找文件、找不到再回落到内建, 这里不必特判 ——
    // 特判的后果是标准库永远走不到文件那条路。
    if (is_builtin_module(imp.module)) {
      env = load_module_ex(base_dir, imp.module, imp.alias, imp.names, env);
      continue;
    }
    env = load_module_ex(base_dir, imp.module, imp.alias, imp.names, env);
  }

  VM vm;
  vm.b = m->base.get();
  (void)vm;   // 顶层定义各自起 VM (bind_defs), 这里只是保留一句"代码库是这一份"
  env = bind_defs(m->base, m->defs, env, m->records, m->file, m->types);

  VP mainfn = env_lookup(env, "main");
  if (!mainfn) {
    // 没有 main 也不算错, 只要顶层有裸表达式 —— 那本身就是入口, Python 的
    // 模块就是这样。两样都没有才是"什么都不跑", 那种才该说一句。
    bool has_top = false;
    for (const BcModule::TopDef& td : m->defs)
      if (!td.is_fn && td.name.empty()) { has_top = true; break; }
    if (!has_top) {
      diag_plain("no `main` defined");
      return nullptr;
    }
    io_drain();
    return mk_nil();
  }

  // main 本身就是一个 navis: 主 nauta (就是这里这个线程) 跑它, 附 nauta 在
  // 需要时起来分担。全体跑干之后才返回 —— 收尾统计和 live 才是稳定值。
  nautas_start();
  // 主 nauta 也要会"顺手干活": 等 root 的时候从队列里拿别的 navis 跑, 否则
  // 主线程干等就成了这套模型里唯一一个不肯让出的线程。
  t_on_nauta = true;
  t_wait_hook = &navis_wait;

  auto prom = std::make_shared<std::promise<VP>>();
  std::shared_future<VP> fut = prom->get_future().share();
  Navis* root = new Navis();
  root->vm.b = m->base.get();
  root->vm.start_call(mainfn, {}, false);
  root->prom = prom;
  if (root->vm.frames.empty()) {
    // main 直接就是个内建 (或类型值): 值已经在栈上, 没有可挂起的东西。
    VP v = root->vm.stack.empty() ? mk_nil() : root->vm.stack.back();
    delete root;
    return v;
  }
  navis_spawn(root, "root");
  VP r = navis_wait(fut);
  navis_wait_all();
  return r;
}

// ---------------- 逐段求值 (REPL) ----------------
//
// 和 bc_exec_module 是同一条流水线, 只差两处:
//   1. 起始环境从外面传进来 (REPL 跨行持有它), 不是自建的干净环境;
//   2. 不找 main, 而是把这一段的值/绑定交回去。
//
// 编译器在这条路径上是"只追加": bc_compile 往共享代码库后面接着排, 已有的函数
// 下标一个都不动, 所以上一段编出来的闭包在下一段的 VM 实例里照样能调 —— 这正是
// 环境能跨段活着的前提。
EnvP bc_import(const std::string& from_file, const std::string& module,
               const std::string& alias, const std::vector<std::string>& only,
               EnvP env) {
  std::string base_dir = from_file.empty() ? std::string(".") : module_dir_of(from_file);
  return load_module_ex(base_dir, module, alias, only, env);
}

void bc_import_reset() { reset_loader(); }

namespace {

// 环境链的节点数。Env::extend 会把当前节点**拷一份**当新的 parent (见 value.h),
// 所以链上节点的地址不保证复用, 不能拿指针相等当"到此为止"。绑定了几个名字,
// 链就长了几节 —— 用长度差数新绑定。
size_t env_depth(const EnvP& e) {
  size_t n = 0;
  for (EnvP p = e; p; p = p->parent) ++n;
  return n;
}

}  // namespace

static std::string tref_text(const TypeRefP& r) {
  if (!r) return "Any";
  switch (r->k) {
    case TypeRef::K::Named: return r->name;
    case TypeRef::K::Var:   return "'" + r->name;
    case TypeRef::K::List:  return "List(" + (r->args.empty() ? std::string("Any") : tref_text(r->args[0])) + ")";
    case TypeRef::K::Map:
      return "Map(" + (r->args.size() > 0 ? tref_text(r->args[0]) : std::string("Any")) + ", " +
             (r->args.size() > 1 ? tref_text(r->args[1]) : std::string("Any")) + ")";
    case TypeRef::K::Tuple: {
      std::string s = "(";
      for (size_t k = 0; k < r->args.size(); ++k) { if (k) s += ", "; s += tref_text(r->args[k]); }
      s += ")";
      return s;
    }
    case TypeRef::K::Record: {
      std::string s = "( ";
      for (size_t k = 0; k < r->fields.size(); ++k) {
        if (k) s += ", ";
        s += r->fields[k].first + ": " + tref_text(r->fields[k].second);
      }
      s += " )";
      return s;
    }
    case TypeRef::K::Fn: {
      std::string s = "fn(";
      for (size_t k = 0; k < r->args.size(); ++k) { if (k) s += ", "; s += tref_text(r->args[k]); }
      s += ") -> " + tref_text(r->ret);
      return s;
    }
    case TypeRef::K::Union: {
      std::string s;
      for (size_t k = 0; k < r->args.size(); ++k) { if (k) s += " | "; s += tref_text(r->args[k]); }
      return s;
    }
  }
  return "Any";
}

BcEvalResult bc_eval_chunk(const std::string& src, const std::string& file,
                           EnvP env, bool is_def,
                           const std::map<std::string, OuterSig>* outer) {
  BcEvalResult out;
  out.env = env;

  // REPL 表达式/定义也可能触发 AsyncBind 把超过 5ms 的活摘成 navis。
  // 没有启动调度器/等待钩子的话, 后面的 force() 会直接卡在主线程等一个
  // 永远没人执行的 future (尤其是 timer(fn() = 大循环) 这种写法)。
  if (!g_on_nauta_) nautas_start();
  t_on_nauta = true;
  t_wait_hook = &navis_wait;

  std::vector<Token> toks = lex(src, file);

  if (is_def) {
    Program prog = parse(toks, file);
    // 类型检查: 和批处理路径同一份实现, 区别只是多带一张"外面有什么"的表。
    auto type_errors = check_program(prog, file, outer);
    if (!type_errors.empty()) {
      std::string first = type_errors.front();
      for (size_t k = 1; k < type_errors.size(); ++k)
        diag_from_message(type_errors[k]);
      throw VelaError(first, "type");
    }
    for (const Definition& d : prog.defs) {
      OuterSig sg;
      sg.is_fn = d.is_fn;
      if (d.is_fn) {
        sg.params = d.param_types;
        sg.ret = d.return_type;
        sg.param_names = d.params;
      }
      out.sigs[d.name] = std::move(sg);
    }
    // 导入过的模块名也要记住: 下一段写 `json.parse(...)` 时, 检查器得知道
    // `json` 是个模块, 而不是"未定义的名字"。
    for (const ImportDecl& imp : prog.imports) {
      // 整包导入 / 别名导入绑定模块名; 点名导入不绑定模块名。
      if (!imp.alias.empty() || imp.names.empty()) {
        std::string name;
        if (!imp.alias.empty()) {
          name = imp.alias;
        } else if (imp.module.rfind("std.", 0) == 0) {
          name = strip_std_prefix(imp.module);
        } else {
          name = imp.module;
          size_t cut = name.find_last_of("./\\");
          if (cut != std::string::npos) name = name.substr(cut + 1);
          size_t dot = name.find_last_of('.');
          if (dot != std::string::npos && dot > 0) name = name.substr(0, dot);
        }
        if (!name.empty()) {
          OuterSig sg;
          sg.is_module = true;
          out.sigs[name] = std::move(sg);
        }
      }
      // 点名导入的名字也要记: 下一段写 `trim(...)` 时它得是已知的。
      for (const std::string& picked : imp.names) {
        OuterSig v;
        out.sigs[picked] = std::move(v);
      }
    }
    // 类型名同理: 上一段 `type Point = ...`, 下一段 `f() -> Point` 得能认出
    // Point 是个类型, 而不是"未定义的名字"。
    for (const TypeDef& td : prog.types) {
      OuterSig sg;
      sg.is_type = true;
      sg.is_record = td.is_record;
      if (td.is_record) {
        for (const auto& f : td.fields)
          sg.record_fields.push_back(f.first + ": " + tref_text(f.second));
      }
      out.sigs[td.name] = std::move(sg);
    }
    std::shared_ptr<BcModule> m = bc_compile(prog, file);

    // 导入先于定义, 顺序和 bc_exec_module 一致。导入扩展出来的别名不算
    // "本段定义", 所以记下这里的环境当分界点。
    EnvP before_imports = env;
    for (size_t k = 0; k < m->imports.size(); ++k) {
      const ImportDecl& imp = m->imports[k];
      env = load_module_ex(module_dir_of(file), imp.module, imp.alias, imp.names, env);
    }
    // 整包导入会把导出名直接绑进环境; 这些名字必须同步进下一段的检查器快照,
    // 否则补全能列出 `now_ns`，下一句 `now_ns` 却被检查器报未定义。
    {
      size_t imp_added = env_depth(env) - env_depth(before_imports);
      EnvP at_imp = env;
      for (size_t k = 0; k < imp_added && at_imp; ++k, at_imp = at_imp->parent) {
        const std::string& nm = at_imp->name;
        if (nm.empty()) continue;
        auto prev = out.sigs.find(nm);
        if (prev != out.sigs.end() && prev->second.is_module) continue;
        OuterSig sg;
        if (!at_imp->fut) {
          VP v = at_imp->val;
          if (v && v->tag == Tag::Fn && v->fn) {
            sg.is_fn = true;
            sg.params = v->fn->param_types;
            sg.ret = v->fn->ret_type;
            sg.param_names = v->fn->params;
          }
        }
        out.sigs[nm] = std::move(sg);
      }
    }
    EnvP after_imports = env;

    env = bind_defs(m->base, m->defs, env, m->records, m->file, m->types);

    // 环境是不可变链: 绑定顺序就是"从新头往回数"的顺序, 所以取链头那段新增的
    // 节点再倒过来。空名字的节点 (根) 跳过 —— 它只是链的锚点, 不是绑定。
    size_t added = env_depth(env) - env_depth(after_imports);
    EnvP   at    = env;
    for (size_t k = 0; k < added && at; ++k, at = at->parent)
      if (!at->name.empty()) out.bound.push_back(at->name);
    std::reverse(out.bound.begin(), out.bound.end());

    out.env = env;
    navis_wait_all();
    return out;
  }

  // 表达式: 包成一条非函数顶层定义 (编译成零参代码块, 执行完就 Ret), 但不绑名 ——
  // 求值表达式不该往环境里塞东西, REPL 的补全列表和 :env 得干净。
  ExprPtr e = parse_expr_only(toks, file);
  Program prog;
  // 手工拼的 Program 也得带上文件名: 调用栈里这一帧是顶层, 它要说得出
  // 自己是哪个文件。
  prog.file = file;
  Definition d;
  d.name  = "__repl_expr";
  d.is_fn = false;
  d.body  = e;
  d.line  = e ? e->line : 1;
  prog.defs.push_back(d);

  // 表达式也要检查: `f("x")` 这一步就该被拒, 不是跑到运行时的 `+` 才炸。
  auto type_errors = check_program(prog, file, outer);
  if (!type_errors.empty()) {
    std::string first = type_errors.front();
    for (size_t k = 1; k < type_errors.size(); ++k)
      diag_from_message(type_errors[k]);
    throw VelaError(first, "type");
  }

  std::shared_ptr<BcModule> m = bc_compile(prog, file);
  VM vm;
  vm.b = m->base.get();
  out.value = vm.exec(m->defs[0].func, env);
  navis_wait_all();
  return out;
}
