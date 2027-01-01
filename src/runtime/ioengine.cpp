/**
 * \file runtime/ioengine.cpp
 */

#include "ioengine.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include <vector>

namespace {

// 文件 IO 计数(并行通道)。--explain 用它证明"提交即返回"确实发生过:
// 提交数 == 完成数说明提交的活都落地了。print 走有序通道, 不计。
std::atomic<long> g_io_submitted{0};
std::atomic<long> g_io_completed{0};


// 有序队列: 一个 IO 线程按提交顺序逐个执行。
// 慢 IO 排在这里会让后面的输出晚到, 但不会阻塞任何计算线程 —— 提交方
// 拿到 future 就返回了, 真要结果的时候才 get。
struct OrderedChannel {
  std::deque<std::function<void()>> q;
  std::mutex m;
  std::condition_variable cv;
  bool stop = false;
  bool busy = false;   // 有任务正在执行(已经出队但还没跑完)
  std::thread worker;
  bool started = false;

  void start_locked() {
    if (started) return;
    started = true;
    worker = std::thread([this] {
      for (;;) {
        std::function<void()> job;
        {
          std::unique_lock<std::mutex> lk(m);
          cv.wait(lk, [this] { return stop || !q.empty(); });
          if (q.empty()) {
            if (stop) return;
            continue;
          }
          job = std::move(q.front());
          q.pop_front();
          busy = true;
        }
        job();
        {
          std::lock_guard<std::mutex> lk2(m);
          busy = false;
        }
        // 必须通知: drain 等的是"队列空且没有在跑的", 少了这一下就永久挂起
        cv.notify_all();
      }
    });
  }

  std::shared_future<VP> submit(std::function<VP()> fn) {
    auto task = std::make_shared<std::packaged_task<VP()>>(std::move(fn));
    auto fut = task->get_future().share();
    {
      std::lock_guard<std::mutex> lk(m);
      start_locked();
      // 有序通道不计数: 它承载的是输出(print)这类"提交即完成"的活,
      // 统计要反映的是真正落到文件系统上的操作, 那些走并行通道。
      q.push_back([this, task] { (*task)(); });
    }
    cv.notify_one();
    return fut;
  }

  void drain() {
    std::unique_lock<std::mutex> lk(m);
    if (!started) return;
    // 只等 q 空是不够的: 任务出队之后还在跑, 这时候返回等于没等。
    cv.wait(lk, [this] { return q.empty() && !busy; });
  }

  ~OrderedChannel() {
    {
      std::lock_guard<std::mutex> lk(m);
      stop = true;
    }
    cv.notify_all();
    if (worker.joinable()) worker.join();
  }
};

OrderedChannel& ordered() {
  static OrderedChannel c;
  return c;
}

// 并行读: 直接用 std::async, 不占计算池(计算池里等 IO 会自锁)。
std::shared_future<VP> parallel_run(std::function<VP()> fn) {
  g_io_submitted.fetch_add(1, std::memory_order_relaxed);
  auto fut = std::async(std::launch::async, [fn]() -> VP {
    VP r = fn();
    g_io_completed.fetch_add(1, std::memory_order_relaxed);
    return r;
  });
  return fut.share();
}

}  // namespace

std::shared_future<VP> io_ordered(std::function<VP()> fn) {
  return ordered().submit(std::move(fn));
}

std::shared_future<VP> io_parallel(std::function<VP()> fn) {
  return parallel_run(std::move(fn));
}

std::shared_future<VP> io_sleep_ms(long long ms) {
  g_io_submitted.fetch_add(1, std::memory_order_relaxed);
  auto prom = std::make_shared<std::promise<VP>>();
  std::shared_future<VP> fut = prom->get_future().share();
  std::thread([ms, prom]() {
    if (ms > 0)
      std::this_thread::sleep_for(std::chrono::milliseconds(ms));
    prom->set_value(mk_nil());
    g_io_completed.fetch_add(1, std::memory_order_relaxed);
  }).detach();
  return fut;
}

void io_drain() { ordered().drain(); }

void io_wait_all() {
  ordered().drain();
  for (;;) {
    const long sub = g_io_submitted.load(std::memory_order_acquire);
    const long comp = g_io_completed.load(std::memory_order_acquire);
    if (sub == comp) break;
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
}

IoStats io_stats() {
  IoStats s;
  s.submitted = g_io_submitted.load(std::memory_order_relaxed);
  s.completed = g_io_completed.load(std::memory_order_relaxed);
  return s;
}
