/**
 * \file frontend/lexer.cpp
 * \brief Vela 词法分析器。
 * 缩进敏感: 行首每 2 个空格一级, 产出 Indent / Dedent; 行尾产出 Newline。
 * 排版规定见 design/vela-design.md 第 3 节, 这里只做机械翻译。
 */

#include "lexer.h"

#include "value.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

bool is_digit(char c) { return c >= '0' && c <= '9'; }
bool is_lower(char c) { return c >= 'a' && c <= 'z'; }
bool is_upper(char c) { return c >= 'A' && c <= 'Z'; }
bool is_alpha(char c) { return is_lower(c) || is_upper(c); }

int hex_val(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}
bool is_hex(char c) { return hex_val(c) >= 0; }

// 非 ASCII (UTF-8 首字节 >= 0x80) 一律当标识符字符: 中文名合法。
bool is_ident_start(unsigned char c) {
  return c == '_' || is_alpha(static_cast<char>(c)) || c >= 0x80u;
}
bool is_ident_cont(unsigned char c) {
  return is_ident_start(c) || is_digit(static_cast<char>(c));
}

// 保留字表。只放真正需要词法层锁死的词: 它们出现在表达式开头, 或作为
// 字面量/控制流/内建类型名, 不锁就会和普通标识符、函数调用分不清。
// 只作语法标记的词 (then/else/in/with/as/from/requires/ensures/extern/
// import/export) 是上下文关键字, 由 parser 在相应位置按 Ident 文本识别,
// 在其它位置仍可作普通名字; 它们的清单见 docs/spec/05-lexical。
// 内建类型名 (Int / Str / List / ...) 在这里: 它们是语言预定义的类型值,
// 不是可被用户重定义或当变量使用的普通 TypeName。
const char* const kKeywords[] = {
    // 声明与类型
    "type", "Int", "Float", "Str", "Bool", "Bytes", "List", "Tuple",
    "Record", "Range", "Map", "Set", "Fn", "Type", "Any",
    // 控制流
    "if", "match", "for", "while", "break", "continue", "yield", "syncwall",
    // 函数
    "fn",
    // 字面量
    "true", "false", "nil",
};

// 两条错误消息的临时缓冲区。纯实现细节, 不是策略: 一行错误消息加上编码
// 转换最多几十字节, 128 / 64 留足了余量, 也小到能在栈上随手放。
constexpr size_t kFullWidthMsgCap = 128;
constexpr size_t kCharMsgCap = 64;
bool is_keyword(const std::string& s) {
  for (const char* k : kKeywords) {
    if (s == k) return true;
  }
  return false;
}

// 最长匹配, 两字符运算符优先。
const char* const kTwoCharOps[] = {
    "<-", "==", "!=", "<=", ">=", "..", "->", "=>", "?>", "|>", "&&", "||",
    // ** 是幂。必须排在单个 * 前面被匹配 —— 最长匹配的表就是这个顺序。
    "**",
    // 增量绑定: `acc += i` 是 `acc = acc + i` 的糖。循环用绑定推进时写这个,
    // 比 `acc = acc + i` 少一次重复, 也不会把名字写错。
    "+=", "-=", "*=", "/=", "%=", "^=", "&=", "|=",
    // 移位。必须排在 < 和 > 前面被匹配。
    "<<", ">>",
};
const char kSingleOps[] = "=<>+-*/%^|&.:,()[]{}!@?";

// 全角标点: UTF-8 前缀都是 EF BC, 第三字节 = 0x80 + (码点低 8 位)。
struct FullWidth {
  unsigned char b3;
  char          half;
};
const FullWidth kFullWidth[] = {
    {0x9A, ':'}, {0x88, '('}, {0x89, ')'}, {0x9C, '<'},
    {0x9D, '='}, {0x9E, '>'}, {0x8C, ','},
};

