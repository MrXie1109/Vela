/**
 * \file tooling/complete.cpp
 * \brief REPL 的 Tab 补全：几种上下文各给各的候选。
 *
 * "不是傻子"的判据是**看光标前面是什么**，而不是只做前缀匹配：
 *
 *   `import std.`        补模块名        std.list / std.string / ...
 *   `list.`              补那个模块的导出  list.map / list.filter / ...
 *   `m.`（m 是个 record）补那个值的字段    record 的字段名
 *   `:env` 这类元命令     补元命令名
 *   裸词                 补关键字 + 环境绑定 + 全局内建
 *
 * 拿不到上下文时（比如 `foo.` 里 foo 未定义）就退回空候选，不猜。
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

// 语言关键字。和 lexer 的 keywords 表保持一致 —— 那边改了这边要跟着改，
// check_repl.py 里有一条用例钉这件事。
const char* const kKeywords[] = {
    "and",   "as",    "elif",  "else",  "export", "false", "fn",    "for",
    "if",    "import", "in",   "match", "Nil",   "not",   "or",    "true",
    "type",  "when",  "while", "with",  "acc",   "Any",   nullptr};

// 补全器认这些字符是一个"词"。点也算 —— `list.ma` 是一个词。
bool is_word_char(char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
         (c >= '0' && c <= '9') || c == '_' || c == '.';
}

// 光标前那个词的起点（字节偏移）。
size_t word_start(const std::string& line, size_t cursor) {
  size_t i = cursor;
  while (i > 0 && is_word_char(line[i - 1])) --i;
  return i;
}

// 光标前是不是一个还没闭合的字符串。闭合的字符串里不补全。
bool in_string(const std::string& line, size_t cursor) {
  bool s = false;
  for (size_t i = 0; i < cursor && i < line.size(); ++i) {
    if (line[i] == '\\' && s) { ++i; continue; }
    if (line[i] == '"') s = !s;
    if (line[i] == '#' && !s) return false;   // 注释里也不补
  }
  return s;
}

// 环境链上的所有名字。REPL 里那条链很浅（全局 + 每行的绑定），走一遍不贵。
void env_names_of(const EnvP& env, std::vector<std::string>& out) {
  for (EnvP e = env; e; e = e->parent)
    if (!e->name.empty()) out.push_back(e->name);
}

// 把候选限制在"以 prefix 开头"，排序去重，截断。
std::vector<std::string> finish(std::vector<std::string> v, const std::string& prefix) {
  std::vector<std::string> out;
  for (auto& s : v)
    if (s.size() > prefix.size() && s.compare(0, prefix.size(), prefix) == 0)
      out.push_back(s);
  std::sort(out.begin(), out.end());
  out.erase(std::unique(out.begin(), out.end()), out.end());
  // 不在这里截断: 上层要说"N candidates"时, 报的得是真数。截断留给显示。
  return out;
}

// std.* 下有哪些模块。读源码目录，不是硬编码表 —— 加一个 .vela 就自动
// 出现在补全里。列不出来时退回一张短表，总比没有强。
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

  const size_t b   = word_start(line, cursor);
  const std::string word = line.substr(b, cursor - b);
  const std::string before = line.substr(0, b);   // 词之前的整段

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

  // ---- 点号之后：模块导出 / record 字段 ----
  size_t dot = word.rfind('.');
  if (dot != std::string::npos && dot > 0) {
    const std::string obj = word.substr(0, dot);
    const std::string rest = word.substr(dot + 1);
    VP v = env_lookup(env, obj);
    if (!v) {
      auto it = g_globals.find(obj);
      if (it != g_globals.end()) v = it->second;
    }
    if (v) {
      v = force(v);
      std::vector<std::string> v2;
      if (v && v->tag == Tag::Record) {
        for (auto& f : v->fields) v2.push_back(obj + "." + f.first);
      }
      return finish(v2, word);
    }
    // 对象没定义：不猜，给空。硬给一堆候选比没有更烦人。
    return {};
  }

  // ---- 空词：不列 ----
  //
  // 在一行空处、或者空格后面按 Tab, 列出一百多个关键字和内建名没有意义:
  // 用户在打一个新词, 不是在想"我有哪些名字"。这时候该什么都不给, 让 Tab
  // 退回它最常见的意思 —— 缩进(由调用方决定)或者干脆没反应。
  if (word.empty()) return {};

  // ---- 裸词：关键字 + 环境 + 全局 ----
  std::vector<std::string> v;
  for (int k = 0; kKeywords[k]; ++k) v.push_back(kKeywords[k]);
  std::vector<std::string> names;
  env_names_of(env, names);
  for (auto& n : names) v.push_back(n);
  for (auto& kv : g_globals) v.push_back(kv.first);
  return finish(v, word);
}

// ---------------- 语法着色 ----------------
//
// 这里**不用前端的 lexer**: 它遇到半截输入会抛错, 而半截输入正是打字的常态
// (`print("ab` 那一刻不该整行失去颜色)。所以自己扫一遍, 规则只有"看起来像
// 什么"，不做任何语义判断。

namespace {

// 和 complete_candidates 里的关键字表是同一张，但这里需要快速查找。
bool is_keyword(const std::string& w) {
  for (int k = 0; kKeywords[k]; ++k)
    if (w == kKeywords[k]) return true;
  return false;
}

bool all_digits(const std::string& w) {
  if (w.empty()) return false;
  bool dot = false;
  for (char c : w) {
    if (c == '.') {
      if (dot) return false;
      dot = true;
    } else if (!(c >= '0' && c <= '9')) {
      return false;
    }
  }
  return true;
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
  // 整行拼回一个串再扫，因为跨 cell 的词（多字节除外）要一起看。
  std::string s;
  std::vector<size_t> off(cells.size() + 1, 0);   // 每个 cell 在 s 里的起点
  for (size_t i = 0; i < cells.size(); ++i) {
    off[i] = s.size();
    s += cells[i];
  }
  off[cells.size()] = s.size();

  // 字节位 -> cell 下标（用于把类别写回去）
  auto mark = [&](size_t from, size_t to, int color) {
    for (size_t i = 0; i < cells.size(); ++i) {
      size_t a = off[i], b = off[i + 1];
      if (b > from && a < to) out[i] = color;
    }
  };

  size_t i = 0, n = s.size();
  // 上一个标识符: 用来判断 `list.map` 里的 map 该不该着色 —— 点号后面那个
  // 词是模块的导出, 在环境里查不到, 但它确实是个已知名字。
  std::string prev_ident;
  bool after_dot = false;
  while (i < n) {
    char c = s[i];

    // 注释到行尾
    if (c == '#') { mark(i, n, 4); break; }

    // 字符串：找不到闭合就一直接到行尾（半截输入）
    if (c == '"') {
      size_t j = i + 1;
      while (j < n) {
        if (s[j] == '\\') { j += 2; continue; }
        if (s[j] == '"') { ++j; break; }
        ++j;
      }
      mark(i, j, 2);
      i = j;
      continue;
    }

    // 数字
    if ((c >= '0' && c <= '9')) {
      size_t j = i;
      while (j < n && ((s[j] >= '0' && s[j] <= '9') || s[j] == '.')) ++j;
      mark(i, j, 3);
      i = j;
      continue;
    }

    // 标识符 / 关键字 / 类型名
    if (ident_start(c)) {
      size_t j = i;
      while (j < n && ident_char(s[j])) ++j;
      std::string w = s.substr(i, j - i);
      int color = 0;
      if (is_keyword(w)) {
        // true / false / Nil 走内建那档绿色，别的关键字洋红
        color = (w == "true" || w == "false" || w == "Nil") ? 6 : 1;
      } else if (all_digits(w)) {
        color = 3;
      } else if (looks_type(w)) {
        // 大写开头当类型名。不查表 —— 半截输入里查表也查不到。
        color = 5;
      } else {
        // 环境里有 / 是全局内建 -> 绿色
        VP v = env_lookup(env, w);
        if (!v && g_globals.find(w) != g_globals.end()) v = g_globals[w];
        if (v) color = 6;
        // 点号后面: 查前面那个值是不是 record, 是的话这个字段也算已知
        if (!color && after_dot && !prev_ident.empty()) {
          VP base = env_lookup(env, prev_ident);
          if (!base) {
            auto it = g_globals.find(prev_ident);
            if (it != g_globals.end()) base = it->second;
          }
          if (base) {
            base = force(base);
            if (base && base->tag == Tag::Record) {
              for (auto& f : base->fields)
                if (f.first == w) { color = 6; break; }
            }
          }
        }
      }
      mark(i, j, color);
      prev_ident = w;
      after_dot = false;
      i = j;
      continue;
    }

    if (c == '.') { after_dot = true; ++i; continue; }
    after_dot = false;
    ++i;
  }
  return out;
}
