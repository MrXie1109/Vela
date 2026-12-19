// 原生 C 构建：源文件自动发现，无手写源列表。
#ifndef VELA_PKG_NATIVE_H
#define VELA_PKG_NATIVE_H

#include <string>
#include <vector>

#include "pkg/manifest.h"

namespace vela {
namespace pkg {

std::string platform_key();
std::string shared_lib_ext();

// 包的本地产物文件: <build>/<host>/<owner>/<repo>/<commit>/<platform>/<abi>/libvela_<leaf>.<ext>
std::string artifact_path(const std::string& import_path, const std::string& commit);

// 递归发现 pkg_dir 下所有 .c 文件（跳过 .git/build/vela_modules/.vela-env/dist/third_party/node_modules/.venv）。
std::vector<std::string> native_sources(const std::string& pkg_dir);

// 确保产物存在（必要时编译），返回路径。包没有 C 源返回空串。
std::string ensure_native(const Manifest& m, const std::string& import_path,
                          const std::string& commit, const std::string& pkg_dir);

// Vela 自带头文件 vela.h 所在目录。
std::string sdk_include_dir();

}  // namespace pkg
}  // namespace vela

#endif  // VELA_PKG_NATIVE_H
