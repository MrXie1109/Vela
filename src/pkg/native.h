// 本地产物: 规范 §6。仓库里只有 C 源, 编出来的 .so/.dll 存用户缓存。
//
// 缓存键把 vela.h 的指纹也算进去 —— 解释器的 ABI 一变, 旧产物就是毒药,
// 而且它不报错, 只会在某个调用上崩得莫名其妙。
#ifndef VELA_PKG_NATIVE_H
#define VELA_PKG_NATIVE_H

#include <string>
#include <vector>

#include "pkg/manifest.h"

namespace vela {
namespace pkg {

// windows-x64 / linux-x64 / linux-arm64 / darwin-arm64 / darwin-x64
std::string platform_key();

// .dll / .so / .dylib
std::string shared_lib_ext();

// 包的本地产物文件: <build>/<host>/<owner>/<repo>/<commit>/<platform>/<abi>/libvela_<leaf>.<ext>
std::string artifact_path(const std::string& import_path, const std::string& commit);

// 确保产物存在 (必要时下载或编译), 返回路径。包没有 native 段返回空串。
std::string ensure_native(const Manifest& m, const std::string& import_path,
                          const std::string& url, const std::string& commit,
                          const std::string& pkg_dir);

// Vela 自带头文件 vela.h 所在目录 (给 native 编译与 IDE 配置用)。
std::string sdk_include_dir();

// Explicit native sources plus automatically discovered C files in pkg_dir.
std::vector<std::string> native_sources(const Manifest& m, const std::string& pkg_dir);

}  // namespace pkg
}  // namespace vela

#endif  // VELA_PKG_NATIVE_H
