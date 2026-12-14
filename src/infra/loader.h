#pragma once
/**
 * \file infra/loader.h
 * \brief 多文件模块加载。
 * 一个 .vela 文件就是一个模块。`import "./util" as u` 会把 util.vela 里
 * `export` 出来的名字包成一个 record 绑到 u; 没有 `as` 时, 那些名字直接
 * 并进当前环境。
 * 三种状态分开记:
 * - 正在加载 (loading): 用来发现循环导入, 碰到环就报错而不是栈溢出。
 * - 已加载 (done): 同一个文件导入第二次直接复用导出值, 副作用只跑一遍。
 * - 模块自己的环境: 模块内部的 import / 定义都绑在这里, 不污染调用方。
 * 只认文件模块; `std.*` 这类内建模块留给 run_file 走内建函数表。
 */

#include <string>
#include <vector>

#include "value.h"

/// 递归加载一个 .vela 文件, 把它所有 export 的名字绑进给定环境, 返回新环境。
/// path 相对「当前正在加载的文件」所在目录解析 (没有正在加载的文件时相对 cwd),
/// 自动补 .vela; 绝对路径原样使用。
EnvP load_module(const std::string& path,
                 const std::string& alias,
                 const EnvP& env);

/// 同上, 但显式给出「从哪个文件 import」, 用它所在目录当基准。
/// only 非空时只绑这几个名字 (import "./util" (double) 的点名形式)。
EnvP load_module_from(const std::string& from_file,
                      const std::string& module_path,
                      const std::string& alias,
                      const std::vector<std::string>& only,
                      const EnvP& env);

/// 判断一个模块名是不是内建模块 ("std.xxx")。内建模块不进文件加载器。
bool is_builtin_module(const std::string& module);

/// 把一个路径的目录部分取出来, 已归一化。给调用方拼相对路径用。
std::string module_dir_of(const std::string& file);

/// 清掉加载缓存和「正在加载」栈。进程内跑一次 run_file 用不上,
/// 但 REPL / 批量跑文件时得能重来。
void loader_reset();

/// 标准库目录: 里面放的是普通 .vela 文件(std/core.vela 之类)。
/// 编译器不认识它们的内容, 只是按搜索路径找文件 —— 和 C++ 找 \<vector\> 一样。
/// 搜索顺序: VELA_STDLIB 环境变量 -> 可执行文件同级 lib/ -> 上级 lib/ -> 编译期默认。
std::string stdlib_dir();
/// 可执行文件所在目录。`extern "vela:xxx"` 用它解析。
std::string executable_dir();
