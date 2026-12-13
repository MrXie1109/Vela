/**
 * \file runtime/builtins.cpp
 * \brief Vela 标准库内建实现。
 * 所有函数纯函数式: 不修改入参, 一律返回新值 (print / fs / time 之外)。
 */

#include "builtins.h"
#include "ioengine.h"
#include "net.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <random>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <mutex>
#include <cstring>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

// ---- 平台: os.hostname / os.pid ----
//
// Windows 上只声明这两个符号, 不引 windows.h —— 那头的 min/max 宏和 -Wall
// 噪音不值得 (同 bc_cache.cpp 的做法)。两个都在 kernel32 里, 不需要额外链接。
#if defined(_WIN32)
extern "C" __declspec(dllimport) unsigned long __stdcall
GetComputerNameA(char* buf, unsigned long* size);
extern "C" __declspec(dllimport) unsigned long __stdcall GetCurrentProcessId();
#else
#include <unistd.h>
#endif

// ---------------------------------------------------------------------------
// 公共小工具: 参数检查 + 报错信息
// ---------------------------------------------------------------------------

namespace {

const char* tag_name(const VP& v) {
  if (!v) return "nil";
  return tag_type_name(v->tag);
}

// "1st" .. "4th", then "5th" and beyond: plain ordinal suffix
std::string nth(size_t k) {
  static const char* suf[] = {"th", "st", "nd", "rd"};
  std::string s = std::to_string(k);
  size_t m = k % 100;
  if (m >= 11 && m <= 13) return s + "th";
  m = k % 10;
  return s + ((m <= 3 && m >= 1) ? suf[m] : "th");
}

void want_arity(const char* f, const std::vector<VP>& a, size_t n) {
  if (a.size() != n) {
    fail(std::string(f) + ": expected " + std::to_string(n) + " arguments, got " +
         std::to_string(a.size()) + " args");
  }
}

void want_list(const char* f, const VP& v, size_t pos) {
  if (!v || v->tag != Tag::List) {
    fail(std::string(f) + ": " + nth(pos) + "argument must be List, got " + tag_name(v) +
         " (" + repr(v) + ")");
  }
}

void want_str(const char* f, const VP& v, size_t pos) {
  if (!v || v->tag != Tag::Str) {
    fail(std::string(f) + ": " + nth(pos) + "argument must be Str, got " + tag_name(v) +
         " (" + repr(v) + ")");
  }
}

void want_map(const char* f, const VP& v, size_t pos) {
  if (!v || v->tag != Tag::Map) {
    fail(std::string(f) + ": " + nth(pos) + "argument must be Map, got " + tag_name(v) +
         " (" + repr(v) + ")");
  }
}

void want_int(const char* f, const VP& v, size_t pos) {
  if (!v || (v->tag != Tag::Int && v->tag != Tag::Float && v->tag != Tag::Bool)) {
    fail(std::string(f) + ": " + nth(pos) + "argument must be Int, got " + tag_name(v) +
         " (" + repr(v) + ")");
  }
}

void want_num(const char* f, const VP& v, size_t pos) {
  if (!is_num(v)) {
    fail(std::string(f) + ": " + nth(pos) + "argument must be a number, got " + tag_name(v) +
         " (" + repr(v) + ")");
  }
}

void want_fn(const char* f, const VP& v, size_t pos) {
  if (!v || (v->tag != Tag::Fn && v->tag != Tag::Builtin)) {
    fail(std::string(f) + ": " + nth(pos) + "argument must be a function, got " + tag_name(v) +
         " (" + repr(v) + ")");
  }
}

// Str 的 UTF-8 码点数 (首字节不是 10xxxxxx 的字节算一个码点)
size_t utf8_length(const std::string& s) {
  size_t n = 0;
  for (unsigned char c : s) {
    if ((c & 0xC0) != 0x80) ++n;
  }
  return n;
}

// str(x) / print(x) 用的文本形式: 字符串裸出, 其它按字面量。
std::string to_text(const VP& v) {
  if (!v) return "Nil";
  switch (v->tag) {
    case Tag::Str:   return v->s;
    case Tag::Int:   return std::to_string(v->i);
    case Tag::Bool:  return v->b ? "true" : "false";
    case Tag::Float: return repr(v);
    // 类型值: str(Int) 是 "Int", 和 print 看到的一致
    case Tag::TypeVal: return v->s;
    case Tag::Range:   return repr(v);
    default:         return repr(v);
  }
}

VP ok(const VP& v) { return mk_adt("Ok", std::vector<VP>{v}); }
VP err(const std::string& m) { return mk_adt("Err", std::vector<VP>{mk_str(m)}); }

// sort_by 的排序键: 数字或字符串, 且整列必须同族。
struct SortRow {
  VP      key;
  size_t  idx;
  VP      val;
};

bool key_is_number(const VP& k) { return k && (k->tag == Tag::Int || k->tag == Tag::Float); }
bool key_is_string(const VP& k) { return k && k->tag == Tag::Str; }

}  // namespace

// ---------------------------------------------------------------------------
// core
// ---------------------------------------------------------------------------

static VP fn_length(const std::vector<VP>& a) {
  want_arity("length", a, 1);
  const VP& v = a[0];
  if (v && v->tag == Tag::Str) return mk_int((int64_t)utf8_length(v->s));
  if (v && v->tag == Tag::List) return mk_int((int64_t)v->items.size());
  if (v && v->tag == Tag::Tuple) return mk_int((int64_t)v->items.size());
  // Map 收: 键数。没有第二种读法 —— Map 的大小就是有几个键。
  if (v && v->tag == Tag::Map) return mk_int((int64_t)map_entries(v).size());
  // 区间的长度是算出来的, 不用先物化成 List。
  if (v && v->tag == Tag::Range && v->items.size() == 2) {
    int64_t lo = as_int(v->items[0]);
    int64_t hi = as_int(v->items[1]);
    return mk_int(lo > hi ? 0 : hi - lo + 1);
  }
  // Record 还是不收: 字段数是个编译期概念, 运行期问它多半是想干别的
  // (遍历字段应该用 record.entries)。
  const char* hint = "";
  if (v && v->tag == Tag::Record) hint = "; use record.entries(r) then length(...)";
  fail("length: argument must be List, Tuple, Map or Str, got " +
       std::string(tag_name(v)) + " (" + repr(v) + ")" + hint);
}

static VP fn_append(const std::vector<VP>& a) {
  want_arity("append", a, 2);
  const VP& x = a[0];
  const VP& y = a[1];
  if (x && y && x->tag == Tag::List && y->tag == Tag::List) {
    std::vector<VP> out = x->items;
    out.insert(out.end(), y->items.begin(), y->items.end());
    return mk_list(std::move(out));
  }
  if (x && y && x->tag == Tag::Str && y->tag == Tag::Str) {
    return mk_str(x->s + y->s);
  }
  fail("append: both arguments must be List or both Str, got " + std::string(tag_name(x)) +
       " and " + tag_name(y));
}

static VP fn_type_of(const std::vector<VP>& a) {
  want_arity("type_of", a, 1);
  VP v = a[0];
  if (!v) return mk_str("Nil");
  switch (v->tag) {
    case Tag::Nil:     return mk_str("Nil");
    case Tag::Int:     return mk_str("Int");
    // 超出 int64 的数仍然报 Int: BigInt 是表示, 不是用户可见的类型。
    case Tag::BigInt:  return mk_str("Int");
    case Tag::Float:   return mk_str("Float");
    case Tag::Bool:    return mk_str("Bool");
    case Tag::Str:     return mk_str("Str");
    case Tag::List:    return mk_str("List");
    case Tag::Tuple:   return mk_str("Tuple");
    case Tag::Record:  return mk_str("Record");
    case Tag::Map:     return mk_str("Map");
    case Tag::Adt:     return mk_str("Adt");
    case Tag::Fn:      return mk_str("Fn");
    case Tag::Builtin: return mk_str("Builtin");
    case Tag::TypeVal: return mk_str(v->s);
    case Tag::Range:   return mk_str("Range");
    case Tag::Pending: return mk_str("Pending");
  }
  return mk_str("?");
}

