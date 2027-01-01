/**
 * \file frontend/parser.cpp
 * \brief Vela 语法分析器。
 * 语法以 design/vela-design.md 附录 A 为准; 文档没写死的地方按 goal/programs
 * 里的实际写法补齐(见最终报告的"补丁清单")。
 * 类型标注解析完就丢, 运行时不需要。
 */

#include "parser.h"

#include "lexer.h"

#include <cstdint>
#include <cstdlib>
#include <memory>
#include <set>
#include <stdexcept>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace {

// 解析错误带上"是不是卡在输入末尾"这个信息。
//
// 交互式输入需要区分两种失败: "你写错了"和"你还没写完"。靠关键字猜
// (是不是 match / 有没有 =>) 永远有漏 —— 已经踩过三次。正确的判据在
// parser 手里: 如果错误发生在 Eof 上, 那就是还没写完。
struct ParseError : VelaError {
  bool at_eof;
  ParseError(const std::string& what, bool eof)
      : VelaError(what, "syntax"), at_eof(eof) {}
};

[[noreturn]] void throw_err(const std::string& file, int line,
                            const std::string& msg, bool at_eof = false) {
  throw ParseError(file + ":" + std::to_string(line) + ": " + msg, at_eof);
}

// 这个十进制串装得进 int64 吗。
bool fits_i64_literal(const std::string& s) {
  std::string d = s;
  bool neg = false;
  if (!d.empty() && (d[0] == '-' || d[0] == '+')) { neg = d[0] == '-'; d = d.substr(1); }
  if (d.empty()) return true;
  // 去前导零
  size_t k = 0;
  while (k + 1 < d.size() && d[k] == '0') ++k;
  d = d.substr(k);
  const char* limit = neg ? "9223372036854775808" : "9223372036854775807";
  size_t n = std::strlen(limit);
  if (d.size() != n) return d.size() < n;
  return d <= limit;
}

int64_t parse_i64(const std::string& s) {
  return static_cast<int64_t>(std::strtoll(s.c_str(), nullptr, 0));
}
double parse_f64(const std::string& s) { return std::strtod(s.c_str(), nullptr); }

static bool continuation_op(const Token& x) {
  if (x.kind != Token::K::Op) return false;
  static const char* const ops[] = {
      "+", "-", "*", "/", "%", "**", "&", "|", "^", "<<", ">>",
      "==", "!=", "<", "<=", ">", ">=", "&&", "||", "|>", "?>"};
  for (const char* op : ops)
    if (x.text == op) return true;
  return false;
}

// 上下文关键字: 只在特定位置是关键字, 其它位置仍是普通标识符。续行判断
// 不能把行尾的 `else` / `in` 之类误当成一个普通表达式操作数, 否则下一行
// 以 `-` 等运算符开头的缩进体就会被拼成一行。
static bool contextual_keyword(const std::string& s) {
  static const char* const words[] = {
      "then", "else", "in", "with", "as", "from", "requires", "ensures",
      "extern", "import", "export"};
  for (const char* w : words)
    if (s == w) return true;
  return false;
}

// 内建类型名: 词法上走保留字, 但它们是类型/类型值, 不是控制流。parser 在
// 表达式和类型标注里要放行它们。
static bool builtin_type_name(const std::string& s) {
  static const char* const names[] = {
      "Int", "Float", "Str", "Bool", "Bytes", "Nil", "List", "Tuple",
      "Record", "Range", "Map", "Set", "Fn", "Type", "Any"};
  for (const char* n : names)
    if (s == n) return true;
  return false;
}

// 换行续写: 行尾留着二元运算符, 或下一行缩进更深并且以二元运算符开头。
// 把中间的 NEWLINE/INDENT 抹掉, 并记账让它配对的 DEDENT 也消失 —— 词法
// 缩进层级保持不变, 解析器看到的是一条拉平的表达式。
static std::vector<Token> normalize_continuations(const std::vector<Token>& in) {
  std::vector<Token> out;
  int skip_dedent = 0;
  int join_line = -1;   // 续行合并后，逻辑上属于上一行的行号
  for (size_t i = 0; i < in.size(); ++i) {
    Token cur = in[i];
    if (cur.kind == Token::K::Dedent && skip_dedent > 0) {
      --skip_dedent;
      continue;
    }
    if (cur.kind == Token::K::Newline) {
      size_t j = out.size();
      while (j > 0 && (out[j - 1].kind == Token::K::Newline ||
                       out[j - 1].kind == Token::K::Indent ||
                       out[j - 1].kind == Token::K::Dedent))
        --j;
      bool trail = j > 0 && continuation_op(out[j - 1]);
      bool prev_expr = false;
      if (j > 0) {
        const Token& q = out[j - 1];
        prev_expr =
            q.kind == Token::K::Int || q.kind == Token::K::Float ||
            q.kind == Token::K::Str || q.kind == Token::K::Bytes ||
            (q.kind == Token::K::Ident && !contextual_keyword(q.text)) ||
            q.kind == Token::K::TypeName || q.kind == Token::K::TypeVar ||
            (q.kind == Token::K::Op &&
             (q.text == ")" || q.text == "]" || q.text == "}" || q.text == "?")) ||
            (q.kind == Token::K::Kw &&
             (q.text == "true" || q.text == "false" ||
              builtin_type_name(q.text)));
      }
      size_t k = i + 1;
      int nind = 0;
      while (k < in.size() && in[k].kind == Token::K::Indent) { ++nind; ++k; }
      bool lead = prev_expr && nind > 0 && k < in.size() && continuation_op(in[k]) &&
                  in[k].text != "*";
      if (trail || lead) {
        skip_dedent += nind;
        if (j > 0) join_line = out[j - 1].line;
        i = k - 1;
        continue;
      }
    }
    if (join_line >= 0 && cur.kind != Token::K::Newline && cur.kind != Token::K::Eof)
      cur.line = join_line;
    bool was_newline = cur.kind == Token::K::Newline;
    out.push_back(std::move(cur));
    if (was_newline) join_line = -1;
  }
  return out;
}

struct Parser {
  std::vector<Token>        owned;
  const std::vector<Token>& t;
  size_t                    p = 0;
  const std::string&        file;
  int                       paren = 0;  // >0 时 Newline/Indent/Dedent 视为空白
  int                       no_range = 0;  // >0 时 `..` 不归 parse_range 管
  int                       gensym = 0;

  Parser(const std::vector<Token>& toks, const std::string& f)
      : owned(normalize_continuations(toks)), t(owned), file(f) {}

  // ---------- 基础 ----------

  [[noreturn]] void err(const std::string& msg) {
    // 报错时不跳过 soft token, 用当前真实位置的行号
    int line = t[p].line;
    // 卡在 Eof 上 = 输入没写完, 不是写错了。交互式输入靠这个决定"继续读"
    // 还是"报错", 不需要任何关键字启发式。
    //
    // 要**跳过末尾的 Newline/Dedent** 再看: `match 1` 打到行尾时的位置在
    // Newline 上, 不跳过就会把"等着写分支"误判成"写错了"。
    size_t q = p;
    while (q < t.size() && (t[q].kind == Token::K::Newline ||
                            t[q].kind == Token::K::Dedent))
      ++q;
    bool eof = (q >= t.size()) || (t[q].kind == Token::K::Eof);
    throw_err(file, line, msg, eof);
  }

  static bool is_soft(const Token& x) {
    return x.kind == Token::K::Newline || x.kind == Token::K::Indent ||
           x.kind == Token::K::Dedent;
  }

  void skip_soft() {
    while (paren > 0 && p + 1 < t.size() && is_soft(t[p])) p += 1;
  }

  const Token& tok() {
    skip_soft();
    return t[p];
  }

  // 当前 token 之后第 n 个"有效"token (跳过 soft)。
  const Token& peek(int n) {
    skip_soft();
    size_t q = p;
    for (int k = 0; k < n; ++k) {
      if (q + 1 >= t.size()) break;
      q += 1;
      while (paren > 0 && q + 1 < t.size() && is_soft(t[q])) q += 1;
    }
    return t[q];
  }

  void adv() {
    skip_soft();
    if (p + 1 < t.size()) p += 1;
  }

  bool is_op(const char* s) {
    const Token& x = tok();
    return x.kind == Token::K::Op && x.text == s;
  }
  bool at_ellipsis() {
    return is_op("..") && peek(1).kind == Token::K::Op && peek(1).text == ".";
  }
  void eat_ellipsis() { adv(); adv(); }
  bool is_kw(const char* s) {
    const Token& x = tok();
    return x.kind == Token::K::Kw && x.text == s;
  }
  // 上下文关键字按文本识别: 词法阶段它们是 Ident, 只有 parser 在特定位置
  // 才把它们当关键字。保留字也走这个辅助函数, 避免两类词的调用点分裂。
  bool is_word(const char* s) {
    const Token& x = tok();
    return (x.kind == Token::K::Kw || x.kind == Token::K::Ident) && x.text == s;
  }
  bool match_op(const char* s) {
    if (!is_op(s)) return false;
    adv();
    return true;
  }
  bool match_kw(const char* s) {
    if (!is_kw(s)) return false;
    adv();
    return true;
  }
  bool match_word(const char* s) {
    if (!is_word(s)) return false;
    adv();
    return true;
  }

  // 当前位置是函数体开头的契约子句吗? `requires = ...` / `requires: T = ...`
  // 是以上下文关键字命名的普通绑定; `requires + 1` 这类以二元运算符开头的
  // 也是普通表达式。只有后面能开始一个表达式时才按契约子句读。
  bool at_contract_clause() {
    const Token& x = tok();
    if (!((x.kind == Token::K::Kw || x.kind == Token::K::Ident) &&
          (x.text == "requires" || x.text == "ensures")))
      return false;
    const Token& n = peek(1);
    if (n.kind == Token::K::Ident || n.kind == Token::K::TypeName ||
        n.kind == Token::K::Int || n.kind == Token::K::Float ||
        n.kind == Token::K::Str || n.kind == Token::K::Bytes ||
        n.kind == Token::K::TypeVar ||
        n.kind == Token::K::Kw)
      return true;
    if (n.kind != Token::K::Op) return false;
    return n.text == "-" || n.text == "!" || n.text == "*" || n.text == "(" ||
           n.text == "[" || n.text == "{";
  }
  void expect_op(const char* s, const char* what) {
    if (!is_op(s)) err(std::string("expected ") + what);
    adv();
  }

  std::string expect_name(const char* what) {
    const Token& x = tok();
    if (x.kind == Token::K::Ident || x.kind == Token::K::TypeName) {
      std::string s = x.text;
      adv();
      return s;
    }
    err(std::string("expected ") + what);
  }

  // `Str(x)` 的语法树。插值里每个非字面量片段都要包一层。
  ExprPtr str_of(ExprPtr inner, int line) {
    ExprPtr callee = mk(NK::Var, line);
    callee->s = "Str";
    ExprPtr call = mk(NK::Call, line);
    call->lhs = std::move(callee);
    call->args.push_back(std::move(inner));
    return call;
  }

