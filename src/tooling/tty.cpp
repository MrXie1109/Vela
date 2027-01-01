/**
 * \file tooling/tty.cpp
 * \brief 交互式行编辑器实现。
 * 两条输入路径(Windows 控制台 / POSIX 终端)各自把按键归一化成 KeyEvent,
 * 剩下的绘制、历史、补全只有一份代码。绘制模型见 redraw() 的注释。
 */

#include "tty.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/ioctl.h>
#include <unistd.h>
#endif

// POSIX 的 read(2) 会被 LineEditor::read(提示符, 补全器, 着色器) 遮住 ——
// 类作用域里的名字先于全局函数被找到, 于是 next_key 里的
// read(STDIN_FILENO, &b, 1) 变成"用三个实参调成员函数", 编译直接失败。
// 这里先把全局那个捞出来存成 ::vela_posix_read, 调用点写它就不会再被遮。
#ifndef _WIN32
namespace {
int posix_read_fd(int fd, void* buf, size_t n) { return ::read(fd, buf, n); }
}  // namespace
#define vela_read posix_read_fd
#else
#define vela_read _read
#endif

namespace {

// ---------------- 调色板 ----------------
//
// 编号由调用方给(tty 不认识 Vela), 这里只负责把编号翻成转义序列。
// 和 diag.cpp 的配色同一套, 免得 REPL 的输入和报错看起来像两个程序。
const char* palette(int c) {
  switch (c) {
    case 1:  return "\033[35m";   // 关键字     洋红
    case 2:  return "\033[33m";   // 字符串     黄
    case 3:  return "\033[36m";   // 数字       青
    case 4:  return "\033[90m";   // 注释       亮黑
    case 5:  return "\033[94m";   // 类型名     亮蓝（深蓝在深色终端上看不清）
    case 6:  return "\033[32m";   // 内建/布尔  绿
    case 7:  return "\033[31m";   // 出错       红
    default: return "\033[0m";    // 默认
  }
}

// ---------------- UTF-8 工具 ----------------

// 一个码点占几个字节(只看首字节)。非法首字节按 1 算, 坏输入不该卡住编辑。
size_t utf8_len(unsigned char c) {
  if (c < 0x80) return 1;
  if ((c & 0xE0) == 0xC0) return 2;
  if ((c & 0xF0) == 0xE0) return 3;
  if ((c & 0xF8) == 0xF0) return 4;
  return 1;
}

unsigned long utf8_code(const std::string& s) {
  unsigned char c0 = (unsigned char)s[0];
  size_t n = utf8_len(c0);
  if (n == 1) return c0;
  unsigned long cp = c0 & ((1u << (7 - (n <= 4 ? n : 4))) - 1);
  for (size_t k = 1; k < n && k < s.size(); ++k)
    cp = (cp << 6) | ((unsigned char)s[k] & 0x3F);
  return cp;
}

std::vector<std::string> split_cells(const std::string& s) {
  std::vector<std::string> out;
  size_t i = 0;
  while (i < s.size()) {
    size_t n = utf8_len((unsigned char)s[i]);
    if (i + n > s.size()) n = s.size() - i;
    out.push_back(s.substr(i, n));
    i += n;
  }
  return out;
}

std::string join_cells(const std::vector<std::string>& cs) {
  std::string s;
  for (size_t k = 0; k < cs.size(); ++k) s += cs[k];
  return s;
}

// 组合符号不占列, 中日韩占两列。范围够用即可, 不是完整的 Unicode 表。
bool is_zero_width(unsigned long cp) {
  return (cp >= 0x0300 && cp <= 0x036F) || (cp >= 0x200B && cp <= 0x200F) ||
         (cp >= 0xFE00 && cp <= 0xFE0F) || cp == 0x00AD;
}

bool is_wide(unsigned long cp) {
  return (cp >= 0x1100 && cp <= 0x115F) || (cp >= 0x2E80 && cp <= 0x303E) ||
         (cp >= 0x3041 && cp <= 0x33FF) || (cp >= 0x3400 && cp <= 0x4DBF) ||
         (cp >= 0x4E00 && cp <= 0x9FFF) || (cp >= 0xA000 && cp <= 0xA4CF) ||
         (cp >= 0xAC00 && cp <= 0xD7A3) || (cp >= 0xF900 && cp <= 0xFAFF) ||
         (cp >= 0xFE30 && cp <= 0xFE4F) || (cp >= 0xFF00 && cp <= 0xFF60) ||
         (cp >= 0xFFE0 && cp <= 0xFFE6) || cp >= 0x20000;
}

int cell_width(const std::string& cell) {
  if (cell.empty()) return 0;
  unsigned long cp = utf8_code(cell);
  if (is_zero_width(cp)) return 0;
  return is_wide(cp) ? 2 : 1;
}

// 去掉 ANSI 转义之后的可见宽度。提示符带颜色时靠它算光标落在第几列。
size_t visible_width(const std::string& s) {
  size_t w = 0, i = 0;
  while (i < s.size()) {
    if (s[i] == '\033') {
      size_t j = i + 1;
      if (j < s.size() && s[j] == '[') {
        ++j;
        while (j < s.size() && (s[j] == ';' || (s[j] >= '0' && s[j] <= '9'))) ++j;
        if (j < s.size()) ++j;
      }
      i = j;
      continue;
    }
    size_t n = utf8_len((unsigned char)s[i]);
    if (i + n > s.size()) n = s.size() - i;
    w += (size_t)cell_width(s.substr(i, n));
    i += n;
  }
  return w;
}

size_t term_width() {
#ifdef _WIN32
  CONSOLE_SCREEN_BUFFER_INFO info;
  if (GetConsoleScreenBufferInfo(GetStdHandle(STD_OUTPUT_HANDLE), &info)) {
    int w = info.srWindow.Right - info.srWindow.Left + 1;
    if (w > 20) return (size_t)w;
  }
#else
  struct winsize ws;
  if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0 && ws.ws_col > 0)
    return (size_t)ws.ws_col;
#endif
  const char* c = getenv("COLUMNS");
  if (c) {
    int v = atoi(c);
    if (v >= 20) return (size_t)v;
  }
  return 80;
}

