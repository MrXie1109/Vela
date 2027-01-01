/**
 * \file infra/diag.cpp
 */

#include "diag.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <sstream>
#include <vector>

#ifdef _WIN32
#include <io.h>
#include <windows.h>
#else
#include <unistd.h>   // isatty / fileno
#endif

namespace {

bool g_color = true;
bool g_checked = false;

// 报错附带的调用栈。
std::vector<DiagFrame> g_stack;

// 源文件行缓存。同一个文件的多条报错只读一次盘; REPL 用 diag_set_source
// 直接塞进来, 走同一个表。
std::map<std::string, std::vector<std::string>> g_lines;

const char* kReset = "\033[0m";
const char* kRed = "\033[1;31m";
const char* kDim = "\033[2m";

#ifdef _WIN32
void enable_vt() {
  static bool done = false;
  if (done) return;
  done = true;
  HANDLE h = GetStdHandle(STD_ERROR_HANDLE);
  if (h == INVALID_HANDLE_VALUE) return;
  DWORD mode = 0;
  if (!GetConsoleMode(h, &mode)) return;
  SetConsoleMode(h, mode | 0x0004);   // ENABLE_VIRTUAL_TERMINAL_PROCESSING
}
#else
void enable_vt() {}
#endif

const char* c(const char* code) { return g_color ? code : ""; }

// 颜色只在 stderr 是终端时开。NO_COLOR 存在也关。
void check_color() {
  if (g_checked) return;
  g_checked = true;
  if (std::getenv("NO_COLOR")) {
    g_color = false;
    return;
  }
#ifdef _WIN32
  if (!_isatty(_fileno(stderr))) g_color = false;
#else
  if (!isatty(fileno(stderr))) g_color = false;
#endif
}

const std::string* source_line(const std::string& file, int line) {
  if (line <= 0) return nullptr;
  auto it = g_lines.find(file);
  if (it == g_lines.end()) {
    std::vector<std::string> ls;
    std::ifstream in(file.c_str(), std::ios::binary);
    std::string   s;
    while (std::getline(in, s)) {
      if (!s.empty() && s.back() == '\r') s.pop_back();
      ls.push_back(std::move(s));
    }
    it = g_lines.emplace(file, std::move(ls)).first;
  }
  if ((size_t)line > it->second.size()) return nullptr;
  return &it->second[(size_t)line - 1];
}

std::string ltrim_copy(const std::string& s) {
  size_t i = 0;
  while (i < s.size() && (s[i] == ' ' || s[i] == '\t')) ++i;
  return s.substr(i);
}

// 异常名。用 Python 那三个: 用户的直觉是从那儿来的, 而且它们确实分得清
// "还没开始跑就错了"(SyntaxError / TypeError) 和"跑着跑着错了"(RuntimeError)。
const char* exc_name(const std::string& kind) {
  if (kind == "syntax") return "SyntaxError";
  if (kind == "type") return "TypeError";
  if (kind == "name") return "NameError";
  if (kind == "runtime") return "RuntimeError";
  if (kind == "contract") return "ContractError";
  return "Error";
}

// 一帧停在哪一行。
//
// 只给源码行, 不给插入符。没有列号的话, 一串 ^ 只能盖住整行 —— 那等于指着
// "这一行", 和上面那行 "File ..., line N" 说的一样多, 白占一行的位置。
// Python 也是这么分的: 能定位到列才画 ~^^~, 定位不到就只给源码。
void print_source_line(const std::string& file, int line) {
  const std::string* src = source_line(file, line);
  if (!src) return;
  std::string trimmed = ltrim_copy(*src);
  if (trimmed.empty()) return;
  std::fprintf(stderr, "    %s\n", trimmed.c_str());
}

// `File "x.vela", line 5, in main`
void print_frame_loc(const std::string& file, int line, const std::string& fn) {
  std::fprintf(stderr, "  File \"%s\"", file.c_str());
  if (line > 0) std::fprintf(stderr, ", line %d", line);
  if (!fn.empty()) std::fprintf(stderr, ", in %s", fn.c_str());
  std::fprintf(stderr, "\n");
}

}  // namespace

void diag_set_color(bool on) {
  g_color   = on;
  g_checked = true;
}

