/**
 * \file frontend/checker.cpp
 * \brief Vela 启动时类型检查。
 * 做法: 标注驱动的局部推断 (按 design 6.2 的要求, 启动检查必须快)。
 * * 顶层定义按出现顺序检查, 前面定义的签名对后面可见; 函数自己先登记签名,
 * 所以自递归可用。
 * * 每个函数体走一遍, 单趟推断, 不做不动点迭代。
 * * 有标注的地方标注说了算, 没标注的从初始化表达式推, 推不出来就是 Any,
 * Any 与任何类型兼容 —— 宁可漏检, 不误报。
 * 注: 这里的 Any 是类型系统里"推不出来"的唯一表示, 不是 OCaml 那种
 * "任意类型"的量词; 它能被写出成标注 (f(x: Any) -> Any), 写出来就是
 * "这里不检查"。
 * 标注从 ast.h 的 TypeRef 结构直接读: Definition::param_type_refs 与
 * return_ref, 以及 TypeDef::fields / variant_args。以前那两个字符串字段只留
 * 最后一个原子名 (`List(Str)` 存成 "Str"), 检查器只能对容器一律放行; 现在
 * 容器/元组/record 的元素类型都在结构里, 比对是真的按结构比。
 * 主程序的 AST 是外部传进来的; 只有一条例外: 要看被导入文件的 export 名单
 * (11.6.3), 那个信息不在主程序的 AST 里, 只能把被导入的文件读进来 lex/parse
 * 一遍。解析失败就放行 —— 真正的诊断由加载器报, 检查器不抢它的话。
 */

#include "checker.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "builtins.h"
#include "lexer.h"
#include "loader.h"
#include "parser.h"


// 编辑距离（只算插入/删除/替换，不做换位）。名字都很短，O(nm) 无所谓。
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

// 从候选里挑一个最像的。门槛按名字长度放宽一点: 短名字（x, i）差一个字母
// 就完全可能是别的东西了, 长名字差两个还能接受。
static std::string closest_name(const std::string& want,
                                const std::vector<std::string>& pool) {
  std::string best;
  int best_d = 1 << 30;
  const int limit = want.size() <= 3 ? 1 : 2;
  for (const std::string& cand : pool) {
    if (cand == want || cand.empty()) continue;
    // 前缀关系也算像: st -> Str
    if (cand.size() > want.size() &&
        cand.compare(0, want.size(), want) == 0 &&
        std::tolower((unsigned char)cand[0]) == std::tolower((unsigned char)want[0])) {
      int d = (int)(cand.size() - want.size());
      if (d < best_d) { best_d = d; best = cand; }
      continue;
    }
    int d = edit_distance(want, cand);
    if (d <= limit && d < best_d) { best_d = d; best = cand; }
  }
  return best;
}

namespace {

// ---------- 类型表示 ----------

struct Ty;
using TP = std::shared_ptr<const Ty>;

struct Ty {
  // Union: `A | B`。args 是各分支, 拍平过 (不套 Union), 去重过。
  // 它只在"两个分支都得收下"的地方产生: if / 标注里的 `|`。
  // Param: 类型声明里的类型参数 (`type Result(T) = Ok(T) | ...` 的 T)。
  // 它只在解析类型声明时出现, 由 unify/subst 换成真实类型; 漏到别处就是
  // 没实例化, 按 Any 处理 (不检查)。
  // Named 的 args 是类型实参: `Result(Int)` 是 Named{"Result", [Int]}。
  enum class K { Any, Base, List, Map, Tup, Fn, Rec, Named, Module, Union, Param } k = K::Any;
  std::string name;                            // Base / Named / Param 的名字
  std::vector<TP> args;                        // List:1 Map:2 Tup:n Fn:形参+返回 Named:实参
  std::vector<std::pair<std::string, TP>> fs;  // Rec 的字段, 保序
};

TP t_any() {
  static TP s = std::make_shared<Ty>();
  return s;
}

TP t_base(const std::string& n) {
  static std::map<std::string, TP> cache;
  auto it = cache.find(n);
  if (it != cache.end()) return it->second;
  auto t = std::make_shared<Ty>();
  t->k = Ty::K::Base;
  t->name = n;
  cache[n] = t;
  return t;
}

TP t_list(TP e) {
  auto t = std::make_shared<Ty>();
  t->k = Ty::K::List;
  t->args.push_back(std::move(e));
  return t;
}

TP t_map(TP k, TP v) {
  auto t = std::make_shared<Ty>();
  t->k = Ty::K::Map;
  t->args.push_back(std::move(k));
  t->args.push_back(std::move(v));
  return t;
}

TP t_tup(std::vector<TP> es) {
  auto t = std::make_shared<Ty>();
  t->k = Ty::K::Tup;
  t->args = std::move(es);
  return t;
}

TP t_rec(std::vector<std::pair<std::string, TP>> fs) {
  auto t = std::make_shared<Ty>();
  t->k = Ty::K::Rec;
  t->fs = std::move(fs);
  return t;
}

TP t_fn(std::vector<TP> ps, TP ret) {
  auto t = std::make_shared<Ty>();
  t->k = Ty::K::Fn;
  t->args = std::move(ps);
  t->args.push_back(std::move(ret));
  return t;
}

TP t_named(const std::string& n) {
  auto t = std::make_shared<Ty>();
  t->k = Ty::K::Named;
  t->name = n;
  return t;
}

// 带类型实参的应用型: `Result(Int)`。
TP t_applied(const std::string& n, std::vector<TP> as) {
  auto t = std::make_shared<Ty>();
  t->k = Ty::K::Named;
  t->name = n;
  t->args = std::move(as);
  return t;
}

TP t_param(const std::string& n) {
  auto t = std::make_shared<Ty>();
  t->k = Ty::K::Param;
  t->name = n;
  return t;
}

bool is_any(const TP& t);   // 定义见下面 (t_union 要先用它)

// 结构相等。union 的去重要用它 —— 共享指针相等不够: t_base 有 cache,
// t_list 没有, 同一个 List(Int) 可能是两个对象。
bool same_type(const TP& a, const TP& b) {
  if (!a || !b) return !a && !b;
  if (a->k != b->k || a->name != b->name) return false;
  if (a->args.size() != b->args.size()) return false;
  for (size_t k = 0; k < a->args.size(); ++k)
    if (!same_type(a->args[k], b->args[k])) return false;
  if (a->fs.size() != b->fs.size()) return false;
  for (size_t k = 0; k < a->fs.size(); ++k) {
    if (a->fs[k].first != b->fs[k].first) return false;
    if (!same_type(a->fs[k].second, b->fs[k].second)) return false;
  }
  return true;
}

// 联合类型。拍平 + 去重, 并且: 分支里有 Any 就退化成 Any (Any 与一切兼容,
// 留着别的分支没有信息量)。
TP t_union(const std::vector<TP>& branches) {
  auto t = std::make_shared<Ty>();
  t->k = Ty::K::Union;
  for (auto& b : branches) {
    if (is_any(b)) return t_any();
    if (!b) return t_any();
    if (b->k == Ty::K::Union) {
      for (auto& sub : b->args) {
        if (is_any(sub)) return t_any();
        bool dup = false;
        for (auto& have : t->args)
          if (same_type(have, sub)) dup = true;
        if (!dup) t->args.push_back(sub);
      }
      continue;
    }
    bool dup = false;
    for (auto& have : t->args)
      if (same_type(have, b)) dup = true;
    if (!dup) t->args.push_back(b);
  }
  if (t->args.size() == 1) return t->args[0];
  return t;
}

TP t_module() {
  static TP s = [] {
    auto t = std::make_shared<Ty>();
    t->k = Ty::K::Module;
    return t;
  }();
  return s;
}

bool is_any(const TP& t) { return !t || t->k == Ty::K::Any; }

bool is_str(const TP& t) {
  return t && t->k == Ty::K::Base && t->name == "Str";
}

bool is_num(const TP& t) {
  return t && t->k == Ty::K::Base && (t->name == "Int" || t->name == "Float");
}

std::string ty_str(const TP& t) {
  if (!t) return "Any";
  switch (t->k) {
    case Ty::K::Any: return "Any";
    case Ty::K::Base:    return t->name;
    case Ty::K::Param:   return t->name;
    case Ty::K::Named: {
      if (t->args.empty()) return t->name;
      std::string s = t->name + "(";
      for (size_t k = 0; k < t->args.size(); ++k) {
        if (k) s += ", ";
        s += ty_str(t->args[k]);
      }
      return s + ")";
    }
    case Ty::K::Module:  return "module";
    case Ty::K::Union: {
      std::string s;
      for (size_t k = 0; k < t->args.size(); ++k) {
        if (k) s += " | ";
        s += ty_str(t->args[k]);
      }
      return s;
    }
    case Ty::K::List:    return "List(" + ty_str(t->args[0]) + ")";
    case Ty::K::Map:
      return "Map(" + ty_str(t->args[0]) + ", " + ty_str(t->args[1]) + ")";
    case Ty::K::Tup: {
      std::string s = "(";
      for (size_t k = 0; k < t->args.size(); ++k) {
        if (k) s += ", ";
        s += ty_str(t->args[k]);
      }
      return s + ")";
    }
    case Ty::K::Fn: {
      std::string s = "(";
      for (size_t k = 0; k + 1 < t->args.size(); ++k) {
        if (k) s += ", ";
        s += ty_str(t->args[k]);
      }
      return s + ") -> " + ty_str(t->args.back());
    }
    case Ty::K::Rec: {
      // 和值的 record 字面量同形, 也和标注里能写的样子同形。
      std::string s = "(";
      for (size_t k = 0; k < t->fs.size(); ++k) {
        if (k) s += ", ";
        s += t->fs[k].first + ": " + ty_str(t->fs[k].second);
      }
      return s + ")";
    }
  }
  return "Any";
}

// ---------- 内建签名的文本 ----------
//
// 写法就是标注那一套: `List(T), (T) -> B -> List(B)` —— 逗号分开参数,
// `->` 之后是返回类型。只认内建表里会出现的那点语法, 不是通用解析器。
//
// 类型变量 (T / K / V / A / B / E) 不在内置名字表里, 一律按 Param 处理:
// 它的意思只是"同一个字母指同一个类型"。检查器不去推它, 比对时放行 ——
// 内建签名的用处是让 `map(xs, f)` 的结果知道自己是个 List, 而不是让
// `fold` 的参数关系变成静态错误。

static void sig_ws(const std::string& s, size_t& i) {
  while (i < s.size() && (s[i] == ' ' || s[i] == '\t')) ++i;
}

static std::string sig_word(const std::string& s, size_t& i) {
  size_t b = i;
  while (i < s.size() &&
         (std::isalnum((unsigned char)s[i]) || s[i] == '_'))
    ++i;
  return s.substr(b, i - b);
}

TP sig_atom(const std::string& s, size_t& i);

TP sig_type(const std::string& s, size_t& i) {
  std::vector<TP> bs;
  bs.push_back(sig_atom(s, i));
  for (;;) {
    sig_ws(s, i);
    if (i < s.size() && s[i] == '|') {
      ++i;
      bs.push_back(sig_atom(s, i));
    } else {
      break;
    }
  }
  return bs.size() == 1 ? bs[0] : t_union(bs);
}

// `(...)`: 先看是不是 record (`x: T`) —— 判据和值那边一样, 名字后面跟冒号。
TP sig_paren(const std::string& s, size_t& i) {
  ++i;   // (
  sig_ws(s, i);
  if (i < s.size() && s[i] == ')') {
    ++i;
    return t_tup({});
  }
  size_t j = i;
  std::string first = sig_word(s, j);
  sig_ws(s, j);
  if (!first.empty() && j < s.size() && s[j] == ':') {
    std::vector<std::pair<std::string, TP>> fs;
    i = j + 1;
    fs.emplace_back(first, sig_type(s, i));
    for (;;) {
      sig_ws(s, i);
      if (i < s.size() && s[i] == ',') {
        ++i;
        sig_ws(s, i);
        std::string n = sig_word(s, i);
        sig_ws(s, i);
        if (i < s.size() && s[i] == ':') ++i;
        fs.emplace_back(n, sig_type(s, i));
      } else {
        break;
      }
    }
    sig_ws(s, i);
    if (i < s.size() && s[i] == ')') ++i;
    return t_rec(std::move(fs));
  }
  std::vector<TP> es;
  es.push_back(sig_type(s, i));
  for (;;) {
    sig_ws(s, i);
    if (i < s.size() && s[i] == ',') {
      ++i;
      es.push_back(sig_type(s, i));
    } else {
      break;
    }
  }
  sig_ws(s, i);
  if (i < s.size() && s[i] == ')') ++i;
  return es.size() == 1 ? es[0] : t_tup(std::move(es));
}

TP sig_atom(const std::string& s, size_t& i) {
  sig_ws(s, i);
  if (i >= s.size()) return t_any();
  if (s[i] == '(') return sig_paren(s, i);
  // 'T: 标注文本里的类型参数。sig_parse 读的是标注的**渲染结果**, 所以
  // 单引号也得认。
  if (s[i] == '\'') {
    ++i;
    std::string n = sig_word(s, i);
    return n.empty() ? t_any() : t_param(n);
  }
  std::string n = sig_word(s, i);
  if (n.empty()) {
    ++i;   // 认不出的字符: 跳过, 别卡死
    return t_any();
  }
  std::vector<TP> as;
  sig_ws(s, i);
  if (i < s.size() && s[i] == '(') {
    ++i;
    sig_ws(s, i);
    if (i < s.size() && s[i] != ')') {
      as.push_back(sig_type(s, i));
      for (;;) {
        sig_ws(s, i);
        if (i < s.size() && s[i] == ',') {
          ++i;
          as.push_back(sig_type(s, i));
        } else {
          break;
        }
      }
    }
    sig_ws(s, i);
    if (i < s.size() && s[i] == ')') ++i;
    sig_ws(s, i);
    // `fn(A) -> B` 是函数类型, 不是叫 fn 的应用型
    if (n == "fn") {
      TP ret = t_any();
      if (i + 1 < s.size() && s[i] == '-' && s[i + 1] == '>') {
        i += 2;
        ret = sig_type(s, i);
      }
      return t_fn(std::move(as), ret);
    }
    if (n == "List") return t_list(as.empty() ? t_any() : as[0]);
    if (n == "Map")
      return as.size() == 2 ? t_map(as[0], as[1]) : t_map(t_any(), t_any());
    return t_applied(n, std::move(as));
  }
  if (n == "Any") return t_any();
  if (is_builtin_type_name(n)) return t_base(n);
  return t_param(n);
}

// 整条签名。返回 false 表示这条 sig 读不动 (调用方当"没标注")。
bool sig_parse(const std::string& s, std::vector<TP>& params, TP& ret) {
  params.clear();
  size_t i = 0;
  sig_ws(s, i);
  if (i >= s.size()) return false;
  // 零参数写成 `-> T`。不认的话, 上一段定义的 `f() -> Int` 记进 REPL 之后
  // 就再也调用不了 —— 签名拼出来是 "Int", 这里解析失败, 名字就被当没定义。
  if (i + 1 < s.size() && s[i] == '-' && s[i + 1] == '>') {
    i += 2;
    ret = sig_type(s, i);
    return true;
  }
  for (;;) {
    params.push_back(sig_type(s, i));
    sig_ws(s, i);
    if (i < s.size() && s[i] == ',') {
      ++i;
      continue;
    }
    break;
  }
  sig_ws(s, i);
  if (i + 1 >= s.size() || s[i] != '-' || s[i + 1] != '>') return false;
  i += 2;
  ret = sig_type(s, i);
  return true;
}

// ---------- 类型声明表 ----------
//
// 全部来自 ast.h 的 TypeDef: record 字段类型在 fields, ADT 构造器参数类型在
// variant_args。parser 填好了, 这里只做一次 TypeRef -> Ty 的翻译。

// 一个构造器: 它属于哪个 Adt, 以及带哪些参数。
//
// **同名构造器是允许的** —— 两个 ADT 都可以有 `Err`。关键是"这个 Err 属于
// 谁": 构造时按上下文选, 匹配时按被匹配值的类型选。所以这里存的是列表,
// 不是一个名字对一组参数。
struct VariantSig {
  std::string       owner;
  std::vector<TP>   args;
};

struct DeclInfo {
  std::map<std::string, std::vector<std::pair<std::string, TP>>> recs;
  std::map<std::string, std::vector<VariantSig>>                 variants;
  std::set<std::string>                                          adt_names;
  // 每个类型声明的类型参数名 (`type Result(T)` 里的 T)。下标就是它在
  // `Result(Int)` 的 args 里的位置 —— 变体参数里的 T 靠这张表反推实参。
  std::map<std::string, std::vector<std::string>>                type_params;
};

// ---------- 检查器 ----------

struct Sig {
  std::vector<TP> params;
  // 参数名。`-> t` 这种"返回类型由某个参数决定"的写法要靠它把标注里的
  // `t` 和位置对上 —— 类型本身看不出名字。
  std::vector<std::string> param_names;
  TP              ret;
  bool            has_ret = false;
  size_t          arity = 0;
  // 重载: 同名的其它签名。非空时调用要逐个试, 有一个匹配就算过 ——
  // 具体用哪个是运行时按实参类型选的(见 pick_overload)。
  std::vector<std::shared_ptr<Sig>> overloads;   // 空表示没有重载
};

struct Checker {
  std::string              file;
  std::vector<std::string> errs;