#ifdef _WIN32
// 转义符要生效必须先开虚拟终端处理, 否则 Windows 上会原样打印成乱码。
// 和上色开关分开: 光标移动同样依赖它, 所以 NO_COLOR 也得开。
//
// 只有 Windows 有这回事 —— POSIX 终端天生认转义序列, 留一个空函数在那边
// 只会让 -Wunused-function 一直响, 于是整段搬进 #ifdef。
void enable_vt_output() {
  static bool done = false;
  if (done) return;
  done = true;
  HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
  DWORD m = 0;
  if (h != INVALID_HANDLE_VALUE && GetConsoleMode(h, &m))
    SetConsoleMode(h, m | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
}
#endif

bool color_env_off() { return getenv("NO_COLOR") != nullptr; }

bool color_env_forced() {
  const char* f = getenv("VELA_FORCE_COLOR");
  return f && *f != '0';
}

}  // namespace

// ---------------- 终端模式 ----------------

#ifdef _WIN32

// 原始模式下 Ctrl-C 变成字符 3 而不是打断进程, 所以退出得 REPL 自己实现。
// 只留 ENABLE_WINDOW_INPUT: 行缓冲、回显、Ctrl-C 处理、快捷方式全都关掉。
bool win_enter_raw(HANDLE h, DWORD& saved) {
  if (!GetConsoleMode(h, &saved)) return false;
  return SetConsoleMode(h, ENABLE_WINDOW_INPUT) != 0;
}

LineEditor::LineEditor() {
  HANDLE hin  = GetStdHandle(STD_INPUT_HANDLE);
  HANDLE hout = GetStdHandle(STD_OUTPUT_HANDLE);
  DWORD  m    = 0;
  interactive_ = hin != INVALID_HANDLE_VALUE && hout != INVALID_HANDLE_VALUE &&
                 GetConsoleMode(hin, &m) && GetConsoleMode(hout, &m);
  if (interactive_) {
    in_handle_ = hin;
    enable_vt_output();
    raw_ = win_enter_raw(hin, saved_mode_);
    if (!raw_) interactive_ = false;  // 进不去原始模式就别自己画, 免得两边打架
  }
  load_history();
}