void append_utf8(std::string& out, uint32_t cp) {
  if (cp < 0x80u) {
    out += static_cast<char>(cp);
  } else if (cp < 0x800u) {
    out += static_cast<char>(0xC0u | (cp >> 6));
    out += static_cast<char>(0x80u | (cp & 0x3Fu));
  } else if (cp < 0x10000u) {
    out += static_cast<char>(0xE0u | (cp >> 12));
    out += static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu));
    out += static_cast<char>(0x80u | (cp & 0x3Fu));
  } else {
    out += static_cast<char>(0xF0u | (cp >> 18));
    out += static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu));
    out += static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu));
    out += static_cast<char>(0x80u | (cp & 0x3Fu));
  }
}

struct Lexer {
  const std::string& src;
  const std::string& file;
  size_t             i = 0;
  int                line = 1;
  bool               at_line_start = true;
  int                bracket = 0;  // 括号深度: 续行不参与缩进
  std::vector<int>   levels{0};
  std::vector<Token> out;

  Lexer(const std::string& s, const std::string& f) : src(s), file(f) {}

  [[noreturn]] void err(const std::string& msg) const {
    throw VelaError(file + ":" + std::to_string(line) + ": " + msg, "syntax");
  }

  bool eof() const { return i >= src.size(); }
  char at(size_t off) const { return i + off < src.size() ? src[i + off] : '\0'; }

  void emit(Token::K k, std::string text) {
    Token t;
    t.kind = k;
    t.text = std::move(text);
    t.line = line;
    out.push_back(std::move(t));
  }

  void newline() {
    if (!eof() && src[i] == '\r' && at(1) == '\n') {
      i += 2;
    } else {
      i += 1;
    }
    line += 1;
    at_line_start = true;
  }

  // 行首: 量缩进列宽 (Tab 按每 4 列一个制表位展开), 跳过空行和纯注释行。
  // 返回 false 表示已经到文件尾。缩进宽度自由，只要同一块的行对齐即可。
  bool begin_line() {
    int spaces = 0;
    while (!eof() && (src[i] == ' ' || src[i] == '\t')) {
      if (src[i] == '\t') spaces = (spaces / 4 + 1) * 4;
      else spaces += 1;
      i += 1;
    }
    if (eof()) return false;
    char c = src[i];
    if (c == '\r' || c == '\n') {  // 空行: 不影响缩进层级
      newline();
      return true;
    }
    if (c == '#') {  // 纯注释行: 同样不参与缩进
      while (!eof() && src[i] != '\n' && src[i] != '\r') i += 1;
      if (!eof()) newline();
      return true;
    }
    if (bracket > 0) {  // 括号里的续行: 缩进不参与层级计算
      at_line_start = false;
      return true;
    }
    apply_indent(spaces);
    at_line_start = false;
    return true;
  }

  void apply_indent(int col) {
    int cur = levels.back();
    if (col > cur) {
      levels.push_back(col);
      emit(Token::K::Indent, "");
    } else if (col < cur) {
      while (!levels.empty() && levels.back() > col) {
        levels.pop_back();
        emit(Token::K::Dedent, "");
      }
      if (levels.empty() || levels.back() != col)
        err("indentation does not match any outer level, this line has " +
            std::to_string(col) + " columns");
    }
  }

