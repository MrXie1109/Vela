/**
 * \file runtime/runtime.cpp
 */

#include "runtime.h"

#include <condition_variable>
#include <deque>
#include <mutex>
#include <chrono>
#include <thread>
#include <vector>

bool g_explain = false;

thread_local bool t_in_task = false;

std::map<std::string, VP> g_globals;

RunStats g_stats;

namespace {

struct Pool {
  std::vector<std::thread> workers;
  std::deque<std::function<void()>> q;
  size_t active = 0;   // 正在执行的任务数, drain 要等它归零
  std::mutex m;
  std::condition_variable cv;
  bool stop = false;

  static Pool& get() {
    static Pool p;
    return p;
  }

  void start() {
    if (!workers.empty()) return;
    unsigned n = std::thread::hardware_concurrency();
    if (n == 0) n = 4;
    if (n > 32) n = 32;
    for (unsigned k = 0; k < n; ++k) {
      workers.emplace_back([this] {
        for (;;) {
          std::function<void()> job;
          {
            std::unique_lock<std::mutex> lk(m);
            cv.wait(lk, [this] { return stop || !q.empty(); });
            if (stop && q.empty()) return;
            job = std::move(q.front());
            q.pop_front();
          }
          {
            std::lock_guard<std::mutex> lk2(m);
            ++active;
          }
          job();
          {
            std::lock_guard<std::mutex> lk2(m);
            --active;
          }
        }
      });
    }
  }

  void push(std::function<void()> job) {
    start();
    {
      std::lock_guard<std::mutex> lk(m);
      q.push_back(std::move(job));
    }
    cv.notify_one();
  }

  // 等队列空且没有正在执行的任务。用忙等 + 小睡: 池里没暴露"在跑几个",
  // 加个计数器也行, 但收尾只在进程退出前调一次, 简单可靠更重要。
  void drain() {
    if (workers.empty()) return;
    for (;;) {
      {
        std::lock_guard<std::mutex> lk(m);
        if (q.empty() && active == 0) break;
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
  }

  unsigned size() {
    unsigned n = std::thread::hardware_concurrency();
    if (n == 0) n = 4;
    if (n > 32) n = 32;
    return n;
  }

  ~Pool() {
    {
      std::lock_guard<std::mutex> lk(m);
      stop = true;
    }
    cv.notify_all();
    for (auto& t : workers) t.join();
  }
};

}  // namespace

std::shared_future<VP> submit(std::function<VP()> fn) {
  auto task = std::make_shared<std::packaged_task<VP()>>(std::move(fn));
  std::shared_future<VP> fut = task->get_future().share();
  Pool::get().push([task] { (*task)(); });
  return fut;
}

void submit_void(std::function<void()> job) { Pool::get().push(std::move(job)); }

std::shared_future<VP> ready(VP v) {
  std::promise<VP> p;
  p.set_value(std::move(v));
  return p.get_future().share();
}

unsigned pool_size() { return Pool::get().size(); }

void pool_drain() {
  Pool::get().drain();
  navis_drain();
}

void note_for(bool sharded, long nshards) {
  if (!g_explain) return;
  g_stats.fors++;
  if (sharded) {
    g_stats.sharded++;
    g_stats.shards += nshards;
  } else {
    g_stats.serial++;
  }
}

void runtime_reset() {
  g_stats.async_binds = 0;
  g_stats.sync_binds = 0;
  g_stats.fors = 0;
  g_stats.sharded = 0;
  g_stats.serial = 0;
  g_stats.shards = 0;
  g_stats.navis_created = 0;
  g_stats.navis_done = 0;
  g_stats.navis_suspended = 0;
  g_stats.slices = 0;
  g_stats.slice_us = 0;
  g_globals.clear();
  g_dep_graph.clear();
}
