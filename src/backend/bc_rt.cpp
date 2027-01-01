/**
 * \file backend/bc_rt.cpp
 * \brief Vela 字节码的共享运行时。
 * 这里放"全进程只有一份、编译器和虚拟机都要用"的东西:
 * - 代码库 g_base 和它的编译互斥 g_compile_mu
 * - 内建函数表 g_globals
 * - 隐式并行的线程池 Pool / 池线程标记 t_in_task / ready()
 * - --explain 的调度统计 g_stats
 * navis / nauta 的调度器不在这里, 在 bc_vm.cpp —— 它要碰 VM 的内部状态
 * (值栈、帧栈), 而 rt 只通过 bc_navis_drain() 一个回调进来。
 * - run 入口: bc_run / bc_run_file / bc_stats / bc_reset
 * 编译器不该include 这个文件的任何实现细节, 它只通过 bc_internal.h 拿
 * g_base / g_compile_mu; 虚拟机拿池和内建表同理。谁也别在这里定义 VM 的东西。
 * 线程池是进程级的, 只有这一份: 批处理和 REPL 共用。语言层的并行 (绑定、实参、
 * 分片) 已经全部走 navis/nauta, 池留着给 IO 引擎和收尾。
 */

#include "bc_internal.h"
#include "ioengine.h"
#include "runtime.h"
#include "diag.h"

#include "bc_cache.h"
#include "config.h"
#include "pkg/fsutil.h"

#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <deque>
#include <fstream>
#include <functional>
#include <future>
#include <iostream>
#include <map>
#include <mutex>
#include <sstream>
#include <thread>
#include <vector>

#include "builtins.h"
#include "checker.h"
#include "lexer.h"
#include "loader.h"
#include "parser.h"

// 进程内共用一份代码库: 主程序和它导入的模块都往这里追加, 函数下标全局唯一,
// 闭包只要记住下标就能找到自己的代码。
std::shared_ptr<BcModule::Base> g_base;
std::mutex                      g_compile_mu;

std::shared_future<VP> bc_pool_submit(std::function<VP()> f) {
  return submit(std::move(f));
}

void bc_pool_submit_void(std::function<void()> job) { submit_void(std::move(job)); }

namespace {

// 全局内建表 + 点名导入的内建名字, 和 run_file 的顺序一致。
void setup_globals() {
  g_globals.clear();
  install_builtins(g_globals);
}

}  // namespace

void bc_install_globals() { setup_globals(); }

// ---------------- run 入口 ----------------

VP bc_run(const std::shared_ptr<BcModule>& m) {
  if (!m) fail("empty module");
  setup_globals();
  reset_loader();
  return bc_exec_module(m);
}