  DeclInfo decl;
  std::map<std::string, Sig> sigs;       // 已检查过的顶层函数
  std::map<std::string, TP>  top_vals;   // 顶层非函数定义
  std::set<std::string>      known;      // 已知但类型未知的全局名(内建/导入/模块)
  std::set<std::string>      all_defs;   // 本文件里的全部顶层名字
  // 其中是**函数**的那些。函数体延迟执行, 所以可以前向引用; 值不行。
  std::set<std::string>      fn_defs;
  std::set<std::string>      earlier;    // 到目前为止已经定义过的顶层名字
  std::set<std::string>      modules;     // 模块前缀或模块别名, 取字段时一律放行
  std::map<std::string, int> builtin;     // 内建函数名 -> 参数个数(-1 变参)
  // 有类型签名的内建。内建表里写了 sig 的才在这里, 其余仍然只有参数个数,
  // 返回值按 Any 处理 —— 宁可漏检, 不误报。
  std::map<std::string, Sig> builtin_sigs;
  // 类型转换名 Str / Int / Float / Bool: 双重身份。写在标注里是类型
  // (from_ref 走 is_builtin_type_name), 写在值位置是可调用值 Fn(Any) -> T。
  // 内建表里也有这四个名字 (实现见 builtins.cpp), 但内建表只说得出参数个数,
  // 说不出一律返回什么类型, 所以返回类型在这里再登记一份。
  std::map<std::string, TP> conv_ret;
  std::vector<std::map<std::string, TP>> scopes;
  bool                     name_check = true;   // 名字没解析出来就报错的开关

  // 被导入文件的可见性, 键是 import 里的别名。11.6.3 要靠它区分
  // "定义存在但没导出" 与 "根本没有这个定义"。
  struct ImportedModule {
    std::string           label;     // import 里原样写的路径
    std::set<std::string> exported;
    std::set<std::string> declared;  // 全部顶层定义名, 含未导出的
    // 导出名字的类型。函数是 t_fn, 值绑定是它的标注类型本身。
    // 没有标注的名字不在里面 —— 查不到就是 Any, 和以前一样。
    std::map<std::string, TP> types;
  };
  std::map<std::string, ImportedModule> imported;

  // --- 基础 ---
  void report(int line, const std::string& msg) {
    std::ostringstream os;
    os << file << ":" << line << ": type error: " << msg;
    errs.push_back(os.str());
  }

  const std::vector<std::pair<std::string, TP>>* rec_fields(const TP& t) {
    if (!t) return nullptr;
    if (t->k == Ty::K::Rec) return &t->fs;
    if (t->k == Ty::K::Named) {
      auto it = decl.recs.find(t->name);
      if (it != decl.recs.end()) return &it->second;
    }
    return nullptr;
  }

  const TP* rec_field(const TP& t, const std::string& f) {
    const auto* fs = rec_fields(t);
    if (!fs) return nullptr;
    for (auto& kv : *fs)
      if (kv.first == f) return &kv.second;
    return nullptr;
  }

  // 当前正在解析的类型声明自己的类型参数名。from_ref 靠它把 T 认成
  // 类型变量, 而不是"认不出来的名字, 一律 Any" —— 后者会让 Ok 的形参
  // 退化成 Any, 于是 `Ok(1)` 和 `Ok("s")` 推出来的类型没有区别,
  // 泛型标注也就没法真检查。
  const std::vector<std::string>* tparams = nullptr;
  // 正在检查的那个定义的参数名。`-> t` 里裸写的参数名要认成"依赖参数",
  // 所以 from_ref 得知道当前函数有哪些参数。
  const std::set<std::string>* fn_params = nullptr;

  bool is_tparam(const std::string& n) const {
    if (!tparams) return false;
    for (const auto& p : *tparams)
      if (p == n) return true;
    return false;
  }

  const std::vector<std::string>* params_of(const std::string& adt) const {
    auto it = decl.type_params.find(adt);
    return it == decl.type_params.end() ? nullptr : &it->second;
  }