LineEditor::~LineEditor() {
  if (raw_) SetConsoleMode((HANDLE)in_handle_, saved_mode_);
}

bool tty_color_on() {
  enable_vt_output();
  if (color_env_forced()) return true;
  if (color_env_off()) return false;
  HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
  DWORD  m = 0;
  return h != INVALID_HANDLE_VALUE && GetConsoleMode(h, &m);
}

#else

bool posix_enter_raw(struct termios& saved) {
  if (tcgetattr(STDIN_FILENO, &saved) != 0) return false;
  struct termios raw = saved;
  raw.c_lflag &= (tcflag_t)~(ICANON | ECHO);
  raw.c_iflag &= (tcflag_t)~(IXON | ICRNL);
  raw.c_cc[VMIN]  = 1;
  raw.c_cc[VTIME] = 0;
  return tcsetattr(STDIN_FILENO, TCSADRAIN, &raw) == 0;
}

LineEditor::LineEditor() {
  interactive_ = isatty(STDIN_FILENO) && isatty(STDOUT_FILENO);
  if (interactive_) {
    raw_ = posix_enter_raw(saved_termios_);
    if (!raw_) interactive_ = false;
  }
  load_history();
}

LineEditor::~LineEditor() {
  if (raw_) tcsetattr(STDIN_FILENO, TCSADRAIN, &saved_termios_);
}

bool tty_color_on() {
  if (color_env_forced()) return true;
  if (color_env_off()) return false;
  return isatty(STDOUT_FILENO);
}

#endif

// ---------------- 按键 ----------------