  // `"a${x}b"` -> `"a" + Str(x) + "b"`。
  //
  // 拆在 parser 而不是 lexer: 片段里是完整的表达式(可能带括号、嵌套字符串),
  // 交给一个独立的 lexer 读比在 token 流里塞标记干净得多。行号跟着外层走,
  // 报错时指的还是用户写的那一行。
  ExprPtr interpolate(const Token& tk) {
    // text 已经被 lexer 切好: NUL 之间是表达式原文, 其余是字面量。
    // 切分放在 lexer 是因为片段里能写带引号的字符串, 在外层字符串的扫描
    // 阶段就得跳过去, 否则内层的 " 会把外层截断在中间。
    const std::string& s = tk.text;
    std::vector<ExprPtr> parts;
    std::string          cur;
    size_t               i = 0;
    auto flush = [&]() {
      if (cur.empty()) return;
      ExprPtr lit = mk(NK::Str, tk.line);
      lit->s = cur;
      parts.push_back(std::move(lit));
      cur.clear();
    };
    while (i < s.size()) {
      if (s[i] == '\0') {
        flush();
        size_t j = s.find('\0', i + 1);
        if (j == std::string::npos) err("unterminated ${...} in string");
        std::string inner = s.substr(i + 1, j - (i + 1));
        // 去掉首尾空白: 子 lexer 会把行首的空格当缩进, `${ if ... }` 这种
        // 写法里那个空格就变成"缩进 1", 直接报错。
        size_t b = inner.find_first_not_of(" \t");
        size_t e2 = inner.find_last_not_of(" \t");
        inner = (b == std::string::npos) ? std::string() : inner.substr(b, e2 - b + 1);
        if (inner.empty()) err("empty {} in string");
        i = j + 1;
        // `{expr:spec}` —— 按**顶层**的冒号切开。括号/字符串里的冒号不算。
        std::string spec;
        {
          int depth = 0;
          bool in_str = false;
          for (size_t q = 0; q < inner.size(); ++q) {
            char ch = inner[q];
            if (in_str) {
              if (ch == '\\') { ++q; continue; }
              if (ch == '"') in_str = false;
              continue;
            }
            if (ch == '"') { in_str = true; continue; }
            if (ch == '(' || ch == '[' || ch == '{') { ++depth; continue; }
            if (ch == ')' || ch == ']' || ch == '}') { --depth; continue; }
            if (ch == ':' && depth == 0) {
              spec = inner.substr(q + 1);
              inner = inner.substr(0, q);
              break;
            }
          }
        }
        {
          size_t b2 = inner.find_first_not_of(" \t");
          size_t e3 = inner.find_last_not_of(" \t");
          inner = (b2 == std::string::npos) ? std::string()
                                            : inner.substr(b2, e3 - b2 + 1);
        }
        std::vector<Token> ts = lex(inner, file);
        for (Token& t2 : ts) t2.line += tk.line - 1;
        Parser sub(ts, file);
        ExprPtr raw_ex = sub.parse_expr_entry();
        ExprPtr ex = spec.empty() ? str_of(raw_ex, tk.line) : raw_ex;
        if (!spec.empty()) {
          // 有 spec 就交给 format_value, 和 format() 共用同一套规则。
          ExprPtr callee = mk(NK::Var, tk.line);
          callee->s = "format_value";
          ExprPtr sp = mk(NK::Str, tk.line);
          sp->s = spec;
          ExprPtr call = mk(NK::Call, tk.line);
          call->lhs = callee;
          call->args.push_back(std::move(ex));
          call->args.push_back(std::move(sp));
          ex = std::move(call);
        }
        parts.push_back(std::move(ex));
        continue;
      }
      cur += s[i++];
    }
    flush();
    if (parts.empty()) {
      ExprPtr lit = mk(NK::Str, tk.line);
      return lit;
    }
    if (parts.size() == 1) return parts[0];
    ExprPtr out = parts[0];
    for (size_t k = 1; k < parts.size(); ++k) {
      ExprPtr bin = mk(NK::Bin, tk.line);
      bin->s = "+";
      bin->lhs = std::move(out);
      bin->rhs = std::move(parts[k]);
      out = std::move(bin);
    }
    return out;
  }

  ExprPtr mk(NK k, int line) {
    auto e = std::make_shared<Expr>();
    e->kind = k;
    e->line = line;
    return e;
  }

  // `__builtins.<mod>.<name>` 的取值表达式，推导式脱糖后调用内建原语用。
  ExprPtr builtin_field(int line, const std::string& mod, const std::string& name) {
    ExprPtr base = mk(NK::Var, line);
    base->s = "__builtins";
    ExprPtr f1 = mk(NK::Field, line);
    f1->lhs = base;
    f1->s = mod;
    ExprPtr f2 = mk(NK::Field, line);
    f2->lhs = f1;
    f2->s = name;
    return f2;
  }

  // ---------- 表达式 ----------

  ExprPtr parse_expr() { return parse_pipe(); }

  // 管道: a |> f(b) 展开成 Call(f, [a, b])，只做调用插入，不做 bind。
  // `?` 是普通后缀 try，写在哪一步就作用于那一步的管道调用：
  //   x |> f? |> g   == g(f(x)?)
  //   x |> f |> g?   == g(f(x))?
  // 因此 `x |> f |> g?` 不会在 f 返回 Err 时提前终止（Err 会作为普通实参
  // 传给 g）；需要链式错误传播时写 `?>`。
  // `?>` 是带错误传播的 bind 管道:
  //   a ?> f(b): a=Ok(x) -> f(x,b); a=Err(e) -> Err(e) (短路);
  //               a=普通值 -> f(a,b)。整个链的结果是 Result。
  // 链末尾写一个 `?` 时作用于整条链: `foo(42) ?> bar ?> xzy(5)?` 等于
  // `(foo(42) ?> bar ?> xzy(5))?`。
  ExprPtr parse_pipe() {
    ExprPtr e = parse_or();
    bool bind_chain = false;
    while (is_op("|>") || is_op("?>")) {
      const bool bind = is_op("?>");
      int ln = tok().line;
      adv();
      // 管道右边先不要吃掉末尾的 `?`：先把管道化的值塞进右边的调用，
      // 再让后缀（包括 `?`）接到这个管道调用上，于是 `x |> f?` 是
      // `(x |> f)?`，而不是 `x |> (f?)`。
      ExprPtr rhs = parse_postfix_tail(parse_primary(), false);
      if (bind) {
        // 右侧调用先留一个占位实参, 由 PipeBind 在运行时把左侧的
        // Ok 载荷（或普通值）填进来；不能先把左侧整个塞进去。
        ExprPtr hole = mk(NK::PipeHole, ln);
        ExprPtr call;
        if (rhs->kind == NK::Call) {
          rhs->args.insert(rhs->args.begin(), hole);
          rhs->line = ln;
          call = rhs;
        } else {
          call = mk(NK::Call, ln);
          call->lhs = rhs;
          call->args.push_back(hole);
        }
        ExprPtr pb = mk(NK::PipeBind, ln);
        pb->lhs = e;
        pb->rhs = call;
        e = pb;
        bind_chain = true;
        continue;
      }
      if (rhs->kind == NK::Call) {
        rhs->args.insert(rhs->args.begin(), e);
        rhs->line = ln;
        e = rhs;
      } else {
        ExprPtr c = mk(NK::Call, ln);
        c->lhs = rhs;
        c->args.push_back(e);
        e = c;
      }
      e = parse_postfix_tail(e, true);
    }
    if (bind_chain && is_op("?")) {
      // `?>` 链的结果是 Result；链末尾的 `?` 作用在整条链上，等价于加括号。
      int ln = tok().line;
      adv();
      ExprPtr t = mk(NK::Try, ln);
      t->lhs = std::move(e);
      e = std::move(t);
    }
    return e;
  }

  ExprPtr bin_level(ExprPtr (Parser::*next)(), const char* const* ops, int n) {
    ExprPtr e = (this->*next)();
    // 中缀运算符**必须和左操作数在同一行**。
    //
    // Vela 用缩进不用分号, 所以没有语句分隔符。不带这条检查的话:
    //   b = match 0
    //     0 => "z"
    //   *print(b)          ← 这里的 * 会被当成"match 结果 * print(b)"
    // 解析器会把下一条语句吃进表达式, 绑定名凭空消失。
    const int line0 = e ? e->line : 0;
    for (;;) {
      const Token& x = tok();
      if (x.kind != Token::K::Op) return e;
      // `|>` 是例外: 管道本来就靠换行续写
      if (x.line != line0 && x.text != "|>") return e;
      bool hit = false;
      for (int k = 0; k < n; ++k) {
        if (x.text == ops[k]) {
          hit = true;
          break;
        }
      }
      if (!hit) return e;
      std::string op = x.text;
      int ln = x.line;
      adv();
      ExprPtr r = (this->*next)();
      // 字符串字面量拼接是编译期常量折叠：解释器只看到合并后的一个 Str,
      // 不在运行时执行字符串拼接。只有两边都是纯字符串字面量时才合并。
      if (op == "+" && e && r && e->kind == NK::Str && r->kind == NK::Str) {
        ExprPtr folded = mk(NK::Str, ln);
        folded->s = e->s + r->s;
        e = folded;
        continue;
      }
      ExprPtr b = mk(NK::Bin, ln);
      b->s = op;
      b->lhs = e;
      b->rhs = r;
      e = b;
    }
  }

  ExprPtr parse_or() {
    static const char* const ops[] = {"||"};
    return bin_level(&Parser::parse_and, ops, 1);
  }
  ExprPtr parse_and() {
    static const char* const ops[] = {"&&"};
    return bin_level(&Parser::parse_cmp, ops, 1);
  }
  ExprPtr parse_cmp() {
    static const char* const ops[] = {"==", "!=", "<", "<=", ">", ">="};
    return bin_level(&Parser::parse_bor, ops, 6);
  }
  // 位或 / 位与 / 异或: 比比较松、比移位紧, 和 C 一致。
  // `2 * 3 | 1` 是 `(2*3) | 1`。
  ExprPtr parse_bor() {
    static const char* const ops[] = {"|"};
    return bin_level(&Parser::parse_xor, ops, 1);
  }
  ExprPtr parse_xor() {
    static const char* const ops[] = {"^"};
    return bin_level(&Parser::parse_band, ops, 1);
  }
  ExprPtr parse_band() {
    static const char* const ops[] = {"&"};
    return bin_level(&Parser::parse_range, ops, 1);
  }
  // `1..10` 是**惰性区间**; `[1..10]` 仍然是一张 List, 由 parse_bracket 单独
  // 处理 —— 两者语法位置不同, 不用猜。
  //
  // 位置在比较**下面**: `r == 1..10` 要读成 `r == (1..10)`, 不是
  // `(r == 1)..10`。区间是"造一个值", 比比较绑得紧才合直觉。
  ExprPtr parse_range() {
    ExprPtr e = parse_shift();
    // 方括号里的 `..` 由 parse_bracket 自己管 (`[1..10]` 是 List) —— 这一层
    // 先让开, 否则它会在 first 那里就把 `1..10` 吃成一个区间。
    if (no_range > 0 || !is_op("..")) return e;
    int ln = tok().line;
    adv();
    ExprPtr hi = parse_shift();
    ExprPtr r = mk(NK::RangeObj, ln);
    r->lhs = e;
    r->rhs = hi;
    return r;
  }
  // 移位比加减**低**一级, 和 C 一致: `a + b << c` 是 `(a+b) << c`。
  // 所以 shift 在 add 外面: 先把加减收完, 再看移位。
  ExprPtr parse_shift() {
    static const char* const ops[] = {"<<", ">>"};
    return bin_level(&Parser::parse_add, ops, 2);
  }
  ExprPtr parse_add() {
    static const char* const ops[] = {"+", "-"};
    return bin_level(&Parser::parse_mul, ops, 2);
  }
  ExprPtr parse_mul() {
    static const char* const ops[] = {"*", "/", "%"};
    return bin_level(&Parser::parse_pow, ops, 3);
  }

  // ** 是幂, 右结合。`^` 让给异或(见 parse_xor 那一层)。
  ExprPtr parse_pow() {
    ExprPtr e = parse_unary();
    if (is_op("**")) {
      int ln = tok().line;
      adv();
      ExprPtr b = mk(NK::Bin, ln);
      b->s = "**";
      b->lhs = e;
      b->rhs = parse_pow();
      return b;
    }
    return e;
  }

