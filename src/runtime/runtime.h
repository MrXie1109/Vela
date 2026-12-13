#pragma once
/**
 * \file runtime/runtime.h
 * \brief Vela 的运行时设施: 线程池、可立即取用的 future、全局内建表、调度统计。
 * 这里只放"两个执行器都要用"的东西。树遍历 (eval.cpp) 和字节码 (bc_*.cpp)
 * 各自有一套求值逻辑, 但线程池、内建表、统计不该各建一份 —— 两套池意味着
 * 两倍线程数, 两份内建表意味着改一个内建要记得改两处, 两份统计意味着
 * --explain 的数字对不上。
 * 依赖方向: 本文件只依赖 value.h。执行器依赖它, 它不认识执行器。
 */

#include <atomic>
#include <functional>
#include <future>
#include <map>
#include <string>

#include "value.h"

/// --explain 开关。命令行解析时置位。
extern bool g_explain;

/// 当前线程是否已经在池内任务里。是的话, 块绑定必须走同步路径,
/// 否则池内任务再往池里塞任务并等待, 池一满就是自锁。
extern thread_local bool t_in_task;

/// 把一段工作提交给线程池, 立刻返回 future。
std::shared_future<VP> submit(std::function<VP()> fn);
/// 提交一个没有返回值的任务到池上。和 submit 的区别只是不建 promise ——
/// 纯副作用的活不需要等结果。
void                   submit_void(std::function<void()> job);

/// 已经装好值的 future, 用于同步路径。
std::shared_future<VP> ready(VP v);

/// 线程池实际开出的线程数。分片决策要按它来, 不能自己另问 hardware_concurrency。
unsigned pool_size();

/// 全局内建表。键是 "list.map" 这种完整名; 点名导入时另加裸名。
extern std::map<std::string, VP> g_globals;

/// 调度统计。指令分派和块求值都往这里加, --explain 统一输出。
struct RunStats {
  std::atomic<long> async_binds{0};   // 块顶层 `=` 发射的次数
  std::atomic<long> sync_binds{0};    // `<-` 或池内降级的同步绑定次数
  std::atomic<long> fors{0};          // for 循环总数
  std::atomic<long> sharded{0};       // 其中走了分片的
  std::atomic<long> serial{0};        // 其中串行的
  std::atomic<long> shards{0};        // 累计派发的分片数

  // ---- navis / nauta ----
  std::atomic<long> navis_created{0};    // 造出来的 navis 总数
  std::atomic<long> navis_done{0};       // 跑完的
  std::atomic<long> navis_suspended{0};  // 被 5ms 抢占、放回队列的次数
  std::atomic<long> slices{0};           // 累计调度切片数 (一次 = 一个 navis 跑一段)
  std::atomic<long> slice_us{0};         // 切片时长总和 (微秒), 算平均用
  std::atomic<long> nautas{0};           // 实际开出的 nauta 数
  std::atomic<long> busy{0};             // 此刻正在跑 navis 的 nauta 数
  std::atomic<long> busy_peak{0};        // 上面那个数的历史最大值
};
extern RunStats g_stats;

/// for 的调度记录。两个执行器都调它, 保证 --explain 口径一致。
void note_for(bool sharded, long nshards);

/// 等线程池里排队的任务全部跑完。程序收尾时用: 不然 --explain 的存活值
/// 是在任务还没结束的时刻拍的快照, 每次都不一样。
void pool_drain();

/// 等所有 navis 跑完。和 pool_drain 一样是收尾用的: 队列里还有活的时候
/// --explain 的计数是半截的, `live:` 也在动。
void navis_drain();

/// 清空统计与全局表 (每次 run_file 开始前调)。
void runtime_reset();