  // 类型参数名集合。'T 是标注里唯一的变量来源, 所以两处都只认 Param。
  static void ref_vars(const TypeRefP& r, std::set<std::string>& out) {
    if (!r) return;
    if (r->k == TypeRef::K::Var) {
      out.insert(r->name);
      return;
    }
    for (const auto& a : r->args) ref_vars(a, out);
    for (const auto& f : r->fields) ref_vars(f.second, out);
    ref_vars(r->ret, out);
  }

  static void ty_vars(const TP& t, std::set<std::string>& out) {
    if (!t) return;
    if (t->k == Ty::K::Param) {
      out.insert(t->name);
      return;
    }
    for (const auto& a : t->args) ty_vars(a, out);
    for (const auto& f : t->fs) ty_vars(f.second, out);
  }

  // 形参里的类型变量对着实参绑定。只在推构造器结果的类型时用。
  void unify_one(const TP& f, const TP& a, std::map<std::string, TP>& out) {
    if (!f || !a) return;
    if (f->k == Ty::K::Param) {
      auto it = out.find(f->name);
      if (it == out.end()) {
        out[f->name] = a;
      } else if (!same_type(it->second, a)) {
        // 同一个变量绑到两个不同类型 (`Pair(T, T)` 收到 (1, "s"))。
        // 记成 Any: 这条链上没有确定的实例, 报错交给调用点的标注去报。
        it->second = t_any();
      }
      return;
    }
    if (f->k != a->k || f->args.size() != a->args.size()) return;
    for (size_t k = 0; k < f->args.size(); ++k) unify_one(f->args[k], a->args[k], out);
  }

  // 把类型变量换成实参。**没绑定的变量原样留着** —— 那表示"这里还推不出来",
  // 由调用方决定是报错还是放行, 不在这一层悄悄换成 Any。
  TP subst(const TP& t, const std::map<std::string, TP>& b) {
    if (!t) return t;
    if (t->k == Ty::K::Param) {
      auto it = b.find(t->name);
      if (it == b.end()) return t;
      // 绑定值本身可能还是变量 (lambda 的返回类型借用了形参的变量), 接着代。
      // 绑到自己就停, 否则转不出去。
      if (same_type(it->second, t)) return t;
      return subst(it->second, b);
    }
    if (t->args.empty() && t->fs.empty()) return t;
    auto n = std::make_shared<Ty>();
    n->k = t->k;
    n->name = t->name;
    for (const auto& a : t->args) n->args.push_back(subst(a, b));
    for (const auto& f : t->fs) n->fs.emplace_back(f.first, subst(f.second, b));
    return n;
  }

  // 构造器实参类型 -> 所属 Adt 的类型实参。
  //
  // `Ok(T)` 收到 Int, 意思是 T = Int, 所以 Ok(1) 的类型是 Result(Int)。
  // `Err(Str)` 里没有类型变量, 收什么都推不出 Result 的参数, 给 Any ——
  // 那是事实: Err("x") 可以是 Result(Int), 也可以是 Result(Str)。
  // compat 有三参数版本(带 why), 这里只需要"能不能收"。
  bool fits(const TP& want, const TP& got) { return compat(want, got, nullptr); }

  // 同名构造器可能有多个。选哪一条:
  //   1. 调用处有期望类型 (`want` 是 Named, 且名字就是某一条的 owner) -> 选它;
  //   2. 否则按实参类型挑第一条全兼容的;
  //   3. 都对不上就取第一条, 让后面报参数不匹配 —— 那比"没有这个构造器"有用。
  const VariantSig* pick_variant(const std::string& name,
                                 const std::vector<TP>& actuals, const TP& want) {
    auto it = decl.variants.find(name);
    if (it == decl.variants.end() || it->second.empty()) return nullptr;
    const std::vector<VariantSig>& cands = it->second;
    if (want && want->k == Ty::K::Named) {
      for (const auto& c : cands)
        if (c.owner == want->name) return &c;
    }
    for (const auto& c : cands) {
      if (c.args.size() != actuals.size()) continue;
      bool ok = true;
      for (size_t k = 0; k < actuals.size(); ++k)
        if (!fits(c.args[k], actuals[k])) { ok = false; break; }
      if (ok) return &c;
    }
    return &cands[0];
  }

  std::vector<TP> adt_args_of(const std::string& variant,
                              const std::vector<TP>& actuals, const TP& want) {
    const VariantSig* sig = pick_variant(variant, actuals, want);
    if (!sig) return {};
    const std::vector<std::string>* ps = params_of(sig->owner);
    std::vector<TP> out;
    if (ps) out.assign(ps->size(), t_any());
    std::map<std::string, TP> binds;
    for (size_t k = 0; k < sig->args.size() && k < actuals.size(); ++k)
      unify_one(sig->args[k], actuals[k], binds);
    if (ps)
      for (size_t k = 0; k < ps->size(); ++k) {
        auto b = binds.find((*ps)[k]);
        if (b != binds.end()) out[k] = b->second;
      }
    return out;
  }

  // 标注结构 -> 内部类型。
  //
  // 名字认得出来但没登记的当 Any —— 那是"标注指向别处", 不是错误。
  // 带实参的应用型保留结构: `Result(Int)` 真的带着 Int, 收 Result(Str) 会报错。
  // 写在标注里的**变体名**（`Ok(Int)`）是另一回事: 它的意思就是所属 Adt
  // 应用上这些实参, 所以换成 `Result(Int)` —— 变体的类型就是它的 Adt。
  //
  // "Any" 这个标注名走同一条窄路: 它直接映射到 Any 类型本身 (K::Any),
  // 不是 t_base("Any") —— 后者会被 compat 当成一个具体的原子类型,
  // 和谁都比不相等, 就成不了"这里不检查"。
  TP from_ref(const TypeRefP& r) {
    if (!r) return t_any();
    switch (r->k) {
      case TypeRef::K::Var:
        // 'T。单引号已经说清它是变量, 不需要看上下文 —— 这是它和裸 T
        // 的区别, 后者永远可能是某个已声明的类型名。
        return t_param(r->name);
      case TypeRef::K::Named: {
        const std::string& n = r->name;
        // `Any` 是"不检查"的标注, 直接落到 K::Any。不能走 t_base("Any"):
        // 那会造出一个具体的原子类型, 和谁都比不相等 —— 标注写 Any 反而
        // 让所有实参都报错, 正好和它的意思相反。
        if (n == "Any") return t_any();
        // 类型声明的形参名。在声明自己的作用域里它是个类型变量。
        if (is_tparam(n)) return t_param(n);
        // 函数自己的参数名, 写在返回位置上: `zero(t: Type) -> t`。它的意思
        // 是"返回类型就是这个参数拿到的类型值", 由调用处绑定。
        if (fn_params && fn_params->count(n)) return t_param(n);
        if (is_builtin_type_name(n)) return t_base(n);
        std::vector<TP> as;
        as.reserve(r->args.size());
        for (const auto& a : r->args) as.push_back(from_ref(a));
        if (n == "List")
          return t_list(as.empty() ? t_any() : as[0]);
        if (n == "Map")
          return as.size() == 2 ? t_map(as[0], as[1]) : t_map(t_any(), t_any());
        if (decl.recs.count(n) || decl.adt_names.count(n))
          return as.empty() ? t_named(n) : t_applied(n, std::move(as));
        if (const VariantSig* vs = pick_variant(n, as, nullptr))
          return t_applied(vs->owner, adt_args_of(n, as, nullptr));
        return t_any();
      }
      case TypeRef::K::List:
        if (r->args.size() != 1) return t_any();
        return t_list(from_ref(r->args[0]));
      case TypeRef::K::Map:
        if (r->args.size() != 2) return t_any();
        return t_map(from_ref(r->args[0]), from_ref(r->args[1]));
      case TypeRef::K::Tuple: {
        std::vector<TP> es;
        es.reserve(r->args.size());
        for (auto& a : r->args) es.push_back(from_ref(a));
        if (es.size() == 1) return es[0];   // (T) 就是 T, parser 一般已经压平
        return t_tup(std::move(es));
      }
      case TypeRef::K::Record: {
        std::vector<std::pair<std::string, TP>> fs;
        fs.reserve(r->fields.size());
        for (auto& f : r->fields) fs.emplace_back(f.first, from_ref(f.second));
        return t_rec(std::move(fs));
      }
      case TypeRef::K::Fn: {
        std::vector<TP> ps;
        ps.reserve(r->args.size());
        for (auto& a : r->args) ps.push_back(from_ref(a));
        return t_fn(std::move(ps), from_ref(r->ret));
      }
      case TypeRef::K::Union: {
        // 标注里的 `A | B` (parser 的 parse_type_union 已经给出结构)。
        std::vector<TP> bs;
        bs.reserve(r->args.size());
        for (auto& a : r->args) bs.push_back(from_ref(a));
        if (bs.empty()) return t_any();
        return t_union(bs);
      }
    }
    return t_any();
  }