  // 一元运算。`*` 也在这里: 词法上 `*` 只有一个 token, 前缀 / 中缀靠**位置**
  // 消歧 —— 这个函数只在"要读一个操作数"的位置被调用, 所以走到这里遇到 `*`
  // 一定是前缀汇合; 已经有一个左操作数的位置由 parse_mul 里的中缀循环吃掉,
  // 那边不会进 parse_unary 再看到同一个 `*`。
  //   a * b      -> Bin("*", a, b)          (parse_mul 消费)
  //   *slow()    -> Un("*", Call(...))      (这里)
  //   a * *b     -> Bin("*", a, Un("*", b))
  //   * *a       -> Un("*", Un("*", a))
  ExprPtr parse_unary() {
    if (is_op("-") || is_op("!") || is_op("*")) {
      const Token& x = tok();
      std::string op = x.text;
      int ln = x.line;
      adv();
      ExprPtr operand = parse_unary();
      // 字面量取负直接折进常量: -3 不必在运行期算
      if (op == "-" && operand->kind == NK::Int) {
        operand->i = -operand->i;
        return operand;
      }
      if (op == "-" && operand->kind == NK::Float) {
        operand->f = -operand->f;
        return operand;
      }
      ExprPtr u = mk(NK::Un, ln);
      u->s = op;
      u->lhs = operand;
      return u;
    }
    return parse_postfix();
  }

  ExprPtr parse_postfix() { return parse_postfix_tail(parse_primary(), true); }

  // allow_try 为 false 时在 `?` 前停下, 留给管道的调用插入之后再消费。
  // 其余后缀（调用/字段/下标）照常解析, 保持原优先级。
  ExprPtr parse_postfix_tail(ExprPtr e, bool allow_try) {
    for (;;) {
      const Token& x = tok();
      if (x.kind != Token::K::Op) return e;
      if (x.text == "(") {  // 调用
        int ln = x.line;
        adv();
        paren += 1;
        std::vector<ExprPtr> args;
        std::vector<std::pair<std::string, ExprPtr>> kw_args;
        ExprPtr star_arg, dstar_arg;
        if (!is_op(")")) {
          for (;;) {
            if (is_op("**")) {
              err("keyword spread now uses `...`");
            } else if (at_ellipsis()) {
              eat_ellipsis();
              ExprPtr sp = parse_expr();
              if (!star_arg) star_arg = std::move(sp);
              else if (!dstar_arg) dstar_arg = std::move(sp);
              else err("too many `...` spreads in one call");
            } else if (tok().kind == Token::K::Ident &&
                       peek(1).kind == Token::K::Op && peek(1).text == "=") {
              std::string kn = tok().text;
              adv(); adv();
              kw_args.emplace_back(std::move(kn), parse_expr());
            } else {
              args.push_back(parse_expr());
            }
            if (!match_op(",")) break;
            if (is_op(")")) break;  // 允许尾随逗号
          }
        }
        expect_op(")", ")");
        paren -= 1;
        ExprPtr c = mk(NK::Call, ln);
        c->lhs = e;
        c->args = std::move(args);
        c->kw_args = std::move(kw_args);
        c->star_arg = std::move(star_arg);
        c->dstar_arg = std::move(dstar_arg);
        e = c;
      } else if (x.text == "?") {
        if (!allow_try) return e;
        // e?: 失败就把这个值从当前函数返回。放在 postfix 里, 所以
        // `f(x)?.y` 这种能连着写。
        int ln = x.line;
        adv();
        ExprPtr t = mk(NK::Try, ln);
        t->lhs = std::move(e);
        e = t;
      } else if (x.text == ".") {  // 取字段
        int ln = x.line;
        adv();
        std::string name = expect_name("field name");
        ExprPtr f = mk(NK::Field, ln);
        f->s = std::move(name);
        f->lhs = e;
        e = f;
      } else if (x.text == "[") {  // 索引
        int ln = x.line;
        adv();
        paren += 1;
        ExprPtr idx = parse_expr();
        expect_op("]", "]");
        paren -= 1;
        ExprPtr n = mk(NK::Index, ln);
        n->lhs = e;
        n->rhs = idx;
        e = n;
      } else {
        return e;
      }
    }
  }

  // extern "lib" ["symbol"] [slow] —— 外部函数值。`extern` 是上下文关键字:
  // 只有后面紧跟字符串字面量时才按 extern 读; `extern(x)` / `extern` 变量
  // 仍是普通标识符和调用。
  ExprPtr parse_extern_expr() {
    Token x = tok();
    adv();  // extern
    if (tok().kind != Token::K::Str) err("extern requires a library path");
    ExprPtr e = mk(NK::Extern, x.line);
    e->s = tok().text;      // 库路径
    adv();
    // 可选的符号名: 有些符号在进程里被别的库占了(典型是 libm 的 sin),
    // dlsym 会串到那个上面。这时就把 C 侧的符号改成别的名字:
    //     sin(x: Float) -> Float = extern "libx.so" "vela_sin"
    if (tok().kind == Token::K::Str) {
      ExprPtr sym = mk(NK::Str, tok().line);
      sym->s = tok().text;
      e->args.push_back(std::move(sym));
      adv();
    }
    // `slow` 说这个调用会阻塞 (sleep / 读盘 / 网络)。标了它就放到 worker
    // 线程跑, 调度器能切走 —— 不标的话它同步占住整个时间片, 隐式并行直接失效。
    if (tok().kind == Token::K::Ident && tok().text == "slow") {
      ExprPtr slow = mk(NK::Bool, tok().line);
      slow->b = true;
      e->args.push_back(std::move(slow));
      adv();
    }
    return e;
  }

  ExprPtr parse_primary() {
    Token x = tok();
    switch (x.kind) {
      case Token::K::Int: {
        adv();
        ExprPtr e = mk(NK::Int, x.line);
        // 超出 int64 的字面量: strtoll 会溢出给垃圾值, 所以先自己判一次。
        // 装不下的把十进制串留在 s 里, 编译时造成大数常量。
        if (fits_i64_literal(x.text)) {
          e->i = parse_i64(x.text);
        } else {
          e->s = x.text;
        }
        return e;
      }
      case Token::K::Float: {
        adv();
        ExprPtr e = mk(NK::Float, x.line);
        e->f = parse_f64(x.text);
        return e;
      }
      case Token::K::Str: {
        adv();
        // `${...}` 在词法阶段是普通字符, 到这儿才展开成拼接。
        if (x.text.find('\0') != std::string::npos) return interpolate(x);
        ExprPtr e = mk(NK::Str, x.line);
        e->s = x.text;
        return e;
      }
      case Token::K::Bytes: {
        adv();
        ExprPtr e = mk(NK::Bytes, x.line);
        e->s = x.text;
        return e;
      }
      case Token::K::TypeVar: {
        // `'T` 在表达式位置读取模板参数: 运行时是本次调用推出来的 Type 值。
        // 词法把前导单引号去掉了, AST/环境里用带引号的名字, 和变量名区分开。
        adv();
        ExprPtr e = mk(NK::Var, x.line);
        e->s = "'" + x.text;
        return e;
      }
      case Token::K::Ident:
      case Token::K::TypeName: {
        if (x.kind == Token::K::Ident && x.text == "extern" &&
            peek(1).kind == Token::K::Str)
          return parse_extern_expr();
        // 构造器 Ok(x) 就是普通call Call(Var("Ok"), [x])
        adv();
        ExprPtr e = mk(NK::Var, x.line);
        e->s = x.text;
        return e;
      }
      case Token::K::Kw: {
        if (x.text == "true" || x.text == "false") {
          adv();
          ExprPtr e = mk(NK::Bool, x.line);
          e->b = (x.text == "true");
          return e;
        }
        if (x.text == "nil") {
          adv();
          return mk(NK::Nil, x.line);
        }
        // Fn 开头的完整类型形态是一个整体 Type 值:
        //   Fn / Fn(...) / Fn -> ... / Fn(...) -> ...
        // 不能把 Fn 单独当值、再把 (...) 当调用、把 -> 留给表达式层。
        if (x.text == "Fn") {
          int ln = x.line;
          parse_type();
          ExprPtr e = mk(NK::TypeLit, ln);
          e->s = last_type;
          return e;
        }
        // 内建类型名出现在值位置时是类型值 (Int / List / ...)。它们不是
        // 普通函数; `Int(3.7)` 的调用由运行时 TypeVal 分支处理。
        if (builtin_type_name(x.text)) {
          adv();
          ExprPtr e = mk(NK::Var, x.line);
          e->s = x.text;
          return e;
        }
        if (x.text == "if") return parse_if();
        if (x.text == "match") return parse_match();
        if (x.text == "for") return parse_for();
        if (x.text == "fn") return parse_lambda();
        // while 是语句形状的表达式, 只能出现在表达式位置, 见 parse_while()
        if (x.text == "while") return parse_while();
        // 表达式里的 type(...) 是类型查询; 顶层那个 type 定义在 parse_program
        // 就分走了, 到不了这里。
        if (x.text == "type") return parse_typeof();
        // break / continue 是**表达式**, 但永远不产生值 —— 所以它们能出现在
        // `if c then break` 这种位置, 检查器给 Any(join 时被另一边吸收),
        // 编译器直接跳走。不需要 never 类型。
        if (x.text == "break" || x.text == "continue") {
          adv();
          ExprPtr e = mk(x.text == "break" ? NK::Break : NK::Continue, x.line);
          return e;
        }
        // yield: 把本时间片剩下的部分交出去。不等待、不带条件、返回 Nil ——
        // 和 break 一样是个裸语句, 不占括号。
        if (x.text == "yield") {
          adv();
          return mk(NK::Yield, x.line);
        }
        if (x.text == "syncwall") {
          adv();
          return mk(NK::SyncWall, x.line);
        }
        err("unexpected keyword " + x.text);
        break;
      }
      case Token::K::Op: {
        if (x.text == "(") return parse_paren();
        if (x.text == "[") return parse_bracket();
        if (x.text == "{") return parse_brace();
        if (x.text == "_") err("`_` is only allowed in patterns");
        err("unexpected operator " + x.text);
        break;
      }
      default:
        break;
    }
    err("expected an expression");
    return nullptr;
  }

  // ( expr ) 是分组, ( a, b ) 是元组, ( x: 1 ) 是 record,
  // ( r with x: 1 ) 是不可变更新。
  //
  // record 的括号为什么和元组共用: `{}` 让给 Map 字面量了(见 parse_brace),
  // 而 record 和元组本来就长得像 —— 区别只在字段名后面有没有冒号。
  ExprPtr parse_paren() {
    int ln = tok().line;
    adv();
    paren += 1;
    if (is_op(")")) err("empty () is not an expression");
    // ( a: ... ) —— 标识符紧跟冒号, 是 record
    if (tok().kind == Token::K::Ident && peek(1).kind == Token::K::Op &&
        peek(1).text == ":") {
      ExprPtr e = mk(NK::Record, ln);
      e->fields = parse_record_fields();
      expect_op(")", ")");
      paren -= 1;
      return e;
    }
    ExprPtr first = parse_expr();
    // ( r with ... ) —— 表达式后面跟 with, 是不可变更新
    if (is_word("with")) {
      adv();
      ExprPtr e = mk(NK::Update, ln);
      e->lhs = first;
      e->fields = parse_record_fields();
      expect_op(")", ")");
      paren -= 1;
      return e;
    }
    if (is_op(",")) {
      ExprPtr tup = mk(NK::Tuple, ln);
      tup->args.push_back(first);
      while (match_op(",")) {
        if (is_op(")")) break;
        tup->args.push_back(parse_expr());
      }
      expect_op(")", ")");
      paren -= 1;
      return tup;
    }
    expect_op(")", ")");
    paren -= 1;
    return first;
  }