LineEditor::KeyEvent LineEditor::next_key() {
  KeyEvent ev;

#ifdef _WIN32
  INPUT_RECORD rec;
  DWORD got = 0;
  wchar_t high = 0;
  for (;;) {
    if (!ReadConsoleInputW((HANDLE)in_handle_, &rec, 1, &got) || got != 1) {
      ev.key = K_CtrlD;  // 读不到东西按 EOF 收, 不能让 REPL 空转
      return ev;
    }
    if (rec.EventType != KEY_EVENT || !rec.Event.KeyEvent.bKeyDown) continue;
    const KEY_EVENT_RECORD& k = rec.Event.KeyEvent;
    wchar_t u = k.uChar.UnicodeChar;
    if (u == 0) {
      switch (k.wVirtualKeyCode) {
        case VK_LEFT:   ev.key = K_Left;    return ev;
        case VK_RIGHT:  ev.key = K_Right;   return ev;
        case VK_UP:     ev.key = K_Up;      return ev;
        case VK_DOWN:   ev.key = K_Down;    return ev;
        case VK_HOME:   ev.key = K_Home;    return ev;
        case VK_END:    ev.key = K_End;     return ev;
        case VK_DELETE: ev.key = K_Delete;  return ev;
        default: continue;  // 修饰键、功能键等一律忽略
      }
    }
    // 代理对: 高半区先攒着, 和低半区一起编成 UTF-8, 否则 emoji 会变成两个碎格
    if (u >= 0xD800 && u <= 0xDBFF) { high = u; continue; }
    if (!high && (u & 0xFC00) == 0xDC00) continue;
    unsigned long cp = (unsigned long)u;
    if (high) {
      cp = 0x10000UL + (((unsigned long)(high - 0xD800) << 10) |
                        (unsigned long)((unsigned short)u - 0xDC00));
      high = 0;
    }
    if (cp < 0x80) {
      unsigned char b = (unsigned char)cp;
      switch (b) {
        case '\r': case '\n': ev.key = K_Enter;      return ev;
        case 0x7f: case 0x08: ev.key = K_Backspace;  return ev;
        case '\t':            ev.key = K_Tab;        return ev;
        case 1:               ev.key = K_Home;       return ev;
        case 5:               ev.key = K_End;        return ev;
        case 3:               ev.key = K_CtrlC;      return ev;
        case 4:               ev.key = K_CtrlD;      return ev;
        case 12:              ev.key = K_CtrlL;      return ev;
        case 21:              ev.key = K_CtrlU;      return ev;
        case 23:              ev.key = K_CtrlW;      return ev;
        default: break;
      }
      // 走到这里说明不是上面那些控制键。只有真正的控制字符才忽略;
      // 可打印 ASCII 必须当普通字符插进去 —— 这里曾经一律 continue, 于是
      // 字母数字运算符全被吞掉, 表现就是终端里什么都打不出来。
      if (b < 0x20 || b == 0x7f) continue;
      ev.key = K_Char;
      ev.ch.assign(1, (char)b);
      return ev;
    }
    std::string s;
    if (cp < 0x800) {
      s += (char)(0xC0 | (cp >> 6));
      s += (char)(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
      s += (char)(0xE0 | (cp >> 12));
      s += (char)(0x80 | ((cp >> 6) & 0x3F));
      s += (char)(0x80 | (cp & 0x3F));
    } else {
      s += (char)(0xF0 | (cp >> 18));
      s += (char)(0x80 | ((cp >> 12) & 0x3F));
      s += (char)(0x80 | ((cp >> 6) & 0x3F));
      s += (char)(0x80 | (cp & 0x3F));
    }
    ev.key = K_Char;
    ev.ch  = s;
    return ev;
  }
#else
  unsigned char b = 0;
  if (vela_read(STDIN_FILENO, &b, 1) != 1) { ev.key = K_CtrlD; return ev; }
  if (b == 0) { ev.key = K_CtrlD; return ev; }
  switch (b) {
    case '\r': case '\n': ev.key = K_Enter;      return ev;
    case 0x7f: case 0x08: ev.key = K_Backspace;  return ev;
    case '\t':            ev.key = K_Tab;        return ev;
    case 1:               ev.key = K_Home;       return ev;
    case 5:               ev.key = K_End;        return ev;
    case 3:               ev.key = K_CtrlC;      return ev;
    case 4:               ev.key = K_CtrlD;      return ev;
    case 12:              ev.key = K_CtrlL;      return ev;
    case 21:              ev.key = K_CtrlU;      return ev;
    case 23:              ev.key = K_CtrlW;      return ev;
    default: break;
  }
  if (b == 033) {
    // 转义序列: 没有超时可用, 只能假定跟随字节已经就位(终端就是这么连发的)。
    unsigned char c1 = 0, c2 = 0;
    if (vela_read(STDIN_FILENO, &c1, 1) != 1) { ev.key = K_Esc; return ev; }
    if (c1 != '[' && c1 != 'O') { ev.key = K_Esc; return ev; }
    if (vela_read(STDIN_FILENO, &c2, 1) != 1) { ev.key = K_Esc; return ev; }
    switch (c2) {
      case 'A': ev.key = K_Up;    return ev;
      case 'B': ev.key = K_Down;  return ev;
      case 'C': ev.key = K_Right; return ev;
      case 'D': ev.key = K_Left;  return ev;
      case 'F': ev.key = K_End;   return ev;
      case 'H': ev.key = K_Home;  return ev;
      default: break;
    }
    if (c2 == '3') {  // Delete 键是 ESC [ 3 ~
      unsigned char c3 = 0;
      if (vela_read(STDIN_FILENO, &c3, 1) == 1 && c3 == '~') { ev.key = K_Delete; return ev; }
    }
    ev.key = K_None;  // 认不出来的序列丢掉, 绝不能当字符插进缓冲区
    return ev;
  }
  if (b < 0x20 || (b >= 0x80 && b < 0xC0)) { ev.key = K_None; return ev; }
  size_t need = utf8_len(b);
  std::string s(1, (char)b);
  for (size_t k = 1; k < need; ++k) {
    unsigned char nx = 0;
    if (vela_read(STDIN_FILENO, &nx, 1) != 1) break;
    s += (char)nx;
  }
  ev.key = K_Char;
  ev.ch  = s;
  return ev;
#endif
}

// ---------------- 绘制 ----------------
//
// 布局: 提示符从第 0 行第 1 列开始(它自己不许折行), 正文接在它后面排;
// 某格放不下就先写一个真换行, 所以终端的物理行和这里的逻辑行始终对得上,
// 光标位置也就能算准。重画三步: 回到正文起点 -> 从光标清到屏幕尾 -> 重写正文
// -> 把光标挪回它该在的地方。上面已滚出屏幕的历史不会被抹掉。
void LineEditor::redraw(const std::string& prompt, const Highlighter& hl) {
  if (!interactive_) return;
  const size_t width = term_width();
  const size_t pw    = visible_width(prompt);

  std::string out;
  out.reserve(32 + cells_.size() * 3);

  if (draw_line_ > 0) out += "\033[" + std::to_string(draw_line_) + "A";
  if (pw > 0)         out += "\033[" + std::to_string(pw + 1) + "G";
  out += "\033[0J";

  // 每帧重新算颜色: 用户刚敲的那个字符可能把前一个词的类别整个改掉
  // (`pri` 是标识符, 敲成 `print` 还是标识符, 但敲成 `"pri` 就变字符串了)。
  colors_.clear();
  if (hl) {
    colors_ = hl(cells_);
    if (colors_.size() != cells_.size()) colors_.assign(cells_.size(), 0);
  } else {
    colors_.assign(cells_.size(), 0);
  }

  size_t x = pw, row = 0;
  size_t cur_row = 0, cur_col = 0;
  int    cur_color = -1;
  for (size_t i = 0; i < cells_.size(); ++i) {
    if (i == cur_) { cur_row = row; cur_col = x; }
    int w = cell_width(cells_[i]);
    if (x > 0 && x + (size_t)w > width) { out += '\n'; ++row; x = 0; }
    if (colors_[i] != cur_color) {
      out += palette(colors_[i]);
      cur_color = colors_[i];
    }
    out += cells_[i];
    x += (size_t)w;
  }
  if (cur_color != 0) out += palette(0);
  if (cur_ == cells_.size()) { cur_row = row; cur_col = x; }

  out += "\r";
  if (row > cur_row) out += "\033[" + std::to_string(row - cur_row) + "A";
  out += "\033[" + std::to_string(cur_col + 1) + "G";

  std::fputs(out.c_str(), stdout);
  std::fflush(stdout);
  draw_line_ = cur_row;
}

void LineEditor::set_text(const std::string& s) {
  cells_ = split_cells(s);
  cur_   = cells_.size();
}

// ---------------- 历史 ----------------

void LineEditor::load_history() {
  const char* p = getenv("VELA_HISTORY");
  if (!p || !*p) return;   // 默认不落盘: 不往用户目录里塞文件
  std::ifstream in(p, std::ios::binary);
  if (!in) return;
  std::string line;
  while (std::getline(in, line)) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (!line.empty()) hist_.push_back(line);
  }
  const long over = (long)hist_.size() - 1000;
  if (over > 0) hist_.erase(hist_.begin(), hist_.begin() + over);
  hist_i_ = hist_.size();
}

