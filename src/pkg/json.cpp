#include "pkg/json.h"

#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "pkg/error.h"

namespace vela {
namespace pkg {
namespace {

const int kMaxDepth = 200;

struct Parser {
  const std::string& text;
  const std::string& file;
  size_t             pos = 0;

  // 行号列号按需算: 出错时才回头数一遍, 正常路径不付这个代价。
  [[noreturn]] void fail(const std::string& what) const {
    size_t line = 1, col = 1;
    for (size_t k = 0; k < pos && k < text.size(); ++k) {
      if (text[k] == '\n') {
        ++line;
        col = 1;
      } else if ((static_cast<unsigned char>(text[k]) & 0xC0) != 0x80) {
        ++col;   // UTF-8 续字节不算一列
      }
    }
    char buf[64];
    std::snprintf(buf, sizeof buf, "%zu:%zu: ", line, col);
    pkg_fail(file + ":" + buf + what);
  }

  bool eof() const { return pos >= text.size(); }
  char peek() const { return pos < text.size() ? text[pos] : '\0'; }

  void skip_ws() {
    while (pos < text.size()) {
      const char c = text[pos];
      if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
        ++pos;
      } else {
        break;
      }
    }
  }

  void expect(char c) {
    if (eof() || text[pos] != c)
      fail(std::string("expected '") + c + "'");
    ++pos;
  }

  Json parse_value(int depth) {
    if (depth > kMaxDepth) fail("nesting too deep");
    skip_ws();
    if (eof()) fail("unexpected end of input");
    const char c = peek();
    switch (c) {
      case '{': return parse_object(depth);
      case '[': return parse_array(depth);
      case '"': return Json::string(parse_string());
      case 't':
        literal("true");
        return Json::boolean(true);
      case 'f':
        literal("false");
        return Json::boolean(false);
      case 'n':
        literal("null");
        return Json::null();
      default:
        if (c == '-' || (c >= '0' && c <= '9')) return parse_number();
        fail(std::string("unexpected character '") + c + "'");
    }
  }

  void literal(const char* word) {
    const size_t n = std::strlen(word);
    if (text.compare(pos, n, word) != 0) fail(std::string("expected ") + word);
    pos += n;
  }

  Json parse_object(int depth) {
    expect('{');
    Json obj = Json::object();
    skip_ws();
    if (peek() == '}') {
      ++pos;
      return obj;
    }
    for (;;) {
      skip_ws();
      if (peek() != '"') fail("expected a key");
      std::string key = parse_string();
      skip_ws();
      expect(':');
      Json v = parse_value(depth + 1);
      // 重复键是文档的错, 不是"后者胜出"。静默覆盖会让 vela.json 里的
      // 依赖凭空消失一条, 那是查不出来的。
      if (obj.has(key)) fail("duplicate key \"" + key + "\"");
      obj.set(std::move(key), std::move(v));
      skip_ws();
      if (peek() == ',') {
        ++pos;
        continue;
      }
      expect('}');
      return obj;
    }
  }

  Json parse_array(int depth) {
    expect('[');
    Json arr = Json::array();
    skip_ws();
    if (peek() == ']') {
      ++pos;
      return arr;
    }
    for (;;) {
      arr.push(parse_value(depth + 1));
      skip_ws();
      if (peek() == ',') {
        ++pos;
        continue;
      }
      expect(']');
      return arr;
    }
  }

