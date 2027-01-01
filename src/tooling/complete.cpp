/**
 * \file tooling/complete.cpp
 * \brief REPL 的 Tab 补全与语法着色。
 *
 * 补全看上下文：import std. / 模块导出与 record 字段 / 元命令 / 裸词。
 * 作用域只认当前 REPL 环境链和全局内建；内部绑定（__builtins 等）与
 * 带点的内建全局名不进入裸词候选。
 *
 * 着色用容错扫描器（输入可能是半截），但与补全共享同一套作用域查询：
 * 只有当前环境/全局里确实存在的名字才按“已知名字”着色；点号后的成员只按
 * 接收者 Record 的字段着色，不相干的外层变量不会把它染绿。
 */

#include "tooling/complete.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <system_error>
#include <string>
#include <vector>

#include "builtins.h"
#include "runtime.h"
#include "value.h"

namespace {

// 补全候选里的关键字清单（含上下文关键字，因为它们也可以作普通名字）。
// 着色用的是下面单独的 kHardKeywords：上下文关键字多数时候只是普通标识符，
// 不能整行一律按关键字色显示。
const char* const kKeywords[] = {
    "type",   "fn",     "if",     "match",   "for",    "while",   "break",
    "continue", "yield", "syncwall", "true", "false", "nil", "then", "else",
    "in",     "with",   "as",     "from",    "requires", "ensures", "extern",
    "import", "export", "retval", "this",    "slow",   "main",    nullptr};

// 真正无条件的保留字。上下文关键字（then/else/in/with/as/from/requires/
// ensures/extern/import/export/retval/this/slow/main）在非关键字位置可以作
// 普通变量、参数、字段名，不能一律按关键字着色。
const char* const kHardKeywords[] = {
    "type", "fn", "if", "match", "for", "while", "break", "continue",
    "yield", "syncwall", "true", "false", "nil", nullptr};

bool is_word_char(char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
         (c >= '0' && c <= '9') || c == '_' || c == '.';
}

size_t word_start(const std::string& line, size_t cursor) {
  size_t i = cursor;
  while (i > 0 && is_word_char(line[i - 1])) --i;
  return i;
}

bool in_string(const std::string& line, size_t cursor) {
  bool s = false;
  for (size_t i = 0; i < cursor && i < line.size(); ++i) {
    if (line[i] == '\\' && s) { ++i; continue; }
    if (line[i] == '"') s = !s;
    if (line[i] == '#' && !s) return false;
  }
  return s;
}

// REPL 内部的隐藏绑定/内建占位名，不属于用户可见作用域。
bool hidden_name(const std::string& n) {
  return n == "__builtins" || (n.size() >= 2 && n[0] == '_' && n[1] == '_');
}

// 不触发 future 等待的作用域查询：补全/着色绝不能因为 Pending 绑定卡住。
VP raw_lookup(const EnvP& env, const std::string& name, bool* pending = nullptr) {
  if (pending) *pending = false;
  for (EnvP e = env; e; e = e->parent) {
    if (e->name == name) {
      if (e->fut) {
        if (pending) *pending = true;
        return nullptr;
      }
      return e->val;
    }
  }
  return nullptr;
}

VP visible_value(const EnvP& env, const std::string& name, bool* pending = nullptr) {
  if (pending) *pending = false;
  if (hidden_name(name)) return nullptr;
  if (VP v = raw_lookup(env, name, pending)) return v;
  if (pending && *pending) return nullptr;
  auto it = g_globals.find(name);
  if (it != g_globals.end() && name.find('.') == std::string::npos &&
      !hidden_name(name))
    return it->second;
  return nullptr;
}

void env_names_of(const EnvP& env, std::vector<std::string>& out) {
  for (EnvP e = env; e; e = e->parent)
    if (!e->name.empty() && !hidden_name(e->name)) out.push_back(e->name);
}

std::vector<std::string> finish(std::vector<std::string> v, const std::string& prefix) {
  std::vector<std::string> out;
  for (auto& s : v)
    if (s.size() > prefix.size() && s.compare(0, prefix.size(), prefix) == 0)
      out.push_back(s);
  std::sort(out.begin(), out.end());
  out.erase(std::unique(out.begin(), out.end()), out.end());
  return out;
}

std::vector<std::string> std_modules() {
  std::vector<std::string> out;
  const char* dir = VELA_SOURCE_LIB;
  if (dir) {
    std::error_code ec;
    for (auto& e : std::filesystem::directory_iterator(dir, ec)) {
      if (e.path().extension() == ".vela")
        out.push_back(e.path().stem().string());
    }
  }
  if (out.empty()) {
    static const char* const kFallback[] = {
        "core", "csv", "date", "fs", "hash", "io", "json", "list", "map",
        "math", "net", "os", "path", "random", "regex", "string", "time", nullptr};
    for (int k = 0; kFallback[k]; ++k) out.push_back(kFallback[k]);
  }
  return out;
}

// 沿 Record 字段链解析 `a.b.c`（用于点号补全/着色）。不强制 Pending。
VP resolve_record_path(const EnvP& env, const std::string& path, bool* pending) {
  if (pending) *pending = false;
  size_t pos = 0;
  VP cur;
  bool first = true;
  while (pos <= path.size()) {
    size_t dot = path.find('.', pos);
    std::string part = path.substr(pos, dot == std::string::npos ? std::string::npos
                                                                 : dot - pos);
    if (part.empty()) return nullptr;
    if (first) {
      cur = visible_value(env, part, pending);
      if (pending && *pending) return nullptr;
      first = false;
    } else {
      if (!cur || cur->tag != Tag::Record) return nullptr;
      VP next;
      for (const auto& f : cur->fields)
        if (f.first == part) { next = f.second; break; }
      if (!next) return nullptr;
      cur = next;
    }
    if (dot == std::string::npos) break;
    pos = dot + 1;
  }
  return cur;
}

// 点号补全：解析接收者链，列出它的 Record 字段。
bool complete_member(const EnvP& env, const std::string& word,
                     std::vector<std::string>& out) {
  size_t dot = word.rfind('.');
  if (dot == std::string::npos || dot == 0) return false;
  const std::string obj = word.substr(0, dot);
  bool pending = false;
  VP v = resolve_record_path(env, obj, &pending);
  if (pending || !v || v->tag != Tag::Record) return false;
  for (const auto& f : v->fields)
    if (!hidden_name(f.first)) out.push_back(obj + "." + f.first);
  return true;
}

}  // namespace