void LineEditor::history_add(const std::string& line) {
  if (line.empty()) return;
  if (hist_.empty() || hist_.back() != line) {
    hist_.push_back(line);
    if (hist_.size() > 1000) hist_.erase(hist_.begin(), hist_.begin() + 1);
  }
  hist_i_    = hist_.size();
  searching_ = false;

  const char* p = getenv("VELA_HISTORY");
  if (!p || !*p) return;
  std::ofstream out(p, std::ios::binary | std::ios::app);
  if (out) out << line << '\n';
}

// ↑ 按已打好的前缀往前找, 和 readline 的默认行为一致: 打过一次 `list.map`
// 之后, 只要开头几个字在就能跳回去, 不用翻完整个历史。
void LineEditor::hist_prev() {
  if (hist_.empty()) return;
  if (!searching_) {
    prefix_   = join_cells(cells_);
    draft_    = cells_;
    searching_ = true;
  }
  for (size_t i = hist_i_; i-- > 0;) {
    if (hist_[i].compare(0, prefix_.size(), prefix_) == 0) {
      hist_i_ = i;
      set_text(hist_[i]);
      return;
    }
  }
}

void LineEditor::hist_next() {
  if (hist_.empty() || !searching_) return;
  for (size_t i = hist_i_ + 1; i < hist_.size(); ++i) {
    if (hist_[i].compare(0, prefix_.size(), prefix_) == 0) {
      hist_i_ = i;
      set_text(hist_[i]);
      return;
    }
  }
  hist_i_    = hist_.size();
  searching_ = false;
  cells_     = draft_;
  cur_       = cells_.size();
}