static VP fn_char_code(const std::vector<VP>& a) {
  want_arity("char_code", a, 1);
  want_str("char_code", a[0], 1);
  const std::string& t = a[0]->s;
  if (t.empty()) fail("char_code: string is empty");
  // 取第一个 UTF-8 码点
  unsigned char b0 = (unsigned char)t[0];
  uint32_t cp = b0;
  int extra = 0;
  if (b0 >= 0xF0) { cp = b0 & 0x07u; extra = 3; }
  else if (b0 >= 0xE0) { cp = b0 & 0x0Fu; extra = 2; }
  else if (b0 >= 0xC0) { cp = b0 & 0x1Fu; extra = 1; }
  for (int k = 0; k < extra; ++k) {
    if (1 + (size_t)k >= t.size()) break;
    cp = (cp << 6) | ((unsigned char)t[1 + (size_t)k] & 0x3Fu);
  }
  return mk_int((int64_t)cp);
}

static VP fn_char_from(const std::vector<VP>& a) {
  want_arity("char_from", a, 1);
  want_int("char_from", a[0], 1);
  int64_t cp = as_int(a[0]);
  if (cp < 0 || cp > 0x10FFFF) fail("char_from: code point out of range: " + std::to_string(cp));
  std::string out;
  uint32_t c = (uint32_t)cp;
  if (c < 0x80u) {
    out += (char)c;
  } else if (c < 0x800u) {
    out += (char)(0xC0u | (c >> 6));
    out += (char)(0x80u | (c & 0x3Fu));
  } else if (c < 0x10000u) {
    out += (char)(0xE0u | (c >> 12));
    out += (char)(0x80u | ((c >> 6) & 0x3Fu));
    out += (char)(0x80u | (c & 0x3Fu));
  } else {
    out += (char)(0xF0u | (c >> 18));
    out += (char)(0x80u | ((c >> 12) & 0x3Fu));
    out += (char)(0x80u | ((c >> 6) & 0x3Fu));
    out += (char)(0x80u | (c & 0x3Fu));
  }
  return mk_str(out);
}

// ---------------------------------------------------------------------------
// 类型转换 Str / Int / Float / Bool
// ---------------------------------------------------------------------------
//
// 四个大写名字, 同时是类型 (标注里能用) 和值 (可调用)。值那半边在
// install_builtins 里做成类型值, builtin_id 指回这里的四个内建。
//
// 语义是和用户商定的那套, 不是"尽量成功":
//   Str(x)   == str(x), 文本形式和 print 一样
//   Int(x)   Int 原样; Float 向零截断 (NaN / 溢出是错误); Bool 是 1/0;
//            Str 严格解析 [+-]?[0-9]+, 整串吃完, 失败是运行时错误 ——
//            "解析失败给 0" 会把脏输入变成看起来合法的数据, 那比报错糟得多。
//            要软结果就用 string.parse_int, 它给 Err。
//   Float(x) Int 提升; Float 原样; Bool 是 1.0/0.0; Str 严格解析 (尾随空格放行,
//            和 string.parse_float 一致), 失败是运行时错误
//   Bool(x)  Bool 原样; Int 非 0; Float 非 0 (NaN 算 true);
//            Str 只认 "true"/"false" —— Vela 没有 truthy, 条件位置只收 Bool,
//            所以这里绝不做"非空即真"的隐式判断
// 定义在文件后半的 "数值表示边界" 一节, 那里是 double -> Int 的唯一出口。
static int64_t trunc_to_int(const char* f, double d);

static VP fn_conv_str(const std::vector<VP>& a) {
  want_arity("Str", a, 1);
  return mk_str(to_text(a[0]));
}

// [+-]?[0-9]+, 整串吃完, 不许空白。一律按负数累加 (INT64_MIN 比 INT64_MAX
// 多一格), 溢出必须在乘之前判 —— 和 lib/std/string.vela 的 parse_int 同一条规则。
static int64_t parse_int_strict(const char* f, const std::string& t) {
  const std::string where = std::string(f) + ": cannot convert \"" + t + "\" to Int";
  size_t i = 0;
  bool   neg = false;
  bool   saw_sign = false;
  if (i < t.size() && (t[i] == '+' || t[i] == '-')) {
    neg = (t[i] == '-');
    saw_sign = true;
    ++i;
  }
  if (i >= t.size())
    fail(where + (saw_sign ? ": sign without digits" : ": empty string"));
  const int64_t lim = -(int64_t)922337203685477580;   // -(INT64_MAX / 10)
  int64_t acc = 0;
  for (; i < t.size(); ++i) {
    const char c = t[i];
    if (c < '0' || c > '9') fail(where + ": non-digit characters");
    const int d = c - '0';
    if (acc < lim || (acc == lim && d > (neg ? 8 : 7)))
      fail(where + ": out of Int range");
    acc = acc * 10 - d;
  }
  return neg ? acc : -acc;
}

static VP fn_conv_int(const std::vector<VP>& a) {
  want_arity("Int", a, 1);
  const VP& v = a[0];
  if (!v) fail("Int: cannot convert Nil to Int");
  switch (v->tag) {
    case Tag::Int:   return mk_int(v->i);
    case Tag::Float: return mk_int(trunc_to_int("Int", v->f));
    case Tag::Bool:  return mk_int(v->b ? 1 : 0);
    case Tag::Str:   return mk_int(parse_int_strict("Int", v->s));
    default: break;
  }
  fail(std::string("Int: cannot convert ") + tag_type_name(v->tag) + " to Int (" + repr(v) + ")");
}

static VP fn_conv_float(const std::vector<VP>& a) {
  want_arity("Float", a, 1);
  const VP& v = a[0];
  if (!v) fail("Float: cannot convert Nil to Float");
  switch (v->tag) {
    case Tag::Float: return mk_float(v->f);
    case Tag::Int:   return mk_float((double)v->i);
    case Tag::Bool:  return mk_float(v->b ? 1.0 : 0.0);
    case Tag::Str: {
      const std::string& t = v->s;
      if (t.empty()) fail("Float: cannot convert \"\" to Float: empty string");
      errno = 0;
      char* end = nullptr;
      const double d = std::strtod(t.c_str(), &end);
      if (end == t.c_str())
        fail("Float: cannot convert \"" + t + "\" to Float: not a number");
      while (end && *end == ' ') ++end;
      if (end && *end != '\0')
        fail("Float: cannot convert \"" + t + "\" to Float: trailing characters: \"" +
             std::string(end) + "\"");
      if (errno == ERANGE && (d == HUGE_VAL || d == -HUGE_VAL))
        fail("Float: cannot convert \"" + t + "\" to Float: out of double range");
      return mk_float(d);
    }
    default: break;
  }
  fail(std::string("Float: cannot convert ") + tag_type_name(v->tag) + " to Float (" + repr(v) +
       ")");
}

static VP fn_conv_bool(const std::vector<VP>& a) {
  want_arity("Bool", a, 1);
  const VP& v = a[0];
  if (!v) fail("Bool: cannot convert Nil to Bool");
  switch (v->tag) {
    case Tag::Bool:  return mk_bool(v->b);
    case Tag::Int:   return mk_bool(v->i != 0);
    case Tag::Float: return mk_bool(v->f != 0.0);
    case Tag::Str:
      if (v->s == "true") return mk_bool(true);
      if (v->s == "false") return mk_bool(false);
      fail("Bool: cannot convert \"" + v->s + "\" to Bool (expected \"true\" or \"false\")");
    default: break;
  }
  fail(std::string("Bool: cannot convert ") + tag_type_name(v->tag) + " to Bool (" + repr(v) +
       ")");
}

