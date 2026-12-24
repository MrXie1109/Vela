/**
 * \file tooling/fmt_cmd.cpp
 * \brief `vela fmt [PATH...] [--check] [--json] [--config FILE]`.
 *
 * Formatter v2 follows docs/style-guide.zh.md. Formatting is deterministic and
 * idempotent; it preserves comments, string contents and the token stream
 * (except for compile-time adjacent string-literal splits).
 */
#include "tool_cmd.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <system_error>
#include <vector>

#include "lexer.h"
#include "pkg/fsutil.h"
#include "pkg/json.h"
#include "pkg/project.h"
#include "pkg_cmd.h"

namespace vela {
namespace tooling {
namespace {

namespace fs = std::filesystem;

struct FmtConfig {
  int indent = 2;
  int tab_width = 4;
  int line_width = 80;
  bool use_tabs = false;
  bool trailing_comma = false;
  bool string_wrap = true;
};

bool skip_dir_name(const std::string& name) {
  return name == "vela_modules" || name == ".vela-env" || name == "build" || name == ".git" ||
         name == "node_modules";
}

void collect_vela(const std::string& dir, std::vector<std::string>& out) {
  std::vector<std::string> found;
  std::error_code ec;
  fs::recursive_directory_iterator it(fs::path(dir), fs::directory_options::skip_permission_denied, ec);
  fs::recursive_directory_iterator end;
  for (; !ec && it != end; it.increment(ec)) {
    std::error_code sec;
    if (it->is_directory(sec) && !sec) {
      if (skip_dir_name(it->path().filename().string())) it.disable_recursion_pending();
      continue;
    }
    if (!it->is_regular_file(sec) || sec) continue;
    if (it->path().extension() == ".vela") found.push_back(it->path().generic_string());
  }
  std::sort(found.begin(), found.end());
  out.insert(out.end(), found.begin(), found.end());
}

std::string display_path(const std::string& p) {
  std::error_code ec;
  const fs::path rel = fs::relative(fs::path(p), fs::current_path(), ec);
  if (ec || rel.empty()) return p;
  const std::string s = rel.generic_string();
  if (s.rfind("..", 0) == 0) return p;
  return s;
}

// ---------- configuration ----------

FmtConfig read_config_file(const std::string& path) {
  FmtConfig c;
  std::ifstream in(path.c_str());
  if (!in) throw std::runtime_error("cannot open config " + path);
  std::ostringstream ss;
  ss << in.rdbuf();
  pkg::Json root = pkg::Json::parse(ss.str(), path);
  if (!root.is_obj()) throw std::runtime_error("format config must be a JSON object: " + path);
  auto int_key = [&](const char* key, int* out) {
    const pkg::Json* v = root.find(key);
    if (v && v->is_num() && v->is_int()) *out = (int)v->as_int();
  };
  auto bool_key = [&](const char* key, bool* out) {
    const pkg::Json* v = root.find(key);
    if (v && v->is_bool()) *out = v->as_bool();
  };
  int_key("indent_width", &c.indent);
  int_key("indent", &c.indent);
  int_key("tab_width", &c.tab_width);
  int_key("line_width", &c.line_width);
  int_key("max_line_length", &c.line_width);
  int_key("max_width", &c.line_width);
  int_key("print_width", &c.line_width);
  int_key("width", &c.line_width);
  bool_key("use_tabs", &c.use_tabs);
  bool_key("trailing_comma", &c.trailing_comma);
  bool_key("string_wrap", &c.string_wrap);
  // kebab-case aliases
  int_key("indent-width", &c.indent);
  int_key("tab-width", &c.tab_width);
  int_key("line-width", &c.line_width);
  int_key("max-line-length", &c.line_width);
  bool_key("use-tabs", &c.use_tabs);
  bool_key("trailing-comma", &c.trailing_comma);
  bool_key("string-wrap", &c.string_wrap);
  if (c.indent < 1 || c.indent > 32) throw std::runtime_error("format config: indent must be 1..32");
  if (c.tab_width < 1 || c.tab_width > 32) throw std::runtime_error("format config: tab_width must be 1..32");
  if (c.line_width < 20 || c.line_width > 10000) throw std::runtime_error("format config: line_width must be >= 20");
  return c;
}

bool find_config_upward(const fs::path& start, std::string& found) {
  std::error_code ec;
  fs::path dir = fs::absolute(start, ec);
  if (ec) return false;
  if (!fs::is_directory(dir, ec)) dir = dir.parent_path();
  for (;;) {
    const fs::path cand = dir / ".vela-format.json";
    if (fs::is_regular_file(cand, ec) && !ec) {
      found = cand.string();
      return true;
    }
    const fs::path parent = dir.parent_path();
    if (parent.empty() || parent == dir) break;
    dir = parent;
  }
  return false;
}

// ---------- display width ----------

int cp_display_width(uint32_t cp) {
  if (cp == 0) return 0;
  if (cp < 32 || (cp >= 0x7f && cp < 0xa0)) return 0;
  // combining marks / zero-width format characters
  if ((cp >= 0x0300 && cp <= 0x036f) || (cp >= 0x1ab0 && cp <= 0x1aff) ||
      (cp >= 0x1dc0 && cp <= 0x1dff) || (cp >= 0x20d0 && cp <= 0x20ff) ||
      (cp >= 0xfe00 && cp <= 0xfe0f) || (cp >= 0xfe20 && cp <= 0xfe2f) ||
      cp == 0x200b || cp == 0x200c || cp == 0x200d || cp == 0x2060 || cp == 0xfeff)
    return 0;
  if ((cp >= 0x1100 && cp <= 0x115f) || (cp >= 0x2e80 && cp <= 0x303e) ||
      (cp >= 0x3041 && cp <= 0x33ff) || (cp >= 0x3400 && cp <= 0x4dbf) ||
      (cp >= 0x4e00 && cp <= 0x9fff) || (cp >= 0xa000 && cp <= 0xa4cf) ||
      (cp >= 0xac00 && cp <= 0xd7a3) || (cp >= 0xf900 && cp <= 0xfaff) ||
      (cp >= 0xfe10 && cp <= 0xfe19) || (cp >= 0xfe30 && cp <= 0xfe6f) ||
      (cp >= 0xff01 && cp <= 0xff60) || (cp >= 0xffe0 && cp <= 0xffe6) ||
      (cp >= 0x1f300 && cp <= 0x1f64f) || (cp >= 0x1f900 && cp <= 0x1f9ff) ||
      (cp >= 0x20000 && cp <= 0x3fffd))
    return 2;
  return 1;
}

size_t utf8_next(const std::string& s, size_t i, uint32_t& cp) {
  unsigned char c = (unsigned char)s[i];
  if (c < 0x80) { cp = c; return i + 1; }
  int n = (c < 0xE0) ? 2 : (c < 0xF0) ? 3 : 4;
  if (i + n > s.size()) { cp = c; return i + 1; }
  cp = c & ((1 << (7 - n)) - 1);
  for (int k = 1; k < n; ++k) cp = (cp << 6) | ((unsigned char)s[i + k] & 0x3F);
  return i + (size_t)n;
}

int display_width(const std::string& s) {
  int w = 0;
  size_t i = 0;
  while (i < s.size()) {
    uint32_t cp = 0;
    i = utf8_next(s, i, cp);
    w += cp_display_width(cp);
  }
  return w;
}

// ---------- tokenizer ----------

enum class TK { Word, Num, Str, FStr, Bytes, Op };
struct Tok {
  TK k;
  std::string t;
};

bool is_ident_start(char c) {
  unsigned char u = (unsigned char)c;
  return (u >= 'A' && u <= 'Z') || (u >= 'a' && u <= 'z') || u == '_' || u >= 0x80;
}
bool is_ident_char(char c) {
  unsigned char u = (unsigned char)c;
  return is_ident_start(c) || (u >= '0' && u <= '9');
}

size_t scan_nested_string(const std::string& s, size_t j) {
  j += 1;  // opening quote
  while (j < s.size()) {
    if (s[j] == '\\') { j += 2; continue; }
    if (s[j] == '"') return j + 1;
    ++j;
  }
  throw std::runtime_error("unterminated string inside interpolation");
}

size_t scan_fstring(const std::string& s, size_t i) {
  size_t j = i + 2;  // f"
  while (j < s.size()) {
    char c = s[j];
    if (c == '\\') { j += 2; continue; }
    if (c == '"') return j + 1;
    if (c == '{') {
      if (j + 1 < s.size() && s[j + 1] == '{') { j += 2; continue; }
      ++j;
      int depth = 1;
      while (depth > 0 && j < s.size()) {
        if (s[j] == '"') { j = scan_nested_string(s, j); continue; }
        if (s[j] == '\\') { j += 2; continue; }
        if (s[j] == '{') { ++depth; ++j; continue; }
        if (s[j] == '}') { --depth; ++j; continue; }
        ++j;
      }
      if (depth != 0) throw std::runtime_error("unterminated {...} in f-string");
      continue;
    }
    if (c == '}' && j + 1 < s.size() && s[j + 1] == '}') { j += 2; continue; }
    ++j;
  }
  throw std::runtime_error("unterminated f-string");
}

size_t scan_plain_string(const std::string& s, size_t quote) {
  size_t j = quote + 1;
  while (j < s.size()) {
    if (s[j] == '\\') { j += 2; continue; }
    if (s[j] == '"') return j + 1;
    ++j;
  }
  throw std::runtime_error("unterminated string literal");
}

std::vector<Tok> scan_code(const std::string& line, size_t& comment_pos) {
  static const std::vector<std::string> ops = {
      "...", "<<=", ">>=", "==", "!=", "<=", ">=", "..", "->", "=>", "?>", "|>", "&&", "||",
      "**", "<<", ">>", "+=", "-=", "*=", "/=", "%=", "^=", "&=", "|=", "<-",
      "(", ")", "[", "]", "{", "}", ",", ":", ".", "=", "+", "-", "*", "/", "%", "^", "|",
      "&", "<", ">", "!", "@", "?"};
  std::vector<Tok> out;
  size_t i = 0;
  comment_pos = std::string::npos;
  while (i < line.size()) {
    char c = line[i];
    if (c == ' ' || c == '\t' || c == '\r') { ++i; continue; }
    if (c == '#') { comment_pos = i; break; }
    if (c == 'f' && i + 1 < line.size() && line[i + 1] == '"' &&
        (i == 0 || !is_ident_char(line[i - 1]))) {
      size_t j = scan_fstring(line, i);
      out.push_back({TK::FStr, line.substr(i, j - i)});
      i = j;
      continue;
    }
    if (c == 'b' && i + 1 < line.size() && line[i + 1] == '"' &&
        (i == 0 || !is_ident_char(line[i - 1]))) {
      size_t j = scan_plain_string(line, i + 1);
      out.push_back({TK::Bytes, line.substr(i, j - i)});
      i = j;
      continue;
    }
    if (c == '"') {
      size_t j = scan_plain_string(line, i);
      out.push_back({TK::Str, line.substr(i, j - i)});
      i = j;
      continue;
    }
    if (c == '\'' && i + 1 < line.size() && is_ident_start(line[i + 1])) {
      size_t j = i + 2;
      while (j < line.size() && is_ident_char(line[j])) ++j;
      out.push_back({TK::Word, line.substr(i, j - i)});
      i = j;
      continue;
    }
    if (is_ident_start(c)) {
      size_t j = i + 1;
      while (j < line.size() && is_ident_char(line[j])) ++j;
      out.push_back({TK::Word, line.substr(i, j - i)});
      i = j;
      continue;
    }
    if (std::isdigit((unsigned char)c)) {
      size_t j = i + 1;
      while (j < line.size() && std::isdigit((unsigned char)line[j])) ++j;
      if (j + 1 < line.size() && line[j] == '.' && std::isdigit((unsigned char)line[j + 1])) {
        ++j;
        while (j < line.size() && std::isdigit((unsigned char)line[j])) ++j;
      }
      if (j < line.size() && (line[j] == 'e' || line[j] == 'E')) {
        size_t k = j + 1;
        if (k < line.size() && (line[k] == '+' || line[k] == '-')) ++k;
        if (k < line.size() && std::isdigit((unsigned char)line[k])) {
          j = k + 1;
          while (j < line.size() && std::isdigit((unsigned char)line[j])) ++j;
        }
      }
      out.push_back({TK::Num, line.substr(i, j - i)});
      i = j;
      continue;
    }
    bool matched = false;
    for (const auto& op : ops) {
      if (line.compare(i, op.size(), op) == 0) {
        out.push_back({TK::Op, op});
        i += op.size();
        matched = true;
        break;
      }
    }
    if (!matched) {
      // Keep unknown bytes rather than dropping them; syntax validation has
      // already run before formatting.
      out.push_back({TK::Word, line.substr(i, 1)});
      ++i;
    }
  }
  return out;
}

bool is_atom(const Tok& t) {
  return t.k == TK::Word || t.k == TK::Num || t.k == TK::Str || t.k == TK::FStr || t.k == TK::Bytes;
}

bool is_open(const std::string& t) { return t == "(" || t == "[" || t == "{"; }
bool is_close(const std::string& t) { return t == ")" || t == "]" || t == "}"; }
bool is_binary_op(const std::string& t) {
  static const std::vector<std::string> b = {
      "=", "=>", "->", "?>", "|>", "+", "-", "*", "/", "%", "**", "==", "!=", "<", "<=", ">",
      ">=", "&&", "||", "|", "^", "&", "<<", ">>", "+=", "-=", "*=", "/=", "%=", "^=",
      "&=", "|=", "<-"};
  return std::find(b.begin(), b.end(), t) != b.end();
}
bool is_expr_keyword(const std::string& t) {
  static const std::vector<std::string> k = {
      "if", "then", "else", "match", "for", "in", "while", "fn", "with", "where", "return"};
  return std::find(k.begin(), k.end(), t) != k.end();
}

std::string format_tokens(const std::vector<Tok>& input, const FmtConfig& cfg, bool import_line) {
  std::vector<Tok> ts;
  for (size_t i = 0; i < input.size(); ++i) {
    if (!cfg.trailing_comma && input[i].k == TK::Op && input[i].t == "," &&
        i + 1 < input.size() && input[i + 1].k == TK::Op && is_close(input[i + 1].t))
      continue;
    ts.push_back(input[i]);
  }
  std::string out;
  bool prev_atom = false;
  bool prev_unary = false;
  bool pending = false;
  bool expect_operand = true;
  for (size_t i = 0; i < ts.size(); ++i) {
    const Tok& cur = ts[i];
    const std::string& t = cur.t;
    const bool unary = cur.k == TK::Op && (t == "-" || t == "!" || t == "*") && expect_operand;
    if (cur.k == TK::Op && t == "**" && expect_operand) {
      // Two prefix joins wrote as `* *` must not be merged into the power
      // token `**` by the formatter.
      bool sp = i == 0 ? false : (pending || prev_atom);
      if (sp && !out.empty()) out += ' ';
      out += "* *";
      pending = false; prev_atom = false; prev_unary = true; expect_operand = true;
      continue;
    }
    const bool binary = cur.k == TK::Op && !unary && is_binary_op(t);
    bool space = false;
    if (i == 0) space = false;
    else if (pending) space = true;
    else if (cur.k == TK::Op && (t == "," || t == ":" || t == "." || t == ".." || t == "..." ||
                                 t == "?" || is_close(t)))
      space = false;
    else if (cur.k == TK::Op && (t == "(" || t == "[")) {
      // 关键字后面跟分组/列表要有空格: `for (k, v) in m`、`in [1, 2]`；
      // 函数名/普通标识符后面保持紧贴，`print(...)` 不变。
      bool prev_kw = i > 0 && ts[i - 1].k == TK::Word &&
                     (ts[i - 1].t == "for" || ts[i - 1].t == "in" ||
                      ts[i - 1].t == "if" || ts[i - 1].t == "while" ||
                      ts[i - 1].t == "match");
      space = prev_kw || (import_line && t == "(");
    }
    else if (cur.k == TK::Op && t == "{") space = prev_atom;
    else if (binary) space = true;
    else if (unary) space = prev_atom || (t == "*" && prev_unary);
    else if (prev_atom) space = true;
    else if (prev_unary) space = false;
    else space = false;

    if (space && !out.empty()) out += ' ';
    out += t;

    // update lexer-like context
    if (cur.k == TK::Op && (t == "," || t == ":")) {
      pending = true; prev_atom = false; prev_unary = false; expect_operand = true;
    } else if (binary) {
      pending = true; prev_atom = false; prev_unary = false; expect_operand = true;
    } else if (unary) {
      pending = false; prev_atom = false; prev_unary = true; expect_operand = true;
    } else if (cur.k == TK::Op && is_open(t)) {
      pending = false; prev_atom = false; prev_unary = false; expect_operand = true;
    } else if (cur.k == TK::Op && is_close(t)) {
      pending = false; prev_atom = true; prev_unary = false; expect_operand = false;
    } else if (cur.k == TK::Op && (t == "." || t == ".." || t == "...")) {
      pending = false; prev_atom = false; prev_unary = false; expect_operand = true;
    } else if (cur.k == TK::Op && t == "?") {
      pending = false; prev_atom = true; prev_unary = false; expect_operand = false;
    } else if (is_atom(cur)) {
      pending = false; prev_atom = true; prev_unary = false;
      expect_operand = (cur.k == TK::Word && is_expr_keyword(t));
    } else {
      pending = false; prev_atom = false; prev_unary = false; expect_operand = false;
    }
  }
  return out;
}

// ---------- string splitting ----------

struct Unit {
  std::string raw;
  int width;
};

std::vector<Unit> split_units(const std::string& content) {
  std::vector<Unit> us;
  size_t i = 0;
  while (i < content.size()) {
    if (content[i] == '\\') {
      size_t j = i + 1;
      if (j < content.size() && content[j] == 'x' && j + 2 < content.size()) j += 3;
      else if (j < content.size() && content[j] == 'u') {
        while (j < content.size() && content[j] != '}') ++j;
        if (j < content.size()) ++j;
      } else if (j < content.size()) j += 1;
      std::string u = content.substr(i, j - i);
      us.push_back({u, std::max(1, display_width(u) > 0 ? 1 : 1)});
      i = j;
      continue;
    }
    uint32_t cp = 0;
    size_t j = utf8_next(content, i, cp);
    std::string u = content.substr(i, j - i);
    int w = cp_display_width(cp);
    if (w == 0) w = 0;
    us.push_back({u, w});
    i = j;
  }
  return us;
}

// Split an ordinary string literal into chunks that fit the display width.
// Returns an empty vector if it cannot/should not be split.
std::vector<std::string> split_string_chunks(const std::string& content, int first_avail, int next_avail) {
  std::vector<Unit> us = split_units(content);
  if (us.size() < 2) return {};
  std::vector<std::string> chunks;
  size_t pos = 0;
  int avail = std::max(4, first_avail);
  while (pos < us.size()) {
    std::string cur;
    int w = 0;
    size_t end = pos;
    while (end < us.size() && (end == pos || w + us[end].width <= avail)) {
      cur += us[end].raw;
      w += us[end].width;
      ++end;
      if (end - pos >= 1 && w >= avail && end < us.size()) break;
    }
    if (end < us.size()) {
      // Prefer a whitespace boundary: break after the last whitespace that fits.
      size_t wb = std::string::npos;
      for (size_t k = end; k > pos; --k) {
        const std::string& r = us[k - 1].raw;
        if (r == " " || r == "\t") { wb = k; break; }
      }
      if (wb != std::string::npos && wb > pos) end = wb;
      else if (end == pos) end = pos + 1;
      // Rebuild the chosen prefix (the greedy loop may have gone one unit over).
      cur.clear();
      for (size_t k = pos; k < end; ++k) cur += us[k].raw;
    }
    chunks.push_back(cur);
    pos = end;
    avail = std::max(4, next_avail);
  }
  return chunks;
}

std::string indent_string(int depth, const FmtConfig& cfg) {
  int cols = depth * cfg.indent;
  if (!cfg.use_tabs) return std::string((size_t)std::max(0, cols), ' ');
  int tabs = cols / cfg.tab_width;
  int rem = cols % cfg.tab_width;
  return std::string((size_t)tabs, '\t') + std::string((size_t)rem, ' ');
}

// ---------- line formatting ----------

std::string rstrip_copy(std::string s) {
  while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.pop_back();
  return s;
}

std::vector<std::string> format_one_line(const std::string& raw, const std::string& indent,
                                         const FmtConfig& cfg, bool is_comment_only) {
  std::vector<std::string> result;
  std::string line = rstrip_copy(raw);
  size_t comment_pos = std::string::npos;
  std::vector<Tok> toks = scan_code(line, comment_pos);
  std::string code = line;
  std::string comment;
  if (comment_pos != std::string::npos) {
    code = line.substr(0, comment_pos);
    comment = rstrip_copy(line.substr(comment_pos));
  }
  std::string formatted;
  if (is_comment_only) {
    result.push_back(indent + rstrip_copy(line.substr(line.find_first_not_of(" \t"))));
    return result;
  }
  formatted = format_tokens(toks, cfg, false);
  std::string tail = comment.empty() ? std::string() : std::string("  ") + comment;
  std::string full = indent + formatted + tail;
  if (!cfg.string_wrap || display_width(full) <= cfg.line_width || toks.empty()) {
    result.push_back(full);
    return result;
  }
  // Split the first ordinary string literal that makes the line too long.
  for (const Tok& tok : toks) {
    if (tok.k != TK::Str || tok.t.size() < 4) continue;
    size_t pos = formatted.find(tok.t);
    if (pos == std::string::npos) continue;
    std::string prefix = formatted.substr(0, pos);
    std::string suffix = formatted.substr(pos + tok.t.size());
    std::string content = tok.t.substr(1, tok.t.size() - 2);
    int first_avail = cfg.line_width - display_width(indent) - display_width(prefix) - 2 - 2;
    int next_avail = cfg.line_width - display_width(indent) - 2 * cfg.indent - 2 - 2;
    std::vector<std::string> chunks = split_string_chunks(content, first_avail, next_avail);
    if (chunks.size() < 2) continue;
    std::string cont = indent + std::string((size_t)(cfg.indent * 2), ' ');
    for (size_t k = 0; k < chunks.size(); ++k) {
      std::string out;
      if (k == 0) out = indent + prefix + "\"" + chunks[k] + "\"";
      else out = cont + "\"" + chunks[k] + "\"";
      if (k + 1 < chunks.size()) out += " +";
      else out += suffix + tail;
      result.push_back(out);
    }
    return result;
  }
  result.push_back(full);
  return result;
}

bool is_definition_start(const std::string& s) {
  std::string t = s;
  size_t i = 0;
  while (i < t.size() && (t[i] == ' ' || t[i] == '\t')) ++i;
  t = t.substr(i);
  if (t.empty()) return false;
  if (t.rfind("import ", 0) == 0 || t.rfind("export ", 0) == 0) return false;
  if (t.rfind("type ", 0) == 0) return true;
  // top-level function/value lines: identifier followed by '(' or '='
  size_t j = 0;
  while (j < t.size() && (is_ident_char(t[j]))) ++j;
  if (j == 0) return false;
  while (j < t.size() && (t[j] == ' ' || t[j] == '\t')) ++j;
  return j < t.size() && (t[j] == '(' || t[j] == ':') && t.back() != ',';
}

std::string format_source(const std::string& src, const FmtConfig& cfg) {
  std::vector<std::string> raw_lines;
  {
    std::string cur;
    for (size_t i = 0; i < src.size(); ++i) {
      if (src[i] == '\n') {
        raw_lines.push_back(cur);
        cur.clear();
      } else {
        cur += src[i];
      }
    }
    if (!cur.empty()) raw_lines.push_back(cur);
  }
  std::string eol = "\n";
  {
    const size_t nl = src.find('\n');
    if (nl != std::string::npos && nl > 0 && src[nl - 1] == '\r') eol = "\r\n";
  }
  for (auto& l : raw_lines) if (!l.empty() && l.back() == '\r') l.pop_back();

  std::vector<int> stack{0};
  int bracket = 0;
  bool continuation = false;
  std::vector<std::string> out;
  std::vector<int> out_depth;
  auto push_blank = [&]() {
    if (!out.empty() && !out.back().empty()) {
      out.push_back("");
      out_depth.push_back(-1);
    }
  };

  for (size_t li = 0; li < raw_lines.size(); ++li) {
    const std::string& raw = raw_lines[li];
    size_t first = raw.find_first_not_of(" \t\r");
    if (first == std::string::npos) {
      push_blank();
      continue;
    }
    // original visual indentation column
    int col = 0;
    size_t k = 0;
    while (k < raw.size() && (raw[k] == ' ' || raw[k] == '\t')) {
      if (raw[k] == '\t') col = (col / cfg.tab_width + 1) * cfg.tab_width;
      else col += 1;
      ++k;
    }
    const bool comment_only = raw[first] == '#';
    size_t comment_pos = std::string::npos;
    std::vector<Tok> toks = comment_only ? std::vector<Tok>() : scan_code(raw, comment_pos);
    const int base_depth = (int)stack.size() - 1;
    int depth = base_depth;
    bool starts_pipe = !toks.empty() && (toks[0].t == "|>" || toks[0].t == "?>");
    if (bracket == 0) {
      if (continuation || starts_pipe) {
        depth = base_depth + 2;
      } else if (!comment_only) {
        if (col > stack.back()) stack.push_back(col);
        else if (col < stack.back()) {
          while (stack.size() > 1 && stack.back() > col) stack.pop_back();
          if (stack.back() != col)
            throw std::runtime_error("indentation does not match any outer level, this line has " +
                                     std::to_string(col) + " columns");
        }
        depth = (int)stack.size() - 1;
      }
    } else {
      int lead_close = 0;
      for (const Tok& t : toks) {
        if (t.k == TK::Op && is_close(t.t)) ++lead_close;
        else break;
      }
      depth = base_depth + std::max(0, bracket - lead_close);
    }
    if (comment_only) {
      std::vector<std::string> lines = format_one_line(raw, indent_string(depth, cfg), cfg, true);
      // A comment-only line at top level right after a definition gets a
      // separating blank line when it documents the next definition.
      for (const auto& l : lines) { out.push_back(l); out_depth.push_back(depth); }
      continue;
    }
    // Add one blank line between two top-level definitions when the author
    // omitted it (comments / imports / exports are left alone).
    if (base_depth == 0 && bracket == 0 && !continuation && !starts_pipe && !out.empty() &&
        !out.back().empty() && out_depth.back() == 0) {
      std::string prev = out.back();
      std::string curv = rstrip_copy(raw.substr(first));
      std::string ptrim = prev;
      size_t pb = ptrim.find_first_not_of(" \t");
      if (pb != std::string::npos) ptrim = ptrim.substr(pb);
      bool prev_code = !ptrim.empty() && ptrim[0] != '#' && out.back().find("  #") == std::string::npos;
      if (prev_code && is_definition_start(curv)) {
        push_blank();
      }
    }
    std::string code = raw;
    std::string comment;
    if (comment_pos != std::string::npos) {
      code = raw.substr(0, comment_pos);
      comment = rstrip_copy(raw.substr(comment_pos));
    }
    std::string formatted = format_tokens(toks, cfg, !toks.empty() && toks[0].t == "import");
    std::string tail = comment.empty() ? std::string() : std::string("  ") + comment;
    std::string full = indent_string(depth, cfg) + formatted + tail;
    bool split_safe = true;
    for (const Tok& t : toks) {
      if (t.k == TK::Word && (t.t == "if" || t.t == "then" || t.t == "else" ||
                              t.t == "match" || t.t == "extern"))
        split_safe = false;
      if (t.k == TK::Op && t.t == "=>") split_safe = false;
    }
    int ordinary_strings = 0;
    for (const Tok& t : toks) if (t.k == TK::Str) ++ordinary_strings;
    if (cfg.string_wrap && split_safe && ordinary_strings == 1 &&
        display_width(full) > cfg.line_width) {
      std::vector<std::string> split_lines;
      for (size_t ti = 0; ti < toks.size(); ++ti) {
        const Tok& tok = toks[ti];
        if (tok.k != TK::Str || tok.t.size() < 4) continue;
        size_t pos = formatted.find(tok.t);
        if (pos == std::string::npos) continue;
        std::string prefix = formatted.substr(0, pos);
        std::string suffix = formatted.substr(pos + tok.t.size());
        std::string content = tok.t.substr(1, tok.t.size() - 2);
        int first_avail = cfg.line_width - display_width(indent_string(depth, cfg)) -
                          display_width(prefix) - 2 - 2;
        int next_avail = cfg.line_width - display_width(indent_string(depth, cfg)) -
                         2 * cfg.indent - 2 - 2;
        std::vector<std::string> chunks = split_string_chunks(content, first_avail, next_avail);
        if (chunks.size() < 2) continue;
        int prefix_brackets = 0;
        for (size_t pi = 0; pi < ti; ++pi) {
          const Tok& t = toks[pi];
          if (t.k != TK::Op) continue;
          if (t.t == "(" || t.t == "[" || t.t == "{") ++prefix_brackets;
          else if (is_close(t.t)) --prefix_brackets;
        }
        int cont_depth = prefix_brackets > 0 ? depth + prefix_brackets : depth + 2;
        std::string cont = indent_string(cont_depth, cfg);
        for (size_t c = 0; c < chunks.size(); ++c) {
          std::string l = (c == 0 ? indent_string(depth, cfg) + prefix : cont) + "\"" + chunks[c] + "\"";
          if (c + 1 < chunks.size()) l += " +";
          else l += suffix + tail;
          split_lines.push_back(l);
        }
        break;
      }
      if (!split_lines.empty()) {
        for (const auto& l : split_lines) { out.push_back(l); out_depth.push_back(depth); }
      } else {
        out.push_back(full); out_depth.push_back(depth);
      }
    } else {
      out.push_back(full);
      out_depth.push_back(depth);
    }
    // Update bracket and continuation state from this original line.
    int nb = bracket;
    for (const Tok& t : toks) {
      if (t.k != TK::Op) continue;
      if (t.t == "(" || t.t == "[" || t.t == "{") ++nb;
      else if (is_close(t.t)) nb = std::max(0, nb - 1);
    }
    bracket = nb;
    continuation = false;
    if (bracket == 0 && !toks.empty()) {
      const std::string& last = toks.back().t;
      if (last == "+" || last == "-" || last == "*" || last == "/" || last == "%" ||
          last == "&&" || last == "||" || last == "|>" || last == "?>" || last == "|" || last == "^" ||
          last == "&" || last == "==" || last == "!=" || last == "<" || last == ">" ||
          last == "<=" || last == ">=" || last == "<<" || last == ">>")
        continuation = true;
    }
  }
  while (!out.empty() && out.back().empty()) { out.pop_back(); out_depth.pop_back(); }
  // Ensure exactly one blank line between adjacent top-level definitions at
  // the end as well (the main loop covers most cases; normalize runs here).
  std::vector<std::string> final_lines;
  for (size_t i = 0; i < out.size(); ++i) {
    if (out[i].empty() && !final_lines.empty() && final_lines.back().empty()) continue;
    final_lines.push_back(out[i]);
  }
  while (!final_lines.empty() && final_lines.back().empty()) final_lines.pop_back();
  std::string res;
  for (const auto& l : final_lines) { res += l; res += eol; }
  return res;
}

std::string format_file_text(const std::string& src, const std::string& file, const FmtConfig& cfg) {
  try {
    lex(src, file);
  } catch (const std::exception& e) {
    throw std::runtime_error(std::string("cannot parse for formatting: ") + e.what());
  }
  return format_source(src, cfg);
}

}  // namespace

int cmd_fmt(int argc, char** argv) {
  bool check = false, json = false;
  std::string config_path;
  std::vector<std::string> paths;
  for (int i = 2; i < argc; ++i) {
    const std::string a = argv[i];
    if (a == "--check") check = true;
    else if (a == "--json") json = true;
    else if (a == "--config") {
      if (i + 1 >= argc) return pkg::pkg_usage("--config needs a file path");
      config_path = argv[++i];
    } else if (a.size() > 1 && a[0] == '-') return pkg::pkg_usage("unknown option for `fmt`: " + a);
    else paths.push_back(a);
  }
  if (paths.empty()) {
    const std::string root = pkg::project_root_of(".");
    paths.push_back(root.empty() ? std::string(".") : root);
  }

  std::vector<std::string> files;
  for (size_t i = 0; i < paths.size(); ++i) {
    std::error_code ec;
    if (fs::is_directory(fs::path(paths[i]), ec) && !ec)
      collect_vela(paths[i], files);
    else if (fs::is_regular_file(fs::path(paths[i]), ec) && !ec)
      files.push_back(paths[i]);
    else {
      std::cerr << "vela: no such file or directory: " << paths[i] << "\n";
      return 1;
    }
  }

  int changed = 0, io_err = 0;
  pkg::Json changed_arr = pkg::Json::array();
  for (size_t i = 0; i < files.size(); ++i) {
    std::ifstream in(files[i].c_str(), std::ios::binary);
    if (!in) {
      ++io_err;
      if (!json) std::cerr << "vela: cannot read " << files[i] << "\n";
      continue;
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    const std::string src = ss.str();
    FmtConfig cfg;
    try {
      if (!config_path.empty()) cfg = read_config_file(config_path);
      else {
        std::string found;
        if (find_config_upward(fs::path(files[i]).parent_path(), found)) cfg = read_config_file(found);
      }
      const std::string dst = format_file_text(src, files[i], cfg);
      if (dst == src) continue;
      ++changed;
      const std::string disp = display_path(pkg::normalize(files[i]));
      changed_arr.push(pkg::Json::string(disp));
      if (!check) {
        std::ofstream out(files[i].c_str(), std::ios::binary | std::ios::trunc);
        out << dst;
        if (!out) {
          ++io_err;
          if (!json) std::cerr << "vela: cannot write " << files[i] << "\n";
          continue;
        }
      }
      if (json) continue;
      if (check) std::cout << "would reformat " << disp << "\n";
      else std::cout << "formatted " << disp << "\n";
    } catch (const std::exception& e) {
      ++io_err;
      std::cerr << "vela: " << files[i] << ": " << e.what() << "\n";
    }
  }

  if (json) {
    pkg::Json root = pkg::Json::object();
    root.set("files", pkg::Json::integer((int64_t)files.size()));
    root.set("changed", pkg::Json::integer((int64_t)changed));
    root.set("changed_files", changed_arr);
    std::cout << root.dump(2) << "\n";
  } else if (check) {
    if (changed == 0 && io_err == 0)
      std::cout << "ok: " << files.size() << " file(s) already formatted\n";
    else
      std::cout << files.size() << " file(s) checked, " << changed << " need formatting\n";
  } else {
    std::cout << files.size() << " file(s) checked, " << changed << " reformatted\n";
  }
  if (io_err) return 1;
  return (check && changed > 0) ? 1 : 0;
}

}  // namespace tooling
}  // namespace vela
