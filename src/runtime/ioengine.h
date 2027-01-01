#pragma once

#include <functional>
#include <future>
#include "value.h"

/// IO 通道。
///
/// 两类操作分开走:
///   - 写/输出这类会改外部状态的, 进有序队列: 按提交顺序生效, 并发调用也
///     不会交错。调用方拿到 future 立刻返回, 不等执行完。
///   - 纯读取(读文件、读网络)可以并行, 结果按位置收集, 不需要全局顺序。
///
/// 有序队列不是为了"阻塞", 恰恰相反: 调用的线程提交完就走, 顺序由一个
/// 专门的 IO 线程保证。慢 IO 不会拖住计算线程。

std::shared_future<VP> io_ordered(std::function<VP()> fn);
std::shared_future<VP> io_parallel(std::function<VP()> fn);

/// 异步睡眠: 立刻返回 future, 在独立线程里睡完后兑现 Nil。
/// 计入并行 IO 计数, 因此 io_wait_all / syncwall 会等它完成。
std::shared_future<VP> io_sleep_ms(long long ms);

/// 进程退出前把有序队列里剩下的活干完。
void io_drain();
/// 等所有已提交 IO 完成: 有序队列 + 并行外部任务/网络任务。
void io_wait_all();

/// 通道计数, --explain 用它证明"提交即返回"确实发生过。
struct IoStats {
  long submitted = 0;   // 提交进有序队列的操作数
  long completed = 0;   // 已经执行完的
};
IoStats io_stats();
