/**
 * \file tooling/repl.cpp
 * \brief Vela REPL。见 repl.h —— 语义全是借来的, 这里只有"怎么读一行"和"怎么排版"。
 */

#include "repl.h"

#include <algorithm>
#include <cstdio>
#include <iostream>
#include <map>
#include <string>
#include <vector>

#include "bc.h"
#include "frontend/parser.h"
#include "builtins.h"
#include "diag.h"
#include "ioengine.h"
#include "tooling/complete.h"
#include "lexer.h"
#include "runtime.h"
#include "tty.h"
#include "value.h"

namespace {

const char* const kFile = "<repl>";

// ---------------- 配色 ----------------
//
// 值的字面量形式借 repr, 但 repr 不认识颜色; 也不给它加色 —— 那会让它变成
// 两头兼顾的函数。这里按同一棵树走一遍: 标量上色, 容器用暗色括号。
// 一律先拼成 std::string 再一次写出: 颜色开关就是"返回空串"这么实现。

const char* const kReset = "\033[0m";
const char* const kB1    = "\033[1m";
const char* const kInt   = "\033[1;36m";   // 青  整数
const char* const kFloat = "\033[1;35m";   // 品红 浮点
const char* const kStr   = "\033[1;32m";   // 绿  字符串
const char* const kTag   = "\033[1;33m";   // 黄  布尔 / ADT 构造器
const char* const kDim   = "\033[2m";      // 暗  Nil、函数、括号
const char* const kName  = "\033[1;34m";   // 蓝  绑定名 / 字段名

bool use_color = false;

std::string C(const char* code) { return use_color ? code : std::string(); }

std::string paint(const char* code, const std::string& s) {
  if (!use_color) return s;
  return std::string(code) + s + kReset;
}

void put(const std::string& s) { std::fputs(s.c_str(), stdout); }

// ---------------- 值的彩色打印 ----------------

void print_val(const VP& v, int depth, std::string& out) {
  if (!v) { out += C(kDim) + "Nil" + C(kReset); return; }
  switch (v->tag) {
    case Tag::Nil:
      out += C(kDim) + "Nil" + C(kReset);
      return;
    case Tag::Int:
      out += C(kInt) + std::to_string(v->i) + C(kReset);
      return;
    case Tag::Float:
      // 小数位数交给 repr 的格式化, 别自己 sprintf 出 3.140000
      out += C(kFloat) + repr(v) + C(kReset);
      return;
    case Tag::Bool:
      out += C(kTag) + (v->b ? "true" : "false") + C(kReset);
      return;
    case Tag::Str:
      out += C(kStr) + repr(v) + C(kReset);
      return;
    case Tag::TypeVal:
      // 类型值不加引号: REPL 里打出来就是 Int, 和 print 一致
      out += C(kTag) + v->s + C(kReset);
      return;
    case Tag::Fn:
    case Tag::Builtin:
      // 同上: 签名由 type_value_of 一处决定。
      {
        VP t = type_value_of(v);
        out += C(kDim) + (t ? t->s : std::string("Fn")) + C(kReset);
      }
      return;
    default:
      break;
  }

  if (depth >= 8) { out += C(kDim) + "..." + C(kReset); return; }

  const std::string sep = C(kDim) + ", ";
  switch (v->tag) {
    case Tag::List:
    case Tag::Tuple: {
      out += C(kDim) + (v->tag == Tag::List ? "[" : "(");
      for (size_t k = 0; k < v->items.size(); ++k) {
        if (k) out += sep;
        print_val(v->items[k], depth + 1, out);
      }
      out += C(kDim) + (v->tag == Tag::List ? "]" : ")") + C(kReset);
      return;
    }
    case Tag::Adt: {
      out += C(kTag) + v->s + C(kReset);
      if (v->items.empty()) return;
      out += C(kDim) + "(";
      for (size_t k = 0; k < v->items.size(); ++k) {
        if (k) out += sep;
        print_val(v->items[k], depth + 1, out);
      }
      out += C(kDim) + ")" + C(kReset);
      return;
    }
    case Tag::Record: {
      // 圆括号: record 字面量就是 `(x: 1)`, 回显得跟写出来的一样。
      // 花括号是 Map, 两者长得像但不是一个东西, 括号区分开才认得出。
      // 括号内侧不留空格 —— 和 str() / repr 的输出逐字一致, 免得同一份值
      // 在 REPL 和 print 里长得不一样。
      out += C(kDim) + "(";
      for (size_t k = 0; k < v->fields.size(); ++k) {
        if (k) out += sep;
        out += C(kName) + v->fields[k].first + C(kReset) + C(kDim) + ": ";
        print_val(v->fields[k].second, depth + 1, out);
      }
      out += C(kDim) + ")" + C(kReset);
      return;
    }
    case Tag::Map: {
      out += C(kDim) + "{";
      for (size_t k = 0; k < map_entries(v).size(); ++k) {
        if (k) out += sep;
        print_val(map_entries(v)[k].first, depth + 1, out);
        out += C(kDim) + ": ";
        print_val(map_entries(v)[k].second, depth + 1, out);
      }
      out += C(kDim) + "}" + C(kReset);
      return;
    }
    default:
      break;
  }
  out += repr(v);   // Pending 等漏网形态: repr 已经能给出可辨认的文字
}

void print_result(const VP& v) {
  // Nil 不回显。`print("x")` 的返回值是 Nil —— 再打一行 "= Nil" 只是噪音,
  // 而 print 自己的输出已经在上一行了。Python 的 REPL 对 None 也是这么做的。
  if (!v || v->tag == Tag::Nil) return;
  std::string out = paint(kB1, "= ");
  print_val(v, 0, out);
  out += "\n";
  put(out);
}

// ---------------- 补全与着色 ----------------
//
// 具体逻辑在 complete.cpp; 这里只是把它们接到 LineEditor 的回调签名上。

// ---------------- 这段写完没 / 是不是定义 ----------------
//
// REPL 只需自己决定一件事: 这一段是定义还是表达式 —— 顶层有没有 =, 或以
// import/type/export 开头 (见 looks_like_def)。
//
// "写完了没有"曾经由四个启发式函数猜 (括号配平 / 末 token 是运算符 /
// 悬挂关键字 / 树状 match 分支), 现在判给 probe_chunk: 试解析一遍, 错误
// 落在 Eof 上就是"还没写完", 落在别处才叫"写错了"。那四个函数因此全部
// 删掉 —— 留着没人调, 编译器只会报 -Wunused-function。

// 词法器给的 token, 失败返回 false —— 调用方各自决定是"继续等"还是"报错"。
bool lex_into(const std::string& src, std::vector<Token>& toks) {
  try {
    toks = lex(src, kFile);
    return true;
  } catch (...) {
    return false;
  }
}

// 顶层(括号深度 0)出现 = -> 定义。第一个 token 不是名字就谈不上定义。
bool looks_like_def(const std::string& src) {
  std::vector<Token> toks;
  if (!lex_into(src, toks)) return false;
  size_t i = 0;
  while (i < toks.size() && toks[i].kind == Token::K::Newline) ++i;
  if (i >= toks.size()) return false;
  if (toks[i].kind == Token::K::Kw) {
    const std::string& k = toks[i].text;
    // `type` 有两种身份: 类型定义(type Shape = ...)和类型查询(type(x))。
    // 判据和 parser 里一致 —— 紧跟左括号的是查询, 是表达式不是声明。
    if (k == "type") {
      size_t j = i + 1;
      while (j < toks.size() && toks[j].kind == Token::K::Newline) ++j;
      return !(j < toks.size() && toks[j].kind == Token::K::Op &&
               toks[j].text == "(");
    }
    return k == "import" || k == "export";
  }
  if (toks[i].kind != Token::K::Ident && toks[i].kind != Token::K::TypeName)
    return false;
  // import / export 现在是上下文关键字: 顶层后跟模块路径 / 导出名时才是
  // 声明; 它们作普通变量名时仍按下面的 "=" 规则判定。
  if (toks[i].kind == Token::K::Ident &&
      (toks[i].text == "import" || toks[i].text == "export")) {
    size_t j = i + 1;
    while (j < toks.size() && toks[j].kind == Token::K::Newline) ++j;
    if (j < toks.size()) {
      bool decl = toks[i].text == "import"
                      ? (toks[j].kind == Token::K::Str || toks[j].kind == Token::K::Ident ||
                         toks[j].kind == Token::K::TypeName)
                      : (toks[j].kind == Token::K::Ident || toks[j].kind == Token::K::TypeName);
      if (decl) return true;
    }
  }
  int depth = 0;
  for (; i < toks.size(); ++i) {
    const Token& t = toks[i];
    if (t.kind == Token::K::Op) {
      if (t.text == "(" || t.text == "[" || t.text == "{") { ++depth; continue; }
      if (t.text == ")" || t.text == "]" || t.text == "}") { --depth; continue; }
      // 增量赋值也算定义: `n += 5` 是 `n = n + 5`, 不是表达式。
      if (depth == 0 && (t.text == "=" || t.text == "+=" || t.text == "-=" ||
                         t.text == "*=" || t.text == "/=" || t.text == "%=" ||
                         t.text == "^=" || t.text == "&=" || t.text == "|="))
        return true;
    }
  }
  return false;
}

// src 里有没有出现过缩进的行。多行块 (match / for / if 的体) 靠它判断
// "块已经开始了" —— 之后再出现一行不缩进的, 就是新语句, 得先把上一段提交掉。
bool has_indented_line(const std::string& src) {
  bool first = true;
  for (char c : src) {
    if (c == '\n') { first = true; continue; }
    if (first && c != ' ' && c != '\t') first = false;
    if (first && (c == ' ' || c == '\t')) return true;
  }
  return false;
}

bool starts_indented(const std::string& line) {
  return !line.empty() && (line[0] == ' ' || line[0] == '\t');
}

bool blank(const std::string& s) {
  for (size_t i = 0; i < s.size(); ++i)
    if (s[i] != ' ' && s[i] != '\t' && s[i] != '\r') return false;
  return true;
}

// ---------------- 一段输入的求值 ----------------

// 表达式形态: `1 + 1`、`xs |> list.map(f)` —— 求值并把值打出来。
// 前面几段定义过的函数签名, 类型写成标注文本。
//
// 每段单独检查, 只看得到自己 —— 不带上这份快照的话, `add(1, 2)` 里的 add
// 是"未定义的名字", 而 `add("x", 1)` 更糟: 一路跑到运行时的 `+` 才炸。
std::map<std::string, OuterSig> g_outer;

void run_expr(const std::string& src, const EnvP& env) {
  VP v = force(bc_eval_chunk(src, kFile, env, false, &g_outer).value);
  io_drain();          // print 走有序通道, 先落地再打结果, 顺序才对
  print_result(v);
}

// 定义形态: `x = 42`、`add(a, b) = a + b`、`import "std.list" as list`。
// 编译和绑定都在字节码那边做 (bc_eval_chunk 的 is_def=true 分支), 这里只剩下
// 打印: 走一遍这一段新绑的名字, 函数打 "fn", 其余打值 —— 和以前树遍历时的
// 输出一致。环境和会话同生命周期, 所以 env 每段都往下传。
void run_defs(const std::string& src, EnvP& env) {
  BcEvalResult r = bc_eval_chunk(src, kFile, env, true, &g_outer);
  for (auto& kv : r.sigs) g_outer[kv.first] = std::move(kv.second);
  for (size_t k = 0; k < r.bound.size(); ++k) {
    const std::string& name = r.bound[k];
    VP v = force(env_lookup(r.env, name));
    std::string out = paint(kName, name) + C(kDim) + " = ";
    if (v && v->tag == Tag::Fn) {
      // 走 type_value_of, 和 `type(foo)` **同一个函数** —— 两处各写一套的话
      // 迟早不一致(这里原来写死 "fn", 而 type(foo) 给 "fn() -> Int")。
      {
        VP t = type_value_of(v);
        out += C(kDim) + (t ? t->s : std::string("Fn")) + C(kReset);
      }
    } else {
      print_val(v, 1, out);
    }
    out += C(kReset) + "\n";
    put(out);
  }
  env = r.env;
  io_drain();
}

// 这次会话输入过的全部代码, 按行累积。
//
// REPL 的每一段都是单独编译的, 行号各自从 1 开始 —— 报错说"第 1 行"毫无信息
// 量, 而 <repl> 又不是磁盘上的文件, 源码行也读不出来。两个问题一起解决:
// 把历史留着, 编译新的一段时在前面补空行, 行号自然接上去; 整份源码顺手交给
// diag, 它就能像普通文件一样显示上下文。
std::string g_history;

int count_lines(const std::string& s) {
  int n = 0;
  for (char c : s)
    if (c == '\n') ++n;
  return n;
}

std::vector<std::string> split_lines(const std::string& s) {
  std::vector<std::string> out;
  std::string cur;
  for (char c : s) {
    if (c == '\n') {
      out.push_back(std::move(cur));
      cur.clear();
    } else {
      cur += c;
    }
  }
  out.push_back(std::move(cur));
  return out;
}

// 整段只有空行和注释。这种输入该被忽略, 而不是让 parser 报
// "expected an expression" —— 在文件里注释是合法的, REPL 没理由例外。
bool only_comments(const std::string& src) {
  for (size_t i = 0; i < src.size();) {
    size_t eol = src.find('\n', i);
    if (eol == std::string::npos) eol = src.size();
    size_t j = i;
    while (j < eol && (src[j] == ' ' || src[j] == '\t' || src[j] == '\r')) ++j;
    if (j < eol && src[j] != '#') return false;
    i = eol + 1;
  }
  return true;
}

void run_chunk(const std::string& src, EnvP& env) {
  if (only_comments(src)) return;
  // 前面补的空行让本段第一行的行号 = 历史行数 + 1。补的是空行不是历史本身,
  // 因为这段要单独编译; 给 diag 的那份才是真正的累积源码 —— 两者行号对齐,
  // 报错时能显示"第几行原本是什么"。
  std::string padded(count_lines(g_history), '\n');
  padded += src;

  std::string full = g_history + src;
  if (full.empty() || full.back() != '\n') full += '\n';
  diag_set_source(kFile, split_lines(full));
  g_history = std::move(full);

  g_src_file = kFile;
  g_src_line = 0;
  try {
    if (looks_like_def(src)) run_defs(padded, env);
    else                     run_expr(padded, env);
  } catch (const VelaError& e) {
    io_drain();
    std::cout.flush();
    if (!diag_from_message(e.what(), e.kind)) diag_plain(e.what());
  } catch (const std::exception& e) {
    io_drain();
    std::cout.flush();
    std::cerr << "vela: internal: " << e.what() << '\n';
  }
}

// ---------------- 元命令 ----------------

const char* const kHelp =
    "  <expr>            evaluate and show the value\n"
    "  name = <expr>     bind; multi-line body: finish with a blank line\n"
    "  :env              list bindings in this session\n"
    "  :clear            drop bindings, back to builtins only\n"
    "  :quit             quit (Ctrl-D also works)\n"
    "  Tab completes, Up/Down walk the history\n";


// `:env` 列当前会话的绑定。
//
// 输出按**能调用 / 不能调用**分成两段: 会话里通常一半是函数一半是值, 混在
// 一起看很累。段内按名字排序, 名字对齐到最长的那个。
//
// 值那一列给的是"简短表示": 标量直接给值, 容器给 `[3 items]` 这种形状 ——
// 一个几千元素的表打印出来对调试没帮助。
void cmd_env(const EnvP& env) {
  std::vector<std::string> names;
  for (EnvP e = env; e; e = e->parent)
    if (!e->name.empty()) names.push_back(e->name);
  std::sort(names.begin(), names.end());
  names.erase(std::unique(names.begin(), names.end()), names.end());

  std::vector<std::pair<std::string, VP>> fns, vals;
  size_t width = 0;
  for (auto& nm : names) {
    VP v = env_lookup(env, nm);
    if (!v) continue;
    v = force(v);
    if (v && (v->tag == Tag::Fn || v->tag == Tag::Builtin)) fns.emplace_back(nm, v);
    else vals.emplace_back(nm, v);
    width = std::max(width, nm.size());
  }

  auto brief = [](const VP& v) -> std::string {
    if (!v) return "Nil";
    switch (v->tag) {
      case Tag::List:   return "[" + std::to_string(v->items.size()) + " items]";
      case Tag::Tuple:  return "(" + std::to_string(v->items.size()) + " items)";
      case Tag::Record: return "{" + std::to_string(v->fields.size()) + " fields}";
      case Tag::Map:    return "{" + std::to_string(map_entries(v).size()) + " entries}";
      case Tag::Str: {
        std::string r = repr(v);
        return r.size() > 40 ? r.substr(0, 37) + "...\"" : r;
      }
      default: {
        std::string r = repr(v);
        return r.size() > 40 ? r.substr(0, 37) + "..." : r;
      }
    }
  };

  auto dump = [&](const char* title,
                  const std::vector<std::pair<std::string, VP>>& xs, bool show_val) {
    if (xs.empty()) return;
    put(C(kDim) + std::string(title) + C(kReset) + "\n");
    for (auto& kv : xs) {
      std::string line = "  " + paint(kName, kv.first);
      line += std::string(width - kv.first.size() + 1, ' ');
      line += C(kDim) + ":" + C(kReset) + " ";
      {
        VP t = type_value_of(kv.second);
        line += paint(kTag, t ? t->s : std::string("Any"));
      }
      if (show_val) {
        line += C(kDim) + "  " + C(kReset) + brief(kv.second);
      }
      put(line + "\n");
    }
  };

  dump("functions", fns, false);
  if (!fns.empty() && !vals.empty()) put("\n");
  dump("values", vals, true);

  size_t total = fns.size() + vals.size();
  if (total == 0) {
    put(C(kDim) + "no bindings" + C(kReset) + "\n");
  } else {
    put(C(kDim) + std::to_string(total) + " binding" + (total == 1 ? "" : "s") +
        " (" + std::to_string(fns.size()) + " fn, " +
        std::to_string(vals.size()) + " value)" + C(kReset) + "\n");
  }
}

// :clear 就是换个环境 —— 没有别的全局状态要清。
EnvP fresh_env() {
  g_globals.clear();
  install_builtins(g_globals);
  EnvP env = std::make_shared<Env>();
  auto it  = g_globals.find("__builtins");
  if (it != g_globals.end()) env = env_extend(env, "__builtins", it->second);
  return env;
}

}  // namespace

