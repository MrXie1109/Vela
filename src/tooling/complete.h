#pragma once
/**
 * \file tooling/complete.h
 * \brief REPL 的 Tab 补全与语法着色。
 *
 * 都放在 tooling/ 而不是 runtime/: 它们只服务 REPL, 不参与求值。
 */

#include <string>
#include <vector>

#include "value.h"

/// 光标前那个"词"（含点，所以 `list.ma` 是一个词）。
std::string complete_word_at(const std::string& line, size_t cursor);

/// 给整行和光标位置，返回补全候选（完整词，不是后缀）。
///
/// 上下文决定候选来源：
///   - `import std.` 之后   → 模块名
///   - `xxx.` 之后          → xxx 的导出 / 字段（xxx 未定义则空）
///   - 行首 `:` 之后        → 元命令
///   - 裸词                 → 关键字 + 环境绑定 + 全局内建
///   - 字符串或注释里       → 空
std::vector<std::string> complete_candidates(const EnvP& env, const std::string& line,
                                             size_t cursor);

/// 给一行（按码点切开），返回每个码点的颜色编号。
///
/// 编号：0 默认 / 1 关键字 / 2 字符串 / 3 数字 / 4 注释 / 5 类型名 /
///       6 内建与布尔 / 7 出错。
///
/// 用的是**容错的**扫描：输入可能半截（`print("abc`），不能因为语法不对就
/// 不上色 —— 正在打字的时候正好是最需要颜色的时刻。
std::vector<int> highlight_line(const std::vector<std::string>& cells, const EnvP& env);