  // want 能不能收下 got。why 非空时写入第一个具体原因。
  bool compat(const TP& want, const TP& got, std::string* why) {
    if (is_any(want) || is_any(got)) return true;
    // 没实例化的类型变量: 不知道它是什么, 一律放行。
    if (want->k == Ty::K::Param || got->k == Ty::K::Param) return true;
    if (want->k == Ty::K::Module || got->k == Ty::K::Module) return true;
    // 实参是联合: 每一支都得被收下 —— 联合值可能是任意一支, 只有全都兼容
    // 才保证运行期不出事。这条要排在"期望是联合"前面: 两边都是联合时,
    // 逐支拿去做 want 那边的"任一支"判断 (否则 Int | Str 对着 Int | Str
    // 会先拿 Int 去比整个联合, 再正确地失败)。
    if (got->k == Ty::K::Union) {
      for (auto& b : got->args) {
        std::string sub;
        if (!compat(want, b, &sub)) {
          if (why) *why = "union arm " + ty_str(b) + (sub.empty() ? std::string() : ": " + sub);
          return false;
        }
      }
      return true;
    }
    // 期望是联合: 实参符合其中任一支就算过 (标注写 `Int | Str` 就是这个意思)
    if (want->k == Ty::K::Union) {
      for (auto& b : want->args)
        if (compat(b, got, why)) return true;
      if (why)
        // 主消息里已经写了 expects X, got Y, 这里只说"哪条分支都没接住",
        // 不重复整句 —— 重复只会让错误变长而不变清楚。
        *why = "no branch of the union matched";
      return false;
    }

    switch (want->k) {
      case Ty::K::Base: {
        if (got->k == Ty::K::Base)
          return want->name == got->name ||
                 (want->name == "Float" && got->name == "Int");
        // 标注是原子类型, 实参却是容器/元组/记录/派生值。标注不再被截断,
        // 这里就没什么可"可能其实是容器"的了 —— 形状对不上就是错。
        // 外层消息里已经带了"expected X, 实际是 Y", 这里不再重复一份 why。
        return false;
      }
      case Ty::K::Named: {
        if (got->k == Ty::K::Named) {
          if (want->name != got->name) {
            if (why) *why = "expected " + want->name + ", got " + got->name;
            return false;
          }
          // 类型实参逐个比。任何一边没写全 (`Result` 对 `Result(Int)`) 时
          // 只比两边都有的位置 —— 少写的那边表示"这里不指定", 不是不匹配。
          // 不填 why: 主消息里的 `Result(Int)` / `Result(Str)` 已经说全了。
          const size_t n = std::min(want->args.size(), got->args.size());
          for (size_t k = 0; k < n; ++k)
            if (!compat(want->args[k], got->args[k], nullptr)) return false;
          return true;
        }
        if (got->k == Ty::K::Rec) {
          const auto* fs = rec_fields(want);
          if (!fs) return true;   // 字段表未知
          for (auto& f : *fs) {
            const TP* gf = rec_field(got, f.first);
            if (!gf) {
              if (why) *why = "record is missing field " + f.first;
              return false;
            }
            std::string sub;
            if (!compat(f.second, *gf, &sub)) {
              if (why) {
                *why = "field " + f.first + " " + (sub.empty() ? std::string("type mismatch")
                                                              : sub);
              }
              return false;
            }
          }
          return true;
        }
        return true;
      }
      case Ty::K::List: {
        if (got->k == Ty::K::List) return compat(want->args[0], got->args[0], why);
        if (why) *why = "expected List, got " + ty_str(got);
        return false;
      }
      case Ty::K::Map: {
        // `{}` 这种空字面量在 AST 里是空 record, 标注成 Map 时语义上就是空表。
        if (got->k == Ty::K::Rec && got->fs.empty()) return true;
        if (got->k == Ty::K::Map)
          return compat(want->args[0], got->args[0], why) &&
                 compat(want->args[1], got->args[1], why);
        if (why) *why = "expected Map, got " + ty_str(got);
        return false;
      }
      case Ty::K::Tup: {
        if (got->k != Ty::K::Tup) {
          if (why) *why = "expected a tuple, got " + ty_str(got);
          return false;
        }
        if (want->args.size() != got->args.size()) {
          if (why)
            *why = "tuple length mismatch: expected " + std::to_string(want->args.size()) +
                   ", got " + std::to_string(got->args.size());
          return false;
        }
        for (size_t k = 0; k < want->args.size(); ++k)
          if (!compat(want->args[k], got->args[k], why)) return false;
        return true;
      }
      case Ty::K::Rec: {
        // 字段表拿不到(ADT、别名类型名)就放行, 只比结构能比的部分。
        const auto* gfs = rec_fields(got);
        if (!gfs) return true;
        for (auto& f : want->fs) {
          const TP* gf = rec_field(got, f.first);
          if (!gf) {
            if (why) *why = "record is missing field " + f.first;
            return false;
          }
          std::string sub;
          if (!compat(f.second, *gf, &sub)) {
            if (why)
              *why = "field " + f.first + " expected " + ty_str(f.second) + ", got " +
                     ty_str(*gf) + (sub.empty() ? std::string() : " (" + sub + ")");
            return false;
          }
        }
        return true;
      }
      case Ty::K::Fn:
        return true;
      default:
        return true;
    }
  }

  bool compatible(const TP& want, const TP& got) { return compat(want, got, nullptr); }

  // 两个分支/元素之间的公共类型。返回 nullptr 表示"打架"。
  TP join(const TP& a, const TP& b) {
    if (is_any(a)) return b;
    if (is_any(b)) return a;
    if (a->k == Ty::K::Named || b->k == Ty::K::Named) {
      if (a->k != b->k || a->name != b->name) return t_any();
      // 同一个类型名: 逐位求公共类型, 某一支打架就退化成 Any (那个位置
      // 不知道具体是什么, 但仍然知道自己是个 Result)。
      const size_t n = std::max(a->args.size(), b->args.size());
      std::vector<TP> as;
      as.reserve(n);
      for (size_t k = 0; k < n; ++k) {
        TP x = k < a->args.size() ? a->args[k] : t_any();
        TP y = k < b->args.size() ? b->args[k] : t_any();
        TP j = join(x, y);
        as.push_back(j ? j : t_any());
      }
      return as.empty() ? t_named(a->name) : t_applied(a->name, std::move(as));
    }
    if (a->k == Ty::K::Param || b->k == Ty::K::Param) return t_any();
    if (a->k == Ty::K::Module || b->k == Ty::K::Module) return t_any();
    if (a->k == Ty::K::Base && b->k == Ty::K::Base) {
      if (a->name == b->name) return a;
      if (is_num(a) && is_num(b)) return t_base("Float");
      return nullptr;
    }
    if (a->k == Ty::K::List && b->k == Ty::K::List) {
      TP e = join(a->args[0], b->args[0]);
      return t_list(e ? e : t_any());
    }
    if (a->k == Ty::K::Map && b->k == Ty::K::Map) {
      TP ka = join(a->args[0], b->args[0]);
      TP va = join(a->args[1], b->args[1]);
      return t_map(ka ? ka : t_any(), va ? va : t_any());
    }
    if (a->k == Ty::K::Tup && b->k == Ty::K::Tup) {
      if (a->args.size() != b->args.size()) return nullptr;
      std::vector<TP> es;
      for (size_t k = 0; k < a->args.size(); ++k) {
        TP e = join(a->args[k], b->args[k]);
        if (!e) return nullptr;
        es.push_back(e);
      }
      return t_tup(std::move(es));
    }
    if (a->k == Ty::K::Rec && b->k == Ty::K::Rec) {
      if (a->fs.size() != b->fs.size()) return nullptr;
      std::vector<std::pair<std::string, TP>> fs;
      for (auto& f : a->fs) {
        const TP* bf = nullptr;
        for (auto& g : b->fs)
          if (g.first == f.first) bf = &g.second;
        if (!bf) return nullptr;
        TP e = join(f.second, *bf);
        if (!e) return nullptr;
        fs.emplace_back(f.first, e);
      }
      return t_rec(std::move(fs));
    }
    if (a->k == Ty::K::Fn && b->k == Ty::K::Fn) return t_any();
    return nullptr;
  }

  // --- 作用域 ---
  void push() { scopes.emplace_back(); }
  void pop() { scopes.pop_back(); }

  TP find_local(const std::string& n) {
    for (auto it = scopes.rbegin(); it != scopes.rend(); ++it) {
      auto f = it->find(n);
      if (f != it->end()) return f->second;
    }
    return nullptr;
  }

  void bind_pat(const Pattern& p, const TP& t, std::map<std::string, TP>& out) {
    switch (p.k) {
      case Pattern::K::Wild:
        return;
      case Pattern::K::Lit:
        return;
      case Pattern::K::Var:
        if (p.name != "_") out[p.name] = is_any(t) ? t_any() : t;
        return;
      case Pattern::K::Ctor: {
        std::vector<TP> ps;
        // 同名构造器有多条: 被匹配值如果是 `Result(Int)`, 取 owner 是 Result
        // 的那一条, 于是 `Ok(v)` 里的 v 就是 Int。不指定就取第一条 —— 分支
        // 内部的绑定变成 Any, 而 compat 对 Any 放行, 不会误报。
        const VariantSig* sig = pick_variant(p.name, {}, t);
        if (sig) {
          std::map<std::string, TP> binds;
          const std::vector<std::string>* tp = params_of(sig->owner);
          if (tp && t && t->k == Ty::K::Named && t->name == sig->owner)
            for (size_t k = 0; k < tp->size() && k < t->args.size(); ++k)
              binds[(*tp)[k]] = t->args[k];
          ps.reserve(sig->args.size());
          for (auto& a : sig->args) ps.push_back(subst(a, binds));
        }
        for (size_t k = 0; k < p.subs.size(); ++k)
          bind_pat(p.subs[k], k < ps.size() ? ps[k] : t_any(), out);
        return;
      }
      case Pattern::K::Tuple: {
        bool ok = t && t->k == Ty::K::Tup && t->args.size() == p.subs.size();
        for (size_t k = 0; k < p.subs.size(); ++k)
          bind_pat(p.subs[k], ok ? t->args[k] : t_any(), out);
        return;
      }
      case Pattern::K::Record: {
        for (auto& f : p.fields) {
          const TP* ft = rec_field(t, f.first);
          bind_pat(f.second, ft ? *ft : t_any(), out);
        }
        return;
      }
      case Pattern::K::List: {
        TP el = (t && t->k == Ty::K::List) ? t->args[0] : t_any();
        for (auto& s : p.subs) bind_pat(s, el, out);
        return;
      }
      case Pattern::K::Cons: {
        TP el = (t && t->k == Ty::K::List) ? t->args[0] : t_any();
        for (auto& s : p.subs) bind_pat(s, el, out);
        if (p.tail) bind_pat(*p.tail, (t && t->k == Ty::K::List) ? t : t_any(), out);
        return;
      }
    }
  }

  void bind_in_current(const Pattern& p, const TP& t) {
    std::map<std::string, TP> got;
    bind_pat(p, t, got);
    if (scopes.empty()) scopes.emplace_back();
    for (auto& kv : got) scopes.back()[kv.first] = kv.second;
  }

  // --- 推断 ---

  // want 是"上下文期望的类型", 只在少数几处往下传: 调用实参(按形参标注)、
  // 函数体(按返回标注)、块尾。目前唯一的用处是空列表字面量 [] 的类型 ——
  // 见 infer 里 NK::List 分支。传 nullptr 就是"没有期望"。
  TP infer(const ExprPtr& e, const TP& want = nullptr);
  TP infer_var(const ExprPtr& e);
  TP infer_call(const ExprPtr& e);
  TP infer_bin(const ExprPtr& e);
  TP infer_block(const std::shared_ptr<Block>& b, const TP& want = nullptr);
  TP infer_for(const ExprPtr& e);
  TP infer_match(const ExprPtr& e);
  TP infer_lambda(const ExprPtr& e, const TP& want = nullptr);
  TP infer_field(const ExprPtr& e);
  TP infer_record(const ExprPtr& e);
  TP infer_update(const ExprPtr& e);

  // 把被导入文件读进来, 记下 export 名单和全部顶层定义名。失败就返回, 不报错。
  void read_imported_module(const std::string& spec, const std::string& alias);
  // std.<name> 模块走这条: 文件在 stdlib_dir(), 不是相对当前文件。
  void read_std_module(const std::string& name);
  // 从一份解析结果里收集**导出名字**的类型。没有标注的不收。
  void collect_module_types(const Program& prog, ImportedModule& m);

