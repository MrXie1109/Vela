#pragma once
/**
 * \file tooling/tty.h
 * \brief 交互式行编辑器。REPL 的输入层, 不认识 Vela, 只管一行字符。
 * 为什么不链 readline: 那是外部依赖, 而本项目到现在零第三方库(网络用系统
 * WinHTTP 是同一个理由)。自己写的代价是要照顾的细节不少, 所以能力边界写死:
 * 有   —— UTF-8 码点级光标(中文不错位)、显示宽度(宽字符按两列)、上下键翻
 * 历史(按已打前缀筛, 和 readline 同行为)、Tab 补全(候选由调用方给)、
 * 长行折行后光标仍落在该落的地方、Ctrl-A/E/U/W/L/D/C、Home/End/Delete。
 * 没有 —— 跨屏滚动、vi 模式、增量反向搜索、括号闪跳。
 * stdin 不是终端时(管道或重定向)自动退化成逐行读, 于是
 * `echo 'print(1)' | vela repl` 照样能跑, 且不打印提示符。
 */

#include <functional>
#include <string>
#include <vector>

#ifndef _WIN32
#include <termios.h>
#endif

/// 打开终端的 ANSI 支持, 并判断该不该上色。非终端、NO_COLOR 时返回 false。
/// 与 diag.cpp 同口径, 但 diag 那个开关管 stderr, 这个管 stdout。
bool tty_color_on();

class LineEditor {
public:
  // 补全请求。**不只是一个词** —— 要知道整行和光标位置才可能补对:
  //   `list.` 后面该给 list 的导出, `import std.` 后面该给模块名,
  //   裸词该给环境里的绑定和关键字。只给一个 word 的话, 补全器只能做
  //   前缀匹配, 那就是"傻"的来源。
  /// Tab 会做什么。抽出来是为了能测。
  enum class TabAction { Nothing, Extend, Ask, List };
  /// 同一个词上, 上一次 Tab 走到哪一步了。用来保证"列出来之后就不再重复列"。
  enum class TabState { None, Asked, Listed };
  static TabAction decide_tab(const std::vector<std::string>& cand,
                              const std::string& word,
                              std::string& prefix,
                              const std::string& prev_word,
                              size_t prev_count,
                              TabState prev_state);

  struct Completion {
    std::string line;    // 整行文本(不含提示符)
    size_t      cursor;  // 光标在该行里的**字节**偏移
    std::string word;    // 光标前的那个词(可能为空, 也可能含点)
  };
  using Completer = std::function<std::vector<std::string>(const Completion&)>;

  // 着色请求: 给整行(按码点切开), 返回每个码点的颜色编号。
  // 0 = 默认色。tty 层不认识 Vela, 只认编号, 具体颜色查 palette。
  using Highlighter = std::function<std::vector<int>(const std::vector<std::string>&)>;

  struct Read {
    std::string text;       // 不含行尾换行
    bool eof       = false; // Ctrl-D 或管道到头
    bool interrupt = false; // Ctrl-C, 本行作废
  };

  LineEditor();
  ~LineEditor();

  LineEditor(const LineEditor&)            = delete;
  LineEditor& operator=(const LineEditor&) = delete;

  bool interactive() const { return interactive_; }

  // 读一行。prompt 可以带 ANSI 转义, 其宽度不计入排版。
  // highlighter 为空时整行一个颜色(纯文本)。
  Read read(const std::string& prompt, const Completer& completer,
            const Highlighter& highlighter = Highlighter());

  // 进本次会话的历史。设了 VELA_HISTORY 才顺带落盘 —— 不默认往用户目录写东西。
  void history_add(const std::string& line);

private:
  // 一次按键归一化后的结果。箭头键在两条输入路径上最后都收敛到同一个 Key。
  enum Key {
    K_None, K_Char, K_Enter, K_Backspace, K_Delete,
    K_Left, K_Right, K_Up, K_Down, K_Home, K_End,
    K_Tab, K_Esc, K_CtrlC, K_CtrlD, K_CtrlL, K_CtrlU, K_CtrlW
  };
  struct KeyEvent {
    Key         key = K_None;
    std::string ch;                    // key == K_Char 时的字符(UTF-8)
  };

  using Cells = std::vector<std::string>;  // 一格 = 一个 UTF-8 码点

  KeyEvent next_key();
  void     redraw(const std::string& prompt, const Highlighter& hl);
  void     set_text(const std::string& s);
  // 返回 false 表示"已经往屏幕上画了东西, 别马上重画"。
  bool     do_complete(const std::string& prompt, const Completer& completer,
                       const Highlighter& hl);
  std::string line_text() const;   // cells_ 拼回一个串
  void     hist_prev();
  void     hist_next();
  void     load_history();

  // 二次确认: 上次按 Tab 时的词和候选数。词的候选多到一屏放不下时, 第一次
  // 只说个数, 同样的词再按一次才列。
  std::string tab_word_;
  size_t      tab_count_ = 0;
  TabState    tab_state_ = TabState::None;

  Cells   cells_;
  std::vector<int> colors_;         // 每个码点的颜色编号, 和 cells_ 等长
  size_t  cur_       = 0;   // 光标在 cells_ 里的下标
  size_t  draw_line_ = 0;   // 回到提示符行要上移几行(正文折行 + 补全列表都会加上)

  std::vector<std::string> hist_;
  size_t      hist_i_    = 0;
  bool        searching_ = false;
  std::string prefix_;               // 进历史搜索时的前缀
  Cells       draft_;                // 进搜索前的原文, ↓ 走过头时还原

  bool interactive_ = false;
  bool raw_         = false;

#ifdef _WIN32
  void*         in_handle_  = nullptr;  // HANDLE, 不放类型免得头文件拖进 windows.h
  unsigned long saved_mode_ = 0;        // DWORD
#else
  struct termios saved_termios_;
#endif
};