  // [a, b] 是列表, [a .. b] 是范围
  ExprPtr parse_bracket() {
    int ln = tok().line;
    adv();
    paren += 1;
    if (is_op("]")) {
      adv();
      paren -= 1;
      return mk(NK::List, ln);
    }
    // [for ... => expr]：列表推导式；头的子句语法与 for 完全一致。
    if (tok().kind == Token::K::Kw && tok().text == "for") {
      ExprPtr f = parse_for();
      for (const ForClause& c : f->clauses)
        if (c.is_from) err("comprehension does not support accumulator clauses");
      expect_op("]", "]");
      paren -= 1;
      return f;
    }
    no_range += 1;
    ExprPtr first = parse_expr();
    no_range -= 1;
    if (is_op("..")) {
      adv();
      ExprPtr hi = parse_expr();
      expect_op("]", "]");
      paren -= 1;
      ExprPtr r = mk(NK::Range, ln);
      r->lhs = first;
      r->rhs = hi;
      return r;
    }
    ExprPtr lst = mk(NK::List, ln);
    lst->args.push_back(first);
    while (match_op(",")) {
      if (is_op("]")) break;  // 允许尾随逗号
      lst->args.push_back(parse_expr());
    }
    expect_op("]", "]");
    paren -= 1;
    return lst;
  }

  // { k: v } 是 Map 字面量, {} 是空 Map。键可以是任意表达式。
  //
  // record 搬去了圆括号 ( x: 1 ) —— 两者语义不同: record 的字段名是编译期
  // 已知的标识符, Map 的键是运行期的值, 所以键写成表达式才对。
  ExprPtr parse_brace() {
    int ln = tok().line;
    adv();
    paren += 1;
    if (is_op("/")) {
      adv();
      expect_op("}", "}");
      paren -= 1;
      return mk(NK::SetLit, ln);   // {/} 空 Set 字面量
    }
    if (is_op("}")) {
      adv();
      paren -= 1;
      return mk(NK::MapLit, ln);   // {} 仍然是空 Map
    }
    // {for ... => expr} 是集合推导式；{for ... => key: value} 是字典推导式。
    // 两者都脱糖成带一个内部累加器的 for（串行、按迭代顺序合并），分别用
    // set.add / index.set 累积；这样去重和重复键的“后者覆盖”都是确定的。
    if (tok().kind == Token::K::Kw && tok().text == "for") {
      ExprPtr f = parse_for();
      for (const ForClause& c : f->clauses)
        if (c.is_from) err("comprehension does not support accumulator clauses");
      std::string aname = "$comp_acc$" + std::to_string(++gensym);
      ExprPtr accv = mk(NK::Var, ln);
      accv->s = aname;
      ForClause ac;
      ac.pat.k = Pattern::K::Var;
      ac.pat.name = aname;
      ac.is_from = true;
      ExprPtr call = mk(NK::Call, ln);
      if (is_op(":")) {
        adv();                                  // :
        ExprPtr key = f->third;
        ExprPtr val = parse_expr();
        expect_op("}", "}");
        paren -= 1;
        ac.src = mk(NK::MapLit, ln);
        call->lhs = builtin_field(ln, "index", "set");
        call->args.push_back(accv);
        call->args.push_back(key);
        call->args.push_back(val);
      } else {
        expect_op("}", "}");
        paren -= 1;
        ac.src = mk(NK::SetLit, ln);
        call->lhs = builtin_field(ln, "set", "add");
        call->args.push_back(accv);
        call->args.push_back(f->third);
      }
      f->clauses.push_back(std::move(ac));
      f->third = call;
      return f;
    }
    ExprPtr first = parse_expr();
    if (is_op(":")) {
      adv();
      ExprPtr e = mk(NK::MapLit, ln);
      e->args.push_back(first);
      e->args.push_back(parse_expr());
      for (;;) {
        if (!match_op(",")) break;
        if (is_op("}")) break;   // 尾随逗号
        e->args.push_back(parse_expr());
        expect_op(":", ":");
        e->args.push_back(parse_expr());
      }
      expect_op("}", "}");
      paren -= 1;
      return e;
    }
    // {1, 2, 3} —— 集合字面量; 空集合写 Set() 或 std.set。
    ExprPtr e = mk(NK::SetLit, ln);
    e->args.push_back(first);
    for (;;) {
      if (!match_op(",")) break;
      if (is_op("}")) break;
      e->args.push_back(parse_expr());
    }
    expect_op("}", "}");
    paren -= 1;
    return e;
  }

  std::vector<std::pair<std::string, ExprPtr>> parse_record_fields() {
    std::vector<std::pair<std::string, ExprPtr>> fs;
    if (is_op("}")) return fs;
    for (;;) {
      std::string name = expect_name("record field name");
      expect_op(":", ":");
      fs.emplace_back(std::move(name), parse_expr());
      if (!match_op(",")) break;
      if (is_op("}")) break;  // 尾随逗号
    }
    return fs;
  }

  // if c then a else b。
  // then / else 后面的体都走 parse_body(): 同一行是表达式, 换行 + Indent 是缩进块
  // (块的产物是尾表达式的值, 由 NK::BlockLit 承担, 求值器已经能求它)。
  // else 允许换行到同缩进的行首 (04_errors.vela 就这么写)。
  ExprPtr parse_if() {
    int ln = tok().line;
    adv();
    ExprPtr e = mk(NK::If, ln);
    e->lhs = parse_expr();
    if (!match_word("then")) err("if requires `then`");
    e->rhs = parse_body();
    // then 体是块时, 它的 Dedent 后面紧跟的就是 else 行; 单行体则可能先有一个
    // Newline。两种都把中间的空行吃掉, 但只在下一个有效 token 是 else 时才吃。
    // `else = ...` / `else: T = ...` 是名为 else 的普通绑定, 不是 else 分支。
    if (paren == 0) {
      while (t[p].kind == Token::K::Newline && p + 1 < t.size() &&
             (t[p + 1].kind == Token::K::Kw || t[p + 1].kind == Token::K::Ident) &&
             t[p + 1].text == "else" &&
             !(p + 2 < t.size() && t[p + 2].kind == Token::K::Op &&
               (t[p + 2].text == "=" || t[p + 2].text == ":"))) {
        adv();
      }
    }
    // 缩进块之后如果紧跟 `else = ...` / `else: T = ...`, 那是名为 else 的
    // 普通绑定, 不是 else 分支; 不吞掉它, 让外层块把它当绑定。
    bool else_binding = is_word("else") && peek(1).kind == Token::K::Op &&
                        (peek(1).text == "=" || peek(1).text == ":");
    if (else_binding) {
      e->third = mk(NK::Nil, ln);
      return e;
    }
    if (!match_word("else")) {
      // 兼容期: 缺 else 就补一个 Nil 字面量节点, 不再报错。
      // 只在这条 if 确实到此为止时补 —— then 体后面直接是行尾 / 块结束 /
      // 外层括号 / 分隔符, 说明没有 else 分支; 别的 token 仍然算语法错,
      // 免得把 `if c then a +` 这种烂输入吞成 Nil。
      if (!if_ends_here()) err("if expression requires else");
      e->third = mk(NK::Nil, ln);
      return e;
    }
    e->third = parse_body();
    return e;
  }

  // if 的 then 体之后是不是"到这儿就完了"。
  bool if_ends_here() {
    // then 体是**块**时, 块结束的那个 Dedent 已经被 parse_body 消费掉了,
    // 此刻站的位置就是下一条语句 —— if 到此为止。
    // 不认这条的话, `if c then` + 缩进块 + 下一行是 `*f()` 就会被判成
    // "if 还没完", 报 requires else。
    if (p > 0 && t[p - 1].kind == Token::K::Dedent) return true;
    const Token& x = tok();
    if (x.kind == Token::K::Newline || x.kind == Token::K::Dedent ||
        x.kind == Token::K::Eof) {
      return true;
    }
    if (x.kind != Token::K::Op) return false;
    return x.text == ")" || x.text == "]" || x.text == "}" || x.text == "," ||
           x.text == "=>";
  }

  // match e Newline Indent (pattern [if g] -> body)+ Dedent
  ExprPtr parse_match() {
    int ln = tok().line;
    adv();
    ExprPtr e = mk(NK::Match, ln);
    e->lhs = parse_expr();
    if (tok().kind == Token::K::Newline) adv();
    if (tok().kind != Token::K::Indent) err("match arms must be indented on new lines");
    adv();
    for (;;) {
      if (tok().kind == Token::K::Dedent || tok().kind == Token::K::Eof) break;
      if (tok().kind == Token::K::Newline) {
        adv();
        continue;
      }
      // 左边可能是 or-pattern: p1 | p2 | ... [if g] -> body
      // desugar 成多个 MatchArm, 每个 arm 共享同一个 guard 和 body。
      // 语义上是 "任一分支匹配且 guard 成立就进 body", 求值器逐 arm 试
      // pattern -> guard -> body, 所以顺序展开完全等价。
      std::vector<Pattern> alts = parse_pat_or();
      ExprPtr guard;
      if (match_kw("if")) guard = parse_expr();
      // 分支箭头只认 =>。旧的 -> 已经移除(它和返回类型标注的 -> 长得一样,
      // 留着只会让人分不清哪处是分支、哪处是类型)。
      if (is_op("->"))
        err("`->` is gone in match arms; use `=>`");
      if (!is_op("=>")) err("match arm requires =>");
      adv();
      ExprPtr body = parse_body();
      for (auto& alt : alts) {
        MatchArm arm;
        arm.pat = std::move(alt);
        arm.guard = guard;
        arm.body = body;
        e->arms.push_back(std::move(arm));
      }
      if (tok().kind == Token::K::Newline) adv();
    }
    if (e->arms.empty()) err("match requires at least one arm");
    if (tok().kind != Token::K::Dedent) err("unterminated match arm block");
    adv();
    return e;
  }

  // for c1, c2 => body
  ExprPtr parse_for() {
    int ln = tok().line;
    adv();
    ExprPtr e = mk(NK::For, ln);
    for (;;) {
      ForClause c;
      // 累积子句两种写法: `acc = init`(新) 和 `acc from init`(旧, 兼容期)。
      // 判据只看 `名字` 后面跟的是 `=` 还是 `from`, 和迭代子句的 `x in xs`
      // 互斥 —— 三种都是 "Ident + 一个关键字/符号", 不会歧义。
      bool is_acc = tok().kind == Token::K::Ident &&
                    peek(1).kind == Token::K::Op && peek(1).text == "=";
      // `acc from init` 已经移除, 只认 `acc = init`。
      if (tok().kind == Token::K::Ident &&
          (peek(1).kind == Token::K::Kw || peek(1).kind == Token::K::Ident) &&
          peek(1).text == "from")
        err("`acc from init` is gone; write `acc = init`");
      if (is_acc) {
        c.pat.k = Pattern::K::Var;
        c.pat.name = tok().text;
        adv();
        adv();  // = 或 from
        c.src = parse_expr();
        c.is_from = true;
      } else {
        c.pat = parse_pattern();
        if (!match_word("in")) err("for clause requires `in`");
        c.src = parse_expr();
        // for 的守卫和 match 分支的守卫用同一个关键字 `if`。`when` 不再占用
        // —— 一个语言里"过滤条件"只有一种写法, 不用记哪个位置用哪个词。
        if (match_word("if")) c.guard = parse_expr();
      }
      e->clauses.push_back(c);
      if (!match_op(",")) break;
    }
    if (!is_op("=>")) err("for clause requires =>");
    adv();
    e->third = parse_loop_body();  // for 的体走 third
    // 多个累积子句: `for x in xs, a = 0, b = 0 => (a + 1, b + x)`。
    // 把 a/b 打包成单个 tuple 累加器, 体前解构 a,b; 体的返回值仍是 tuple,
    // 整个 for 的值就是最终 tuple。
    std::vector<const ForClause*> accs;
    for (const ForClause& c : e->clauses)
      if (c.is_from) accs.push_back(&c);
    if (accs.size() > 1) {
      std::string aname = "__for_acc_" + std::to_string(++gensym) + "_" +
                          std::to_string(ln);
      ExprPtr tup = mk(NK::Tuple, ln);
      for (const ForClause* c : accs) tup->args.push_back(c->src);
      Pattern pat;
      pat.k = Pattern::K::Tuple;
      for (const ForClause* c : accs) {
        Pattern v;
        v.k = Pattern::K::Var;
        v.name = c->pat.name;
        pat.subs.push_back(std::move(v));
      }
      std::vector<ForClause> nc;
      for (ForClause& c : e->clauses)
        if (!c.is_from) nc.push_back(std::move(c));
      ForClause ac;
      ac.pat.k = Pattern::K::Var;
      ac.pat.name = aname;
      ac.src = tup;
      ac.is_from = true;
      nc.push_back(std::move(ac));
      e->clauses = std::move(nc);
      ExprPtr accvar = mk(NK::Var, ln);
      accvar->s = aname;
      BindItem bind;
      bind.pat = std::move(pat);
      bind.ex = accvar;
      if (e->third && e->third->kind == NK::BlockLit && e->third->body) {
        e->third->body->binds.insert(e->third->body->binds.begin(), std::move(bind));
      } else {
        auto blk = std::make_shared<Block>();
        blk->binds.push_back(std::move(bind));
        blk->tail = e->third;
        ExprPtr bl = mk(NK::BlockLit, ln);
        bl->body = blk;
        e->third = bl;
      }
    }
    return e;
  }