void diag_set_stack(std::vector<DiagFrame> fs) {
  if (!g_stack.empty()) return;   // 先到的那份是最完整的现场, 别覆盖
  g_stack = std::move(fs);
}

bool diag_has_stack() { return !g_stack.empty(); }

void diag_clear_stack() { g_stack.clear(); }

void diag_set_source(const std::string& file, std::vector<std::string> lines) {
  g_lines[file] = std::move(lines);
}

void diag_plain(const std::string& msg, const std::string& kind) {
  check_color();
  enable_vt();
  // fail() 会给无位置的错误加 "vela: " 前缀, 这里已经统一挂异常名,
  // 不去掉就变成 "RuntimeError: vela: ..."
  std::string m = msg;
  if (m.rfind("vela: ", 0) == 0) m.erase(0, 6);
  std::fprintf(stderr, "%s%s%s: %s\n", c(kRed), exc_name(kind), c(kReset), m.c_str());
  g_stack.clear();
}

void diag_emit(const std::string& kind, const std::string& file, int line,
               const std::string& msg) {
  check_color();
  enable_vt();

  // 运行时错误照 Python 的 traceback 来: 头一行, 从最外层到最内层每一帧
  // (`File "...", line N, in fn` + 源码行), 最后一行是异常名和消息。
  // 语法/类型错误还没开始跑, 没有栈 —— 只有位置 + 源码 + 异常名。
  // 契约违反也是运行期错误, 同样给出调用栈: 只报"某个被调函数里条件不成立"
  // 而看不到从哪儿调进来的, 很难定位。
  if (kind == "runtime" || kind == "contract") {
    std::fprintf(stderr, "%sTraceback (most recent call last):%s\n", c(kDim),
                 c(kReset));
    if (g_stack.empty()) {
      if (!file.empty()) {
        print_frame_loc(file, line, std::string());
        print_source_line(file, line);
      }
    } else {
      for (const DiagFrame& f : g_stack) {
        print_frame_loc(f.file, f.line,
                        f.fn.empty() ? std::string("<lambda>") : f.fn);
        print_source_line(f.file, f.line);
      }
    }
  } else {
    if (!file.empty()) {
      print_frame_loc(file, line, std::string());
      print_source_line(file, line);
    }
  }

  std::fprintf(stderr, "%s%s%s: %s\n", c(kRed), exc_name(kind), c(kReset),
               msg.c_str());
  g_stack.clear();
}

bool diag_from_message(const std::string& what, const std::string& kind_in) {
  // 期望形状: <file>:<line>: <message>
  // Windows 路径自己带冒号 (C:\...), 所以从右往左找 ":<数字>:" 而不是找第一个冒号。
  size_t colon = std::string::npos;
  size_t num_beg = 0, num_end = 0;
  for (size_t i = what.size(); i-- > 0;) {
    if (what[i] != ':') continue;
    size_t j = i + 1, d = j;
    while (d < what.size() && what[d] >= '0' && what[d] <= '9') ++d;
    if (d == j) continue;                        // 冒号后不是数字
    if (d >= what.size() || what[d] != ':') continue;  // 数字后不是冒号
    colon = i; num_beg = j; num_end = d;
    break;
  }
  if (colon == std::string::npos || colon == 0) {
    diag_plain(what, kind_in);   // 拆不出位置也要打出来, 不能吞
    return true;                 // 已经输出过; 调用方不要再兜底打印一次
  }

  std::string file = what.substr(0, colon);
  int         line = std::atoi(what.substr(num_beg, num_end - num_beg).c_str());
  std::string msg  = what.substr(num_end + 1);
  if (!msg.empty() && msg[0] == ' ') msg.erase(0, 1);

  // 消息自己带的 "type error: " / "name error: " 前缀提到异常名里, 不重复输出。
  std::string kind = kind_in;
  const std::string ttag = "type error: ";
  const std::string ntag = "name error: ";
  if (msg.rfind(ttag, 0) == 0) {
    kind = "type";
    msg  = msg.substr(ttag.size());
  } else if (msg.rfind(ntag, 0) == 0) {
    kind = "name";
    msg  = msg.substr(ntag.size());
  }

  diag_emit(kind, file, line, msg);
  return true;
}