  // 一行的剩余部分。
  void lex_line_rest() {
    while (!eof()) {
      char c = src[i];
      if (c == '\r' || c == '\n') {
        if (bracket == 0) emit(Token::K::Newline, "");  // 括号里的换行不是行尾
        newline();
        return;
      }
      if (c == ' ' || c == '\t') {
        i += 1;
        continue;
      }
      if (c == '#') {  // 行尾注释
        while (!eof() && src[i] != '\n' && src[i] != '\r') i += 1;
        continue;
      }
      // f"..." 是插值字符串。只在 f 紧贴引号、且 f 本身不接标识符字符时算。
      if (c == 'f' && at(1) == '"') {
        i += 1;
        lex_string(true);
        continue;
      }
      // b"..." 是字节串字面量。
      if (c == 'b' && at(1) == '"') {
        i += 1;
        lex_bytes();
        continue;
      }
      if (c == '"') {
        lex_string(false);
        continue;
      }
      // 'T: 标注里的类型参数。单引号是标记, 不是名字的一部分 —— 词法上就
      // 把它和类型名分开, 于是"这个 T 是变量还是类型"永远不用猜。
      // 单引号在别处没有含义 (字符串用双引号), 不会和任何东西抢位置。
      if (c == '\'') {
        i += 1;
        if (eof() || !is_ident_start(static_cast<unsigned char>(src[i])))
          err("' must be followed by a type parameter name");
        size_t start = i;
        while (!eof() && is_ident_cont(static_cast<unsigned char>(src[i]))) i += 1;
        emit(Token::K::TypeVar, src.substr(start, i - start));
        continue;
      }
      if (is_digit(c)) {
        lex_number();
        continue;
      }
      check_full_width();
      if (is_ident_start(static_cast<unsigned char>(c))) {
        lex_ident();
        continue;
      }
      lex_op();
    }
  }

  void check_full_width() {
    if (static_cast<unsigned char>(at(0)) != 0xEF) return;
    if (static_cast<unsigned char>(at(1)) != 0xBC) return;
    unsigned char b3 = static_cast<unsigned char>(at(2));
    for (const FullWidth& fw : kFullWidth) {
      if (fw.b3 != b3) continue;
      char buf[kFullWidthMsgCap];
      std::snprintf(buf, sizeof buf,
                    "full-width '%c' (U+FF%02X); use the ASCII '%c' here",
                    fw.half, static_cast<unsigned>(b3 - 0x80u), fw.half);
      err(buf);
    }
  }

  void lex_ident() {
    size_t start = i;
    while (!eof() && is_ident_cont(static_cast<unsigned char>(src[i]))) i += 1;
    std::string s = src.substr(start, i - start);
    if (s == "_") {  // 通配符单独成 token
      emit(Token::K::Op, s);
      return;
    }
    if (is_keyword(s)) {
      emit(Token::K::Kw, s);
      return;
    }
    emit(is_upper(s[0]) ? Token::K::TypeName : Token::K::Ident, s);
  }

  void lex_number() {
    size_t start = i;
    if (src[i] == '0' && (at(1) == 'x' || at(1) == 'X') && is_hex(at(2))) {
      i += 2;
      while (!eof() && is_hex(src[i])) i += 1;
      emit(Token::K::Int, src.substr(start, i - start));
      return;
    }
    bool is_float = false;
    while (!eof() && is_digit(src[i])) i += 1;
    // 1..10 : 后面是 .. 运算符, 不是小数点
    if (!eof() && src[i] == '.' && at(1) != '.') {
      is_float = true;
      i += 1;
      while (!eof() && is_digit(src[i])) i += 1;
    }
    if (!eof() && (src[i] == 'e' || src[i] == 'E')) {
      size_t j = i + 1;
      if (j < src.size() && (src[j] == '+' || src[j] == '-')) j += 1;
      if (j < src.size() && is_digit(src[j])) {
        is_float = true;
        i = j;
        while (!eof() && is_digit(src[i])) i += 1;
      }
    }
    emit(is_float ? Token::K::Float : Token::K::Int, src.substr(start, i - start));
  }

