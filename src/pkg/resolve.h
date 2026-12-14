// 求解: 规范 §5。把根清单 + 每个包的清单摊平成"每个导入路径一个版本"。
//
// MVS 的骨架很小: 每个包攒约束, 取满足全部约束的最低版本, 展开它的依赖,
// 重复到不动。没有回溯 —— 这正是"最小版本选择"的全部意义: 结果只取决于
// 声明, 不取决于求解顺序。
#ifndef VELA_PKG_RESOLVE_H
#define VELA_PKG_RESOLVE_H

#include <string>
#include <utility>
#include <vector>

#include "pkg/lockfile.h"
#include "pkg/manifest.h"

namespace vela {
namespace pkg {

struct ResolvedPackage {
  std::string name;        // 导入路径
  std::string version;     // 来自它的 vela.json
  std::string source;      // "path:<相对路径>" 或 "git+<url>"
  std::string url;         // git 来源的克隆地址
  std::string commit;      // git 才有
  std::string dir;         // path 来源的源目录
  std::vector<std::string> deps;
  // 这个包被哪些约束、被谁拉进来: (约束原文, 提出者; 根用 "<root>")。
  // 求解时攒下来的来源记录, `vela why` 原样打印。path / rev 依赖记的是
  // 目录或提交号本身。
  std::vector<std::pair<std::string, std::string>> constraints;
};

struct ResolveResult {
  std::vector<ResolvedPackage> packages;   // 按 name 排序
};

// 求解整个项目。path 依赖本地读, git 依赖走缓存/网络 (§9)。
ResolveResult resolve_project(const std::string& project_root, const Manifest& root);

// 把求解结果写进锁文件结构 (给 LockFile::save 用)。
LockFile to_lock(const ResolveResult& r);

// 远端某个包有哪些版本 (tag -> 提交里的 vela.json.version)。结果按版本升序。
struct Candidate {
  Version     version;
  std::string version_text;
  std::string commit;
  std::string tag;
};
std::vector<Candidate> candidates_of(const std::string& url);

}  // namespace pkg
}  // namespace vela

#endif  // VELA_PKG_RESOLVE_H