// ---------------------------------------------------------------------------
// format
// ---------------------------------------------------------------------------
//
// 语义照抄 lib/std/core.vela 里那份 Vela 实现 (原来要 import std.core 才有,
// 现在和 print 同级):
//   * `{}` 按顺序吃掉一个参数, 替换成 str(参数)
//   * 参数不够: 多出来的 `{}` 原样留在输出里 —— 这是老实现的行为
//     (`format_take` 在 args 为空时 acc + "{}"), 不是出错
//   * 参数多了: 用不完的直接丢掉, 不报错
//   * 其它字符原样
// 按字节扫而不是先拆成码点: '{' '}' 是 ASCII, UTF-8 里绝不会出现在多字节
// 序列的后续字节上, 两种扫法逐字节等价, 少一次 chars() 的分配。
// ---------- format-spec (C++20 std::format 的子集) ----------
//
// 语法: {[[fill]align][sign][#][0][width][.precision][type]}
//   align  < 左  > 右  ^ 居中      fill 是 align 前面那一个字符
//   sign   +  -  空格              #     前缀 (0x / 0b / 0o)
//   0      补零而不是补空格
//   width  最小宽度
//   .prec  浮点小数位 / 字符串截断
//   type   整数 b B o d x X, 浮点 a e E f F g G, 通用 s
//
// 写错了**报错**而不是原样输出 —— 以前 `{:<8}` 会被吐回模板里, 参数还静默
// 少一个, 那种错没人看得见。
struct FmtSpec {
  char fill = ' ';
  char align = 0;      // '<' '>' '^'
  char sign = 0;       // '+' '-' ' '
  bool alt = false;    // '#'
  bool zero = false;   // '0'
  int  width = 0;
  int  prec = -1;
  char type = 0;
};

bool parse_spec(const std::string& s, FmtSpec& sp) {
  size_t i = 0;
  auto is_align = [](char c) { return c == '<' || c == '>' || c == '^'; };
  if (s.size() >= 2 && is_align(s[1])) {
    sp.fill = s[0];
    sp.align = s[1];
    i = 2;
  } else if (i < s.size() && is_align(s[i])) {
    sp.align = s[i++];
  }
  if (i < s.size() && (s[i] == '+' || s[i] == '-' || s[i] == ' ')) sp.sign = s[i++];
  if (i < s.size() && s[i] == '#') { sp.alt = true; ++i; }
  if (i < s.size() && s[i] == '0') { sp.zero = true; ++i; }
  while (i < s.size() && std::isdigit((unsigned char)s[i]))
    sp.width = sp.width * 10 + (s[i++] - '0');
  if (i < s.size() && s[i] == '.') {
    ++i;
    sp.prec = 0;
    while (i < s.size() && std::isdigit((unsigned char)s[i]))
      sp.prec = sp.prec * 10 + (s[i++] - '0');
  }
  if (i < s.size()) {
    char c = s[i++];
    static const std::string kTypes = "bBodxXaAeEfFgGs";
    if (kTypes.find(c) == std::string::npos) return false;
    sp.type = c;
  }
  return i == s.size();
}

// 把 body 按 spec 摆好: 补齐、对齐、补零。
static std::string pad_to(const std::string& body, const std::string& prefix,
                          const FmtSpec& sp) {
  const int total = (int)(body.size() + prefix.size());
  if (sp.width <= total) return prefix + body;
  const int n = sp.width - total;
  if (sp.zero && !sp.align) {
    // 补零写在正负号/前缀后面: -007 不是 00-7
    return prefix + std::string(n, '0') + body;
  }
  const char align = sp.align ? sp.align : '<';
  if (align == '>') return std::string(n, sp.fill) + prefix + body;
  if (align == '^') {
    const int l = n / 2;
    return std::string(l, sp.fill) + prefix + body + std::string(n - l, sp.fill);
  }
  return prefix + body + std::string(n, sp.fill);
}

static std::string spec_int(int64_t v, const FmtSpec& sp) {
  std::string body, prefix;
  const bool neg = v < 0;
  uint64_t u = neg ? (uint64_t)(-(v + 1)) + 1 : (uint64_t)v;
  const char base = sp.type ? sp.type : 'd';
  auto digits = [&](unsigned b, bool upper) {
    std::string out;
    if (u == 0) out = "0";
    while (u) {
      unsigned d = (unsigned)(u % b);
      out += (char)(d < 10 ? '0' + d : (upper ? 'A' : 'a') + (d - 10));
      u /= b;
    }
    std::reverse(out.begin(), out.end());
    return out;
  };
  switch (base) {
    case 'b': body = digits(2, false);  if (sp.alt) prefix = "0b"; break;
    case 'B': body = digits(2, true);   if (sp.alt) prefix = "0B"; break;
    case 'o': body = digits(8, false);  if (sp.alt) prefix = "0o"; break;
    case 'x': body = digits(16, false); if (sp.alt) prefix = "0x"; break;
    case 'X': body = digits(16, true);  if (sp.alt) prefix = "0X"; break;
    default:  body = digits(10, false);
  }
  std::string sign_s;
  if (neg) sign_s = "-";
  else if (sp.sign == '+') sign_s = "+";
  else if (sp.sign == ' ') sign_s = " ";
  return pad_to(body, sign_s + prefix, sp);
}

static std::string spec_float(double d, const FmtSpec& sp) {
  const char type = sp.type ? sp.type : 'g';
  char buf[64];
  std::string body;
  const int prec = sp.prec < 0 ? 6 : sp.prec;
  if (type == 'f' || type == 'F') {
    std::snprintf(buf, sizeof buf, "%.*f", prec, d);
    body = buf;
  } else if (type == 'e' || type == 'E') {
    std::snprintf(buf, sizeof buf, "%.*e", prec, d);
    body = buf;
    if (type == 'E')
      for (char& c : body) c = (char)std::toupper((unsigned char)c);
  } else if (type == 'a' || type == 'A') {
    std::snprintf(buf, sizeof buf, "%a", d);
    body = buf;
  } else if (sp.prec >= 0) {
    std::snprintf(buf, sizeof buf, "%.*g", prec, d);
    body = buf;
  } else {
    body = to_text(mk_float(d));
  }
  std::string sign_s;
  if (!body.empty() && body[0] == '-') { sign_s = "-"; body.erase(0, 1); }
  else if (sp.sign == '+') sign_s = "+";
  else if (sp.sign == ' ') sign_s = " ";
  return pad_to(body, sign_s, sp);
}

static std::string apply_spec(const VP& v, const FmtSpec& sp, std::string& why) {
  if (v && (v->tag == Tag::Int || v->tag == Tag::BigInt)) {
    if (v->tag == Tag::BigInt) return pad_to(to_text(v), "", sp);
    if (sp.type && std::string("bBodxX").find(sp.type) == std::string::npos) {
      why = std::string("integer cannot use type `") + sp.type + "`";
      return std::string();
    }
    return spec_int(v->i, sp);
  }
  if (v && v->tag == Tag::Float) {
    if (sp.type && std::string("aAeEfFgG").find(sp.type) == std::string::npos) {
      why = std::string("float cannot use type `") + sp.type + "`";
      return std::string();
    }
    return spec_float(v->f, sp);
  }
  // 其余类型: 先转文本, 只支持对齐 / 宽度 / 截断。
  std::string body = to_text(v);
  if (sp.prec >= 0 && (int)body.size() > sp.prec) {
    // 截断按码点走, 别把 UTF-8 切一半
    int n = 0;
    size_t i = 0;
    while (i < body.size() && n < sp.prec) {
      unsigned char c = (unsigned char)body[i];
      i += (c < 0x80) ? 1 : (c < 0xE0) ? 2 : (c < 0xF0) ? 3 : 4;
      ++n;
    }
    body.resize(i);
  }
  return pad_to(body, "", sp);
}