  // 在一个名字的各条签名里, 找出**这条定义**对应的那一条。
  // 依据是参数类型的标注序列 —— 它们在一份源文件里唯一。
  const Sig* ptr_of_own_sig(const std::map<std::string, Sig>::iterator& it,
                            const Definition& d) {
    if (it == sigs.end()) return nullptr;
    std::vector<TP> want;
    for (auto& r : d.param_type_refs) want.push_back(r ? from_ref(r) : t_any());
    auto same = [&](const Sig& s) {
      if (s.params.size() != want.size()) return false;
      for (size_t k = 0; k < want.size(); ++k)
        if (ty_str(s.params[k]) != ty_str(want[k])) return false;
      return true;
    };
    if (same(it->second)) return &it->second;
    for (auto& o : it->second.overloads)
      if (o && same(*o)) return o.get();
    return &it->second;
  }

  // 定义处的类型参数检查: `T 能推出来的唯一来源是实参。
  void check_type_params(const Definition& d) {
    std::set<std::string> bound;
    for (const auto& r : d.param_type_refs) ref_vars(r, bound);
    std::set<std::string> ret;
    ref_vars(d.return_ref, ret);
    for (const std::string& v : ret) {
      if (bound.count(v)) continue;
      report(d.line, "type parameter '" + v + " of " + d.name +
                         " is not determined by any argument");
    }
  }

  // 调用点的类型参数代入。
  //
  // 'T 没有声明, 也没有地方写死它 —— 唯一的信息来源是实参。所以这里按实参
  // 把形参里的变量一个个绑上, 再用绑定替换返回类型。
  // 返回类型里还剩没绑上的变量, 说明这个调用推不出来 —— 报错, 不退回 Any。
  TP bind_call(const std::string& name, const Sig& sg, const ExprPtr& e) {
    if (!sg.ret) return t_any();
    std::set<std::string> want;
    ty_vars(sg.ret, want);
    if (want.empty()) return sg.ret;   // 没有类型参数, 走老路

    std::map<std::string, TP> binds;
    for (size_t k = 0; k < sg.params.size() && k < e->args.size(); ++k)
      unify_one(sg.params[k], infer(e->args[k], sg.params[k]), binds);
    // 类型值是**一等对象**, 所以返回类型可以写成某个参数的名字:
    //
    //     zero(t: Type) -> t = t()
    //     zero(Int)        # Int
    //
    // 参数的实参如果是类型名本身, 就把这个参数名绑到那个类型上。
    for (size_t k = 0; k < sg.param_names.size() && k < e->args.size(); ++k) {
      const ExprPtr& arg = e->args[k];
      if (!arg || arg->kind != NK::Var) continue;
      // 能当值用的类型名: 标量、容器, 加上本文件声明的 record / ADT。
      static const std::set<std::string> kTypeVals = {
          "Int", "Float", "Str", "Bool", "Nil", "List", "Map", "Tuple",
          "Range", "Type"};
      if (!kTypeVals.count(arg->s) && !decl.recs.count(arg->s) &&
          !decl.adt_names.count(arg->s))
        continue;
      binds[sg.param_names[k]] = arg->s.empty() ? t_any() : t_named(arg->s);
    }

    std::vector<std::string> missing;
    for (const std::string& v : want)
      if (!binds.count(v)) missing.push_back(v);
    if (!missing.empty()) {
      std::string list;
      for (size_t k = 0; k < missing.size(); ++k) {
        if (k) list += ", ";
        list += "'" + missing[k];
      }
      report(e->line, "call to " + name + ": cannot infer type parameter " + list +
                          " from the arguments");
      return t_any();
    }
    return subst(sg.ret, binds);
  }

  // break / continue 是**控制流**, 不是值: 它们能当语句、能当 if/match 的
  // 分支, 但不能被"用掉" —— 绑定右值、实参、容器元素、运算符操作数都不行。
  // 把这些位置堵上, `x = break` 这种就不会悄悄编过去。
  void reject_control(const ExprPtr& e, const char* what, int line) {
    if (!e) return;
    if (e->kind != NK::Break && e->kind != NK::Continue) return;
    report(line, std::string("`") +
                      (e->kind == NK::Break ? "break" : "continue") +
                      "` is control flow, not a value (cannot be used as " + what +
                      ")");
  }

  void check_args(const std::string& name, const std::vector<TP>& want, size_t arity,
                  const ExprPtr& e) {
    for (const auto& a : e->args) reject_control(a, "an argument", e->line);
    size_t got_n = e->args.size();
    if (arity != got_n)
      report(e->line, "call to " + name + ": expected " + std::to_string(arity) +
                          " arguments, got " + std::to_string(got_n));
    size_t n = std::min(arity, got_n);
    for (size_t k = 0; k < n; ++k) {
      TP          got = infer(e->args[k], want[k]);
      std::string why;
      if (!compat(want[k], got, &why)) {
        std::ostringstream os;
        os << "call to " << name << ": argument " << (k + 1) << " expects "
           << ty_str(want[k]) << ", got " << ty_str(got);
        if (!why.empty()) os << " (" << why << ")";
        report(e->line, os.str());
      }
    }
  }

  void check_fn(const Definition& d) {
    scopes.clear();
    push();
    // 参数重名: 后一个静默盖掉前一个, 调用方传两个值只有一个能读到。
    // 这几乎一定是笔误(写 `f(x, x)` 想要的是两个不同的参数名)。
    std::map<std::string, size_t> pseen;
    for (size_t k = 0; k < d.params.size(); ++k) {
      auto it = pseen.find(d.params[k]);
      if (it != pseen.end()) {
        report(d.line, "duplicate parameter `" + d.params[k] + "` in " + d.name +
                           " (parameter " + std::to_string(it->second + 1) +
                           " and " + std::to_string(k + 1) + ")");
      } else {
        pseen[d.params[k]] = k;
      }
      TP pt = k < d.param_type_refs.size() ? from_ref(d.param_type_refs[k]) : t_any();
      scopes.back()[d.params[k]] = pt;
    }
    auto it = sigs.find(d.name);
    // 重载: 找**这一条**定义对应的签名。用 sigs[name] 那个(重载集的头)会拿
    // 别的重载的返回类型来检查这条的体 —— 第二个 `g(a,b) -> Str` 会被按
    // 第一个的 `-> Int` 判错。
    const Sig* self = ptr_of_own_sig(it, d);
    bool has_ret = self && self->has_ret;
    // 返回标注同时是体的期望类型: 体是 [] 时才知道要 List(T)。
    TP got = infer(d.body, has_ret ? self->ret : nullptr);
    if (has_ret) {
      const TP& want = self->ret;
      std::string why;
      if (!compat(want, got, &why)) {
        std::ostringstream os;
        os << "function " << d.name << " declares return type " << ty_str(want)
           << ", body returns " << ty_str(got);
        if (!why.empty()) os << " (" << why << ")";
        report(d.line, os.str());
      }
    }
    scopes.clear();
  }