int bc_run_file(const std::string& path) {
  g_src_file = path;
  g_src_line = 0;
  std::ifstream in(path.c_str(), std::ios::binary);
  if (!in) {
    std::cerr << "vela: cannot open file " << path << "\n";
    return 2;
  }
  std::ostringstream ss;
  ss << in.rdbuf();
  std::string src = ss.str();

  // 缓存命中就完全跳过 lex/parse/check/compile。命中判定只看路径 + 内容哈希 +
  // 编译器指纹, 不看 mtime。读回来的段已经并进 g_base, 和现编的产物等价。
  auto t_load0 = std::chrono::steady_clock::now();
  bc_cache_reset_stats();
  BcCacheResult cres = BcCacheResult::Off;
  std::shared_ptr<BcModule> mod;
  if (!g_cache_off) mod = bc_cache_load_main(path, src, &cres);

  if (!mod) {
    auto toks = lex(src, path);
    Program prog = parse(toks, path);

    auto type_errors = check_program(prog, path);
    if (!type_errors.empty()) {
      for (auto& m : type_errors) diag_from_message(m);
      return 1;
    }

    BcPoolMark mark = bc_pool_mark();
    mod = bc_compile(prog, path);
    // 写不进去 (只读目录之类) 就算了, 下次还是 miss, 但本次照跑。
    bc_cache_store_main(path, src, mark, mod);
  }

  io_drain();   // 有序 IO 队列里还没跑完的写, 退出前必须做完
  auto t_start = std::chrono::steady_clock::now();
  double load_ms = std::chrono::duration<double, std::milli>(t_start - t_load0).count();
  VP r = bc_run(mod);
  io_wait_all();   // 14.2.4: 未解析的未就绪值在退出前必须完成
  // 模块这会儿才都加载完, 依赖清单才收得齐 —— 缓存条目在这里落盘。命中路径
  // 没有待写的条目, 这里是空操作。
  bc_cache_commit_main();
  auto t_end = std::chrono::steady_clock::now();

  if (!r) return 1;

  if (g_explain) {
    double ms = std::chrono::duration<double, std::milli>(t_end - t_start).count();
    // 先让队列跑干: 统计和 live 才是稳定值。不 drain 的话看到的是半截快照。
    pool_drain();
    io_drain();
    std::cerr << "[explain]\n";
    std::cerr << "  binds: " << g_stats.async_binds.load() << " async, "
              << g_stats.sync_binds.load() << " sync\n";
    std::cerr << "  for:   " << g_stats.fors.load() << " loops, "
              << g_stats.sharded.load() << " sharded (" << g_stats.shards.load()
              << " shards), " << g_stats.serial.load() << " serial\n";
    {
      // navis / nauta 的三个数: 造了多少、跑完多少、被 5ms 抢下多少次。
      // 平均切片时长 = 总时长 / 切片数 —— 它接近 5ms 说明抢占真的在发生,
      // 远小于 5ms 说明活都太短, 一次就跑完了 (那才是常态, 也是好事)。
      const long sl = g_stats.slices.load();
      const long us = g_stats.slice_us.load();
      char avg[32];
      if (sl > 0) snprintf(avg, sizeof avg, "%.2f ms", (double)us / (double)sl / 1000.0);
      else snprintf(avg, sizeof avg, "-");
      std::cerr << "  navis: " << g_stats.navis_created.load() << " created, "
                << g_stats.navis_done.load() << " completed, "
                << g_stats.navis_suspended.load() << " suspended\n";
      std::cerr << "  slice: " << sl << " runs, avg " << avg << " ("
                << vela::kNavisSliceMs << " ms cap, check every "
                << vela::kNavisCheckInstrs << " instrs)\n";
    }
    std::cerr << "  nauta: " << g_stats.nautas.load() << " workers, "
              << g_stats.busy_peak.load() << " busy at peak\n";
    std::cerr << "  code:  " << mod->instrs << " instrs, " << mod->nfuncs << " funcs\n";
    std::cerr << "  cache: " << bc_cache_result_name(cres) << ", modules: "
              << bc_cache_module_hits() << " hit / " << bc_cache_module_misses() << " miss\n";
    // 条目里记了几个依赖文件。0 就是没有 import (没有依赖清单)。
    if (bc_cache_last_deps() > 0)
      std::cerr << "  deps:  " << bc_cache_last_deps() << " files\n";
    std::cerr << "  live:  " << g_live_values.load() << " values\n";
    // load: 从读完源文件到这个模块可以跑 —— 缓存命中 = 读盘+校验+并段,
    //       未命中 = lex/parse/check/compile(+落盘)。冷热对比就看它。
    // 只在 VELA_EXPLAIN_LOAD 下打, 理由和 cost 行一样:
    // 这条是给"量时间"的, 不该混进 tools/dual.py 的键集对比 (两个引擎
    // 编同一份源码花的毫秒数天生不同, 那是测量对象, 不是分歧)。
    if (std::getenv("VELA_EXPLAIN_LOAD")) std::cerr << "  load:  " << load_ms << " ms\n";
    if (!g_dep_graph.empty()) {
      std::cerr << "  deps:\n";
      for (auto& kv : g_dep_graph) {
        std::cerr << "    " << kv.first << " <- ";
        // 只画绑定之间的边: 参数、全局名、模块名不是这张图的节点
        bool first = true;
        for (auto& d : kv.second) {
          if (!g_dep_graph.count(d)) continue;
          if (!first) std::cerr << ", ";
          std::cerr << d;
          first = false;
        }
        if (first) std::cerr << "(none)";
        std::cerr << "\n";
      }
    }
    {
      // 总是输出, 即使为 0 —— "没有 IO" 和 "有 IO 但没数到" 是两件事,
      // 不输出分不清。
      IoStats ios = io_stats();
      std::cerr << "  io:    " << ios.submitted << " submitted, "
                << ios.completed << " completed\n";
    }
    std::cerr << "  wall:  " << ms << " ms\n";
  }
  return 0;
}