  Json parse_number() {
    const size_t start = pos;
    if (peek() == '-') ++pos;
    while (!eof() && text[pos] >= '0' && text[pos] <= '9') ++pos;
    bool is_float = false;
    if (!eof() && text[pos] == '.') {
      is_float = true;
      ++pos;
      while (!eof() && text[pos] >= '0' && text[pos] <= '9') ++pos;
    }
    if (!eof() && (text[pos] == 'e' || text[pos] == 'E')) {
      is_float = true;
      ++pos;
      if (!eof() && (text[pos] == '+' || text[pos] == '-')) ++pos;
      while (!eof() && text[pos] >= '0' && text[pos] <= '9') ++pos;
    }
    const std::string lit = text.substr(start, pos - start);
    if (lit.empty() || lit == "-") fail("bad number");
    if (!is_float) {
      // 整数优先: 版本号、端口这些不该经过 double 再回来。
      errno = 0;
      char* end = nullptr;
      const long long v = std::strtoll(lit.c_str(), &end, 10);
      if (errno == 0 && end && *end == '\0' && v >= INT64_MIN && v <= INT64_MAX)
        return Json::integer(static_cast<int64_t>(v));
    }
    errno = 0;
    char* end = nullptr;
    const double d = std::strtod(lit.c_str(), &end);
    if (!end || *end != '\0') fail("bad number \"" + lit + "\"");
    return Json::number(d);
  }