  // lambda: fn(x) = e / fn() = e / fn(a, b) = e    (新)
  //         fn x -> e / fn (a, b) -> e / fn -> e   (旧, 兼容期保留)
  //
  // 切分规则: `fn` 之后先读参数表; 参数表之后的 `=`(或旧的 `->`) 就是 lambda
  // 体的起点。顶层定义 f(x) = ... 完全同形, 区别只在行首有没有 `fn` 这个关键字
  // —— 所以 `map(xs, fn(x) = x * x)` 里那个 `=` 不会被当成外层实参的分隔符:
  // 它在 parse_primary -> parse_lambda 里就被本函数吃掉了。
  ExprPtr parse_lambda() {
    int ln = tok().line;
    adv();
    ExprPtr e = mk(NK::Lambda, ln);
    if (match_op("(")) {
      paren += 1;
      if (!is_op(")")) {
        for (;;) {
          if (is_op("**")) err("kwargs parameter now uses `...`");
          if (at_ellipsis()) {
            eat_ellipsis();
            e->kwarg = expect_name("kwargs parameter name");
            if (!match_op(",")) break;
            if (is_op(")")) break;
            continue;
          }
          if (is_op("*")) {
            adv();
            e->vararg = expect_name("varargs parameter name");
            if (!match_op(",")) break;
            if (is_op(")")) break;
            continue;
          }
          e->params.push_back(expect_name("lambda parameter"));
          if (match_op("=")) e->param_defaults.push_back(parse_expr());
          else e->param_defaults.push_back(nullptr);
          if (!match_op(",")) break;
          if (is_op(")")) break;
        }
      }
      expect_op(")", ")");
      paren -= 1;
    } else if (!is_op("=")) {
      e->params.push_back(expect_name("lambda parameter"));
    }
    if (is_op("->"))
      err("`fn x -> e` is gone; write `fn(x) = e`");
    if (!is_op("=")) err("lambda requires =");
    adv();
    e->body = to_block(parse_body());
    return e;
  }

  // while cond => body。体的形态是**单个表达式**, 不是块:
  //   while i < 10 => i = i + 1
  // 表达式层本来没有赋值, 所以 `名字 = 表达式` 这一种在体位置上单独认,
  // 落成 NK::Assign(s = 名字, rhs = 右侧)。体也可以写成换行 + 缩进块,
  // 那是 parse_body 本来就支持的写法, 顺带保留。
  // while 条件 [, 变量 = 初值]* => 步进
  //
  //   i = while i < 3, i = i => i + 1
  //
  // 循环变量是 while 自己的一份: 初值由 `变量 = 初值` 给, 每轮把步进的结果
  // 绑回同名变量, 下一轮的条件看得到。循环结束交出最后一轮的值 —— 要让它
  // 离开循环, 外面得显式写 `i = while ...`。这是"while 碰不了外层 i"的意思:
  // 循环内部有自己的 i, 外面那个只有 `i = ...` 这一句能改。
  //
  // `, 变量 = 初值` 和 for 的累积子句同形, 所以复用 ForClause(pat + src)。
  ExprPtr parse_while() {
    int ln = tok().line;
    adv();
    ExprPtr e = mk(NK::While, ln);
    e->lhs = parse_expr();
    // 最多一个循环变量: 步进只产出一个值, 两个变量没法同时绑。
    // 要同时累积几样东西, 用 for 的多个 acc 子句。
    if (match_op(",")) {
      if (e->clauses.size() >= 1) err("while takes at most one loop variable");
      ForClause c;
      c.pat.k = Pattern::K::Var;
      c.pat.name = expect_name("while loop variable");
      if (!match_op("=")) err("while loop variable requires = initial value");
      c.src = parse_expr();
      e->clauses.push_back(c);
    }
    if (!is_op("=>")) err("while requires =>");
    adv();
    e->rhs = parse_while_step();
    return e;
  }

  // 步进: 换行 + 缩进块, 或者单行的 `i = i + 1` / `i += 1`。
  ExprPtr parse_while_step() { return parse_loop_body(); }

  // 循环体的单行形态: `i = i + 1` 或 `acc += i`。
  // 两者都落成 NK::Assign(名字, 新值) —— 增量就是 `acc = acc + i` 的糖。
  ExprPtr parse_loop_body() {
    if (paren == 0 && tok().kind == Token::K::Newline) return parse_body();
    const Token& a = tok();
    const Token& b = peek(1);
    bool is_assign = a.kind == Token::K::Ident && b.kind == Token::K::Op &&
                     (b.text == "=" || b.text == "+=" || b.text == "-=" ||
                      b.text == "*=" || b.text == "/=" ||
                      b.text == "%=" || b.text == "^=" ||
                      b.text == "&=" || b.text == "|=");
    if (is_assign) {
      int ln = a.line;
      std::string name = a.text;
      std::string aug;
      if (b.text != "=") aug = b.text.substr(0, 1);
      adv();  // 名字
      adv();  // = 或 +=
      ExprPtr rhs = parse_expr();
      if (!aug.empty()) {
        ExprPtr lhs = mk(NK::Var, ln);
        lhs->s = name;
        ExprPtr bin = mk(NK::Bin, ln);
        bin->s = aug;
        bin->lhs = lhs;
        bin->rhs = rhs;
        rhs = bin;
      }
      ExprPtr as = mk(NK::Assign, ln);
      as->s = std::move(name);
      as->rhs = rhs;
      return as;
    }
    return parse_expr();
  }

  // type(expr): 表达式里的类型查询。
  // 和类型定义消歧: 类型定义的名字必须是类型名(大写开头), 所以
  //   type TypeName ...   -> 类型定义 (parse_program 里分走)
  //   type ( ...          -> 类型查询, 就是这里
  // 这两个前缀不会同时成立, 规则是可靠的。
  ExprPtr parse_typeof() {
    int ln = tok().line;
    adv();  // type
    if (!is_op("(")) err("type query requires (");
    adv();
    paren += 1;
    ExprPtr inner = parse_expr();
    expect_op(")", ")");
    paren -= 1;
    ExprPtr e = mk(NK::TypeOf, ln);
    e->lhs = inner;
    return e;
  }

  // lambda 的体一律包成 Block: 求值器对 Fn::body 直接 eval_block。
  std::shared_ptr<Block> to_block(ExprPtr x) {
    if (x->kind == NK::BlockLit && x->body) return x->body;
    auto b = std::make_shared<Block>();
    b->tail = x;
    return b;
  }

  // 右边: 同一行的表达式, 或者换行 + 更深缩进的块
  ExprPtr parse_body() {
    if (paren == 0 && t[p].kind == Token::K::Newline) {
      adv();
      if (tok().kind != Token::K::Indent) err("expected an indented block");
      adv();
      ExprPtr b = parse_block();
      if (tok().kind != Token::K::Dedent) err("unterminated block");
      adv();
      return b;
    }
    return parse_expr();
  }

  // 函数体: 和 parse_body 一样读一个缩进块, 但额外收集块开头的契约子句。
  // 契约只属于函数, 且必须写在真正的函数体之前:
  //   f(x) =
  //     requires x > 0
  //     ensures retval > 0
  //     x + 1
  ExprPtr parse_contract_body(Definition& d) {
    if (paren != 0 || tok().kind != Token::K::Newline)
      err("contract clauses require an indented function body");
    adv();
    if (tok().kind != Token::K::Indent) err("expected an indented block");
    adv();
    ExprPtr b = parse_block(&d.requires_exprs, &d.ensures_expr);
    if (tok().kind != Token::K::Dedent) err("unterminated block");
    adv();
    return b;
  }

  struct Stmt {
    bool    is_bind = false;
    bool    is_join = false;
    Pattern pat;
    ExprPtr ex;
    TypeRefP ann;
  };