static VP fn_format(const std::vector<VP>& a) {
  want_arity("format", a, 2);
  want_str("format", a[0], 1);
  want_list("format", a[1], 2);
  const std::string& t = a[0]->s;
  const auto&        xs = a[1]->items;
  std::string out;
  out.reserve(t.size() + 16);
  size_t ai = 0;
  for (size_t i = 0; i < t.size();) {
    const char ch = t[i];
    if (ch == '{' && i + 1 < t.size() && t[i + 1] == '{') { out += '{'; i += 2; continue; }
    if (ch == '}' && i + 1 < t.size() && t[i + 1] == '}') { out += '}'; i += 2; continue; }
    if (ch != '{') { out += ch; ++i; continue; }
    // {[arg-id][:spec]}
    size_t j = i + 1;
    size_t id = 0;
    bool has_id = false;
    while (j < t.size() && std::isdigit((unsigned char)t[j])) {
      id = id * 10 + (size_t)(t[j] - '0');
      has_id = true;
      ++j;
    }
    std::string spec;
    if (j < t.size() && t[j] == ':') {
      size_t b = ++j;
      int depth = 0;
      while (j < t.size()) {
        if (t[j] == '{') ++depth;
        else if (t[j] == '}') { if (depth == 0) break; --depth; }
        ++j;
      }
      spec = t.substr(b, j - b);
    }
    if (j >= t.size() || t[j] != '}')
      return err("format: unbalanced `{` at offset " + std::to_string(i));
    i = j + 1;
    const size_t k = has_id ? id : ai++;
    if (k >= xs.size())
      return err("format: no argument " + std::to_string(k) + " (only " +
                 std::to_string(xs.size()) + " given)");
    FmtSpec sp;
    if (!parse_spec(spec, sp))
      return err("format: bad spec `" + spec + "`");
    std::string why;
    std::string body = apply_spec(force(xs[k]), sp, why);
    if (!why.empty()) return err("format: " + why);
    out += body;
  }
  // 参数给多了也是错: 静默丢掉意味着模板漏写了一个 {}, 那种 bug 只能靠肉眼
  if (ai < xs.size())
    return err("format: " + std::to_string(xs.size() - ai) +
               " unused argument(s)");
  return mk_str(std::move(out));
}

// format_value(v, spec) -> Str
// 插值 `f"{x:>8}"` 编译成这个调用, 和 format 共用同一套 spec。
static VP fn_format_value(const std::vector<VP>& a) {
  want_arity("format_value", a, 2);
  want_str("format_value", a[1], 2);
  FmtSpec sp;
  if (!parse_spec(a[1]->s, sp))
    return err("format: bad spec `" + a[1]->s + "`");
  std::string why;
  std::string body = apply_spec(force(a[0]), sp, why);
  if (!why.empty()) return err("format: " + why);
  return mk_str(std::move(body));
}

// type(x): 返回类型值。Pending 在 type_value_of 里先 force —— 问的是值,
// 不是"还没算出来"。
static VP fn_type(const std::vector<VP>& a) {
  want_arity("type", a, 1);
  return type_value_of(a[0]);
}

static VP fn_print(const std::vector<VP>& a) {
  want_arity("print", a, 1);
  // 输出走有序通道: 按提交顺序写, 提交完就返回。调用方不阻塞,
  // 整行原子性由通道的串行执行保证, 不需要额外的锁。
  std::string line = to_text(a[0]);
  return mk_pending(io_ordered([line]() -> VP {
    std::cout << line << '\n';
    std::cout.flush();
    return mk_nil();
  }));
}

static VP fn_assert(const std::vector<VP>& a) {
  want_arity("assert", a, 2);
  want_str("assert", a[1], 2);
  if (!truthy(a[0])) fail(a[1]->s);
  return mk_nil();
}

// ---------------------------------------------------------------------------
// list
// ---------------------------------------------------------------------------

// filter 和 sort_by 是内建里仅剩的两个需要回调用户函数的地方。
// map 不在这里: 标准库用 `for x in xs => f(x)` 写, 那条路能自动分片。
// 回调一律走 bc_call_value: 实参是字节码闭包, 只有 VM 能执行它 —— 这也是
// 树遍历求值器不再参与批量执行的关键一步。它内部另起一个 VM 实例, 所以在这里
// (VM::step 的 Op::Call 里) 调它是安全的, 见 bc_vm.cpp。

static VP fn_list_filter(const std::vector<VP>& a) {
  want_arity("list.filter", a, 2);
  want_list("list.filter", a[0], 1);
  want_fn("list.filter", a[1], 2);
  std::vector<VP> out;
  for (const VP& x : a[0]->items) {
    if (truthy(bc_call_value(a[1], std::vector<VP>{x}))) out.push_back(x);
  }
  return mk_list(std::move(out));
}

static VP fn_list_sort_by(const std::vector<VP>& a) {
  want_arity("list.sort_by", a, 2);
  want_list("list.sort_by", a[0], 1);
  want_fn("list.sort_by", a[1], 2);

  std::vector<SortRow> rows;
  rows.reserve(a[0]->items.size());
  for (size_t k = 0; k < a[0]->items.size(); ++k) {
    VP v = a[0]->items[k];
    VP key = bc_call_value(a[1], std::vector<VP>{v});
    if (!key_is_number(key) && !key_is_string(key)) {
      fail("list.sort_by: sort key must be number or string, got " + nth(k + 1) + " element returned " +
           std::string(tag_name(key)) + " (" + repr(key) + ")");
    }
    rows.push_back(SortRow{key, k, v});
  }

  // 键族混用没有全序, 直接报错, 不猜。
  bool any_num = false, any_str = false;
  for (const SortRow& r : rows) {
    if (key_is_number(r.key)) any_num = true;
    if (key_is_string(r.key)) any_str = true;
  }
  if (any_num && any_str) {
    fail("list.sort_by: sort keys mix numbers and strings");
  }

  std::stable_sort(rows.begin(), rows.end(), [](const SortRow& l, const SortRow& r) {
    if (key_is_number(l.key)) return as_float(l.key) < as_float(r.key);
    return as_str(l.key) < as_str(r.key);
  });

  std::vector<VP> out;
  out.reserve(rows.size());
  for (const SortRow& r : rows) out.push_back(r.val);
  return mk_list(std::move(out));
}

// ---------------------------------------------------------------------------
// map
// ---------------------------------------------------------------------------

static VP fn_map_get(const std::vector<VP>& a) {
  want_arity("map.get", a, 3);
  want_map("map.get", a[0], 1);
  VP v = map_get(a[0], a[1]);
  return v ? v : a[2];
}

static VP fn_map_set(const std::vector<VP>& a) {
  want_arity("map.set", a, 3);
  want_map("map.set", a[0], 1);
  return map_set(a[0], a[1], a[2]);
}

// ---------------------------------------------------------------------------
// string
// ---------------------------------------------------------------------------

// ---------------------------------------------------------------------------
// io (标准流)
// ---------------------------------------------------------------------------

// io.read_line() -> Ok(Str) | Err(Str)
//
// 同步读一行。这里不能走有序队列: 队列是「提交完就走」的, 而我们要的是
// 阻塞到有输入为止。反过来, 读之前必须 io_drain(), 否则前面 print 的提示语
// 可能还排在队列里没落地, 用户看到的是空白光标。
//
// 行尾的 \n 去掉; Windows 的 \r\n 也要去掉 \r, 不然每行都拖一个回车。
// EOF(含读到半行就到头之后的下一次调用) 返回 Err("eof")。
// io.write_err(s): 写 stderr。和 print 一样补换行, 区别只在通道和 "不等"。
// stderr 不缓冲, 直接同步写: 报错信息晚到就没有意义了。
// io.read_all() -> Ok(Str) | Err(Str)
//
// 一路读到 EOF。一个字节都没读到就报 Err("eof") —— 和 read_line 同一条规矩,
// 调用方只需要认一种终止信号, 不用为"空流"单独写一支。
//
// 读之前 io_drain(): 前面的 print 可能还排在队列里, 不等它们落地就开始读,
// 用户看到的顺序就是错的。
// io.write(s): 写 stdout, 不换行。
// 故意不 flush: "写到哪儿" 和 "什么时候落地" 是两件事, 后者交给 io.flush。
// 走有序通道, 所以和 print 之间的先后由通道的提交顺序定, 不用自己排队。
// io.flush(): 先把有序通道灌干, 再刷 stdout。
// 顺序不能反: 只刷 stdout 而队列里还压着没执行的写, 刷出去的是旧的。
// ---------------------------------------------------------------------------
// fs
// ---------------------------------------------------------------------------