  // 字节串字面量 `b"..."`: 内容按字节收, 只做转义。
  // 额外支持 \xHH (两位十六进制); 不做插值。
  void lex_bytes() {
    i += 1;  // 开头的 "
    std::string val;
    for (;;) {
      if (eof()) err("unterminated escape in bytes literal");
      char c = src[i];
      if (c == '"') {
        i += 1;
        break;
      }
      if (c == '\n' || c == '\r') err("bytes literal cannot span lines");
      if (c != '\\') {
        val += c;
        i += 1;
        continue;
      }
      i += 1;
      if (eof()) err("escape at end of input");
      char e = src[i];
      i += 1;
      switch (e) {
        case 'n': val += '\n'; break;
        case 't': val += '\t'; break;
        case 'r': val += '\r'; break;
        case '0': val += '\0'; break;
        case '\\': val += '\\'; break;
        case '"': val += '"'; break;
        case '\'': val += '\''; break;
        case 'x': {
          if (i + 1 >= src.size() || hex_val(src[i]) < 0 || hex_val(src[i + 1]) < 0)
            err("\\x needs exactly two hex digits");
          int hi = hex_val(src[i]);
          int lo = hex_val(src[i + 1]);
          val += static_cast<char>((hi << 4) | lo);
          i += 2;
          break;
        }
        default: {
          std::string m = "unknown escape \\";
          m += e;
          err(m);
        }
      }
    }
    emit(Token::K::Bytes, val);
  }

  void lex_string(bool interp = false) {
    i += 1;  // 开头的 "
    std::string val;
    for (;;) {
      if (eof()) err("unterminated escape in string");
      char c = src[i];
      if (c == '"') {
        i += 1;
        break;
      }
      if (c == '\n' || c == '\r') err("string literal cannot span lines");
      // `${...}`: 里面是**表达式**, 不是字符串内容。整段原样收进来留给
      // parser 展开, 不做转义 —— 内层的 "\n" 是表达式里的字符串字面量,
      // 该由子 lexer 去解。
      //
      // 为什么必须在这一层做: 片段里可以写任何表达式, 包括带引号的字符串。
      // 若等到 parser, 外层字符串早被内层的 " 提前截断了。
      // f"{x}" 用裸 {}; "..." 里的 ${x} 仍然认(老写法)。
      if (interp && c == '{' && at(1) == '{') { val += '{'; i += 2; continue; }
      if (interp && c == '}' && at(1) == '}') { val += '}'; i += 2; continue; }
      if (interp && c == '{') {
        val += '\0';
        i += 1;
        int depth = 1;
        while (depth > 0) {
          if (eof()) err("unterminated {...} in f-string");
          char ic = src[i];
          if (ic == '\n' || ic == '\r') err("f-string cannot span lines");
          if (ic == '"') {
            val += ic;
            i += 1;
            while (!eof() && src[i] != '"') {
              if (src[i] == '\\' && !eof()) val += src[i++];
              val += src[i++];
            }
            if (eof()) err("unterminated string inside {...}");
            val += src[i++];
            continue;
          }
          // 嵌套的 {} 只可能出现在 spec 里, 按深度算
          if (ic == '{') { ++depth; val += ic; i += 1; continue; }
          if (ic == '}') {
            --depth;
            i += 1;
            if (depth == 0) break;
            val += ic;
            continue;
          }
          val += ic;
          i += 1;
        }
        val += '\0';
        continue;
      }
      if (c == '$' && at(1) == '{') {
        val += '\0';   // 片段边界, 见 parser 的 interpolate
        i += 2;
        int depth = 1;
        while (depth > 0) {
          if (eof()) err("unterminated ${...} in string");
          char ic = src[i];
          if (ic == '\n' || ic == '\r') err("string literal cannot span lines");
          if (ic == '"') {           // 内层字符串: 原样跳过
            val += ic;
            i += 1;
            while (!eof() && src[i] != '"') {
              if (src[i] == '\\' && !eof()) {
                val += src[i++];
                if (eof()) break;
              }
              val += src[i++];
            }
            if (eof()) err("unterminated string inside ${...}");
            val += src[i++];         // 收尾的 "
            continue;
          }
          if (ic == '}') {
            --depth;
            i += 1;
            if (depth == 0) break;   // 收尾的 } 不进片段
            val += ic;
            continue;
          }
          if (ic == '{') ++depth;
          val += ic;
          i += 1;
        }
        val += '\0';
        continue;
      }
      if (c != '\\') {
        val += c;
        i += 1;
        continue;
      }
      i += 1;  // 反斜杠
      if (eof()) err("escape at end of input");
      char e = src[i];
      i += 1;
      switch (e) {
        case 'n': val += '\n'; break;
        case 't': val += '\t'; break;
        case 'r': val += '\r'; break;
        case '0': val += '\0'; break;
        case 'x': {
          if (i + 1 >= src.size() || hex_val(src[i]) < 0 || hex_val(src[i + 1]) < 0)
            err("\\x needs exactly two hex digits");
          int hi = hex_val(src[i]);
          int lo = hex_val(src[i + 1]);
          val += static_cast<char>((hi << 4) | lo);
          i += 2;
          break;
        }
        case '\\': val += '\\'; break;
        case '"': val += '"'; break;
        case '\'': val += '\''; break;
        // \$ 是字面美元符: 字符串插值用 ${, 想写字面的就得转义掉。
        case '$': val += '$'; break;
        case 'u': {
          if (eof() || src[i] != '{') err("\\u must be followed by {XXXX}");
          i += 1;
          uint32_t cp = 0;
          int digits = 0;
          while (!eof() && src[i] != '}') {
            int d = hex_val(src[i]);
            if (d < 0) err("\\u{...} accepts hex digits only");
            cp = cp * 16 + static_cast<uint32_t>(d);
            digits += 1;
            if (digits > 6) err("\\u{...} allows at most 6 hex digits");
            i += 1;
          }
          if (eof()) err("\\u{...} missing closing }");
          i += 1;  // }
          if (digits == 0) err("\\u{} has no digits");
          if (cp > 0x10FFFFu) err("\\u{...} code point exceeds U+10FFFF");
          append_utf8(val, cp);
          break;
        }
        default: {
          std::string m = "unknown escape \\";
          m += e;
          err(m);
        }
      }
    }
    emit(Token::K::Str, val);
  }