  // 已经吃掉了 Indent, 解析到 Dedent 之前
  ExprPtr parse_block(std::vector<ExprPtr>* reqs = nullptr,
                      ExprPtr* ensures = nullptr) {
    int ln = tok().line;
    std::vector<Stmt> items;
    const bool contract_mode = reqs != nullptr || ensures != nullptr;
    bool seen_body = false;
    for (;;) {
      Token::K k = tok().kind;
      if (k == Token::K::Dedent || k == Token::K::Eof) break;
      if (k == Token::K::Newline) {
        adv();
        continue;
      }
      if (contract_mode && at_contract_clause()) {
        if (seen_body)
          err("`" + tok().text + "` must appear before the function body");
        if (tok().text == "requires") {
          if (!reqs) err("`requires` is only allowed on a function");
          adv();
          reqs->push_back(parse_expr());
        } else {
          if (!ensures) err("`ensures` is only allowed on a function");
          if (*ensures) err("a function can have only one `ensures` clause");
          adv();
          // 后置条件的返回值固定叫 retval。主写法是 `ensures retval >= 0`;
          // 为了平滑旧写法, 也接受 `(retval) => ...` / `retval => ...`,
          // 但参数名必须是 retval, 由用户另起名字会被拒绝。
          bool arrow_with_paren =
              is_op("(") && peek(1).kind == Token::K::Ident &&
              peek(2).kind == Token::K::Op && peek(2).text == ")" &&
              peek(3).kind == Token::K::Op && peek(3).text == "=>";
          bool arrow_bare = tok().kind == Token::K::Ident && tok().text == "retval" &&
                            peek(1).kind == Token::K::Op && peek(1).text == "=>";
          if (arrow_with_paren) {
            if (peek(1).text != "retval")
              err("ensures parameter is fixed to `retval`; write `ensures retval >= 0`");
            for (int k = 0; k < 4; ++k) adv();   // ( retval ) =>
            *ensures = parse_expr();
          } else if (arrow_bare) {
            adv();  // retval
            adv();  // =>
            *ensures = parse_expr();
          } else {
            *ensures = parse_expr();
          }
        }
        if (tok().kind == Token::K::Newline) {
          adv();
        } else if (tok().kind != Token::K::Dedent && tok().kind != Token::K::Eof) {
          err("contract clause must end at a newline");
        }
        continue;
      }
      seen_body = true;
      Stmt s;
      // `a[i] = v` 是重绑定糖: 展开成 `a = __builtins.index.set(a, i, v)`。
      // Map 走持久化 set, List/Tuple 复制后替换元素; 改的是名字 a 指向的
      // 新容器, 旧值不变。
      if (looks_index_assign()) {
        s.is_bind = true;
        int iln = tok().line;
        const std::string name = tok().text;
        adv();                       // 名字
        adv();                       // [
        ExprPtr idx = parse_expr();
        expect_op("]", "]");
        if (!is_op("=")) err("index assignment requires =");
        adv();                       // =
        ExprPtr val = parse_expr();

        ExprPtr b = mk(NK::Var, iln);
        b->s = "__builtins";
        ExprPtr f1 = mk(NK::Field, iln);
        f1->lhs = b;
        f1->s = "index";
        ExprPtr f2 = mk(NK::Field, iln);
        f2->lhs = f1;
        f2->s = "set";
        ExprPtr cur = mk(NK::Var, iln);
        cur->s = name;
        ExprPtr call = mk(NK::Call, iln);
        call->lhs = f2;
        call->args.push_back(cur);
        call->args.push_back(idx);
        call->args.push_back(val);

        s.pat = Pattern{};
        s.pat.k = Pattern::K::Var;
        s.pat.name = name;
        s.ex = call;
        items.push_back(std::move(s));
        if (tok().kind == Token::K::Newline) adv();
        continue;
      }
      // `p.x = 1` 是字段赋值的糖: 展开成 `p = (p with x: 1)`。
      //
      if (size_t segs = field_assign_len()) {
        // `a.b.c = v` 展开成 `a = (a with b: (a.b with c: v))`。
        //
        // 中间路径会被重算(`a.b` 在内外两层各出现一次), 但值不可变, 两次读到
        // 的 `a` 是同一个 —— 不会读到"改了一半"的状态。
        s.is_bind = true;
        int fln = tok().line;
        std::vector<std::string> path;
        path.push_back(tok().text);
        for (size_t k = 1; k < segs; ++k) {
          adv(); adv();                     // . ident
          path.push_back(tok().text);
        }
        adv();                              // 到 =
        if (!is_op("=")) err("field assignment requires =");
        adv();                              // 越过 =, 到值的第一个 token
        ExprPtr val = parse_expr();

        // 从最内层往外包: base 依次是 a.b.c 的父路径
        ExprPtr cur = val;
        for (int k = (int)segs - 1; k >= 1; --k) {
          // base = a . path[1] . ... . path[k-1]
          ExprPtr base = mk(NK::Var, fln);
          base->s = path[0];
          for (int j = 1; j < k; ++j) {
            ExprPtr f = mk(NK::Field, fln);
            f->lhs = base;
            f->s = path[j];
            base = f;
          }
          ExprPtr upd = mk(NK::Update, fln);
          upd->lhs = base;
          upd->fields.emplace_back(path[k], cur);
          cur = upd;
        }
        s.pat = Pattern{};
        s.pat.k = Pattern::K::Var;
        s.pat.name = path[0];
        s.ex = cur;
        items.push_back(std::move(s));
        if (tok().kind == Token::K::Newline) adv();
        continue;
      }

      if (looks_like_binding()) {
        s.is_bind = true;
        s.pat = parse_pattern();
        // 变量类型标注: `a: Int = 5` (只允许简单变量名; 解构模式不能标注)。
        if (is_op(":")) {
          if (s.pat.k != Pattern::K::Var)
            err("only a plain variable can have a type annotation");
          adv();
          parse_type();
          s.ann = last_ref;
          if (!match_op("=")) err("annotated binding requires =");
          s.is_join = false;
          s.ex = parse_expr();
        } else {
        std::string aug;   // += -= *= /= 的运算符
        if (match_op("=")) {
          s.is_join = false;
        } else if (is_op("<-")) {
          // `<-` 已经移除。留一条专门的诊断, 而不是让词法把它拆成 `<` 和 `-`
          // 报"expected an expression" —— 那样用户猜不到是这个原因。
          err("`<-` is gone; use prefix `*` for join, e.g. `x = *f()`");
        } else if (is_op("+=") || is_op("-=") || is_op("*=") || is_op("/=") ||
                   is_op("%=") || is_op("^=") || is_op("&=") || is_op("|=")) {
          aug = tok().text.substr(0, 1);
          adv();
        } else {
          err("binding requires =");
        }
        s.ex = parse_expr();
        // `acc += i` 就是 `acc = acc + i`: 增量不是新概念, 只是少写一次名字。
        if (!aug.empty()) {
          if (s.pat.k != Pattern::K::Var) err("augmented binding requires a plain name");
          ExprPtr lhs = mk(NK::Var, ln);
          lhs->s = s.pat.name;
          ExprPtr bin = mk(NK::Bin, ln);
          bin->s = aug;
          bin->lhs = lhs;
          bin->rhs = s.ex;
          s.ex = bin;
        }
        }
      } else {
        s.ex = parse_expr();
      }
      items.push_back(std::move(s));
      if (tok().kind == Token::K::Newline) adv();
    }
    if (items.empty())
      err(contract_mode ? "function body requires an expression after contract clauses"
                        : "empty block: needs at least one binding or an expression");
    auto blk = std::make_shared<Block>();
    for (size_t k = 0; k < items.size(); ++k) {
      bool last = k + 1 == items.size();
      if (items[k].is_bind) {
        BindItem b;
        b.pat = items[k].pat;
        b.ex = items[k].ex;
        b.is_join = items[k].is_join;
        b.ann = items[k].ann;
        blk->binds.push_back(std::move(b));
      } else if (last) {
        blk->tail = items[k].ex;
      } else {
        // 块中间的裸表达式: 按"发射后丢弃"处理, 落成通配绑定
        BindItem b;
        b.ex = items[k].ex;
        b.is_join = false;
        blk->binds.push_back(std::move(b));
      }
    }
    if (!blk->tail) blk->tail = mk(NK::Nil, ln);  // 只有绑定没有尾表达式
    ExprPtr e = mk(NK::BlockLit, ln);
    e->body = blk;
    return e;
  }

  // 这一行在括号深度 0 处有没有 = 或 <-  => 是绑定的形状。
  // 行首是关键字的行(if / match / for / fn / while ...)不算: 关键字开不了
  // 模式, 而且 `while i < 3 => i = i + 1` 这种体里带 `=` 的写法会被误判成绑定。
  // ident (. ident)+ =   —— 字段赋值, 任意层
  //
  // 返回路径长度(段的个数); 0 表示不是字段赋值。
  size_t field_assign_len() {
    if (tok().kind != Token::K::Ident) return 0;
    size_t q = p, segs = 1;
    for (;;) {
      if (q + 2 >= t.size()) return 0;
      if (!(t[q+1].kind == Token::K::Op && t[q+1].text == ".")) break;
      if (t[q+2].kind != Token::K::Ident) break;
      segs += 1;
      q += 2;
    }
    if (segs < 2) return 0;
    if (q + 1 >= t.size()) return 0;
    if (!(t[q+1].kind == Token::K::Op && t[q+1].text == "=")) return 0;
    return segs;
  }

  // `名字[下标] = 值` 的语句形状 (只认最外层的一对 [] 后面紧跟 =)。
  bool looks_index_assign() {
    if (tok().kind != Token::K::Ident) return false;
    size_t q = p + 1;
    if (q >= t.size() || t[q].kind != Token::K::Op || t[q].text != "[") return false;
    int depth = 0;
    while (q < t.size()) {
      const Token& x = t[q];
      if (x.kind == Token::K::Newline || x.kind == Token::K::Eof) return false;
      if (x.kind == Token::K::Op) {
        if (x.text == "(" || x.text == "[" || x.text == "{") {
          depth += 1;
        } else if (x.text == ")" || x.text == "]" || x.text == "}") {
          depth -= 1;
          if (depth == 0) {
            if (x.text != "]") return false;
            return q + 1 < t.size() && t[q + 1].kind == Token::K::Op &&
                   t[q + 1].text == "=";
          }
        }
      }
      q += 1;
    }
    return false;
  }

  bool looks_like_binding() {
    const Token& head = tok();
    if (head.kind == Token::K::Kw && head.text != "true" &&
        head.text != "false" && head.text != "nil") {
      return false;
    }
    int depth = 0;
    size_t q = p;
    while (q < t.size()) {
      const Token& x = t[q];
      if (x.kind == Token::K::Newline || x.kind == Token::K::Indent ||
          x.kind == Token::K::Dedent || x.kind == Token::K::Eof) {
        return false;
      }
      if (x.kind == Token::K::Op) {
        if (x.text == "(" || x.text == "[" || x.text == "{") {
          depth += 1;
        } else if (x.text == ")" || x.text == "]" || x.text == "}") {
          if (depth > 0) depth -= 1;
        } else if (depth == 0 && (x.text == "=" || x.text == "<-" ||
                                  x.text == "+=" || x.text == "-=" ||
                                  x.text == "*=" || x.text == "/=" ||
                                  x.text == "%=" || x.text == "^=" ||
                                  x.text == "&=" || x.text == "|=")) {
          return true;
        }
      }
      q += 1;
    }
    return false;
  }

  // ---------- 模式 ----------

  // 单个模式 (pat_atom)。or-pattern 的 `|` 由调用方决定怎么展开:
  // 目前只有 match 的分支位置支持, 见 parse_pat_or()。
  Pattern parse_pattern() {
    Pattern p = parse_pat_atom();
    if (is_op("|")) err("or-pattern (p1 | p2) is only allowed on the left of a match arm");
    return p;
  }

  // match 分支左边的 or-pattern: pat_atom { "|" pat_atom }
  // 展开成若干并列模式, 由解析器在 arm 层拆成多个 MatchArm (共享 guard 和 body),
  // 所以 ast.h 的 Pattern 不需要新增 Or 节点, eval 也不用改。
  //   Circle(_) | Square(_) | Tri(_)   =>   三个 arm
  // 注意 [h | t] 里的 `|` 是 Cons, 已经在 parse_list_pat 内部吃掉了, 到不了这里。
  std::vector<Pattern> parse_pat_or() {
    std::vector<Pattern> alts;
    alts.push_back(parse_pat_atom());
    while (is_op("|")) {
      adv();
      alts.push_back(parse_pat_atom());
    }
    return alts;
  }

  Pattern lit_pat(VP v) {
    Pattern p;
    p.k = Pattern::K::Lit;
    p.lit = std::move(v);
    return p;
  }

  Pattern parse_pat_atom() {
    Token x = tok();
    if (x.kind == Token::K::Op && x.text == "_") {
      adv();
      Pattern p;
      p.k = Pattern::K::Wild;
      return p;
    }
    if (x.kind == Token::K::Int) {
      adv();
      return lit_pat(mk_int(parse_i64(x.text)));
    }
    if (x.kind == Token::K::Float) {
      adv();
      return lit_pat(mk_float(parse_f64(x.text)));
    }
    if (x.kind == Token::K::Str) {
      adv();
      return lit_pat(mk_str(x.text));
    }
    if (x.kind == Token::K::Kw) {
      if (x.text == "true" || x.text == "false") {
        adv();
        return lit_pat(mk_bool(x.text == "true"));
      }
      if (x.text == "nil") {
        adv();
        return lit_pat(mk_nil());
      }
      err("unexpected keyword " + x.text);
    }
    if (x.kind == Token::K::Ident) {
      adv();
      Pattern p;
      p.k = Pattern::K::Var;
      p.name = x.text;
      return p;
    }
    if (x.kind == Token::K::TypeName) {
      adv();
      Pattern p;
      p.k = Pattern::K::Ctor;
      p.name = x.text;
      if (is_op("(")) {
        adv();
        paren += 1;
        if (is_op(")")) err("constructor pattern () has no sub-patterns");
        p.subs.push_back(parse_pat_atom());
        while (match_op(",")) {
          if (is_op(")")) break;
          p.subs.push_back(parse_pat_atom());
        }
        expect_op(")", ")");
        paren -= 1;
      }
      return p;
    }
    if (x.kind == Token::K::Op) {
      if (x.text == "(") return parse_tuple_pat();
      if (x.text == "[") return parse_list_pat();
      if (x.text == "{") return parse_record_pat();
    }
    err("expected a pattern");
    return Pattern();
  }

  Pattern parse_tuple_pat() {
    adv();
    paren += 1;
    if (is_op(")")) err("tuple pattern has no sub-patterns");
    std::vector<Pattern> subs;
    subs.push_back(parse_pat_atom());
    while (match_op(",")) {
      if (is_op(")")) break;
      subs.push_back(parse_pat_atom());
    }
    expect_op(")", ")");
    paren -= 1;
    if (subs.size() == 1) return subs.front();  // 单个括号是分组
    Pattern p;
    p.k = Pattern::K::Tuple;
    p.subs = std::move(subs);
    return p;
  }