// fs.exists(path) -> Bool
// 不值当为它开一个 future: 一次 stat 而已, 结果还要立刻拿去分支。
// 任何错误(权限、坏路径)都算"不存在" —— 这个函数回答的是"能不能用", 不是"为什么"。
// fs.list_dir(path) -> Ok(List(Str)) | Err(Str)
// 只列一层, 不含 "." / "..", 按文件名字典序排 —— 顺序由这里定死, 调用方
// 不用再排一遍, 也不会因为文件系统返回顺序不同而抖。
static VP fn_fs_list_dir(const std::vector<VP>& a) {
  want_arity("fs.list_dir", a, 1);
  want_str("fs.list_dir", a[0], 1);
  std::string path = a[0]->s;
  return mk_pending(io_parallel([path]() -> VP {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::path dir = fs::u8path(path);
    if (!fs::is_directory(dir, ec) || ec) return err("open failed: " + path);
    std::vector<std::string> names;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
      std::string name = it->path().filename().u8string();
      if (name == "." || name == "..") continue;
      names.push_back(name);
    }
    if (ec) return err("read failed: " + path);
    std::sort(names.begin(), names.end());
    std::vector<VP> out;
    out.reserve(names.size());
    for (const auto& n : names) out.push_back(mk_str(n));
    return ok(mk_list(std::move(out)));
  }));
}

// ---------------------------------------------------------------------------
// fs (续): 读行、写行、追加、目录、复制改名、遍历、元数据、临时目录
// ---------------------------------------------------------------------------

// 一条统一的失败消息: 做了什么 + 哪个路径 + 系统怎么说。
// Err 里就只有这一条文本, 调用方拿去打日志还是给用户看都够用。
static std::string fs_fail(const char* what, const std::string& path,
                           const std::error_code& ec) {
  std::string m = std::string(what) + ": " + path;
  if (ec) {
    // Windows 的系统消息带句号还带换行, 直接拼进 Err 会把一行日志撑成两行。
    std::string why = ec.message();
    while (!why.empty() && (why.back() == '\n' || why.back() == '\r' || why.back() == ' '))
      why.pop_back();
    m += " (" + why + ")";
  }
  return m;
}

// fs.append_file(path, s) -> Ok(Nil) | Err(Str)
static VP fn_fs_append_file(const std::vector<VP>& a) {
  want_arity("fs.append_file", a, 2);
  want_str("fs.append_file", a[0], 1);
  want_str("fs.append_file", a[1], 2);
  std::string path    = a[0]->s;
  std::string content = a[1]->s;
  return mk_pending(io_parallel([path, content]() -> VP {
    std::ofstream out(path, std::ios::binary | std::ios::app);
    if (!out) return err("open failed: " + path);
    out.write(content.data(), (std::streamsize)content.size());
    out.flush();
    if (!out) return err("write failed: " + path);
    return ok(mk_nil());
  }));
}

// fs.read_lines(path) -> Ok(List(Str)) | Err(Str)
// 行尾一律去掉, \n 和 \r\n 都认 —— 文件是别人写的, 平台不确定。
// 末尾没有换行的最后一行也是一行; 而末尾有换行时不额外补一个空行
// (那是分隔符, 不是内容), 这点和 string.split_lines 的判定一致。
static VP fn_fs_read_lines(const std::vector<VP>& a) {
  want_arity("fs.read_lines", a, 1);
  want_str("fs.read_lines", a[0], 1);
  std::string path = a[0]->s;
  return mk_pending(io_parallel([path]() -> VP {
    std::ifstream in(path, std::ios::binary);
    if (!in) return err("open failed: " + path);
    std::vector<VP> lines;
    std::string line;
    while (std::getline(in, line)) {
      if (!line.empty() && line.back() == '\r') line.pop_back();
      lines.push_back(mk_str(line));
    }
    if (in.bad()) return err("read failed: " + path);
    return ok(mk_list(std::move(lines)));
  }));
}

// fs.write_lines(path, xs) -> Ok(Nil) | Err(Str)
// 每行一个, 末尾补换行: 写出来的东西再读回来必须还是那几行,
// 少一个换行的话最后一行会跟下一段内容粘在一起。
static VP fn_fs_write_lines(const std::vector<VP>& a) {
  want_arity("fs.write_lines", a, 2);
  want_str("fs.write_lines", a[0], 1);
  want_list("fs.write_lines", a[1], 2);
  std::string path = a[0]->s;
  std::string body;
  for (const VP& v : a[1]->items) {
    if (!v || v->tag != Tag::Str)
      fail("fs.write_lines: 2nd argument must be List of Str, got an element of type " +
           std::string(tag_name(v)));
    body += v->s;
    body += '\n';
  }
  return mk_pending(io_parallel([path, body]() -> VP {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) return err("open failed: " + path);
    out.write(body.data(), (std::streamsize)body.size());
    out.flush();
    if (!out) return err("write failed: " + path);
    return ok(mk_nil());
  }));
}

// fs.copy(from, to) -> Ok(Nil) | Err(Str)
// 目标是普通文件, 原样覆盖 (copy_options::overwrite_existing); 复制目录要另说,
// 这里只做文件 —— 想整棵树搬走, walk + copy 是显式写出来的更好。
static VP fn_fs_copy(const std::vector<VP>& a) {
  want_arity("fs.copy", a, 2);
  want_str("fs.copy", a[0], 1);
  want_str("fs.copy", a[1], 2);
  std::string from = a[0]->s;
  std::string to   = a[1]->s;
  return mk_pending(io_parallel([from, to]() -> VP {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::copy_file(fs::u8path(from), fs::u8path(to), fs::copy_options::overwrite_existing, ec);
    if (ec) return err(fs_fail("copy failed", from + " -> " + to, ec));
    return ok(mk_nil());
  }));
}

// fs.rename(from, to) -> Ok(Nil) | Err(Str)
// 改名和移动是同一件事; 不覆盖目标 —— 目标已存在时 Windows 和 POSIX 的
// rename 行为不同, 与其挑一个当语义, 不如让 Err 说清楚。
static VP fn_fs_rename(const std::vector<VP>& a) {
  want_arity("fs.rename", a, 2);
  want_str("fs.rename", a[0], 1);
  want_str("fs.rename", a[1], 2);
  std::string from = a[0]->s;
  std::string to   = a[1]->s;
  return mk_pending(io_parallel([from, to]() -> VP {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::rename(fs::u8path(from), fs::u8path(to), ec);
    if (ec) return err(fs_fail("rename failed", from + " -> " + to, ec));
    return ok(mk_nil());
  }));
}

// fs.mkdir(path) -> Ok(Nil) | Err(Str)
// 只建一层: 父目录不存在就是 Err。要递归用 mkdir_all, 两个名字分开,
// 免得"建目录"这一个词背两种失败概率完全不同的语义。
static VP fn_fs_mkdir(const std::vector<VP>& a) {
  want_arity("fs.mkdir", a, 1);
  want_str("fs.mkdir", a[0], 1);
  std::string path = a[0]->s;
  return mk_pending(io_parallel([path]() -> VP {
    namespace fs = std::filesystem;
    std::error_code ec;
    bool made = fs::create_directory(fs::u8path(path), ec);
    if (ec) return err(fs_fail("mkdir failed", path, ec));
    if (!made) return err("mkdir failed: " + path + " (already exists)");
    return ok(mk_nil());
  }));
}

