// vela check / vela test: 不执行整个程序、而是围绕"检查与验证"的两个子命令。
// 入口和包管理子命令一样薄, 参数解析在各自实现里, 用法错误统一走 pkg_usage
// (打一行 "vela: <why>" 再加 main.cpp 的用法表, 退出码 2)。
#ifndef VELA_TOOLING_TOOL_CMD_H
#define VELA_TOOLING_TOOL_CMD_H

namespace vela {
namespace tooling {

// vela check [FILE...] [--json]
int cmd_check(int argc, char** argv);

// vela test [PATH...] [-k SUBSTR] [--list] [--json]
int cmd_test(int argc, char** argv);

// vela why <import-path>
int cmd_why(int argc, char** argv);

// vela outdated [--json]
int cmd_outdated(int argc, char** argv);

// vela doctor [--json] [--strict]
int cmd_doctor(int argc, char** argv);

// vela cache list|prune|verify [...]
int cmd_cache(int argc, char** argv);

// vela doc [PATH...] [--json]
int cmd_doc(int argc, char** argv);

// vela bench [PATH...] [-k SUBSTR] [--reps N] [--warmup N] [--json]
int cmd_bench(int argc, char** argv);

// vela fmt [PATH...] [--check] [--json]
int cmd_fmt(int argc, char** argv);

}  // namespace tooling
}  // namespace vela

#endif  // VELA_TOOLING_TOOL_CMD_H