// ---------------- 补全 ----------------

// 光标处往回取到非标识符字符为止当"词"。候选由调用方给(REPL 从环境和
// 内建表里取), 这里只管唯一候选直接补齐、多候选插公共前缀并列表。
// Tab 的三种结果。抽成纯函数是为了能测 —— 交互模式里按下 Tab 的那个动作
// 没法自动化, 但"该做什么"可以。
//
//   Extend  补进 prefix 这几个字符(唯一候选, 或公共前缀比当前词长)
//   Ask     候选太多, 先说个数, 同样的词再按一次才列
//   List    直接列
// prev_word / prev_count 是**接口的一部分**: 判据只看 prev_state 就够, 但
// 调用方 (和测试) 传的是"上一个词 + 它的候选数 + 走到第几步"。把它们留在
// 签名里, 是因为下一步要做的"候选集变了就别沿用上一次的判断"需要它们;
// 现在没用上, 显式写成 (void) 而不是删参数 —— 删了调用点全要跟着改。
LineEditor::TabAction LineEditor::decide_tab(const std::vector<std::string>& cand,
                                             const std::string& word,
                                             std::string& prefix,
                                             const std::string& prev_word,
                                             size_t prev_count,
                                             TabState prev_state) {
  (void)prev_word;
  (void)prev_count;
  prefix.clear();
  if (cand.empty()) return TabAction::Nothing;

  if (cand.size() == 1) {
    prefix = cand[0].substr(word.size());
    return TabAction::Extend;
  }

  std::string lcp = cand[0];
  for (size_t k = 1; k < cand.size(); ++k) {
    size_t m = 0;
    while (m < lcp.size() && m < cand[k].size() && lcp[m] == cand[k][m]) ++m;
    lcp.resize(m);
  }
  if (lcp.size() > word.size()) {
    prefix = lcp.substr(word.size());
    return TabAction::Extend;
  }

  // 没进展。同一个词上的第二次 Tab 才列表, 第三次什么都不做 —— 再列一遍
  // 一模一样的东西只是把屏幕又刷一遍。
  // 候选多时要求二次确认: 几十个词糊满屏幕, 用户还得回头找自己那行。
  constexpr size_t kListAtOnce = 12;
  if (cand.size() > kListAtOnce && prev_state == TabState::None)
    return TabAction::Ask;
  if (prev_state == TabState::Listed) return TabAction::Nothing;
  return TabAction::List;
}

std::string LineEditor::line_text() const {
  std::string s;
  s.reserve(cells_.size());
  for (const auto& c : cells_) s += c;
  return s;
}