// 队列和 nauta 都在 bc_vm.cpp 的实现里 (它们要碰 VM 的内部状态), 这里只是转。
void bc_navis_drain();
void navis_drain() { bc_navis_drain(); }

BcStats bc_stats() {
  BcStats s;
  s.async_binds = g_stats.async_binds.load();
  s.sync_binds = g_stats.sync_binds.load();
  s.fors = g_stats.fors.load();
  s.sharded = g_stats.sharded.load();
  s.serial = g_stats.serial.load();
  s.shards = g_stats.shards.load();
  return s;
}

void bc_reset() {
  std::lock_guard<std::mutex> lk(g_compile_mu);
  g_base.reset();
  reset_loader();
  g_globals.clear();
}

// ---------------- 只编译不执行 (vela check) ----------------

// 诊断文字 "<file>:<line>: <msg>" -> 结构化。拆不出位置就整体当消息。
// Windows 路径自带冒号, 所以和 diag.cpp 一样从右往左找 ":<数字>:"。
BcDiag bc_split_diag(const std::string& what, const std::string& kind) {
  BcDiag d;
  d.kind = kind;
  d.message = what;
  size_t colon = std::string::npos, num_beg = 0, num_end = 0;
  for (size_t i = what.size(); i-- > 0;) {
    if (what[i] != ':') continue;
    size_t j = i + 1, e = j;
    while (e < what.size() && what[e] >= '0' && what[e] <= '9') ++e;
    if (e == j) continue;
    if (e >= what.size() || what[e] != ':') continue;
    colon = i; num_beg = j; num_end = e;
    break;
  }
  if (colon == std::string::npos || colon == 0) return d;
  d.file = what.substr(0, colon);
  d.line = std::atoi(what.substr(num_beg, num_end - num_beg).c_str());
  std::string msg = what.substr(num_end + 1);
  if (!msg.empty() && msg[0] == ' ') msg.erase(0, 1);
  const std::string ttag = "type error: ";
  const std::string ntag = "name error: ";
  if (msg.rfind(ttag, 0) == 0) {
    d.kind = "type";
    msg = msg.substr(ttag.size());
  } else if (msg.rfind(ntag, 0) == 0) {
    d.kind = "name";
    msg = msg.substr(ntag.size());
  }
  d.message = msg;
  return d;
}

int bc_check_file(const std::string& path, std::vector<BcDiag>& diags) {
  std::ifstream in(path.c_str(), std::ios::binary);
  if (!in) {
    diags.push_back(BcDiag{"", 0, "io", "cannot open file " + path});
    return 0;
  }
  std::ostringstream ss;
  ss << in.rdbuf();
  const std::string src = ss.str();

  int count = 1;
  std::set<std::string> seen;
  seen.insert(vela::pkg::normalize(vela::pkg::absolute(path)));

  std::vector<Token> toks;
  Program prog;
  try {
    toks = lex(src, path);
    prog = parse(toks, path);
  } catch (const VelaError& e) {
    diags.push_back(bc_split_diag(e.what(), "syntax"));
    return count;
  } catch (const std::exception& e) {
    diags.push_back(BcDiag{"", 0, "syntax", e.what()});
    return count;
  }

  auto type_errors = check_program(prog, path);
  for (auto& m : type_errors) diags.push_back(bc_split_diag(m, "type"));

  // 编出字节码但不执行: 建起 g_base (导入闭包的编译往它里面追加), 也把
  // "checker 放行、编译器过不去"的情况挡在这里。有类型错也照样编 ——
  // 诊断已经记下了, 这一步只为让后面的导入检查有代码库可用。
  try {
    (void)bc_compile(prog, path);
  } catch (const VelaError& e) {
    diags.push_back(bc_split_diag(e.what(), "syntax"));
  }

  bc_check_imports(path, prog.imports, diags, seen, count);
  return count;
}
