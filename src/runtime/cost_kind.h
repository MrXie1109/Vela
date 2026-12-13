#pragma once
/**
 * \file runtime/cost_kind.h
 * \brief 内建函数的"会不会长时间阻塞"标签。单独成头, 因为它只被 builtins.h 需要,
 * 而 builtins.h 不该因此拖进 ast.h。
 * **这不是代价分析。** 编译期的代价表 (cost.cpp: CostTable / measured_us /
 * is_cheap_expr) 已经整套删掉了 —— 判断一段用户代码快不快, 唯一的依据是
 * 运行期 5ms 实测。这里的标签回答的是另一个问题, 而且是个事实问题:
 * "这个内建的实现会不会把线程攥在手里睡过去"。答案只存在于 C++ 实现里,
 * 语言层推不出来, 所以必须写死在表里, 和 arity 一样。
 * 唯一用途: 试跑 (VM::trial_run) 撞上 Slow 内建就先把这一段交出去, 别让一次
 * sleep / 读盘把 5ms 预算架成一个笑话。
 */

enum class Cost {
  Fast,      // 纯算术、字段访问、小结构构造
  Linear,    // O(n): 依赖数据规模, 但单元素便宜
  Slow,      // **可能长时间阻塞**: sleep / 文件 / 网络。试跑时会主动让出
  Unknown    // 推不出来
};
