#pragma once
/**
 * \file runtime/builtins.h
 * \brief 标准库内建函数表。名字带模块前缀, 例如 "list.map"。
 * 这张表是内建函数的唯一权威: 名字、参数个数、C++ 实现、会不会长时间阻塞
 * (cost==Slow)、有没有副作用, 五件事都写在同一个条目里。语言层推不出这些
 * 事实(实现只存在于 C++ 里), 所以它们必须写死 —— 但只写这一处。
 */

#include <map>
#include <string>
#include <vector>
#include "cost_kind.h"
#include "value.h"

using BuiltinFn = VP (*)(const std::vector<VP>&);

struct BuiltinEntry {
  const char* name;
  int         arity;   // -1 表示可变参数
  BuiltinFn   fn;
  Cost        cost;    // 会不会长时间阻塞 (Slow = 会), 见 cost_kind.h
  bool        effect;  // 会改外部状态, 顺序敏感, 不能乱序执行
  bool        pure;    // 无 IO/无副作用: 结果没人用时可被死代码消除
  // 类型签名, 写法和标注一样: "List(T), (T) -> B -> List(B)"。
  // 类型变量 (T / K / V) 表示"同一个位置上的东西是同一个类型", 检查器不做
  // 深推, 遇到就放行 —— 这里的用处是让 f(xs: List(Int)) 收到 map(xs, ...)
  // 的结果时知道自己拿到的是 List, 也让返回值参与标注比对。
  // nullptr 表示"没标注, 不检查"。
  const char* sig;
};

const std::vector<BuiltinEntry>& builtin_table();

/// 调用类型值 `Int(x)` / `Float(x)` / `Str(x)` / `Bool(x)`。
///
/// 类型名是 Type 值（Tag::TypeVal），不是内建函数，所以不占 builtin_table
/// 的位置；转换语义由这里按类型名分派。零参默认值由 VM 的 type_default
/// 负责，不经过这里。
VP type_construct(const std::string& name, const std::vector<VP>& args);

/// 把内建表装进 globals, 键是完整名字 "list.map"。
void install_builtins(std::map<std::string, VP>& globals);

/// 脚本自己的命令行参数 (不含程序名、不含脚本名), 由入口灌进来。
///
/// 为什么必须从外面灌: argv 只有 main 看得见, 语言层没有任何办法拿到它。
/// 入口在解析完自己的选项之后调用一次, os.args 之后就一直读这份快照 ——
/// 一次写入, 多处读, 不需要锁。
void set_program_args(const std::vector<std::string>& args);

/// 调用一个 Vela 可调用值(闭包或内建)。实现在 bc_vm.cpp —— 内建要回调用户函数,
/// 而用户函数是字节码, 必须由 VM 执行 (见 bc.h 的 bc_call_value)。
VP bc_call_value(const VP& fn, const std::vector<VP>& args);

// ---- net 的扩展入口 ----
// get/post 的声明在 net.h (它们是"只做一件事"的老接口); 这四个形状不同,
// 而且 head 要交出 Map、download 要写文件, 统一放在这里, 实现仍在 net.cpp。

/// net.head(url) -> Ok(Map) | Err(Str)
VP net_head_builtin(const std::vector<VP>& a);

/// net.request(method, url, headers: Map, body: Str) -> Ok(Str) | Err(Str)
VP net_request_builtin(const std::vector<VP>& a);

/// net.download(url, path) -> Ok(Int) | Err(Str)
VP net_download_builtin(const std::vector<VP>& a);

// ---- hash ----
// 实现见 hash.cpp: 三个摘要各一份标准实现, 不依赖 OpenSSL。