// fs.mkdir_all(path) -> Ok(Nil) | Err(Str)
static VP fn_fs_mkdir_all(const std::vector<VP>& a) {
  want_arity("fs.mkdir_all", a, 1);
  want_str("fs.mkdir_all", a[0], 1);
  std::string path = a[0]->s;
  return mk_pending(io_parallel([path]() -> VP {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::create_directories(fs::u8path(path), ec);
    if (ec) return err(fs_fail("mkdir_all failed", path, ec));
    return ok(mk_nil());
  }));
}

// fs.remove_dir(path) -> Ok(Nil) | Err(Str)
// 非空目录是 Err: 递归删要显式写 remove_dir_all, 别让一个手滑把树删了。
static VP fn_fs_remove_dir(const std::vector<VP>& a) {
  want_arity("fs.remove_dir", a, 1);
  want_str("fs.remove_dir", a[0], 1);
  std::string path = a[0]->s;
  return mk_pending(io_parallel([path]() -> VP {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::path p = fs::u8path(path);
    if (!fs::is_directory(p, ec) || ec) return err("not a directory: " + path);
    bool gone = fs::remove(p, ec);
    if (ec) return err(fs_fail("remove_dir failed", path, ec));
    if (!gone) return err("remove_dir failed: " + path + " (not empty)");
    return ok(mk_nil());
  }));
}

// fs.remove_dir_all(path) -> Ok(Nil) | Err(Str)
// 目录不存在也算成功: 这个函数回答的是"这个目录还在不在", 而不是"我删了几样"。
static VP fn_fs_remove_dir_all(const std::vector<VP>& a) {
  want_arity("fs.remove_dir_all", a, 1);
  want_str("fs.remove_dir_all", a[0], 1);
  std::string path = a[0]->s;
  return mk_pending(io_parallel([path]() -> VP {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::remove_all(fs::u8path(path), ec);
    if (ec) return err(fs_fail("remove_dir_all failed", path, ec));
    return ok(mk_nil());
  }));
}

// fs.walk(path) -> Ok(List(Str)) | Err(Str)
// 递归列出所有普通文件, 路径相对传入的目录, 分隔符统一成 /。
// 顺序定死 (字典序): 同一棵树两次走出来的结果必须一样, 否则断言没法写。
static VP fn_fs_walk(const std::vector<VP>& a) {
  want_arity("fs.walk", a, 1);
  want_str("fs.walk", a[0], 1);
  std::string path = a[0]->s;
  return mk_pending(io_parallel([path]() -> VP {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::path root = fs::u8path(path);
    if (!fs::is_directory(root, ec) || ec) return err("not a directory: " + path);
    std::vector<std::string> found;
    fs::recursive_directory_iterator it(root, ec), end;
    for (; !ec && it != end; it.increment(ec)) {
      std::error_code iec;
      if (!it->is_regular_file(iec) || iec) continue;
      std::string rel = it->path().lexically_relative(root).u8string();
      if (rel.empty()) continue;
      // 相对路径里的分隔符是平台相关的, 这里统一成 /: 返回值的形状
      // 不该随平台变。
      std::replace(rel.begin(), rel.end(), '\\', '/');
      found.push_back(rel);
    }
    if (ec) return err(fs_fail("walk failed", path, ec));
    std::sort(found.begin(), found.end());
    std::vector<VP> out;
    out.reserve(found.size());
    for (const auto& n : found) out.push_back(mk_str(n));
    return ok(mk_list(std::move(out)));
  }));
}

// fs.metadata(path) -> Ok(Record) | Err(Str)
// { size: Int, is_file: Bool, is_dir: Bool, mtime_ms: Int }
//
// size 只对普通文件有意义, 目录给 0 —— 目录的"大小"是分配到多少块,
// 拿它跟文件比是错的。mtime 换成毫秒 epoch: 跟 time.now_ms 同一个刻度,
// 想算"多久之前改的"直接减。
static VP fn_fs_metadata(const std::vector<VP>& a) {
  want_arity("fs.metadata", a, 1);
  want_str("fs.metadata", a[0], 1);
  std::string path = a[0]->s;
  return mk_pending(io_parallel([path]() -> VP {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::path p = fs::u8path(path);
    fs::file_status st = fs::status(p, ec);
    if (ec || st.type() == fs::file_type::not_found) return err("stat failed: " + path);
    bool is_file = fs::is_regular_file(st);
    bool is_dir  = fs::is_directory(st);
    uintmax_t size = 0;
    if (is_file) {
      size = fs::file_size(p, ec);
      if (ec) { ec.clear(); size = 0; }
    }
    int64_t mtime_ms = 0;
    auto ftime = fs::last_write_time(p, ec);
    if (!ec) {
      // file_time_type 的时钟起点是"实现自己挑的", 不能直接读成 epoch。
      // 拿"现在"当支点平移一次就落到 system_clock 上了。
      auto sys_tp = std::chrono::time_point_cast<std::chrono::milliseconds>(
          std::chrono::system_clock::now() +
          (ftime - fs::file_time_type::clock::now()));
      mtime_ms = (int64_t)sys_tp.time_since_epoch().count();
    }
    std::vector<std::pair<std::string, VP>> fields;
    fields.push_back({"size", mk_int((int64_t)size)});
    fields.push_back({"is_file", mk_bool(is_file)});
    fields.push_back({"is_dir", mk_bool(is_dir)});
    fields.push_back({"mtime_ms", mk_int(mtime_ms)});
    return ok(mk_record(std::move(fields)));
  }));
}

// fs.canonicalize(path) -> Ok(Str) | Err(Str)
// 绝对 + 去掉 . / .. + 解开符号链接。要的是"同一个东西的规范名字",
// 所以路径必须真的存在 —— 不存在就没有规范名字, 给 Err 而不是猜一个。
static VP fn_fs_canonicalize(const std::vector<VP>& a) {
  want_arity("fs.canonicalize", a, 1);
  want_str("fs.canonicalize", a[0], 1);
  std::string path = a[0]->s;
  return mk_pending(io_parallel([path]() -> VP {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::path out = fs::canonical(fs::u8path(path), ec);
    if (ec) return err(fs_fail("canonicalize failed", path, ec));
    std::string s = out.u8string();
    std::replace(s.begin(), s.end(), '\\', '/');
    return ok(mk_str(s));
  }));
}

// fs.cwd() -> Str
// 立刻要拿来拼路径, 不值得开 future: 一次 getcwd。
// fs.temp_dir() -> Str
// fs.mkdtemp(prefix) -> Ok(Str) | Err(Str)
// 在系统临时目录下建一个唯一目录。唯一性不靠随机数的质量, 靠 create_directory
// 的原子性: 撞上了它会失败, 换一个名字再试。1000 次还撞, 那说明临时目录
// 已经不能写了。
static VP fn_fs_mkdtemp(const std::vector<VP>& a) {
  want_arity("fs.mkdtemp", a, 1);
  want_str("fs.mkdtemp", a[0], 1);
  std::string prefix = a[0]->s;
  return mk_pending(io_parallel([prefix]() -> VP {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::path base = fs::temp_directory_path(ec);
    if (ec) return err(fs_fail("mkdtemp failed", prefix, ec));
    long long stamp =
        (long long)std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now().time_since_epoch())
            .count();
    for (int k = 0; k < 1000; ++k) {
      fs::path cand = base / (prefix + std::to_string(stamp) + "-" + std::to_string(k));
      std::error_code mec;
      if (fs::create_directory(cand, mec)) {
        std::string s = cand.u8string();
        std::replace(s.begin(), s.end(), '\\', '/');
        return ok(mk_str(s));
      }
      if (mec) return err(fs_fail("mkdtemp failed", cand.u8string(), mec));
    }
    return err("mkdtemp failed: " + prefix + " (name collision)");
  }));
}

