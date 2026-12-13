#pragma once
/**
 * \file tooling/repl.h
 * \brief Vela 交互式 REPL。入口是裸 `vela`, 也保留显式的 `vela repl`。
 * 复用而非新建: 读循环 + 终端行编辑是新写的两层, 剩下的全是现成件 ——
 * lex()                                括号配平 / 悬挂判断 (只看 token 形状)
 * bc_eval_chunk(src, file, env, def)   编译 + 执行一段 (bc.h)
 * install_builtins(g_globals)          内建函数
 * repr / diag_*                        值的字面量形式与诊断输出
 * 执行引擎只有字节码这一台。以前 REPL 另走树遍历的 eval(), 于是内建回调
 * (list.map 之类) 拿到 REPL 造的闭包还得回落一棵树; 现在 REPL 的每一段都编成
 * 字节码, 闭包带的是函数下标, 和跑文件时完全一样, 那条回落路径没了。
 * 于是 REPL 和跑文件看到的是同一套语义, 不会长成第二个语言实现。
 * 有意不做的两件事, 都写在这里而不是悄悄省掉:
 * 1. 不调 check_program。启动检查器只认识一个文件里的顶层定义, REPL 是
 * 一段一段喂进来的, 已经绑进环境的名字它看不见, 会误报 "undefined name"。
 * 代价: 交互式里没有启动期类型错误, 只有运行期错误。
 * 2. 一段一段地编。REPL 每次提交只编这一段的源码, 编出来的函数追加进共享
 * 代码库 (bc_compile 只追加不重排), 环境靠 EnvP 跨段传下去。所以"上一行
 * 定义的函数下一行还能调"是环境链的事, 不是引擎状态的事。
 */

int cmd_repl();