bool LineEditor::do_complete(const std::string& prompt, const Completer& completer,
                             const Highlighter& hl) {
  if (!completer) return true;
  auto is_word = [](char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') || c == '_' || c == '.';
  };
  size_t beg = cur_;
  while (beg > 0) {
    const std::string& c = cells_[beg - 1];
    if (c.size() != 1 || !is_word(c[0])) break;
    --beg;
  }
  std::string word;
  for (size_t i = beg; i < cur_; ++i) word += cells_[i];

  // 交给调用方的不只是这个词 —— 补全器要知道整行和光标在哪才分得出
  // `list.` 和 `import std.` 后面该给什么。
  Completion req;
  req.line   = line_text();
  req.cursor = 0;
  for (size_t i = 0; i < cur_ && i < cells_.size(); ++i) req.cursor += cells_[i].size();
  req.word   = word;

  std::vector<std::string> cand = completer(req);

  std::string prefix;
  switch (decide_tab(cand, word, prefix, tab_word_, tab_count_, tab_state_)) {
    case TabAction::Nothing:
      // 什么都不做, **连重画都不要** —— 屏幕上还留着上一次列出来的候选,
      // 重画会把它清掉。返回 true 就是"消失"的那个 bug。
      return false;
    case TabAction::Extend: {
      Cells add = split_cells(prefix);
      cells_.insert(cells_.begin() + (long)cur_, add.begin(), add.end());
      cur_ += add.size();
      tab_word_.clear();
      tab_count_ = 0;
      tab_state_ = TabState::None;
      return true;          // 补了字符: 让主循环重画一遍新内容
    }
    case TabAction::Ask: {
      tab_word_  = word;
      tab_count_ = cand.size();
      tab_state_ = TabState::Asked;
      const std::string hint =
          std::string("\n") + (tty_color_on() ? "\033[90m" : "") +
          std::to_string(cand.size()) + " candidates, Tab again to list" +
          (tty_color_on() ? "\033[0m" : "");
      std::fputs(hint.c_str(), stdout);
      std::fflush(stdout);
      ++draw_line_;
      return false;         // 提示已经画在屏幕上了, 别让重画把它擦掉
    }
    case TabAction::List:
      // 先把上一次画的"45 candidates, Tab again to list"擦掉。
      //
      // 那行是 Ask 留下的, 现在候选要真的列出来了, 它就成了多余的一行。
      // redraw 顺手把光标放回输入行末尾, 列表从这里往下画。
      if (draw_line_ > 0) redraw(prompt, hl);
      break;
  }
  // 记住"这个词已经列过了", 再按 Tab 就不再重复刷屏。
  tab_word_   = word;
  tab_count_  = cand.size();
  tab_state_  = TabState::Listed;

  // 候选列表另起一行打。打完光标停在列表末尾, 相对行号要按换行数累加 ——
  // 下一帧重画靠它回到提示符行, 顺便用"清到屏幕尾"把列表抹掉。
  const size_t cols = term_width();
  std::string list = "\n";
  size_t x = 0;
  // 全部列出, 不截断。
  //
  // 原来留了 3 屏的上限, 多的收成 "... N more" —— 但那些收起来的候选用户
  // 既看不到也选不到, 等于白给。终端本来就能往上翻, 屏幕宽裕得很。
  //
  // 候选特别多的时候靠前面的二次确认挡一下: 第一次 Tab 只报个数, 用户点头
  // 了才真列。那比"列一半藏一半"诚实。
  for (size_t k = 0; k < cand.size(); ++k) {
    size_t w = visible_width(cand[k]) + 2;
    if (x > 0 && x + w > cols) { list += '\n'; x = 0; }
    list += cand[k] + "  ";
    x += w;
  }
  for (size_t k = 0; k < list.size(); ++k)
    if (list[k] == '\n') ++draw_line_;
  std::fputs(list.c_str(), stdout);
  std::fflush(stdout);
  (void)prompt;
  return false;           // 同上: 列表留在屏幕上
}

// ---------------- 主循环 ----------------