// ---------------------------------------------------------------------------
// time
// ---------------------------------------------------------------------------

// time.monotonic_ms() -> Int
//
// 和 now_ms 的区别, 一句话: **now_ms 报时刻, monotonic_ms 量耗时**。
//   - now_ms 读的是 system_clock: 它回答"现在几点"。这个值会被系统时间调整、
//     时区/NTP 校时、用户手动改钟影响, 可以往回跳。适合打时间戳。
//   - monotonic_ms 读的是 steady_clock: 它回答"从某个固定起点到现在过了多久"。
//     起点是任意的(通常就是开机/进程启动), 绝对值没有意义, 但它保证不倒退。
//     所以 t1 - t0 这种差值只能用它算 —— 用 now_ms 算差值, 校时那一刻可能得到负数。
// ---------------------------------------------------------------------------
// math: 三角函数与立方根
// ---------------------------------------------------------------------------
//
// 这九个是 math 里唯一不留在 Vela 的部分。理由不是"难写", 是"写不出便宜又
// 正确的": sin/cos 要自己做大弧度规约(否则 1e10 附近一位都不剩), asin/acos
// 在 ±1 附近收敛极慢, atan2 要按象限拼回去。libm 就在 <cmath> 里, 一行拿到
// 的就是各平台自己校过的那个值。math 的另外 26 个导出仍在 lib/std/math.vela
// 里用语言写 —— 那边没有跨表示的原语, 也不需要定精度。
//
// 参数统一走 want_num: Int 也能传进来按 Float 解释, 和 + - * / 的混合算术
// 一个口径, 调用方不用先包一层 Float(...)。

// ---------------- 随机数 ----------------
//
// 线程局部发生器: 每个 nauta 一个, 互不干扰, 也就不需要锁。种子来自
// random_device —— 每个线程各自播一次。
//
// 没有 seed / state 这类接口: 随机数就是一个"每次不一样"的查询, 想复现
// 请自己传序号(见下面 at 系列)。全局状态在这里是刻意的 —— 它只活在线程
// 局部, 不会跨线程泄露。
// atan2(y, x): 象限由两个参数的符号决定, 不能折成 atan(y/x)。
// hypot: 先各自缩放再开方, 3e200 这种自己平方会溢出。
// cbrt: 负数立方根有实数值, 不能用 pow(x, 1/3) 代替 —— 1/3 不是二进制有限
// 小数, exp/log 那条路给不出精确的 3.0, 而且底数为负时整条路都是 NaN。
// ---------------------------------------------------------------------------
// os (进程、环境、机器)
// ---------------------------------------------------------------------------

// 脚本参数。入口灌一次, 之后只读。
static std::vector<std::string> g_program_args;

void set_program_args(const std::vector<std::string>& args) { g_program_args = args; }

// os.args() -> List(Str)
// 不含程序名, 也不含脚本名 —— 和 python 的 sys.argv[1:] 对齐。
// 没有参数时是 [], 不是 Nil。
// sleep 留在内建: 它是调度器要看见的阻塞点。外部函数标了 slow 会走 worker
// 线程, 但"这一支在等"要由 VM 记账 —— 交给库就记不上了, 隐式并行会退化成
// "两段 sleep 串行"。
static VP fn_time_sleep_ms(const std::vector<VP>& a) {
  want_arity("time.sleep_ms", a, 1);
  want_int("time.sleep_ms", a[0], 1);
  int64_t n = as_int(a[0]);
  if (n > 0) std::this_thread::sleep_for(std::chrono::milliseconds(n));
  return mk_nil();
}

static VP fn_os_args(const std::vector<VP>& a) {
  want_arity("os.args", a, 0);
  std::vector<VP> out;
  out.reserve(g_program_args.size());
  for (const auto& s : g_program_args) out.push_back(mk_str(s));
  return mk_list(std::move(out));
}

// os.env(name) -> Ok(Str) | Err(Str)
// 变量存在但值是空串, 那是 Str("") 而不是错 —— getenv 返回的是空串, 不是空指针。
// os.set_env(name, value) -> Ok(Nil) | Err(Str)
// Windows 上是 _putenv_s, 别的平台是 setenv。两个都改得动 os.env 看得到的那份
// 环境块 (不是只改自己进程内的副本)。
// os.exit(code): 真的退出进程, 不返回。
// 退出前必须 io_drain(): 有序通道是异步的, 前面 print 的行可能还在队列里,
// 直接 std::exit 会把它们丢掉 —— 调用方看到的是"少了几行输出"。
// os.platform() -> Str
// 编译期宏决定, 运行时零成本。
// os.hostname() -> Ok(Str) | Err(Str)
// os.pid() -> Int
// os.system(cmd) -> Ok(Int) | Err(Str)
// 跑一条 shell 命令, 返回退出码。给脚本一个"让 CI 知道我失败了"的手段 ——
// 光靠 `main` 返回 Err 不影响进程退出码。
// os.cwd() -> Str
// 拿不到就给 ".": 这个函数返回 Str 而不是 Result, 所以它必须有个答案。
// 真的想知道能不能读, 用 chdir 的返回值。
// os.chdir(path) -> Ok(Nil) | Err(Str)
// ---------------------------------------------------------------------------
// 数值表示边界
// ---------------------------------------------------------------------------
//
// 只有"跨 Int/Float 表示"的这两步必须在 C++ 里: 语言层面没有位模式可以看,
// 也判断不了 NaN/溢出。floor/ceil/round/sqrt/pow 都拿这两个原语在 Vela 里写
// (见 src/std_src.cpp 的 kMath), 因为这五个是纯逻辑, 没有理由占一个内建名额。

// double -> Int 的唯一出口: 向零截断(C 的强制转换就是这个语义)。
// NaN 没有整数表示, 超出范围转过去是未定义行为, 两个都在这里拦掉,
// 而不是让 (int64_t) 这种转换在边界上碰运气。
static int64_t trunc_to_int(const char* f, double d) {
  if (std::isnan(d)) fail(std::string(f) + ": NaN is not convertible to Int");
  const double lo = -9223372036854775808.0;   // -2^63
  const double hi = 9223372036854775808.0;    //  2^63
  if (d < lo || d >= hi) fail(std::string(f) + ": Float out of Int range");
  return (int64_t)d;
}

// int_of_float(f) -> Int, 向零截断: int_of_float(2.9) == 2, int_of_float(-2.9) == -2
static VP fn_int_of_float(const std::vector<VP>& a) {
  want_arity("int_of_float", a, 1);
  want_num("int_of_float", a[0], 1);
  return mk_int(trunc_to_int("int_of_float", as_float(a[0])));
}

// float_of_int(i) -> Float
static VP fn_float_of_int(const std::vector<VP>& a) {
  want_arity("float_of_int", a, 1);
  want_num("float_of_int", a[0], 1);
  return mk_float(as_float(a[0]));
}

// ---------------------------------------------------------------------------
// 表
// ---------------------------------------------------------------------------