// ---------------- 读循环 ----------------

int cmd_repl() {
  use_color = tty_color_on();
  LineEditor ed;
  EnvP env = fresh_env();

  const std::string prompt_main =
      use_color ? std::string(kB1) + kInt + "vela> " + kReset : "vela> ";
  const std::string prompt_cont =
      use_color ? std::string(kDim) + "  ... " + kReset : "  ... ";

  std::vector<std::string> lines;   // 攒着还没提交的输入
  bool want_block = false;          // 正在等缩进块

  // Tab 补全: 给整行和光标位置, 由 complete.cpp 按上下文决定候选。
  const LineEditor::Completer completer = [&env](const LineEditor::Completion& req) {
    return complete_candidates(env, req.line, req.cursor);
  };

  // 输入着色: 每帧重算。半截输入也要有颜色 —— 打字时最需要它。
  const LineEditor::Highlighter highlighter = [&env](
      const std::vector<std::string>& cells) {
    return highlight_line(cells, env);
  };

  auto join_lines = [&lines]() {
    std::string s;
    for (size_t k = 0; k < lines.size(); ++k) s += lines[k] + "\n";
    return s;
  };

  auto submit = [&]() {
    const std::string src = join_lines();
    if (!blank(src)) run_chunk(src, env);
    std::string hist;
    for (size_t k = 0; k < lines.size(); ++k) {
      hist += lines[k];
      if (k + 1 < lines.size()) hist += "\n";
    }
    ed.history_add(hist);
    lines.clear();
    want_block = false;
  };

  for (;;) {
    LineEditor::Read in =
        ed.read(want_block || !lines.empty() ? prompt_cont : prompt_main, completer,
                                   highlighter);

    if (in.eof) {
      // 管道输入到头: 攒着的那段也跑掉, 否则脚本喂多行定义会少一段
      if (!ed.interactive() && !lines.empty()) submit();
      break;
    }
    if (in.interrupt) {
      lines.clear();
      want_block = false;
      continue;
    }

    const std::string line = in.text;

    // 元命令只在一段输入的开头有效, 免得把 :quit 写进多行体里
    if (lines.empty() && !line.empty() && line[0] == ':') {
      std::string cmd = line.substr(1);
      while (!cmd.empty() && (cmd.back() == ' ' || cmd.back() == '\r')) cmd.pop_back();
      io_drain();
      if (cmd == "quit" || cmd == "exit" || cmd == "q") break;
      if (cmd == "help" || cmd == "h" || cmd.empty()) std::fputs(kHelp, stdout);
      else if (cmd == "env")   cmd_env(env);
      else if (cmd == "clear") {
        env = fresh_env();
        // 行号从头算: 环境都换了, 旧历史的行号接着用只会误导。
        g_history.clear();
        g_outer.clear();
        diag_set_source(kFile, {});
        put("environment reset\n");
      }
      else if (cmd.compare(0, 5, "type ") == 0) {
        // :type 删了 —— `type(x)` 是个普通表达式, 直接敲就行。
        std::fprintf(stderr, "`:type` is gone; write `type(x)` instead\n");
      } else {
        std::fprintf(stderr, "unknown command :%s  (try :help)\n", cmd.c_str());
      }
      std::fflush(stdout);
      continue;
    }

    // 空行 = 提交。多行体的体在下一行, 空行是它唯一自然的结束信号。
    if (blank(line)) {
      if (!lines.empty()) submit();
      continue;
    }

    // 攒着的那段已经出现过缩进块, 而这一行不缩进 —— 说明块结束了, 这是一个
    // 新语句。先把上一段提交掉, 否则两段会被拼在一起:
    //   match x
    //     0 => "a"
    //   zs = for i in ...      ← 会被拼进 match 段, 报 trailing input
    // `else` 是例外: 它接在 if 块的缩进体后面, 但自己的缩进可能和外层一致。
    // 这时候不能把 if 那段先提交掉, 否则 else 会变成孤儿。
    const bool is_else_clause =
        line.compare(0, 4, "else") == 0 || line.compare(0, 5, "elif ") == 0;
    if (!lines.empty() && has_indented_line(join_lines()) &&
        !starts_indented(line) && !is_else_clause) {
      submit();
    }

    lines.push_back(line);

    // 判据交给 parser, 不再靠关键字猜。
    //
    // 试解析一遍: 错误落在 Eof 上就是"还没写完", 落在别处就是"写错了"。
    // 这条路是 Python codeop 的做法, 比"看是不是 match、有没有 =>"可靠 ——
    // 之前那套启发式漏过三次, 每次都是某个新形态没进关键字表。
    std::vector<Token> probe_toks;
    if (!lex_into(join_lines(), probe_toks)) {
      // 词法都过不去: 可能是字符串没闭合之类, 也可能是真错。让 submit 去报。
      submit();
      continue;
    }
    ChunkProbe probe = probe_chunk(probe_toks, kFile);
    if (probe.kind == ChunkKind::Incomplete) continue;

    // parser 说"这段完整了", 但**最后一行还缩进** —— 说明用户还在一个块里,
    // 后面可能还有分支/语句。等他自己用一个不缩进的行(或空行)收尾。
    //
    // 为什么还留着这条: 语法上 `match x` + 一个分支就完整了, 但交互式输入
    // 时用户常常还没写完第二个分支。Python 用空行当结束信号, Vela 允许用
    // 不缩进的行, 两条路都通 —— 这里只判"还在缩进里"。
    if (probe.kind != ChunkKind::Error && starts_indented(line)) continue;

    submit();
  }

  io_drain();
  pool_drain();
  if (ed.interactive()) put("\n");
  std::fflush(stdout);
  return 0;
}
