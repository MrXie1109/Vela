#pragma once

#include "ast.h"
#include "value.h"

/// 用模式去匹配一个值, 成功则把绑定写进 env 并返回 true。
///
/// 这里是唯一实现: 字节码 VM 的 TryMatch / PatBind / ForMapP 都直接调它,
/// 树遍历(只剩 REPL 用)也一样。模式语义只能有一份 —— 两个引擎对同一个
/// 模式给出不同结果, 是最难查的那类 bug。
bool match_pattern(const Pattern& p, const VP& v, EnvP& env);