const std::vector<BuiltinEntry>& builtin_table() {
  static const std::vector<BuiltinEntry> table = {
      // core
      {"length", 1, fn_length, Cost::Fast, false, "Any -> Int"},
      {"append", 2, fn_append, Cost::Linear, false, "Any, Any -> Any"},
      // 类型转换: 大写开头, 同时是类型名和可调用值。str 保留 (兼容期),
      // Str 是它的正式名字, 同一个实现。
      {"Str", 1, fn_conv_str, Cost::Fast, false, "Any -> Str"},
      {"Int", 1, fn_conv_int, Cost::Fast, false, "Any -> Int"},
      {"Float", 1, fn_conv_float, Cost::Fast, false, "Any -> Float"},
      {"Bool", 1, fn_conv_bool, Cost::Fast, false, "Any -> Bool"},
      // format 按参数个数线性走一遍模板
      {"format", 2, fn_format, Cost::Linear, false, "Str, List(Any) -> Str"},
      {"format_value", 2, fn_format_value, Cost::Linear, false, "Any, Str -> Str"},
      {"type", 1, fn_type, Cost::Fast, false, "Any -> Type"},
      // 写缓冲区本身是快的; 要的是顺序, 不是阻塞
      {"print", 1, fn_print, Cost::Fast, true, "Any -> Nil"},
      {"assert", 2, fn_assert, Cost::Fast, false, "Bool, Str -> Any"},
      // list
      {"list.filter", 2, fn_list_filter, Cost::Linear, false, "List(T), fn(T) -> Bool -> List(T)"},

      // O(n log n) 且比较器是回调
      {"list.sort_by", 2, fn_list_sort_by, Cost::Slow, false, "List(T), fn(T) -> Any -> List(T)"},

      // map
      {"map.get", 3, fn_map_get, Cost::Fast, false, "Map(K, V), K, V -> V"},
      {"net.get", 1, net_get_builtin, Cost::Slow, false, "Str -> Any"},
      {"net.post", 2, net_post_builtin, Cost::Slow, false, "Str, Str -> Any"},
      {"net.head", 1, net_head_builtin, Cost::Slow, false, "Str -> Any"},
      {"net.request", 4, net_request_builtin, Cost::Slow, false, "Str, Str, Map(Str, Str), Str -> Any"},
      {"net.download", 2, net_download_builtin, Cost::Slow, false, "Str, Str -> Any"},
      // hash: 摘要本身是线性的; 读文件那一个会阻塞




      {"type_of", 1, fn_type_of, Cost::Fast, false, "Any -> Str"},

      {"char_code", 1, fn_char_code, Cost::Fast, false, "Str -> Int"},
      {"char_from", 1, fn_char_from, Cost::Fast, false, "Int -> Str"},
      {"map.set", 3, fn_map_set, Cost::Linear, false, "Map(K, V), K, V -> Map(K, V)"},
      // string

      // fs

      {"fs.list_dir", 1, fn_fs_list_dir, Cost::Slow, false, "Str -> Any"},
      {"fs.append_file", 2, fn_fs_append_file, Cost::Slow, true, "Str, Str -> Any"},
      {"fs.read_lines", 1, fn_fs_read_lines, Cost::Slow, false, "Str -> Any"},
      {"fs.write_lines", 2, fn_fs_write_lines, Cost::Slow, true, "Str, List(Str) -> Any"},
      {"fs.copy", 2, fn_fs_copy, Cost::Slow, true, "Str, Str -> Any"},
      {"fs.rename", 2, fn_fs_rename, Cost::Slow, true, "Str, Str -> Any"},
      {"fs.mkdir", 1, fn_fs_mkdir, Cost::Slow, true, "Str -> Any"},
      {"fs.mkdir_all", 1, fn_fs_mkdir_all, Cost::Slow, true, "Str -> Any"},
      {"fs.remove_dir", 1, fn_fs_remove_dir, Cost::Slow, true, "Str -> Any"},
      {"fs.remove_dir_all", 1, fn_fs_remove_dir_all, Cost::Slow, true, "Str -> Any"},
      {"fs.walk", 1, fn_fs_walk, Cost::Slow, false, "Str -> Any"},
      {"fs.metadata", 1, fn_fs_metadata, Cost::Slow, false, "Str -> Any"},
      {"fs.canonicalize", 1, fn_fs_canonicalize, Cost::Slow, false, "Str -> Any"},

      {"fs.mkdtemp", 1, fn_fs_mkdtemp, Cost::Slow, true, "Str -> Any"},
      // io: 标准流。读会阻塞, 写是有副作用, 两条都别让调度器乱排

      // Int/Float 表示边界的两个原语; math.floor 等在 std_src.cpp 里用它们写
      {"int_of_float", 1, fn_int_of_float, Cost::Fast, false, "Float -> Int"},
      {"float_of_int", 1, fn_float_of_int, Cost::Fast, false, "Int -> Float"},
      // math: 借 libm 的九个; 其余 26 个导出在 lib/std/math.vela 里用语言写

      // time

      // os: args 是内存快照, 其余都碰进程/机器的外部状态
      {"time.sleep_ms", 1, fn_time_sleep_ms, Cost::Slow, false, "Int -> Nil"},
      {"os.args", 0, fn_os_args, Cost::Fast, false, "-> List(Str)"},

  };
  return table;
}

int builtin_id_by_name(const std::string& name) {
  const auto& table = builtin_table();
  for (size_t k = 0; k < table.size(); ++k)
    if (name == table[k].name) return (int)k;
  return -1;
}

void install_builtins(std::map<std::string, VP>& globals) {
  const auto& table = builtin_table();
  // 内建**只**挂进 __builtins 这个嵌套 record, 不挂带点的原名。
  //
  // 挂原名(`globals["fs.read_file"]`)会让"没 import 也能用"成为事实: 用户的
  // `fs.exists(...)` 编译成 TryModField, 运行时拿拼好的 "fs.exists" 去全局表
  // 里查, 一查就中 —— 模块系统形同虚设。
  //
  // 标准库的 .vela 文件用 `read_file = __builtins.fs.read_file` 认领实体,
  // 走的是 __builtins record 的 Field 链, 不依赖原名。
  std::vector<std::pair<std::string, std::vector<std::pair<std::string, VP>>>> by_mod;
  for (size_t k = 0; k < table.size(); ++k) {
    VP fn = mk_builtin((int)k);
    std::string nm = table[k].name;
    size_t dot = nm.find('.');
    if (dot == std::string::npos) {
      // 不带点的内建(length / print / Str)是全局名, 照挂。
      globals[nm] = fn;
      continue;
    }
    // 带点的内建默认**不挂**原名 —— 那会让"没 import 也能用"成为事实。
    // 但有一类例外: 前缀没有对应的 .vela 模块(record.entries 就是), 它不
    // 属于任何模块, 只是一个分层名字。这种照挂, 否则没人能用它。
    //
    // 判据是"lib/std/<前缀>.vela 存不存在", 这里用一张小表写死 —— 加新模块
    // 时如果忘了同步, check_builtin_coverage 会报出来。
    {
      static const char* const kNoModulePrefix[] = {"record", nullptr};
      bool no_mod = false;
      for (int q = 0; kNoModulePrefix[q]; ++q)
        if (nm.compare(0, nm.find('.'), kNoModulePrefix[q]) == 0) no_mod = true;
      if (no_mod) globals[nm] = fn;
    }
    std::string mod = nm.substr(0, dot);
    std::string leaf = nm.substr(dot + 1);
    bool hit = false;
    for (auto& e : by_mod)
      if (e.first == mod) { e.second.push_back({leaf, fn}); hit = true; break; }
    if (!hit) by_mod.push_back({mod, {{leaf, fn}}});
  }
  std::vector<std::pair<std::string, VP>> top;
  for (auto& e : by_mod) top.push_back({e.first, mk_record(std::move(e.second))});
  globals["__builtins"] = mk_record(std::move(top));

  // 类型值: Int / Str / Float / Bool 写在值位置时的样子。这四个是双重身份 ——
  // builtin_id 指回同名的转换内建, 所以 `Int(3.7)` 能调用, `type(x) == Int`
  // 也能比较。其余类型只有一个身份 (类型值, 调用它会报"不是函数")。
  auto conv_id = [&](const char* n) -> int { return builtin_id_by_name(n); };
  globals["Str"]   = mk_typeval("Str", conv_id("Str"));
  globals["Int"]   = mk_typeval("Int", conv_id("Int"));
  globals["Float"] = mk_typeval("Float", conv_id("Float"));
  globals["Bool"]  = mk_typeval("Bool", conv_id("Bool"));
  for (const char* n : {"Nil", "List", "Tuple", "Record", "Map", "Adt", "Fn", "Type", "Any"})
    globals[n] = mk_typeval(n);
}