  Pattern parse_list_pat() {
    adv();
    paren += 1;
    if (is_op("]")) {
      adv();
      paren -= 1;
      Pattern p;
      p.k = Pattern::K::List;
      return p;
    }
    std::vector<Pattern> subs;
    subs.push_back(parse_pat_atom());
    while (match_op(",")) {
      if (is_op("]")) break;
      subs.push_back(parse_pat_atom());
    }
    if (match_op("|")) {  // [h, h2 | rest]
      Pattern tail = parse_pat_atom();
      expect_op("]", "]");
      paren -= 1;
      Pattern p;
      p.k = Pattern::K::Cons;
      p.subs = std::move(subs);
      p.tail = std::make_shared<Pattern>(std::move(tail));
      return p;
    }
    expect_op("]", "]");
    paren -= 1;
    Pattern p;
    p.k = Pattern::K::List;
    p.subs = std::move(subs);
    return p;
  }

  Pattern parse_record_pat() {
    adv();
    paren += 1;
    Pattern p;
    p.k = Pattern::K::Record;
    if (!is_op("}")) {
      for (;;) {
        std::string name = expect_name("record field name");
        expect_op(":", ":");
        p.fields.emplace_back(std::move(name), parse_pat_atom());
        if (!match_op(",")) break;
        if (is_op("}")) break;
      }
    }
    expect_op("}", "}");
    paren -= 1;
    return p;
  }

  // ---------- 类型 ----------
  //
  // 标注建成完整结构 TypeRef, 同时把结构渲染成一行规范文本填进旧的 string
  // 字段。字符串不再是 "最后一个原子名", 而是整段标注的降级表示:
  // `List(Str)` 就是 "List(Str)", `(Int, Str)` 就是 "(Int, Str)"。

  TypeRefP    last_ref;    // parse_type 之后的类型结构
  std::string last_type;   // 上面那棵树的文本形式

  static TypeRefP mk_type(TypeRef::K k) {
    auto t = std::make_shared<TypeRef>();
    t->k = k;
    return t;
  }

  static std::string type_text(const TypeRefP& t) {
    if (!t) return "";
    switch (t->k) {
      case TypeRef::K::Named: {
        std::string s = t->name;
        if (!t->args.empty()) {
          s += "(";
          for (size_t k = 0; k < t->args.size(); ++k) {
            if (k) s += ", ";
            s += type_text(t->args[k]);
          }
          s += ")";
        }
        return s;
      }
      case TypeRef::K::List:
        return "List(" + type_text(t->args.empty() ? nullptr : t->args[0]) + ")";
      case TypeRef::K::Map:
        return "Map(" + type_text(t->args.size() > 0 ? t->args[0] : nullptr) + ", " +
               type_text(t->args.size() > 1 ? t->args[1] : nullptr) + ")";
      case TypeRef::K::Tuple: {
        std::string s = "(";
        for (size_t k = 0; k < t->args.size(); ++k) {
          if (k) s += ", ";
          s += type_text(t->args[k]);
        }
        return s + ")";
      }
      case TypeRef::K::Record: {
        // 和值的 record 字面量同形: `( x: Int, y: Int )`。
        std::string s = "(";
        for (size_t k = 0; k < t->fields.size(); ++k) {
          if (k) s += ", ";
          s += t->fields[k].first + ": " + type_text(t->fields[k].second);
        }
        return s + ")";
      }
      case TypeRef::K::Fn: {
        if (t->fn_keyword) {
          std::string s = "Fn";
          if (!t->open_params) {
            s += "(";
            for (size_t k = 0; k < t->args.size(); ++k) {
              if (k) s += ", ";
              s += type_text(t->args[k]);
            }
            s += ")";
          }
          if (t->ret) s += " -> " + type_text(t->ret);
          return s;
        }
        if (t->args.empty()) return "() -> " + type_text(t->ret);
        if (t->args.size() == 1)
          return type_text(t->args[0]) + " -> " + type_text(t->ret);
        std::string s = "(";
        for (size_t k = 0; k < t->args.size(); ++k) {
          if (k) s += ", ";
          s += type_text(t->args[k]);
        }
        return s + ") -> " + type_text(t->ret);
      }
      case TypeRef::K::Union: {
        std::string s;
        for (size_t k = 0; k < t->args.size(); ++k) {
          if (k) s += " | ";
          s += type_text(t->args[k]);
        }
        return s;
      }
      case TypeRef::K::Var:
        return "'" + t->name;
    }
    return "";
  }

  void parse_type() {
    last_ref = parse_type_fun();
    last_type = type_text(last_ref);
  }

  // 右结合: a -> b -> c 是 a -> (b -> c)。
  TypeRefP parse_type_fun() {
    TypeRefP left = parse_type_union();
    if (!match_op("->")) return left;
    TypeRefP right = parse_type_fun();
    // Fn / Fn(...) 之后紧跟的箭头是补它的返回类型。旧的 `(A, B) -> R`
    // 写法已移除, 函数类型只能用 Fn(...)。
    if (left->k == TypeRef::K::Fn && !left->ret) {
      left->ret = right;
      return left;
    }
    err("function types are written Fn(...) -> ...");
  }

  // a | b -> Union。标注里出现和类型的地方本来就是"多种可能", 结构留全,
  // 由检查器决定能不能推。
  TypeRefP parse_type_union() {
    TypeRefP first = parse_type_atom();
    std::vector<TypeRefP> branches;
    branches.push_back(first);
    while (match_op("|")) branches.push_back(parse_type_atom());
    if (branches.size() == 1) return first;
    TypeRefP u = mk_type(TypeRef::K::Union);
    u->args = std::move(branches);
    return u;
  }

  TypeRefP parse_type_atom() {
    // 分组、元组、record 类型: (T) 是 T, (A, B) 是二元组,
    // (a: T, b: U) 是 record —— 和值那边的写法一致。
    if (is_op("(")) {
      adv();
      paren += 1;
      // ( name: T ) —— record 类型
      if (tok().kind == Token::K::Ident && peek(1).kind == Token::K::Op &&
          peek(1).text == ":") {
        TypeRefP r = mk_type(TypeRef::K::Record);
        for (;;) {
          std::string fname = expect_name("field name");
          expect_op(":", ":");
          parse_type();
          r->fields.emplace_back(std::move(fname), last_ref);
          if (!match_op(",")) break;
          if (is_op(")")) break;
        }
        expect_op(")", ")");
        paren -= 1;
        return r;
      }
      std::vector<TypeRefP> as;
      if (!is_op(")")) {
        parse_type();
        as.push_back(last_ref);
        while (match_op(",")) {
          if (is_op(")")) break;
          parse_type();
          as.push_back(last_ref);
        }
      }
      expect_op(")", ")");
      paren -= 1;
      if (as.size() == 1) return as[0];
      TypeRefP t = mk_type(TypeRef::K::Tuple);
      t->args = std::move(as);
      return t;
    }
    // record: ( x: Float, y: Float )
    //
    // 花括号在这里不是 record —— 值和类型用同一套括号, 值的 `{ x: 1 }`
    // 是 Map, 类型的 `{ x: Float }` 就不该是别的意思。见 parse_brace。
    if (is_op("{")) err("record types are written ( x: T ), not { x: T }");
    const Token& x = tok();
    // `Nil` 现在按普通 TypeName 走下面的通用分支; 这里保留空位只是提醒:
    // nil 是小写字面量, Nil 是类型值/类型名。
    if (x.kind == Token::K::TypeVar) {
      // 'T —— 标注里的类型参数。和类型参数声明没有关系, 也不需要声明。
      adv();
      TypeRefP t = mk_type(TypeRef::K::Var);
      t->name = x.text;
      return t;
    }
    if (x.kind == Token::K::TypeName || x.kind == Token::K::Ident ||
        (x.kind == Token::K::Kw && builtin_type_name(x.text))) {
      std::string name = x.text;
      adv();
      bool had_paren = false;
      std::vector<TypeRefP> as;
      if (is_op("(")) {
        had_paren = true;
        adv();
        paren += 1;
        if (!is_op(")")) {
          parse_type();
          as.push_back(last_ref);
          while (match_op(",")) {
            if (is_op(")")) break;
            parse_type();
            as.push_back(last_ref);
          }
        }
        expect_op(")", ")");
        paren -= 1;
      }
      if (name == "Fn") {
        TypeRefP t = mk_type(TypeRef::K::Fn);
        t->fn_keyword = true;
        t->open_params = !had_paren;
        t->args = std::move(as);
        return t;
      }
      if (as.empty()) {
        TypeRefP t = mk_type(TypeRef::K::Named);
        t->name = std::move(name);
        return t;
      }
      // List / Map 有专用形态; 其它带参数的名字是"应用过的命名类型",
      // 结构上仍是 Named, 参数留在 args 里备查。
      TypeRefP t = mk_type(name == "List" && as.size() == 1   ? TypeRef::K::List
                           : name == "Map" && as.size() == 2 ? TypeRef::K::Map
                                                             : TypeRef::K::Named);
      if (t->k == TypeRef::K::Named) t->name = std::move(name);
      t->args = std::move(as);
      return t;
    }
    err("expected a type");
    return nullptr;   // err 不返回; 这行只为让编译器安静
  }

  // record 类型的字段表。和 record 值同形: `( x: Float, y: Float )`。
  void parse_record_type_fields(TypeDef& td) {
    if (!is_op("(")) err("expected (");
    adv();
    paren += 1;
    if (!is_op(")")) {
      for (;;) {
        std::string fname = expect_name("field name");
        expect_op(":", ":");
        parse_type();
        td.variants.push_back(fname);   // 旧字段: 只有名字, 保序
        td.fields.emplace_back(std::move(fname), last_ref);
        if (!match_op(",")) break;
        if (is_op(")")) break;
      }
    }
    expect_op(")", ")");
    paren -= 1;
  }

  // ---------- 顶层 ----------

  void end_of_decl() {
    if (tok().kind == Token::K::Newline) adv();
  }

  ImportDecl parse_import() {
    adv();  // import
    ImportDecl d;
    if (tok().kind == Token::K::Str) {
      d.module = tok().text;
      adv();
    } else {
      d.module = expect_name("module name");
      while (match_op(".")) {
        d.module += ".";
        d.module += expect_name("module name");
      }
    }
    if (match_word("as")) {
      d.alias = expect_name("alias");
    } else if (match_op("(")) {
      paren += 1;
      if (!is_op(")")) {
        d.names.push_back(expect_name("imported name"));
        while (match_op(",")) {
          if (is_op(")")) break;
          d.names.push_back(expect_name("imported name"));
        }
      }
      expect_op(")", ")");
      paren -= 1;
    }
    end_of_decl();
    return d;
  }

  void parse_export(std::vector<std::string>& sink, std::vector<int>& lines) {
    const int ln = tok().line;
    adv();  // export
    sink.push_back(expect_name("exported name"));
    lines.push_back(ln);
    while (match_op(",")) {
      if (tok().kind == Token::K::Newline) break;
      sink.push_back(expect_name("exported name"));
      lines.push_back(ln);
    }
    end_of_decl();
  }

  void parse_variant(TypeDef& td) {
    std::string name = expect_name("type or constructor name");
    std::vector<TypeRefP> args;
    if (is_op("(")) {
      adv();
      paren += 1;
      if (!is_op(")")) {
        parse_type();
        args.push_back(last_ref);
        while (match_op(",")) {
          if (is_op(")")) break;
          parse_type();
          args.push_back(last_ref);
        }
      }
      expect_op(")", ")");
      paren -= 1;
    }
    td.variants.push_back(std::move(name));
    td.variant_args.push_back(std::move(args));
  }