LineEditor::Read LineEditor::read(const std::string& prompt, const Completer& completer,
                                  const Highlighter& highlighter) {
  cells_.clear();
  cur_        = 0;
  draw_line_  = 0;
  searching_  = false;
  hist_i_     = hist_.size();
  draft_.clear();

  if (!interactive_) {
    // 管道/重定向: 逐行读, 不碰原始模式。
    //
    // **提示符照打**: 把脚本喂进来时, 输出要和交互式一模一样, 这样"读脚本
    // 看到的结果"和"手敲看到的结果"能直接对上 —— 调试时不用在两套输出格式
    // 之间换算。
    //
    // 打到 stdout 而不是 stderr, 因为要的就是"看起来像 REPL"。想把干净结果
    // 拿去管道的话, 用 `grep -v '^vela> '` 或者重定向 stderr。
    std::string line;
    if (!std::getline(std::cin, line)) { Read r; r.eof = true; return r; }
    if (!line.empty() && line.back() == '\r') line.pop_back();
    std::fputs(prompt.c_str(), stdout);
    // 脚本回显也走同一套高亮器（仅在颜色开启时；管道默认关，FORCE_COLOR 可开）。
    if (tty_color_on() && highlighter && !line.empty()) {
      const std::vector<std::string> cs = split_cells(line);
      std::vector<int> cols = highlighter(cs);
      if (cols.size() != cs.size()) cols.assign(cs.size(), 0);
      int cur = 0;
      std::fputs(palette(0), stdout);
      for (size_t k = 0; k < cs.size(); ++k) {
        if (cols[k] != cur) {
          std::fputs(palette(cols[k]), stdout);
          cur = cols[k];
        }
        std::fputs(cs[k].c_str(), stdout);
      }
      if (cur != 0) std::fputs(palette(0), stdout);
    } else {
      std::fputs(line.c_str(), stdout);
    }
    std::fputc('\n', stdout);
    std::fflush(stdout);
    Read r;
    r.text = line;
    return r;
  }

  std::fputs(prompt.c_str(), stdout);
  std::fflush(stdout);

  Read res;
  for (;;) {
    KeyEvent ev = next_key();
    switch (ev.key) {
      case K_Enter:
        std::fputs("\n", stdout);
        std::fflush(stdout);
        res.text = join_cells(cells_);
        return res;

      case K_CtrlD:
        if (cells_.empty()) {
          std::fputs("\n", stdout);
          std::fflush(stdout);
          res.eof = true;
          return res;
        }
        // 行里还有字: Ctrl-D 退化成删除, 和 readline 一样, 不会一句话没说就退出
        if (cur_ < cells_.size()) cells_.erase(cells_.begin() + (long)cur_);
        break;

      case K_CtrlC:
        std::fputs("^C\n", stdout);
        std::fflush(stdout);
        res.interrupt = true;
        return res;

      case K_CtrlU:
        cells_.erase(cells_.begin(), cells_.begin() + (long)cur_);
        cur_ = 0;
        break;

      case K_CtrlW: {
        size_t i = cur_;
        while (i > 0 && cells_[i - 1] == " ") --i;
        while (i > 0 && cells_[i - 1] != " ") --i;
        cells_.erase(cells_.begin() + (long)i, cells_.begin() + (long)cur_);
        cur_ = i;
        break;
      }

      case K_CtrlL:
        draw_line_ = 0;
        std::fputs("\033[2J\033[1;1H", stdout);
        std::fputs(prompt.c_str(), stdout);
        break;

      case K_Left:  if (cur_ > 0)            --cur_; break;
      case K_Right: if (cur_ < cells_.size()) ++cur_; break;
      case K_Home:  cur_ = 0; break;
      case K_End:   cur_ = cells_.size(); break;
      case K_Up:    hist_prev(); break;
      case K_Down:  hist_next(); break;

      case K_Backspace:
        if (cur_ > 0) { cells_.erase(cells_.begin() + (long)(cur_ - 1)); --cur_; }
        break;

      case K_Delete:
        if (cur_ < cells_.size()) cells_.erase(cells_.begin() + (long)cur_);
        break;

      case K_Tab:
        // do_complete 画了候选列表/提示时返回 false —— 那些内容要留在屏幕上
        // 给人看, 而 redraw 里的"清到屏幕尾"会把刚打的东西一起擦掉。等到
        // 用户敲下一个键再重画, 那时才该收起列表。
        if (!do_complete(prompt, completer, highlighter)) continue;
        break;

      case K_Char:
        searching_ = false;
        cells_.insert(cells_.begin() + (long)cur_, ev.ch);
        ++cur_;
        break;

      case K_Esc:
      case K_None:
      default:
        break;  // 忽略, 不动缓冲区
    }
    redraw(prompt, highlighter);
  }
}