  void lex_op() {
    for (const char* op : kTwoCharOps) {
      if (src.size() - i >= 2 && src[i] == op[0] && src[i + 1] == op[1]) {
        i += 2;
        emit(Token::K::Op, op);
        return;
      }
    }
    char c = src[i];
    if (c != '\0' && std::strchr(kSingleOps, c) != nullptr) {
      i += 1;
      if (c == '(' || c == '[' || c == '{') bracket += 1;
      else if ((c == ')' || c == ']' || c == '}') && bracket > 0) bracket -= 1;
      emit(Token::K::Op, std::string(1, c));
      return;
    }
    char buf[kCharMsgCap];
    std::snprintf(buf, sizeof buf, "unrecognized character U+%04X",
                  static_cast<unsigned>(static_cast<unsigned char>(c)));
    err(buf);
  }

  void finish() {
    if (!out.empty() && out.back().kind != Token::K::Newline) emit(Token::K::Newline, "");
    while (levels.size() > 1) {
      levels.pop_back();
      emit(Token::K::Dedent, "");
    }
    emit(Token::K::Eof, "");
  }

  std::vector<Token> run() {
    // 跳过 UTF-8 BOM
    if (src.size() >= 3 && static_cast<unsigned char>(src[0]) == 0xEF &&
        static_cast<unsigned char>(src[1]) == 0xBB &&
        static_cast<unsigned char>(src[2]) == 0xBF) {
      i = 3;
    }
    while (!eof()) {
      if (at_line_start) {
        if (!begin_line()) break;
        if (at_line_start) continue;  // 空行 / 注释行
      }
      lex_line_rest();
    }
    finish();
    return out;
  }
};

}  // namespace

std::vector<Token> lex(const std::string& src, const std::string& file) {
  Lexer lx(src, file);
  return lx.run();
}