  TypeDef parse_type_def() {
    adv();  // type
    TypeDef td;
    td.name = expect_name("type name");
    // `type Result('T) = Ok('T) | Err(Str)` / `type Pair('A, 'B) = ...`
    if (is_op("(")) {
      adv();
      if (!is_op(")")) {
        if (tok().kind != Token::K::TypeVar)
          err("type parameters are written 'T (type-parameter name with a leading ')");
        td.params.push_back(tok().text);
        adv();
        while (match_op(",")) {
          if (tok().kind != Token::K::TypeVar)
            err("type parameters are written 'T (type-parameter name with a leading ')");
          td.params.push_back(tok().text);
          adv();
        }
      }
      if (!match_op(")")) err("expected ) after type parameters");
    }
    // 类型参数在声明体内也必须写成 'T, 不能写成裸 T。
    std::set<std::string> pnames(td.params.begin(), td.params.end());
    auto check_param_refs = [&](auto&& self, const TypeRefP& r) -> void {
      if (!r) return;
      if (r->k == TypeRef::K::Named && pnames.count(r->name))
        err("type parameter `" + r->name + "` must be written `'" + r->name + "`");
      for (const auto& a : r->args) self(self, a);
      for (const auto& f : r->fields) self(self, f.second);
      self(self, r->ret);
    };
    auto check_td = [&]() {
      for (const auto& f : td.fields) check_param_refs(check_param_refs, f.second);
      for (const auto& va : td.variant_args)
        for (const auto& a : va) check_param_refs(check_param_refs, a);
    };
    if (match_op("=")) {
      if (is_op("{")) err("record types are written ( x: T ), not { x: T }");
      if (is_op("(")) {
        td.is_record = true;
        parse_record_type_fields(td);
        check_td();
        end_of_decl();
        return td;
      }
      parse_variant(td);
      while (match_op("|")) parse_variant(td);
      check_td();
      end_of_decl();
      return td;
    }
    if (is_op("{")) err("record types are written ( x: T ), not { x: T }");
    if (is_op("(")) {
      td.is_record = true;
      parse_record_type_fields(td);
      check_td();
      end_of_decl();
      return td;
    }
    if (tok().kind == Token::K::Newline) {
      adv();
      if (tok().kind != Token::K::Indent) err("type definition requires an indented body");
      adv();
      if (!match_op("=")) err("type definition requires =");
      parse_variant(td);
      for (;;) {
        if (tok().kind == Token::K::Newline) {
          adv();
          if (is_op("|")) {
            adv();
            parse_variant(td);
            continue;
          }
          break;
        }
        if (is_op("|")) {
          adv();
          parse_variant(td);
          continue;
        }
        break;
      }
      if (tok().kind != Token::K::Dedent) err("unterminated type definition");
      adv();
      check_td();
      end_of_decl();
      return td;
    }
    err("type definition requires = or record");
    return td;
  }

  Definition parse_definition() {
    Definition d;
    d.line = tok().line;
    d.name = expect_name("definition name");
    if (match_op("(")) {
      d.is_fn = true;
      paren += 1;
      if (!is_op(")")) {
        for (;;) {
          if (is_op("**")) err("kwargs parameter now uses `...`");
          if (at_ellipsis()) {
            eat_ellipsis();
            d.kwarg = expect_name("kwargs parameter name");
            if (match_op(":")) parse_type();
            if (!match_op(",")) break;
            if (is_op(")")) break;
            continue;
          }
          if (is_op("*")) {
            adv();
            d.vararg = expect_name("varargs parameter name");
            if (match_op(":")) parse_type();
            if (!match_op(",")) break;
            if (is_op(")")) break;
            continue;
          }
          d.params.push_back(expect_name("parameter name"));
          d.param_types.push_back("");
          d.param_type_refs.push_back(nullptr);
          if (match_op(":")) {
            parse_type();
            d.param_types.back() = last_type;
            d.param_type_refs.back() = last_ref;
          }
          if (match_op("=")) d.param_defaults.push_back(parse_expr());
          else d.param_defaults.push_back(nullptr);
          if (!match_op(",")) break;
          if (is_op(")")) break;
        }
      }
      expect_op(")", ")");
      paren -= 1;
      if (match_op("->")) {
        parse_type();
        d.return_type = last_type;
        d.return_ref = last_ref;
      }
    } else if (match_op(":")) {
      // `x: T = v` —— 非函数定义也能写类型。标注存在 return_type 里:
      // 对函数它是返回值, 对值它就是值本身, 检查器只在"这个定义产出什么
      // 类型"这一件事上用它。
      parse_type();
      d.return_type = last_type;
      d.return_ref = last_ref;
    }
    // 增量赋值: `n += 5` 是 `n = n + 5` 的糖, 和块内那条同一个意思。
    if (!d.is_fn && (is_op("+=") || is_op("-=") || is_op("*=") || is_op("/=") ||
                     is_op("%=") || is_op("^=") || is_op("&=") || is_op("|="))) {
      std::string aug(1, tok().text[0]);
      adv();
      ExprPtr rhs = parse_body();
      ExprPtr lhs = mk(NK::Var, d.line);
      lhs->s = d.name;
      ExprPtr bin = mk(NK::Bin, d.line);
      bin->s = aug;
      bin->lhs = lhs;
      bin->rhs = rhs;
      d.body = bin;
      return d;
    }
    if (!match_op("=")) err("definition requires =");
    if (d.is_fn && paren == 0 && tok().kind == Token::K::Newline) {
      d.body = parse_contract_body(d);
    } else {
      if (d.is_fn && at_contract_clause())
        err("contract clauses require an indented function body");
      d.body = parse_body();
    }
    return d;
  }

  // 往后看: 当前位置开始的是**定义**还是**表达式**?
  //
  // 定义头有确定形状 —— 名字, 可选参数列表, 可选返回标注, 可选值标注,
  // 然后一个 `=`。表达式在行首这一层不会以 `=` 收尾(`x == 1` 的 `==` 是
  // 另一个记号), 所以扫到行尾就能分开。
  //
  // 为什么要提前判: 两种写法前缀相同 (`foo(5)` 和 `foo(x) = ...` 都从
  // `foo (` 开头), 但读法完全不同。先按定义读再回退需要撤销一堆副作用,
  // 看一眼 token 便宜得多。
  bool looks_like_definition() {
    size_t j = p;
    auto kd = [&](size_t k) { return k < t.size() ? t[k].kind : Token::K::Eof; };
    auto tx = [&](size_t k) -> std::string {
      return k < t.size() ? t[k].text : std::string();
    };
    if (kd(j) != Token::K::Ident && kd(j) != Token::K::TypeName) return false;
    ++j;
    if (kd(j) == Token::K::Op && tx(j) == "(") {
      // 跳到配对的右括号。参数列表里不会有 `=` 之外的坑。
      int depth = 0;
      for (; j < t.size(); ++j) {
        if (kd(j) == Token::K::Eof) return false;
        if (kd(j) != Token::K::Op) continue;
        if (tx(j) == "(") ++depth;
        else if (tx(j) == ")") {
          if (--depth == 0) { ++j; break; }
        }
      }
      if (depth != 0) return false;
    }
    // 标注: `-> T` 或 `: T`。类型里可能有括号和 `|`, 一路跳到 `=` 或换行。
    if (kd(j) == Token::K::Op && (tx(j) == "->" || tx(j) == ":")) {
      int depth = 0;
      for (; j < t.size(); ++j) {
        if (kd(j) == Token::K::Eof || kd(j) == Token::K::Newline) break;
        if (kd(j) != Token::K::Op) continue;
        if (tx(j) == "(") ++depth;
        else if (tx(j) == ")") --depth;
        else if (tx(j) == "=" && depth == 0) break;
      }
    }
    if (kd(j) != Token::K::Op) return false;
    // 增量赋值也是定义: `n += 5` 是 `n = n + 5`。
    const std::string& op = tx(j);
    return op == "=" || op == "+=" || op == "-=" || op == "*=" || op == "/=" ||
           op == "%=" || op == "^=" || op == "&=" || op == "|=";
  }

  // 顶层的一条裸表达式。body 是表达式本身, 名字为空 —— 它不绑定任何东西,
  // 值算出来就丢掉, 只为副作用 (调用、print) 而存在。
  Definition parse_expr_stmt() {
    Definition d;
    d.line = tok().line;
    d.is_expr_stmt = true;
    d.body = parse_expr();
    end_of_decl();
    return d;
  }

  Program parse_program() {
    Program prog;
    for (;;) {
      while (tok().kind == Token::K::Newline) adv();
      const Token& x = tok();
      if (x.kind == Token::K::Eof) break;
      // import / export 是上下文关键字: 只有后面确实跟着模块路径 / 导出名时
      // 才是声明; `import = 1`、`export(x) = x` 仍是普通定义, 裸表达式里的
      // `import` / `export` 仍是普通名字。
      if (is_word("import")) {
        const Token& n = peek(1);
        if (n.kind == Token::K::Str || n.kind == Token::K::Ident ||
            n.kind == Token::K::TypeName) {
          prog.imports.push_back(parse_import());
          continue;
        }
      }
      if (x.kind == Token::K::Kw && x.text == "type") {
        // 顶层 type 的消歧: 类型定义的名字必须是类型名(大写开头) ——
        //   type Result = ...        TypeName 在 = 前面
        //   type Result(T) = ...     TypeName 在 ( 前面
        //   type Shape { ... }       TypeName 后直接 花括号
        // 而类型查询一定写成 type(..., 紧跟左括号, 所以 `(` 作判据是可靠的。
        const Token& n = peek(1);
        bool is_def = n.kind == Token::K::TypeName ||
                      (n.kind == Token::K::Op && n.text == "{");
        if (!is_def) {
          err("a type query is not a declaration; use it inside a definition");
        }
        prog.types.push_back(parse_type_def());
        continue;
      }
      if (is_word("export")) {
        const Token& n = peek(1);
        if (n.kind == Token::K::Ident || n.kind == Token::K::TypeName) {
          parse_export(prog.exports, prog.export_lines);
          continue;
        }
      }
      if (looks_like_definition()) prog.defs.push_back(parse_definition());
      else                        prog.defs.push_back(parse_expr_stmt());
    }
    return prog;
  }

  ExprPtr parse_expr_entry() {
    ExprPtr e = parse_expr();
    while (tok().kind == Token::K::Newline) adv();
    if (tok().kind != Token::K::Eof) err("trailing input after expression");
    return e;
  }
};

}  // namespace

Program parse(const std::vector<Token>& toks, const std::string& file) {
  Parser ps(toks, file);
  Program p = ps.parse_program();
  p.file = file;
  return p;
}

ExprPtr parse_expr_only(const std::vector<Token>& toks, const std::string& file) {
  Parser ps(toks, file);
  return ps.parse_expr_entry();
}

ChunkProbe probe_chunk(const std::vector<Token>& toks, const std::string& file) {
  ChunkProbe out;
  bool eof_expr = false, eof_defs = false;
  std::string msg_expr, msg_defs;

  // 先试表达式。`1 + 1`、`type(x)`、`xs |> f` 都走这条。
  try {
    Parser ps(toks, file);
    out.expr = ps.parse_expr_entry();
    out.kind = ChunkKind::Expr;
    return out;
  } catch (const ParseError& e) {
    eof_expr = e.at_eof;
    msg_expr = e.what();
  } catch (const VelaError& e) {
    msg_expr = e.what();
  }

  // 再试定义。`x = 5`、`f(a) = a`、`import ...`、`type T = ...` 走这条。
  try {
    Parser ps(toks, file);
    out.prog = ps.parse_program();
    out.kind = ChunkKind::Defs;
    return out;
  } catch (const ParseError& e) {
    eof_defs = e.at_eof;
    msg_defs = e.what();
  } catch (const VelaError& e) {
    msg_defs = e.what();
  }

  // 两条都失败。任意一条是"卡在 Eof 上", 就说明输入还没写完 —— 比如
  // `match x`(等着分支)、`x = `(等着右值)、`if c then`(等着体)。
  if (eof_expr || eof_defs) {
    out.kind = ChunkKind::Incomplete;
    return out;
  }

  // 真的写错了。报**更靠后**的那条错误 —— 它通常更接近用户的意图。
  out.kind = ChunkKind::Error;
  out.message = msg_defs.empty() ? msg_expr : msg_defs;
  return out;
}