std::string complete_word_at(const std::string& line, size_t cursor) {
  if (cursor > line.size()) cursor = line.size();
  size_t b = word_start(line, cursor);
  return line.substr(b, cursor - b);
}

std::vector<std::string> complete_candidates(const EnvP& env, const std::string& line,
                                             size_t cursor) {
  if (cursor > line.size()) cursor = line.size();
  if (in_string(line, cursor)) return {};

  const size_t b = word_start(line, cursor);
  const std::string word = line.substr(b, cursor - b);
  const std::string before = line.substr(0, b);

  // ---- import std.xxx ----
  {
    size_t k = before.size();
    while (k > 0 && (before[k - 1] == ' ' || before[k - 1] == '\t')) --k;
    std::string head = before.substr(0, k);
    if (head == "import" || head == "import std") {
      std::vector<std::string> v;
      for (auto& m : std_modules()) v.push_back("std." + m);
      return finish(v, word);
    }
  }

  // ---- 元命令 ----
  {
    size_t k = 0;
    while (k < line.size() && (line[k] == ' ' || line[k] == '\t')) ++k;
    if (k < line.size() && line[k] == ':') {
      std::vector<std::string> v = {":env", ":clear", ":help", ":quit"};
      return finish(v, word.empty() ? ":" : (word[0] == ':' ? word : ":" + word));
    }
  }

  // ---- 点号之后：模块导出 / record 字段（可链式） ----
  if (word.find('.') != std::string::npos) {
    std::vector<std::string> v2;
    if (complete_member(env, word, v2)) return finish(v2, word);
    return {};
  }

  // ---- 空词：不列 ----
  if (word.empty()) return {};

  // ---- 裸词：关键字 + 当前环境 + 可见全局 ----
  std::vector<std::string> v;
  for (int k = 0; kKeywords[k]; ++k) v.push_back(kKeywords[k]);
  std::vector<std::string> names;
  env_names_of(env, names);
  for (auto& n : names) v.push_back(n);
  for (auto& kv : g_globals) {
    if (hidden_name(kv.first) || kv.first.find('.') != std::string::npos) continue;
    v.push_back(kv.first);
  }
  return finish(v, word);
}

