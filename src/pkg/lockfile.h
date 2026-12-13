// vela.lock: 规范 §10。把一次求解的结果钉死。
//
// 有它的时候 install 不再求解 —— 这是"同一份源码在任何机器上装出同一套依赖"
// 的全部实现。所以读它必须严格: 字段缺失、版本不合法、包顺序乱, 都当错误,
// 而不是"尽力而为地修一下"。
#ifndef VELA_PKG_LOCKFILE_H
#define VELA_PKG_LOCKFILE_H

#include <string>
#include <vector>

#include "pkg/version.h"

namespace vela {
namespace pkg {

struct LockedPackage {
  std::string name;
  std::string version_text;
  Version     version;
  std::string source;      // git+https://... 或 path:../local
  std::string commit;      // path 依赖为空
  std::vector<std::string> deps;
};

struct LockFile {
  std::vector<LockedPackage> packages;

  static LockFile load(const std::string& path);
  void save(const std::string& path) const;

  // 按 name 排序 —— 规范 §10.4, 顺序稳定 diff 才干净。
  void sort_by_name();

  const LockedPackage* find(const std::string& name) const;
  bool contains(const std::string& name) const { return find(name) != nullptr; }
};

}  // namespace pkg
}  // namespace vela

#endif  // VELA_PKG_LOCKFILE_H
