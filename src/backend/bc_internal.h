#pragma once
/**
 * \file backend/bc_internal.h
 * \brief 字节码内部的私有契约。bc.h 是对外的 (bc_compile / bc_run / bc_run_file),
 * 这里只放 bc_compile.cpp / bc_vm.cpp / bc_rt.cpp 之间必须共享的东西。
 * 别的 TU 不该 include 这个头。
 * 三个文件的边界:
 * bc_compile.cpp  AST -> Instr。不碰值栈、帧栈、线程池。
 * bc_vm.cpp       值栈 + 帧栈 + 指令分派 + 模块加载。
 * bc_rt.cpp       进程级运行时: 代码库、线程池、内建表、调度统计、run 入口。
 * 依赖方向: 两边都往下 -> bc_rt.cpp (代码库/内建表/池);
 * vm -> compile (拿编译产物结构, 并让加载器编译导入的模块);
 * rt -> vm 只通过 reset_loader() 这一个回调, 不碰 VM 的内部类型。
 */

#include <atomic>
#include <functional>
#include <future>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <vector>

#include "bc.h"

// ---------------- 代码库 ----------------

/// 进程内共用一份代码库: 主程序和它导入的模块都往这里追加, 函数下标全局唯一,
/// 闭包只要记住下标就能找到自己的代码。定义在 bc_rt.cpp。
extern std::shared_ptr<BcModule::Base> g_base;

/// 编译期互斥。g_base 里几张池是可变的共享状态, 追加必须串行。
extern std::mutex g_compile_mu;

// ---------------- 编译入口 ----------------

/// 一次编译的产物摘要。bc_compile() 拿去填 BcModule, 模块加载器拿去 bind_defs,
/// 两处都不该看见 Compiler 的内部结构 (池的下标表等)。
struct BcCompiled {
  std::vector<BcModule::TypeInfo> types;   // ADT 类型表, 迭代协议按它分派
  std::vector<BcModule::RecordInfo> records;
  std::vector<BcModule::TopDef> defs;
  int    first_func = 0;
  size_t instrs     = 0;
};

/// 把 prog 编进给定代码库, 返回顶层定义与统计。不加锁, 调用方自己保证串行
/// (bc_compile 拿 g_compile_mu, 模块加载器在 bc_run 的单线程阶段里调)。
BcCompiled bc_compile_into(const Program& prog,
                           const std::shared_ptr<BcModule::Base>& base);

// ---------------- 运行时共享状态 (bc_rt.cpp) ----------------

/// 内建函数表 + 点名导入的内建。键是 "list.map" 这种完整名, 也允许裸名。
extern std::map<std::string, VP> g_globals;

/// 池线程标记。块绑定在这个线程上必须走同步路径, 否则线程池自我等待。
extern thread_local bool t_in_task;

/// 立刻可用的 future, 包里已经有值。
std::shared_future<VP> ready(VP v);

// 线程池与统计都从 runtime.h 来 —— 两个执行器共用同一个池, 不是各建一份。
#include "runtime.h"

/// 运行时采样门槛: 静态分析看不见用户函数里自己跑的纯 CPU 重活, 实测超门槛就翻案。
constexpr double kSlowUs = 50.0;

void   note_for(bool sharded, long nshards);

// ---------------- vm 提供给 rt 的回调 ----------------

/// 模块缓存和「正在加载」栈清空。定义在 bc_vm.cpp 的模块加载部分。
void reset_loader();

/// 建环境、跑导入、绑顶层定义、调 main —— bc_run 的实体。
/// 定义在 bc_vm.cpp: 它要用 VM 和模块加载器; rt 只负责前后的全局状态。
VP bc_exec_module(const std::shared_ptr<BcModule>& m);

/// 把一组 import 指向的文件 (及其闭包) 逐个检查: 解析、类型检查、编译, 不执行。
/// 定义在 bc_vm.cpp (解析导入路径要它那边的 resolve_path / resolve_package)。
/// seen 是已检查文件的规范化绝对路径集合; 每新检查一个文件 count 加一。
void bc_check_imports(const std::string& from_file, const std::vector<ImportDecl>& imports,
                      std::vector<BcDiag>& diags, std::set<std::string>& seen, int& count);

/// 装内建表 (g_globals)。定义在 bc_rt.cpp; 批量跑多个文件的工具 (vela test)
/// 每个文件开始前调一次, 和 bc_run_file 的入口状态对齐。
void bc_install_globals();