// ---------------- 语法着色 ----------------

namespace {

bool is_hard_keyword(const std::string& w) {
  for (int k = 0; kHardKeywords[k]; ++k)
    if (w == kHardKeywords[k]) return true;
  return false;
}

bool is_literal_keyword(const std::string& w) {
  return w == "true" || w == "false" || w == "nil";
}

bool looks_type(const std::string& w) {
  return !w.empty() && w[0] >= 'A' && w[0] <= 'Z';
}

bool ident_start(char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}
bool ident_char(char c) {
  return ident_start(c) || (c >= '0' && c <= '9');
}

}  // namespace

std::vector<int> highlight_line(const std::vector<std::string>& cells, const EnvP& env) {
  std::vector<int> out(cells.size(), 0);
  std::string s;
  std::vector<size_t> off(cells.size() + 1, 0);
  for (size_t i = 0; i < cells.size(); ++i) {
    off[i] = s.size();
    s += cells[i];
  }
  off[cells.size()] = s.size();

  auto mark = [&](size_t from, size_t to, int color) {
    for (size_t i = 0; i < cells.size(); ++i) {
      size_t a = off[i], b = off[i + 1];
      if (b > from && a < to) out[i] = color;
    }
  };

  size_t first_nonspace = 0;
  while (first_nonspace < s.size() &&
         (s[first_nonspace] == ' ' || s[first_nonspace] == '\t'))
    ++first_nonspace;

  // 类型定义行（type Name = ...），不是类型查询 type(...)。
  bool type_def_line = false;
  if (first_nonspace + 4 <= s.size() &&
      s.compare(first_nonspace, 4, "type") == 0 &&
      (first_nonspace + 4 == s.size() ||
       !ident_char(s[first_nonspace + 4]))) {
    size_t q = first_nonspace + 4;
    while (q < s.size() && (s[q] == ' ' || s[q] == '\t')) ++q;
    if (q < s.size() && s[q] != '(') type_def_line = true;
  }

  // 签名扫描：跳过字符串/注释，并区分 `=` 与 `=>`，避免把普通调用或 match
  // 分支误判成参数表。
  auto looks_like_signature = [&](size_t after_ident) -> bool {
    size_t q = after_ident;
    while (q < s.size() && (s[q] == ' ' || s[q] == '\t')) ++q;
    if (q >= s.size() || s[q] != '(') return false;
    int d = 0;
    bool colon = false;
    bool closed = false;
    size_t r = q;
    while (r < s.size()) {
      char c = s[r];
      if (c == '"') {
        size_t j = r + 1;
        while (j < s.size()) {
          if (s[j] == '\\') { j += 2; continue; }
          if (s[j] == '"') { ++j; break; }
          ++j;
        }
        r = j;
        continue;
      }
      if (c == '#') break;
      if (c == '(') ++d;
      else if (c == ')') {
        --d;
        if (d == 0) { ++r; closed = true; break; }
      } else if (c == ':' && d == 1) {
        colon = true;
      }
      ++r;
    }
    if (!closed) return colon;
    size_t z = r;
    while (z < s.size() && (s[z] == ' ' || s[z] == '\t')) ++z;
    if (z < s.size() && s[z] == '=' &&
        !(z + 1 < s.size() && s[z + 1] == '>'))
      return true;
    if (z + 1 < s.size() && s[z] == '-' && s[z + 1] == '>') return true;
    return colon;
  };

  size_t i = 0, n = s.size();
  int depth = 0;
  bool sig_pending = false;
  bool in_params = false;
  int param_base = 0;
  int type_depth = -1;
  bool param_name_next = false;
  bool param_default = false;
  bool after_params = false;
  bool ret_type = false;
  bool saw_if = false;
  bool saw_for = false;
  std::string first_word;
  std::vector<char> delims;
  int fn_ctx_depth = -1;   // Fn... 函数类型整体按类型色显示

  // 点号成员链的接收者值（只用于当前行内着色，不触发 future 等待）。
  bool after_dot = false;
  VP dot_base;
  VP last_ident_val;

  while (i < n) {
    char c = s[i];

    if (c == '#') { mark(i, n, 4); break; }

    if (c == '"') {
      size_t j = i + 1;
      while (j < n) {
        if (s[j] == '\\') { j += 2; continue; }
        if (s[j] == '"') { ++j; break; }
        ++j;
      }
      mark(i, j, 2);
      i = j;
      last_ident_val.reset();
      after_dot = false;
      continue;
    }

    if (c >= '0' && c <= '9') {
      size_t j = i;
      while (j < n && ((s[j] >= '0' && s[j] <= '9') || s[j] == '.')) ++j;
      mark(i, j, 3);
      i = j;
      last_ident_val.reset();
      after_dot = false;
      continue;
    }

    if (c == '\'') {
      size_t j = i + 1;
      while (j < n && ident_char(s[j])) ++j;
      if (j > i + 1) {
        mark(i, j, 5);
        last_ident_val.reset();
        after_dot = false;
        i = j;
        continue;
      }
    }

    if (ident_start(c)) {
      size_t j = i;
      while (j < n && ident_char(s[j])) ++j;
      std::string w = s.substr(i, j - i);
      const bool is_type_ctx = type_depth >= 0 || ret_type || fn_ctx_depth >= 0;
      const bool is_param_name =
          in_params && depth == param_base && !is_type_ctx && param_name_next;

      // 类型标注里的 record 字段名 `( x: Int )` 不是类型，保持默认色。
      size_t q = j;
      while (q < n && (s[q] == ' ' || s[q] == '\t')) ++q;
      const bool followed_colon = q < n && s[q] == ':';

      const bool record_field = !in_params && !is_type_ctx && followed_colon &&
                                !delims.empty() && delims.back() == '(';
      int color = 0;
      VP ident_val;
      bool ident_resolved = false;
      if (!after_dot && w == "Fn") {
        // 以 Fn 开头的完整类型是一个整体 Type 值。
        fn_ctx_depth = depth;
        color = 5;
      } else if (after_dot) {
        // 点号后的名字只按接收者 Record 的字段解释，不回退到外层/全局变量。
        if (dot_base && dot_base->tag == Tag::Record) {
          for (const auto& f : dot_base->fields)
            if (f.first == w) {
              color = 6;
              ident_val = f.second;
              ident_resolved = true;
              break;
            }
        }
        dot_base = ident_resolved ? ident_val : VP();
      } else if (record_field) {
        color = 0;   // `(x: 1)` 的 x 是字段名，不是外层变量
      } else if (type_def_line && first_word == "type" && !ret_type &&
                 looks_type(w)) {
        color = 5;   // type 定义的名字
      } else if (is_type_ctx) {
        if (looks_type(w) && !followed_colon) color = 5;
      } else if (is_param_name) {
        color = 0;
        param_name_next = false;
      } else if (is_hard_keyword(w)) {
        color = is_literal_keyword(w) ? 6 : 1;
      } else if (i == first_nonspace &&
                 (w == "import" || w == "export" ||
                  w == "requires" || w == "ensures")) {
        color = 1;
      } else if (first_word == "import" && w == "as") {
        color = 1;
      } else if (w == "with" && !delims.empty() && delims.back() == '(') {
        color = 1;
      } else if (w == "then" || w == "else") {
        if (saw_if) color = 1;
      } else if (w == "in") {
        if (saw_for) color = 1;
      } else if (w == "extern") {
        if (q < n && s[q] == '"') color = 1;
      }

      if (color == 0 && !after_dot && !record_field && !is_type_ctx &&
          !is_param_name && !is_hard_keyword(w)) {
        bool pending = false;
        VP v = visible_value(env, w, &pending);
        if (v) {
          color = 6;
          ident_val = v;
          ident_resolved = true;
        } else if (pending) {
          color = 6;   // 名字在作用域里；只是值还没算好，不强制等
          ident_resolved = false;
        }
      }

      mark(i, j, color);
      if (w == "if") saw_if = true;
      if (w == "for") saw_for = true;
      if (i == first_nonspace) first_word = w;

      if (i == first_nonspace && depth == 0) {
        if (!type_def_line && w != "Fn") sig_pending = looks_like_signature(j);
      }

      if (after_dot) {
        last_ident_val = ident_resolved ? ident_val : VP();
        after_dot = false;
      } else {
        last_ident_val = ident_resolved ? ident_val : VP();
      }
      i = j;
      continue;
    }

    if (c == '(' || c == '{' || c == '[') {
      if (c == '(' && sig_pending && depth == 0) {
        in_params = true;
        param_base = 1;
        param_name_next = true;
        param_default = false;
        sig_pending = false;
      }
      if (c == '(') { delims.push_back('('); ++depth; }
      else delims.push_back(c);
      after_dot = false;
      last_ident_val.reset();
      ++i;
      continue;
    }
    if (c == ')' || c == '}' || c == ']') {
      if (!delims.empty()) delims.pop_back();
      if (c == ')' && in_params && depth == param_base) {
        in_params = false;
        type_depth = -1;
        param_default = false;
      }
      if (c == ')' && depth > 0) --depth;
      if (fn_ctx_depth >= 0 && depth < fn_ctx_depth) fn_ctx_depth = -1;
      after_dot = false;
      last_ident_val.reset();
      ++i;
      if (c == ')' && !in_params && depth == 0) {
        size_t z = i;
        while (z < n && (s[z] == ' ' || s[z] == '\t')) ++z;
        if (z + 1 < n && s[z] == '-' && s[z + 1] == '>') after_params = true;
      }
      continue;
    }
    if (c == ',') {
      if (fn_ctx_depth >= 0 && depth == fn_ctx_depth) fn_ctx_depth = -1;
      if (in_params && depth == param_base) {
        type_depth = -1;
        param_name_next = true;
        param_default = false;
      }
      after_dot = false;
      last_ident_val.reset();
      ++i;
      continue;
    }
    if (c == ':') {
      if (in_params && depth == param_base && !param_default) {
        type_depth = depth;
        param_name_next = false;
      } else if (!in_params && depth == 0 && !ret_type) {
        // 顶层绑定/定义标注：`x: Int = ...`
        type_depth = 0;
      }
      after_dot = false;
      last_ident_val.reset();
      ++i;
      continue;
    }
    if (c == '=') {
      if (fn_ctx_depth >= 0 && depth <= fn_ctx_depth) fn_ctx_depth = -1;
      if (in_params && depth == param_base) {
        if (type_depth == param_base) type_depth = -1;
        param_default = true;
        param_name_next = false;
      }
      if (type_def_line && depth == 0) {
        ret_type = true;
      } else if (!in_params && depth == 0 && type_depth == 0) {
        type_depth = -1;
      } else if (ret_type && depth == 0) {
        ret_type = false;
      }
      after_dot = false;
      last_ident_val.reset();
      ++i;
      continue;
    }
    if (after_params && depth == 0 && c == '-' && i + 1 < n && s[i + 1] == '>') {
      ret_type = true;
      after_params = false;
      after_dot = false;
      last_ident_val.reset();
      i += 2;
      continue;
    }
    if (after_params && c != ' ' && c != '\t') after_params = false;

    if (c == '.') {
      dot_base = last_ident_val;
      last_ident_val.reset();
      after_dot = true;
      ++i;
      continue;
    }
    if (fn_ctx_depth >= 0 && depth <= fn_ctx_depth &&
        (std::strchr("+*/%<>!&^", c) != nullptr ||
         (c == '-' && !(i + 1 < n && s[i + 1] == '>')))) {
      // `->` 是函数类型的一部分，不能因为箭头的 '>' 退出类型上下文。
      if (!(c == '>' && i > 0 && s[i - 1] == '-')) fn_ctx_depth = -1;
    }
    if (c != ' ' && c != '\t') {
      after_dot = false;
      last_ident_val.reset();
    }
    ++i;
  }
  return out;
}
