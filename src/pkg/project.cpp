#include "pkg/project.h"

#include "pkg/error.h"
#include "pkg/fsutil.h"

namespace vela {
namespace pkg {

std::string project_root_of(const std::string& dir) {
  std::string cur = normalize(absolute(dir.empty() ? "." : dir));
  for (;;) {
    if (is_file(path_join(cur, "vela.json"))) return cur;
    const std::string up = dir_name(cur);
    if (up.empty() || up == cur) return std::string();
    cur = normalize(up);
  }
}

std::string require_project_root() {
  const std::string root = project_root_of(".");
  if (root.empty())
    pkg_fail("not inside a package: no vela.json here or in any parent directory "
             "(run `vela init` first)");
  return root;
}

Manifest load_manifest(const std::string& project_root) {
  return Manifest::load(manifest_path(project_root));
}

std::string manifest_path(const std::string& project_root) {
  return path_join(project_root, "vela.json");
}

std::string lock_path(const std::string& project_root) {
  return path_join(project_root, "vela.lock");
}

}  // namespace pkg
}  // namespace vela
