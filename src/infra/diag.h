#pragma once

#include <string>
#include <vector>

/// 统一的诊断输出。形状照着编译器该有的样子:
///
///   error[type]: call to add: argument 1 expects Int, got Str
///     --> goal/programs/13_types_bad.vela:7
///      |
///    7 |   print(str(add("x", 2)))
///      |   ^^^^^
///
/// 颜色只在 stderr 是终端时开; 管道或重定向时自动关掉, 免得日志里全是转义符。
/// NO_COLOR 环境变量存在时也关。

struct DiagOpts {
  bool color = true;
};

/// 调用栈上的一帧。运行时报错时由 VM 填进来, 用来回答"从哪儿到这儿"。
struct DiagFrame {
  std::string fn;    // 函数名; 匿名函数为空
  std::string file;  // 函数定义所在的源文件
  int         line = 0;   // 这一帧停在的行 (往下调用的那一行)
};

/// 报错要附带的调用栈。VM 抛之前调用; 打印完自动清掉。
/// 已经有一份时忽略新的 —— 内层 run() 先看见异常, 它拍到的是最完整的现场。
void diag_set_stack(std::vector<DiagFrame> fs);
bool diag_has_stack();
/// 丢掉还没打印的调用栈。工具 (vela test --json) 自己消费失败信息、不走
/// diag_emit 时用: 否则上一条失败的栈会粘到下一条失败上。
void diag_clear_stack();

/// 登记一份内存里的源文件。REPL 的代码不在磁盘上, 报错要显示源码行就得
/// 由它把累积的输入交进来。同名再登记一次就整份替换。
void diag_set_source(const std::string& file, std::vector<std::string> lines);


/// kind: "syntax" / "type" / "name" / "runtime" / "contract" / ""
void diag_emit(const std::string& kind,
               const std::string& file,
               int                line,
               const std::string& msg);

/// 没有位置信息的错误 (比如打不开文件)。
void diag_plain(const std::string& msg, const std::string& kind = "runtime");

/// 从 "file:line: rest" 形状的消息里拆出位置, 拆不出来就整条当 plain 打。
/// 无论如何都会输出一条诊断（返回 true 表示已输出，调用方不必再兜底打印）。
bool diag_from_message(const std::string& what, const std::string& kind = "runtime");

/// 关掉颜色 (测试/日志用)。
void diag_set_color(bool on);
