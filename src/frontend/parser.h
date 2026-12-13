#pragma once

#include <string>
#include <vector>
#include "ast.h"
#include "lexer.h"

/// 把 token 流解析成 Program。语法见 design/vela-design.md 附录 A。
Program parse(const std::vector<Token>& toks, const std::string& file);

/// 解析单个表达式求值单元, 供 REPL 使用 (src/repl.cpp 里逐句求值走这条)。
ExprPtr parse_expr_only(const std::vector<Token>& toks, const std::string& file);

/// 一段输入是什么形态。
enum class ChunkKind {
  Expr,        // 一个表达式, 求值并打印结果
  Defs,        // 定义 / 导入 / 类型声明, 绑定进环境
  Incomplete,  // 还没写完 —— 交互式输入应当继续读下一行
  Error,       // 真的写错了, message 里有位置信息
};

struct ChunkProbe {
  ChunkKind   kind = ChunkKind::Error;
  Program     prog;      // kind == Defs 时有效
  ExprPtr     expr;      // kind == Expr 时有效
  std::string message;   // kind == Error 时的诊断
};

/// 判定一段输入属于哪种形态。
///
/// 这是给交互式输入用的**唯一**判据。以前靠关键字猜(是不是 match、有没有
/// =>、缩进有没有出现), 每一条都是启发式, 每个都漏过:
///   - `match x` 的末 token 是 x, 看不出后面还要接分支
///   - `type(num)` 被当成类型声明
///   - `if c then` 跨行块之后的语句被当成"if 还没完"
///
/// 现在改成 Python codeop 那套: **不猜, 试解析, 看错误落在哪**。错误落在
/// Eof 上就是没写完, 落在别处就是真错。
ChunkProbe probe_chunk(const std::vector<Token>& toks, const std::string& file);
