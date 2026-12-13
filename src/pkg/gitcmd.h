// 跑 git。包管理不内嵌 libgit2 —— 和 curl 那个决定同源: 能用外部程序解决的,
// 不往仓库里塞一份几十万行的库。代价是要处理命令行的引号, 收益是零新增依赖。
#ifndef VELA_PKG_GITCMD_H
#define VELA_PKG_GITCMD_H

#include <string>
#include <vector>

namespace vela {
namespace pkg {

// 执行 git。out 收到 stdout+stderr 合并的内容 (诊断要原样给用户看)。
// 返回进程退出码; 起不了进程返回 -1。
int git_run(const std::vector<std::string>& args, std::string* out,
            const std::string& cwd = std::string());

// git 在不在。第一次调用之后结果缓存。
bool git_available();

}  // namespace pkg
}  // namespace vela

#endif  // VELA_PKG_GITCMD_H