  static void put_utf8(std::string& out, unsigned cp) {
    if (cp < 0x80) {
      out.push_back(static_cast<char>(cp));
    } else if (cp < 0x800) {
      out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
      out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
      out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
      out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
      out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
      out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
      out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
      out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
      out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
  }

  unsigned hex4() {
    unsigned v = 0;
    for (int k = 0; k < 4; ++k) {
      if (eof()) fail("truncated \\u escape");
      const char c = text[pos++];
      v <<= 4;
      if (c >= '0' && c <= '9') v |= static_cast<unsigned>(c - '0');
      else if (c >= 'a' && c <= 'f') v |= static_cast<unsigned>(c - 'a' + 10);
      else if (c >= 'A' && c <= 'F') v |= static_cast<unsigned>(c - 'A' + 10);
      else fail("bad \\u escape");
    }
    return v;
  }

  std::string parse_string() {
    expect('"');
    std::string out;
    for (;;) {
      if (eof()) fail("unterminated string");
      const char c = text[pos++];
      if (c == '"') return out;
      if (c != '\\') {
        // 裸控制字符在 JSON 字符串里非法; 放过去会让 dump 写出坏文档。
        if (static_cast<unsigned char>(c) < 0x20) fail("control character in string");
        out.push_back(c);
        continue;
      }
      if (eof()) fail("unterminated escape");
      const char e = text[pos++];
      switch (e) {
        case '"':  out.push_back('"');  break;
        case '\\': out.push_back('\\'); break;
        case '/':  out.push_back('/');  break;
        case 'b':  out.push_back('\b'); break;
        case 'f':  out.push_back('\f'); break;
        case 'n':  out.push_back('\n'); break;
        case 'r':  out.push_back('\r'); break;
        case 't':  out.push_back('\t'); break;
        case 'u': {
          unsigned cp = hex4();
          // 代理对: 高位之后必须紧跟低位, 单独一个高位是坏文档。
          if (cp >= 0xD800 && cp <= 0xDBFF) {
            if (peek() != '\\') fail("lone surrogate");
            ++pos;
            if (peek() != 'u') fail("lone surrogate");
            ++pos;
            const unsigned lo = hex4();
            if (lo < 0xDC00 || lo > 0xDFFF) fail("bad surrogate pair");
            cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
          } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
            fail("lone surrogate");
          }
          put_utf8(out, cp);
          break;
        }
        default: fail(std::string("bad escape \\") + e);
      }
    }
  }
};

void escape_into(std::string& out, const std::string& s) {
  out.push_back('"');
  for (size_t k = 0; k < s.size(); ++k) {
    const unsigned char c = static_cast<unsigned char>(s[k]);
    switch (c) {
      case '"':  out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\b': out += "\\b";  break;
      case '\f': out += "\\f";  break;
      case '\n': out += "\\n";  break;
      case '\r': out += "\\r";  break;
      case '\t': out += "\\t";  break;
      default:
        if (c < 0x20) {
          char buf[8];
          std::snprintf(buf, sizeof buf, "\\u%04x", c);
          out += buf;
        } else {
          out.push_back(static_cast<char>(c));   // UTF-8 原样过
        }
    }
  }
  out.push_back('"');
}

void num_into(std::string& out, const Json& v) {
  char buf[64];
  if (v.is_int()) {
    std::snprintf(buf, sizeof buf, "%lld", static_cast<long long>(v.as_int()));
  } else {
    const double d = v.as_num();
    if (std::isfinite(d)) {
      // 最短往返表示: %.17g 太吵, 先试 %.15g, 回读不上再补。
      std::snprintf(buf, sizeof buf, "%.15g", d);
      if (std::strtod(buf, nullptr) != d) std::snprintf(buf, sizeof buf, "%.17g", d);
    } else {
      std::snprintf(buf, sizeof buf, "null");   // JSON 没有 inf/nan
    }
  }
  out += buf;
}

}  // namespace

Json Json::null() { return Json(); }

Json Json::boolean(bool b) {
  Json v;
  v.t_ = Type::Bool;
  v.b_ = b;
  return v;
}

Json Json::number(double d) {
  Json v;
  v.t_ = Type::Num;
  v.num_ = d;
  v.is_int_ = false;
  return v;
}

Json Json::integer(int64_t i) {
  Json v;
  v.t_ = Type::Num;
  v.num_ = static_cast<double>(i);
  v.is_int_ = true;
  v.i_ = i;
  return v;
}

Json Json::string(std::string s) {
  Json v;
  v.t_ = Type::Str;
  v.s_ = std::move(s);
  return v;
}

Json Json::array() {
  Json v;
  v.t_ = Type::Arr;
  return v;
}

Json Json::object() {
  Json v;
  v.t_ = Type::Obj;
  return v;
}

const Json* Json::find(const std::string& k) const {
  for (size_t i = 0; i < obj_.size(); ++i)
    if (obj_[i].first == k) return &obj_[i].second;
  return nullptr;
}

bool Json::set(std::string k, Json v) {
  for (size_t i = 0; i < obj_.size(); ++i) {
    if (obj_[i].first == k) {
      obj_[i].second = std::move(v);
      return false;
    }
  }
  obj_.emplace_back(std::move(k), std::move(v));
  return true;
}

Json Json::parse(const std::string& text, const std::string& file) {
  Parser p{text, file};
  Json v = p.parse_value(0);
  p.skip_ws();
  if (!p.eof()) p.fail("trailing content after the document");
  return v;
}

void Json::dump_to(std::string& out, int indent, int depth) const {
  const bool pretty = indent >= 0;
  std::string pad;
  if (pretty) pad.assign(static_cast<size_t>(indent) * static_cast<size_t>(depth + 1), ' ');
  std::string pad_close;
  if (pretty) pad_close.assign(static_cast<size_t>(indent) * static_cast<size_t>(depth), ' ');

  switch (t_) {
    case Type::Null: out += "null"; return;
    case Type::Bool: out += b_ ? "true" : "false"; return;
    case Type::Num:  num_into(out, *this); return;
    case Type::Str:  escape_into(out, s_); return;
    case Type::Arr: {
      if (arr_.empty()) {
        out += "[]";
        return;
      }
      out += '[';
      for (size_t i = 0; i < arr_.size(); ++i) {
        if (i) out += ',';
        if (pretty) {
          out += '\n';
          out += pad;
        }
        arr_[i].dump_to(out, indent, depth + 1);
      }
      if (pretty) {
        out += '\n';
        out += pad_close;
      }
      out += ']';
      return;
    }
    case Type::Obj: {
      if (obj_.empty()) {
        out += "{}";
        return;
      }
      out += '{';
      for (size_t i = 0; i < obj_.size(); ++i) {
        if (i) out += ',';
        if (pretty) {
          out += '\n';
          out += pad;
        }
        escape_into(out, obj_[i].first);
        out += pretty ? ": " : ":";
        obj_[i].second.dump_to(out, indent, depth + 1);
      }
      if (pretty) {
        out += '\n';
        out += pad_close;
      }
      out += '}';
      return;
    }
  }
}

std::string Json::dump(int indent) const {
  std::string out;
  dump_to(out, indent, 0);
  return out;
}

}  // namespace pkg
}  // namespace vela