  void run(const Program& prog);
  void build_decl(const Program& prog, DeclInfo& out);
  /// 把外层已知的签名先登记好, 后面的本地定义可以按它们检查调用。
  void seed_outer(const std::map<std::string, OuterSig>* outer);
};

void Checker::read_imported_module(const std::string& spec, const std::string& alias) {
  namespace fs = std::filesystem;

  fs::path p = fs::path(spec);
  if (p.is_relative()) p = fs::path(file).parent_path() / p;
  if (!p.has_extension()) p += ".vela";

  std::ifstream in(p, std::ios::binary);
  if (!in) return;
  std::ostringstream buf;
  buf << in.rdbuf();

  // 模块自己的语法错误/读不出来的情况留给加载器, 这里只当"什么也不知道"。
  Program prog;
  try {
    prog = parse(lex(buf.str(), p.string()), p.string());
  } catch (const std::exception&) {
    return;
  }

  ImportedModule m;
  m.label = spec;
  for (size_t k = 0; k < prog.exports.size(); ++k) m.exported.insert(prog.exports[k]);
  for (size_t k = 0; k < prog.defs.size(); ++k) m.declared.insert(prog.defs[k].name);
  collect_module_types(prog, m);
  imported[alias] = std::move(m);
}

void Checker::collect_module_types(const Program& prog, ImportedModule& m) {
  // 用**这个文件自己的**类型声明解析它的标注。否则模块里 `Ok(Str)` 会因为
  // 当前文件没声明 Ok 退化成 Any, 跨模块的 Result 就白写了。
  DeclInfo saved = std::move(decl);
  decl = DeclInfo{};
  build_decl(prog, decl);
  // **不**把这些声明并进当前文件: 用户的 `Err` 可能是他自己 ADT 的构造子,
  // 并进来就会让 `Err(Empty)` 撞上标准库的 `Err(Str)` —— 那是误报, 比漏检
  // 糟得多。签名里带上 `Result(...)` 已经够让调用方标注的 `Result` 对上了。

  std::set<std::string> seen;
  for (const Definition& d : prog.defs) {
    if (!m.exported.count(d.name)) continue;
    // 同名重载 (`math.floor` 有 Int 和 Float 两份) 挑不出"那一个"签名:
    // 具体用哪份要按实参定, 而模块边界上只传得回一棵类型树。整个名字退回
    // Any, 调用处不检查 —— 报错宁缺毋滥。
    if (!seen.insert(d.name).second) {
      m.types.erase(d.name);
      continue;
    }
    if (d.is_fn) {
      std::vector<TP> ps;
      ps.reserve(d.param_type_refs.size());
      for (const auto& r : d.param_type_refs) ps.push_back(from_ref(r));
      m.types[d.name] = t_fn(std::move(ps), from_ref(d.return_ref));
    } else if (d.return_ref) {
      // 别名绑定 `take: (List(T), Int) -> List(T) = __builtins...`,
      // 标注已经就是那个函数类型, 原样收下。
      m.types[d.name] = from_ref(d.return_ref);
    }
  }
  decl = std::move(saved);
}

void Checker::read_std_module(const std::string& name) {
  namespace fs = std::filesystem;
  // stdlib_dir() 给的是 lib/ —— 里面放 std/list.vela, 和加载器同一个约定。
  fs::path p = fs::path(stdlib_dir()) / "std" / (name + ".vela");

  std::ifstream in(p, std::ios::binary);
  if (!in) return;
  std::ostringstream buf;
  buf << in.rdbuf();

  Program prog;
  try {
    prog = parse(lex(buf.str(), p.string()), p.string());
  } catch (const std::exception&) {
    return;
  }

  ImportedModule m;
  m.label = "std." + name;
  for (const std::string& e : prog.exports) m.exported.insert(e);
  for (const Definition& d : prog.defs) m.declared.insert(d.name);
  collect_module_types(prog, m);
  imported[name] = std::move(m);
}

TP Checker::infer_var(const ExprPtr& e) {
  const std::string& n = e->s;
  TP local = find_local(n);
  if (local) return local;
  auto s = sigs.find(n);
  if (s != sigs.end()) {
    std::vector<TP> ps = s->second.params;
    return t_fn(std::move(ps), s->second.ret);
  }
  auto v = top_vals.find(n);
  if (v != top_vals.end()) return v->second;
  auto cv = conv_ret.find(n);
  if (cv != conv_ret.end()) return t_fn(std::vector<TP>{t_any()}, cv->second);
  if (modules.count(n)) return t_module();
  if (const VariantSig* vs = pick_variant(n, {}, nullptr)) return t_named(vs->owner);
  // 内建的签名: 写在值位置时它就是那个函数类型。
  auto bs = builtin_sigs.find(n);
  if (bs != builtin_sigs.end()) return t_fn(bs->second.params, bs->second.ret);
  if (known.count(n) || builtin.count(n)) {
    // 后面才定义的名字: **函数**可以前向引用(体是延迟执行的, 调用时名字早就在
    // 环境里了), **值**不行(定义那一刻就要算出来, 那时它还没有)。
    if (name_check && all_defs.count(n) && !earlier.count(n) && !fn_defs.count(n))
      report(e->line, "used before its definition: " + n +
                      " (only functions may be used before they are defined)");
    return t_any();
  }
  // 运行时对任何大写开头的未绑定名字都会造一个 ADT 值, 所以不算未定义。
  if (!n.empty() && std::isupper(static_cast<unsigned char>(n[0]))) return t_any();
  if (name_check) {
    // 像 GCC 那样给一句"你要找的是不是这个"。候选是当前可见的全部名字:
    // 顶层定义、内建、类型变体 —— 用户通常就是拼错了一个字母。
    std::vector<std::string> pool;
    pool.reserve(known.size() + builtin.size() + all_defs.size() + decl.variants.size());
    for (auto& s : known) pool.push_back(s);
    for (auto& kv : builtin) pool.push_back(kv.first);
    for (auto& s : all_defs) pool.push_back(s);
    for (auto& kv : decl.variants) pool.push_back(kv.first);
    std::string hint = closest_name(n, pool);
    if (!hint.empty())
      report(e->line, "undefined name: " + n + " (did you mean `" + hint + "`?)");
    else
      report(e->line, "undefined name: " + n);
  }
  return t_any();
}

TP Checker::infer_call(const ExprPtr& e) {  if (e->lhs && e->lhs->kind == NK::Var) {
    const std::string& n = e->lhs->s;
    if (!find_local(n)) {
      auto s = sigs.find(n);
      if (s != sigs.end()) {
        if (s->second.overloads.empty() || e->args.empty()) {
          check_args(n, s->second.params, s->second.arity, e);
          return bind_call(n, s->second, e);
        }
        // 重载: 先看有没有一个签名能原样接受。有就不报 —— 具体选哪个是
        // 运行时的事, 这里只负责不误报。
        std::vector<TP> got;
        for (auto& a : e->args) got.push_back(infer(a, nullptr));
        std::vector<Sig*> all{&s->second};
        for (auto& o : s->second.overloads) all.push_back(o.get());
        for (Sig* sg : all) {
          if (sg->arity != got.size()) continue;
          bool ok = true;
          for (size_t k = 0; k < got.size(); ++k) {
            std::string why;
            if (!compat(sg->params[k], got[k], &why)) { ok = false; break; }
          }
          if (ok) return bind_call(n, *sg, e);
        }
        // 一个都不匹配: 报第一条签名, 让人有东西可看
        check_args(n, s->second.params, s->second.arity, e);
        return s->second.ret;
      }
      if (decl.variants.count(n)) {
        // 构造器的结果类型带着类型实参: Ok(1) 是 Result(Int), Err("x") 是
        // Result(Any) —— 后者推不出参数, 那本来就有多种可能。
        std::vector<TP> actuals;
        actuals.reserve(e->args.size());
        for (auto& a : e->args) actuals.push_back(infer(a, nullptr));
        // 同名构造器按上下文选一条 (见 pick_variant)。
        const VariantSig* sig = pick_variant(n, actuals, nullptr);
        // 形参里的类型变量按实参实例化后再比, 这样 Pair(T, T) 收到 (1, 2)
        // 不会因为 T 还没定就报错。
        std::map<std::string, TP> binds;
        for (size_t k = 0; k < sig->args.size() && k < actuals.size(); ++k)
          unify_one(sig->args[k], actuals[k], binds);
        std::vector<TP> formals;
        formals.reserve(sig->args.size());
        for (auto& f : sig->args) formals.push_back(subst(f, binds));
        check_args(n, formals, formals.size(), e);
        return t_applied(sig->owner, adt_args_of(n, actuals, nullptr));
      }
      auto cv = conv_ret.find(n);
      if (cv != conv_ret.end()) {
        // 类型值是**一等对象**: `Int` 本身是个值, 所以 `Int()` 是合法的
        // 零参数调用, 得到这个类型的零值。一个参数时才是转换。
        if (e->args.empty()) return t_base(n);
        if (e->args.size() != 1)
          report(e->line, "call to " + n + ": expected 1 arguments, got " +
                              std::to_string(e->args.size()));
        for (auto& a : e->args) infer(a);
        return cv->second;
      }
      auto bsig = builtin_sigs.find(n);
      if (bsig != builtin_sigs.end()) {
        check_args(n, bsig->second.params, bsig->second.arity, e);
        return bsig->second.ret;
      }
      auto bi = builtin.find(n);
      if (bi != builtin.end()) {
        if (bi->second >= 0 && static_cast<size_t>(bi->second) != e->args.size()) {
          report(e->line, "builtin " + n + ": expected " +
                              std::to_string(bi->second) + " arguments, got " +
                              std::to_string(e->args.size()) + " args");
        }
        for (auto& a : e->args) infer(a);
        return t_any();
      }
      if (all_defs.count(n) && !earlier.count(n)) {
        infer_var(e->lhs);   // 定义之前引用, 在这里报一次
        for (auto& a : e->args) infer(a);
        return t_any();
      }
      if (known.count(n) || modules.count(n)) {
        for (auto& a : e->args) infer(a);
        return t_any();
      }
      if (!n.empty() && std::isupper(static_cast<unsigned char>(n[0]))) {
        for (auto& a : e->args) infer(a);
        return t_any();
      }
      // 未知名字: 走 infer_var 报一次错, 再推实参
      infer_var(e->lhs);
      for (auto& a : e->args) infer(a);
      return t_any();
    }
  }
  TP ft = infer(e->lhs);
  // `m.get(x, d)` / `list.map(xs, f)` 这类: 被调值有了类型就用它检查实参。
  // 签名来自模块文件里的标注 (见 collect_module_types) 或记录字段的类型。
  if (ft && ft->k == Ty::K::Fn && ft->args.size() == e->args.size() + 1) {
    std::vector<TP> ps(ft->args.begin(), ft->args.end() - 1);
    std::string label = "call";
    if (e->lhs && e->lhs->kind == NK::Field && e->lhs->lhs && !e->lhs->lhs->s.empty())
      label = e->lhs->lhs->s + "." + e->lhs->s;
    check_args(label, ps, ps.size(), e);
    // `list.take` 这类被导入的函数也带着 `T, 照样按实参代一次。模块签名
    // 未必逐条都写全, 所以这里代不出来就退回 Any, 不报错。
    TP ret = ft->args.back();
    std::set<std::string> want;
    ty_vars(ret, want);
    if (want.empty()) return ret;
    std::map<std::string, TP> binds;
    for (size_t k = 0; k < ps.size() && k < e->args.size(); ++k) {
      // 形参先用**已经绑定的**变量替换一遍再当 hint: `list.map(xs, f)` 里
      // x 的类型来自前一个参数, 不先代入就推不出来, lambda 的体也跟着瞎。
      TP formal = subst(ps[k], binds);
      TP actual = infer(e->args[k], formal);
      unify_one(formal, actual, binds);
    }
    TP out = subst(ret, binds);
    // 还剩下没绑的: 模块签名未必条条写全, 退回 Any, 不报错。
    std::set<std::string> left;
    ty_vars(out, left);
    return left.empty() ? out : t_any();
  }
  for (auto& a : e->args) infer(a);
  return t_any();
}

TP Checker::infer_bin(const ExprPtr& e) {
  reject_control(e->lhs, "an operand", e->line);
  reject_control(e->rhs, "an operand", e->line);
  TP l = infer(e->lhs);
  TP r = infer(e->rhs);
  const std::string& op = e->s;
  static const std::set<std::string> cmp = {"==", "!=", "<", "<=", ">", ">="};
  if (op == "&&" || op == "||") return t_base("Bool");
  if (cmp.count(op)) return t_base("Bool");
  if (op == "+" && (is_str(l) || is_str(r))) return t_base("Str");
  if (is_any(l) || is_any(r)) return t_any();
  if (is_num(l) && is_num(r)) {
    if (l->name == "Float" || r->name == "Float") return t_base("Float");
    return t_base("Int");
  }
  return t_any();
}

TP Checker::infer_block(const std::shared_ptr<Block>& b, const TP& want) {
  if (!b) return t_base("Nil");
  push();
  for (auto& bi : b->binds) {
    // 块里的裸表达式是语句位置 (break/continue 合法); 有模式的才是"取值"。
    if (bi.pat.k != Pattern::K::Wild) reject_control(bi.ex, "a binding value", bi.ex->line);
    TP t = infer(bi.ex);
    bind_in_current(bi.pat, t);
  }
  TP t = b->tail ? infer(b->tail, want) : t_base("Nil");
  pop();
  return t;
}

TP Checker::infer_lambda(const ExprPtr& e, const TP& want) {
  // 形参类型从上下文来。没有上下文时是 Any —— lambda 自己不带标注, 唯一的
  // 信息来源是"这个函数值要交给谁"。`list.map(xs, fn(x) = x * 2)` 里的 x 是
  // Int, 靠的就是 `list.map` 的标注把这个位置说清楚了。
  const bool hint =
      want && want->k == Ty::K::Fn && want->args.size() == e->params.size() + 1;
  push();
  for (size_t k = 0; k < e->params.size(); ++k)
    scopes.back()[e->params[k]] = hint ? want->args[k] : t_any();
  TP ret = infer_block(e->body, hint ? want->args.back() : nullptr);
  pop();
  std::vector<TP> ps;
  ps.reserve(e->params.size());
  for (size_t k = 0; k < e->params.size(); ++k)
    ps.push_back(hint ? want->args[k] : t_any());
  return t_fn(std::move(ps), ret);
}

TP Checker::infer_for(const ExprPtr& e) {
  push();
  bool fold = false;
  for (auto& c : e->clauses) {
    TP src = infer(c.src);
    TP elem = t_any();
    if (c.is_from) {
      fold = true;
      elem = src;
    } else if (src && src->k == Ty::K::List) {
      elem = src->args[0];
    }
    bind_in_current(c.pat, elem);
    if (c.guard) infer(c.guard);
  }
  TP body = infer(e->third);
  pop();
  if (fold) return body;
  return t_list(body);
}

TP Checker::infer_match(const ExprPtr& e) {
  TP scrut = infer(e->lhs);
  push();
  TP acc = nullptr;
  for (size_t ai = 0; ai < e->arms.size(); ++ai) {
    const MatchArm& arm = e->arms[ai];
    // 分支按顺序试匹配。`_`(和变量模式)能匹配任何值, 所以它后面还有分支的话,
    // 那些分支**永远不可达** —— 这几乎一定是把 `_` 写在了前面, 报出来而不是
    // 让人对着"为什么这个分支不生效"发呆。
    if (ai + 1 < e->arms.size() &&
        (arm.pat.k == Pattern::K::Wild || arm.pat.k == Pattern::K::Var) &&
        !arm.guard) {
      report(arm.body ? arm.body->line : e->line,
             "unreachable match arm: `" +
             std::string(arm.pat.k == Pattern::K::Wild ? "_" : arm.pat.name) +
             "` matches everything, so the " +
             std::to_string(e->arms.size() - ai - 1) +
             " arm(s) after it can never run (put it last)");
    }
    push();
    bind_in_current(arm.pat, scrut);
    if (arm.guard) infer(arm.guard);
    TP bt = infer(arm.body);
    pop();
    if (!acc) {
      acc = bt;
      continue;
    }
    // 分支类型不同是合法的, 结果是联合类型 —— 和 `if` 一致。以前这里报错,
    // 于是 `Ok(x) => [1]` 配 `Err(e) => Nil` 写不出来, 而同样的两支写成 if
    // 却没事, 那个不对称没有道理。
    TP j = join(acc, bt);
    acc = j ? j : t_union({acc, bt});
  }
  pop();
  return acc ? acc : t_any();
}

TP Checker::infer_field(const ExprPtr& e) {
  // 11.6.3 未导出的顶层定义不得被其他模块引用。别名取值走静态检查:
  // 只有"定义存在但没 export"才报, 别名下的未知字段照旧留给运行期。
  if (e->lhs && e->lhs->kind == NK::Var && !find_local(e->lhs->s) &&
      !all_defs.count(e->lhs->s)) {
    auto it = imported.find(e->lhs->s);
    if (it != imported.end() && !it->second.exported.count(e->s) &&
        it->second.declared.count(e->s)) {
      report(e->line, "cannot reference unexported definition '" + e->s + "' of module '" +
                          it->second.label + "'");
      return t_any();
    }
  }
  TP base = infer(e->lhs);
  if (base && base->k == Ty::K::Module) {
    // `list.map` 这种取值: 模块文件里写了标注的, 这里就说得出来。
    if (e->lhs && e->lhs->kind == NK::Var) {
      auto it = imported.find(e->lhs->s);
      if (it != imported.end()) {
        auto t = it->second.types.find(e->s);
        if (t != it->second.types.end()) return t->second;
      }
    }
    return t_any();
  }
  if (!base) return t_any();
  if (base->k == Ty::K::Any) return t_any();
  if (base->k == Ty::K::Rec || base->k == Ty::K::Named) {
    const TP* f = rec_field(base, e->s);
    if (f) return *f;
    const auto* fs = rec_fields(base);
    if (fs) {
      report(e->line, "record has no field " + e->s + " (only " + ty_str(base) + ")");
      return t_any();
    }
    return t_any();
  }
  return t_any();
}

TP Checker::infer_record(const ExprPtr& e) {
  std::vector<std::pair<std::string, TP>> fs;
  for (auto& f : e->fields) fs.emplace_back(f.first, infer(f.second));
  return t_rec(std::move(fs));
}

TP Checker::infer_update(const ExprPtr& e) {
  TP base = infer(e->lhs);
  std::vector<std::pair<std::string, TP>> fs;
  for (auto& f : e->fields) fs.emplace_back(f.first, infer(f.second));
  if (base && base->k == Ty::K::Rec) {
    std::vector<std::pair<std::string, TP>> out = base->fs;
    for (auto& f : fs) {
      bool hit = false;
      for (auto& kv : out) {
        if (kv.first == f.first) {
          kv.second = f.second;
          hit = true;
        }
      }
      if (!hit) out.push_back(f);
    }
    return t_rec(std::move(out));
  }
  if (base && base->k == Ty::K::Named) {
    for (auto& f : fs) {
      const auto* all = rec_fields(base);
      if (all && !rec_field(base, f.first))
        report(e->line, "record " + base->name + " no field " + f.first);
    }
    return base;
  }
  return t_any();
}

TP Checker::infer(const ExprPtr& e, const TP& want) {
  if (!e) return t_base("Nil");
  switch (e->kind) {
    case NK::Nil:   return t_base("Nil");
    case NK::Int:   return t_base("Int");
    case NK::Float: return t_base("Float");
    case NK::Str:   return t_base("Str");
    case NK::Bool:  return t_base("Bool");
    case NK::Var:   return infer_var(e);
    case NK::Call:  return infer_call(e);
    case NK::Bin:   return infer_bin(e);
    case NK::Un: {
      TP t = infer(e->lhs);
      if (e->s == "!") return t_base("Bool");
      return is_num(t) ? t : t_any();
    }
    case NK::Lambda: return infer_lambda(e, want);
    case NK::Match:  return infer_match(e);
    case NK::For:    return infer_for(e);
    case NK::If: {
      infer(e->lhs);
      TP a = e->rhs ? infer(e->rhs) : t_base("Nil");
      TP b = e->third ? infer(e->third) : t_base("Nil");
      // 能合并的合并 (Int/Float 推 Float, 同类型就是它本身), 合不了就是
      // 联合类型: `if c then 1 else "s"` 的类型是 Int | Str, 不是错误。
      // 缺 else 时 parser 补的是 Nil, 所以 `if c then 1` 就是 Int | Nil ——
      // Nil 不特殊, 走同一条路。
      TP j = join(a, b);
      if (j) return j;
      return t_union(std::vector<TP>{a, b});
    }
    case NK::List: {
      // 空字面量 [] 的类型由上下文决定: 期望是 List(T) 就给它 List(T),
      // 没有上下文才是 List(Any)。这是给"空列表能传给 f(xs: List(Int))"
      // 开的唯一口子 —— 不做一般的 List(Any) -> List(T) 子类型规则,
      // 所以 [1, "a"] 这种还是按原来的规则 join 成 List(Any)。
      if (e->args.empty() && want && want->k == Ty::K::List) return want;
      TP el = nullptr;
      for (auto& x : e->args) {
        reject_control(x, "a list element", e->line);
        TP t = infer(x);
        if (!el) {
          el = t;
          continue;
        }
        // 混合列表: 推不出公共类型就统一成 Any, 不报错(见报告)。
        TP j = join(el, t);
        el = j ? j : t_any();
        if (is_any(el)) break;
      }
      return t_list(el ? el : t_any());
    }
    // extern "path": 值是个函数, 类型就是这条定义自己的签名。签名由
    // sigs 里那条记录给出, 这里只需要说"它是个函数"。
    case NK::Extern:
      return t_any();
    case NK::RangeObj: {
      infer(e->lhs);
      infer(e->rhs);
      return t_named("Range");
    }
    case NK::Range: {
      TP l = infer(e->lhs);
      TP r = infer(e->rhs);
      if (is_any(l) || is_any(r)) return t_list(t_any());
      if (l->k == Ty::K::Base && r->k == Ty::K::Base && is_num(l) && is_num(r))
        return t_list(t_base("Int"));
      return t_list(t_any());
    }
    case NK::Tuple: {
      std::vector<TP> es;
      es.reserve(e->args.size());
      for (auto& x : e->args) es.push_back(infer(x));
      return t_tup(std::move(es));
    }
    // { k: v } 是 Map, 键是运行期的值, 所以键的类型不参与推断 —— 只推值,
    // 键统一按 Any。空字面量 {} 就是一个空 Map, 类型 Map(Any, Any)。
    // 以前这里没有分支, 落到函数末尾的 `return t_any()`, 于是
    // `m = {"a": 1}` 之后 `m["a"] + 1` 拿不到 Int; 现在至少元素类型是对的。
    case NK::MapLit: {
      TP vs = nullptr;
      for (size_t k = 0; k + 1 < e->args.size(); k += 2) {
        reject_control(e->args[k], "a map key", e->line);
        reject_control(e->args[k + 1], "a map value", e->line);
        infer(e->args[k]);                       // 键: 只检查, 不参与 join
        TP t  = infer(e->args[k + 1]);
        TP jj = vs ? join(vs, t) : t;
        vs = jj ? jj : t_any();
        if (is_any(vs)) break;
      }
      return t_map(t_any(), vs ? vs : t_any());
    }
    case NK::Record: return infer_record(e);
    case NK::Update: return infer_update(e);
    case NK::Field:  return infer_field(e);
    case NK::Index: {
      TP base = infer(e->lhs);
      infer(e->rhs);
      if (base && base->k == Ty::K::List) return base->args[0];
      if (base && base->k == Ty::K::Map) return base->args[1];
      return t_any();
    }
    case NK::BlockLit: return infer_block(e->body, want);
    // 这三个节点 (While / TypeOf / Assign) 的检查语义由 lead 接管;
    // 这里只是占位, 让 -Wswitch 闭嘴并且不崩。别当定论。
    case NK::Try: {
      // `e?` 的值是 e 里包着的那个: Result(T) 给 T, 别的给 Any。
      TP inner = infer(e->lhs, want);
      if (inner && inner->k == Ty::K::Named && !inner->args.empty())
        return inner->args[0];
      return t_any();
    }
    // break / continue 不产生值。给 Any: 它和另一支 join 时被吸收
    // (`if c then break else x` 得到 x 的类型), 作为语句时也不用收。
    // 交出时间片是语句, 值位置上是 Nil —— 和 `if` 的两支合并不打架。
    case NK::Yield:
      return t_base("Nil");
    case NK::Break:
    case NK::Continue:
    case NK::While:
    case NK::TypeOf:
    case NK::Assign:
      return t_any();
  }
  return t_any();
}

void Checker::seed_outer(const std::map<std::string, OuterSig>* outer) {
  if (!outer) return;
  for (const auto& kv : *outer) {
    if (kv.first.empty()) continue;
    if (kv.second.is_module) {
      // 之前某段 import 过的模块: 当模块处理, 取成员一律放行。
      modules.insert(kv.first);
      known.insert(kv.first);
      continue;
    }
    if (!kv.second.is_fn) {
      // 值: 只知道名字。`x + 1` 里 x 是 Any, 不检查, 但也不报未定义。
      known.insert(kv.first);
      earlier.insert(kv.first);
      continue;
    }
    // 标注文本拼回一条签名, 用和内建表同一套解析器。变量 (`T) 认得出,
    // 认不出的名字按 Any —— 和写在一份文件里的行为一致。
    std::string sig;
    for (size_t k = 0; k < kv.second.params.size(); ++k) {
      if (k) sig += ", ";
      sig += kv.second.params[k].empty() ? std::string("Any") : kv.second.params[k];
    }
    // 无条件加箭头: 零参数就是 `-> T` (见 sig_parse)。
    sig += " -> ";
    sig += kv.second.ret.empty() ? std::string("Any") : kv.second.ret;

    Sig sg;
    TP  ret;
    if (!sig_parse(sig, sg.params, ret)) continue;
    sg.arity = sg.params.size();
    sg.ret = ret;
    sg.has_ret = true;
    sg.param_names = kv.second.param_names;
    sigs[kv.first] = std::move(sg);
    known.insert(kv.first);
    earlier.insert(kv.first);
    fn_defs.insert(kv.first);
  }
}

// 类型声明建表。两趟: 先把名字登记上(前向引用的 record/ADT 才能在
// from_ref 里被认成 Named), 再填字段和构造器参数的真实类型。
//
// 抽出来是因为它要跑两次 —— 一次给正在检查的文件, 一次给"被导入的模块"。
// 后者不跑的话, `fs.read_file` 签名里的 `Ok(Str)` 会因为当前文件没声明 Ok
// 而退化成 Any, 跨模块的 Result 就永远对不上。
void Checker::build_decl(const Program& prog, DeclInfo& out) {
  for (const auto& t : prog.types) {
    out.type_params[t.name] = t.params;
    if (t.is_record) {
      out.recs.emplace(t.name, std::vector<std::pair<std::string, TP>>{});
    } else {
      out.adt_names.insert(t.name);
      for (const auto& v : t.variants) out.variants.emplace(v, std::vector<VariantSig>{});
    }
  }
  for (const auto& t : prog.types) {
    // 声明体里的 'T 是类型变量, 不是"认不出来的名字"。
    tparams = t.params.empty() ? nullptr : &out.type_params[t.name];
    if (t.is_record) {
      std::vector<std::pair<std::string, TP>> fs;
      fs.reserve(t.fields.size());
      for (const auto& f : t.fields) fs.emplace_back(f.first, from_ref(f.second));
      out.recs[t.name] = std::move(fs);
      continue;
    }
    for (size_t k = 0; k < t.variants.size(); ++k) {
      std::vector<TP> as;
      if (k < t.variant_args.size()) {
        as.reserve(t.variant_args[k].size());
        for (const auto& a : t.variant_args[k]) as.push_back(from_ref(a));
      }
      VariantSig sig;
      sig.owner = t.name;
      sig.args = std::move(as);
      // 同名不覆盖: 追加。谁被选中由上下文决定, 见 pick_variant。
      out.variants[t.variants[k]].push_back(std::move(sig));
    }
  }
  tparams = nullptr;
}

void Checker::run(const Program& prog) {
  // 内建表: 名字、参数个数, 以及表里写了的那部分类型签名
  for (auto& b : builtin_table()) {
    builtin[b.name] = b.arity;
    if (!b.sig) continue;
    std::vector<TP> ps;
    TP              ret;
    if (!sig_parse(b.sig, ps, ret)) continue;   // 写坏了就当没标注
    Sig sg;
    sg.params = std::move(ps);
    sg.arity = sg.params.size();
    sg.ret = ret;
    sg.has_ret = true;
    builtin_sigs[b.name] = std::move(sg);
  }
  for (auto& b : builtin_table())
    if (std::string(b.name).find('.') == std::string::npos) known.insert(b.name);
  // 类型转换名的返回类型。名字本身已经是内建 (builtins.cpp 的表里), 这里
  // 补的是"调用之后是什么类型"—— 内建表没这个信息。
  conv_ret["Str"]   = t_base("Str");
  conv_ret["Int"]   = t_base("Int");
  conv_ret["Float"] = t_base("Float");
  conv_ret["Bool"]  = t_base("Bool");

  // __builtins: 内建的嵌套 record, 标准库的 .vela 文件用它认领实体。
  // 类型是 Any —— 检查器不跟踪它的字段, 用到时按未知处理(不误报)。
  known.insert("__builtins");

  // 模块前缀: std.xxx 导入后既能点名也能带前缀取值。
  // 前缀集合是内建表名字的函数, 不再手维护一份 —— 加一个 std.newmod.xxx
  // 内建, 这里自动认得。
  for (auto& b : builtin_table()) {
    std::string name = b.name;
    size_t dot = name.find('.');
    if (dot != std::string::npos) modules.insert(name.substr(0, dot));
  }

  for (auto& imp : prog.imports) {
    if (is_std_module(imp.module)) {
      std::string name = strip_std_prefix(imp.module);
      modules.insert(name);
      // 读一遍模块文件, 把导出名字上的标注收进来。读不到就是没有 ——
      // 加载器会替它报错, 检查器不抢这句话。
      read_std_module(name);
      for (auto& n : imp.names) known.insert(n);
      continue;
    }
    if (!imp.alias.empty()) {
      modules.insert(imp.alias);
      read_imported_module(imp.module, imp.alias);   // 11.6.3 的可视性来自这里
      for (auto& n : imp.names) known.insert(n);
      continue;
    }
    for (auto& n : imp.names) known.insert(n);
    // 平铺导入别的文件: 导出名不在 AST 里, 名字检查只能整体关掉
    if (imp.names.empty()) name_check = false;
  }

  build_decl(prog, decl);

  // 同名定义: **允许**, 它是重载。
  //
  // 分派在运行时做(见 pick_overload): 按实参类型和形参类型标注选最匹配的
  // 那个。所以这里只保留一条检查 —— 同一个名字出现两个**签名完全相同**的
  // 定义, 那是真的重复(编译出来两份一样的, 调用时必然二义)。
  std::map<std::string, std::pair<int, std::string>> seen;   // 名字 -> (行, 签名)
  for (auto& d : prog.defs) {
    if (d.is_expr_stmt) continue;   // 顶层裸表达式不绑名字, 不参与重名检查
    if (!d.is_fn) {
      if (seen.count(d.name))
        report(d.line, "duplicate definition: " + d.name + " (first defined on line " +
                           std::to_string(seen[d.name].first) + ")");
      else
        seen[d.name] = {d.line, ""};
      continue;
    }
    std::string sig;
    for (const std::string& t : d.param_types) sig += (t.empty() ? "Any" : t) + ",";
    auto it = seen.find(d.name);
    if (it != seen.end() && it->second.second == sig) {
      report(d.line, "duplicate definition: " + d.name + " with the same signature" +
                         " (first defined on line " + std::to_string(it->second.first) + ")");
    } else if (it == seen.end()) {
      seen[d.name] = {d.line, sig};
    }
    // 内建优先于模块内的同名定义(16.1.9)。所以在这里定义 print / length 之类
    // 不会报错, 但**永远不会被调用到** —— 那是这几种情况里最难查的:
    // 代码看起来对, 测试也过, 因为跑的根本不是这段。
    //
    // 带点的内建(list.take / string.lower)不算: 定义名不可能带点, 而且
    // 标准库正是用 `take = __builtins.list.take` 这种方式认领它们的。
    if (d.is_fn && builtin.count(d.name))
      report(d.line, "definition of `" + d.name +
                         "` is shadowed by a builtin function; it can never be called"
                         " (builtins take priority, see 16.1.9)");
  }

  // 11.8.3 点名导入的名字不得与本模块的定义同名。冲突是诊断 ——
  // 加载时定义会把导入的名字盖掉, 不拦就是静默改变语义。
  for (auto& imp : prog.imports) {
    for (size_t k = 0; k < imp.names.size(); ++k) {
      auto it = seen.find(imp.names[k]);
      if (it == seen.end()) continue;
      report(it->second.first, "imported name conflicts with local definition: " + imp.names[k] +
                             " (imported from " + imp.module + ")");
    }
  }
  for (auto& d : prog.defs) {
    known.insert(d.name);
    all_defs.insert(d.name);
    if (d.is_fn) fn_defs.insert(d.name);
  }
  for (auto& v : decl.variants) known.insert(v.first);

  for (auto& d : prog.defs) {
    if (d.is_expr_stmt) {
      // 值丢掉, 但里面的调用照样要检查。
      infer(d.body);
      continue;
    }
    if (!d.is_fn) {
      TP got = infer(d.body);
      // `x: T = v` 也有标注可查。收下就是收下, 收不下就报 —— 和函数参数
      // 走同一条 compat。标注存在时**以标注为准**: 标准库有一批函数是
      // `名字: (A) -> B = __builtins.x` 这种别名, 体推出来只有一个 Any,
      // 真正的签名写在标注里。
      if (d.return_ref) {
        TP want = from_ref(d.return_ref);
        std::string why;
        if (!compat(want, got, &why))
          report(d.line, "definition " + d.name + " declares " + ty_str(want) +
                             ", value is " + ty_str(got) +
                             (why.empty() ? std::string() : " (" + why + ")"));
        top_vals[d.name] = want;
      } else {
        top_vals[d.name] = got;
      }
      earlier.insert(d.name);
      continue;
    }
    Sig s;
    s.arity = d.params.size();
    s.param_names = d.params;
    // 参数名要先登记进 fn_param_set, from_ref 才认得出 `-> t` 里的 t。
    std::set<std::string> pnames(d.params.begin(), d.params.end());
    fn_params = &pnames;
    for (size_t k = 0; k < d.params.size(); ++k)
      s.params.push_back(k < d.param_type_refs.size() ? from_ref(d.param_type_refs[k])
                                                      : t_any());
    s.has_ret = d.return_ref != nullptr;
    s.ret = from_ref(d.return_ref);
    fn_params = nullptr;
    {
      auto prev = sigs.find(d.name);
      if (prev != sigs.end()) {
        // 同名: 变成重载集。第一个保留在原位(自递归要看得见), 后来者挂上去。
        auto ns = std::make_shared<Sig>(s);
        prev->second.overloads.push_back(ns);
      } else {
        sigs[d.name] = s;    // 先登记自己, 自递归才看得见
      }
    }
    earlier.insert(d.name);
    // 类型参数只能从实参推, 没有别的地方能给。所以返回类型里出现的每一个
    // `T 都必须在某个参数的类型里出现过 —— 没出现过就永远推不出来, 那是
    // 写错了, 不是"暂时不知道"。
    check_type_params(d);
    check_fn(d);
  }
}

}  // namespace

std::vector<std::string> check_program(const Program& prog, const std::string& file,
                                      const std::map<std::string, OuterSig>* outer) {
  Checker c;
  c.file = file;
  c.seed_outer(outer);
  c.run(prog);
  return c.errs;
}
