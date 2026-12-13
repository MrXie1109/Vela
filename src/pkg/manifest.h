// vela.json: 规范 §3。仓库根的那个文件, 一个包的全部声明都在这里。
//
// 校验是严格的: 未知字段报错、必填项缺失报错、name 与仓库路径逐字符比对。
// "宽容一点, 以后再说"在这里不合适 —— 包管理器读错的代价是装错东西, 而
// 装错东西不会立刻表现出来。
#ifndef VELA_PKG_MANIFEST_H
#define VELA_PKG_MANIFEST_H

#include <map>
#include <string>
#include <vector>

#include "pkg/json.h"
#include "pkg/version.h"

namespace vela {
namespace pkg {

enum class DepKind { Tag, Rev, Path };

struct Dependency {
  std::string name;      // 导入路径
  DepKind     kind = DepKind::Tag;
  std::string value;     // 约束串 / 提交 / 本地目录
};

struct NativeAsset {
  std::string url;
  std::string sha256;    // 可空
};

struct Native {
  bool                                  present = false;
  std::vector<std::string>              sources;
  std::vector<std::string>              include;
  std::vector<std::string>              defines;
  std::vector<std::string>              links;
  std::map<std::string, NativeAsset>    assets;   // 平台键 -> 产物
};

struct Manifest {
  std::string  name;
  std::string  version_text;
  Version      version;
  std::string  entry;
  std::string  description;
  std::vector<Dependency>  deps;
  Native       native;
  Json         raw;          // 原样保留, 回写时用

  // 读文件并校验。文件不存在、不是 JSON、字段不对, 一律抛 PkgError。
  static Manifest load(const std::string& path);
  static Manifest from_json(const Json& j, const std::string& file);

  // 规范 §3.2: name 必须与仓库路径逐字符相等。expect 为空表示不比对。
  void check_identity(const std::string& expect_name) const;

  const Dependency* find_dep(const std::string& n) const;
};

// 导入路径的形状: 至少两段, 首段含点 (域名), 不许有空段、不许有 ".."。
bool valid_import_path(const std::string& p);

}  // namespace pkg
}  // namespace vela

#endif  // VELA_PKG_MANIFEST_H
