// 项目根: 往上找第一个含 vela.json 的目录。所有子命令都从它出发。
#ifndef VELA_PKG_PROJECT_H
#define VELA_PKG_PROJECT_H

#include <string>

#include "pkg/manifest.h"

namespace vela {
namespace pkg {

// 找不到返回空。
std::string project_root_of(const std::string& dir);

// 从当前工作目录找, 找不到抛错 (子命令几乎都要求"在一个项目里")。
std::string require_project_root();

Manifest load_manifest(const std::string& project_root);

std::string manifest_path(const std::string& project_root);
std::string lock_path(const std::string& project_root);

}  // namespace pkg
}  // namespace vela

#endif  // VELA_PKG_PROJECT_H
