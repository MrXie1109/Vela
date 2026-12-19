// 包管理的命令行入口。dispatch 里的每个分支都很薄 —— 参数个数检查在 main.cpp
// (那里才有 keyUsage), 这里只做事情本身。
#ifndef VELA_TOOLING_PKG_CMD_H
#define VELA_TOOLING_PKG_CMD_H

#include <string>

namespace vela {
namespace pkg {

// main.cpp 提供: 打一行 "vela: <why>" 再加上 usage, 返回 2。
int pkg_usage(const std::string& why);

int cmd_env(int argc, char** argv);
int cmd_install(int argc, char** argv);
int cmd_update(int argc, char** argv);
int cmd_add(int argc, char** argv);
int cmd_remove(int argc, char** argv);
int cmd_list(int argc, char** argv);
int cmd_tree(int argc, char** argv);
int cmd_verify(int argc, char** argv);
int cmd_vendor(int argc, char** argv);
int cmd_init(int argc, char** argv);
int cmd_native(int argc, char** argv);
void prepare_project_native();

}  // namespace pkg
}  // namespace vela

#endif  // VELA_TOOLING_PKG_CMD_H
