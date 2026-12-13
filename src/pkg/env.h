// 环境: 规范 §8。`~/.vela/env.json` 存的设置 + 同名环境变量, 后者优先。
//
// 优先级刻意和习惯一致: 环境变量 > env.json > 默认值。这样 CI 里一行
// `VELA_OFFLINE=1 vela install` 就能盖住本地配置, 不用改文件。
#ifndef VELA_PKG_ENV_H
#define VELA_PKG_ENV_H

#include <map>
#include <string>
#include <utility>
#include <vector>

namespace vela {
namespace pkg {

struct Env {
  std::string home;      // VELA_HOME
  std::string cache;     // VELA_CACHE
  std::string build;     // VELA_BUILD
  std::string modules;   // VELA_MODULES (相对项目根时按项目解析)
  std::string cc;        // VELA_CC
  std::string mirror;    // VELA_MIRROR
  bool        offline = false;

  // 读一次全局设置。找不到文件就用默认值, 不是错误。
  static Env load();
  static const Env& get();          // 进程内共享的一份
  static Env&       mutable_get();  // 测速择优之后要改 mirror, 只能走这条

  // 建出 §8.2 列的目录。已存在不算错。
  void ensure_dirs() const;

  // 给 `vela env` 打印用: 键 -> 生效值, 顺序固定。
  std::vector<std::pair<std::string, std::string>> listing() const;

  // `vela env -w KEY=VALUE` / `-u KEY`。只动 env.json, 不碰进程环境。
  static void write_setting(const std::string& key, const std::string& value);
  static void unset_setting(const std::string& key);

  // 规范 §9.3: 没配镜像时, 对内置候选列表测速择优, 结果缓存 24 小时。
  // 候选来自 VELA_MIRROR_CANDIDATES (逗号分隔); 没有候选就什么都不做。
  static void probe_mirrors();

  // modules 目录的绝对路径。相对路径按项目根解析。
  std::string modules_dir(const std::string& project_root) const;
};

}  // namespace pkg
}  // namespace vela

#endif  // VELA_PKG_ENV_H
