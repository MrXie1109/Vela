#include "pkg/env.h"

#include <chrono>
#include <cstdlib>
#include <ctime>

#include "pkg/error.h"
#include "pkg/fsutil.h"
#include "pkg/http.h"
#include "pkg/json.h"

namespace vela {
namespace pkg {
namespace {

std::string getenv_str(const char* k) {
  const char* v = std::getenv(k);
  return v ? std::string(v) : std::string();
}

std::string home_dir() {
#if defined(_WIN32)
  const std::string up = getenv_str("USERPROFILE");
  if (!up.empty()) return up;
#else
  const std::string h = getenv_str("HOME");
  if (!h.empty()) return h;
#endif
  return ".";
}

std::string env_file(const std::string& home) { return path_join(home, "env.json"); }

// env.json 里存的是一张字符串表; 读不动就当空表 —— 这是唯一允许"坏文件
// 不算错误"的地方, 因为它只是设置, 重建一次没有损失。
Json read_settings(const std::string& home) {
  const std::string p = env_file(home);
  if (!is_file(p)) return Json::object();
  try {
    const Json j = Json::parse(read_file(p), p);
    if (j.is_obj()) return j;
  } catch (const PkgError&) {
  }
  return Json::object();
}

void write_settings(const std::string& home, const Json& j) {
  write_file(env_file(home), j.dump(2) + "\n");
}

const char* const kKeys[] = {"VELA_HOME",  "VELA_CACHE", "VELA_BUILD",
                             "VELA_MODULES", "VELA_CC",   "VELA_OFFLINE",
                             "VELA_MIRROR"};

bool known_key(const std::string& k) {
  for (size_t i = 0; i < sizeof kKeys / sizeof kKeys[0]; ++i)
    if (k == kKeys[i]) return true;
  return false;
}

std::string pick(const Json& settings, const char* key, const std::string& fallback) {
  const std::string from_env = getenv_str(key);
  if (!from_env.empty()) return from_env;
  const Json* v = settings.find(key);
  if (v && v->is_str() && !v->as_str().empty()) return v->as_str();
  return fallback;
}

// 虚拟环境的标记文件。一个目录里有它，就是 vela 环境。
const char* const kEnvMarker = "vela-env.json";

// 从 dir 往上找当前生效的虚拟环境：
//   - dir 本身带标记 -> 就是它
//   - dir 下有 .vela-env 且带标记 -> 那个
// 找不到返回空串。
std::string find_env_dir(const std::string& dir) {
  std::string cur = normalize(absolute(dir));
  for (;;) {
    if (is_file(path_join(cur, kEnvMarker))) return cur;
    const std::string nested = path_join(cur, ".vela-env");
    if (is_file(path_join(nested, kEnvMarker))) return nested;
    const std::string up = dir_name(cur);
    if (up.empty() || up == cur) return std::string();
    cur = normalize(up);
  }
}

// VELA_HOME 的取值顺序: 环境变量 > 当前虚拟环境 > ~/.vela。
std::string effective_home() {
  const std::string env = getenv_str("VELA_HOME");
  if (!env.empty()) return env;
  const std::string found = find_env_dir(".");
  if (!found.empty()) return found;
  return path_join(home_dir(), ".vela");
}

}  // namespace

Env Env::load() {
  const std::string home = effective_home();
  const Json settings = read_settings(home);

  Env e;
  e.home = home;
  e.cache = pick(settings, "VELA_CACHE", path_join(home, "cache"));
  e.build = pick(settings, "VELA_BUILD", path_join(home, "build"));
  e.modules = pick(settings, "VELA_MODULES", "vela_modules");
  e.cc = pick(settings, "VELA_CC", "cc");
  e.mirror = pick(settings, "VELA_MIRROR", "");
  const std::string off = pick(settings, "VELA_OFFLINE", "0");
  e.offline = (off == "1" || off == "true");
  return e;
}

Env& Env::mutable_get() {
  static Env e = Env::load();
  return e;
}

const Env& Env::get() { return mutable_get(); }

namespace {
std::string mirror_cache_file(const std::string& home) { return path_join(home, "mirror.json"); }

// 读缓存的测速结果: { "mirror": "...", "at": <unix 秒> }
bool read_mirror_cache(const std::string& home, std::string* mirror) {
  const std::string p = mirror_cache_file(home);
  if (!is_file(p)) return false;
  try {
    const Json j = Json::parse(read_file(p), p);
    const Json* m = j.find("mirror");
    const Json* at = j.find("at");
    if (!m || !m->is_str() || m->as_str().empty()) return false;
    const long long stamp = (at && at->is_num()) ? (long long)at->as_int() : 0;
    const long long now = (long long)std::time(nullptr);
    if (now - stamp > 24 * 3600) return false;   // 过期了, 重新测
    *mirror = m->as_str();
    return true;
  } catch (const PkgError&) {
    return false;
  }
}
}  // namespace

void Env::probe_mirrors() {
  Env& e = mutable_get();
  if (!e.mirror.empty()) return;          // 显式配置的优先, 不测
  if (e.offline) return;

  std::string cached;
  if (read_mirror_cache(e.home, &cached)) {
    e.mirror = cached;
    return;
  }

  const std::string list = getenv_str("VELA_MIRROR_CANDIDATES");
  if (list.empty()) return;               // 没有候选: 保持直连

  std::string best;
  long        best_ms = -1;
  size_t      i = 0;
  while (i <= list.size()) {
    const size_t comma = list.find(',', i);
    std::string cand = list.substr(i, comma == std::string::npos ? std::string::npos : comma - i);
    i = (comma == std::string::npos) ? list.size() + 1 : comma + 1;
    cand = trim_newlines(cand);
    if (cand.empty()) continue;
    std::string body, err;
    const std::chrono::steady_clock::time_point t0 = std::chrono::steady_clock::now();
    const bool ok = http_get(cand + "/", &body, &err);
    const long ms = (long)std::chrono::duration_cast<std::chrono::milliseconds>(
                        std::chrono::steady_clock::now() - t0)
                        .count();
    if (!ok) continue;                    // 连不上就不参与比较
    if (best_ms < 0 || ms < best_ms) {
      best_ms = ms;
      best = cand;
    }
  }
  if (best.empty()) return;
  e.mirror = best;

  Json j = Json::object();
  j.set("mirror", Json::string(best));
  j.set("at", Json::integer((int64_t)std::time(nullptr)));
  try {
    write_file(mirror_cache_file(e.home), j.dump(2) + "\n");
  } catch (const PkgError&) {
    // 写不了缓存不算失败: 这一次仍然用测出来的镜像。
  }
}

void Env::ensure_dirs() const {
  mkdir_p(home);
  mkdir_p(cache);
  mkdir_p(build);
  mkdir_p(path_join(home, "bin"));
}

std::vector<std::pair<std::string, std::string>> Env::listing() const {
  std::vector<std::pair<std::string, std::string>> out;
  out.push_back({"VELA_HOME", home});
  out.push_back({"VELA_CACHE", cache});
  out.push_back({"VELA_BUILD", build});
  out.push_back({"VELA_MODULES", modules});
  out.push_back({"VELA_CC", cc});
  out.push_back({"VELA_OFFLINE", offline ? "1" : "0"});
  out.push_back({"VELA_MIRROR", mirror});
  return out;
}

void Env::write_setting(const std::string& key, const std::string& value) {
  if (!known_key(key)) pkg_fail("unknown setting \"" + key + "\"");
  const std::string home = effective_home();
  mkdir_p(home);
  Json j = read_settings(home);
  j.set(key, Json::string(value));
  write_settings(home, j);
}

void Env::unset_setting(const std::string& key) {
  if (!known_key(key)) pkg_fail("unknown setting \"" + key + "\"");
  const std::string home = effective_home();
  Json j = read_settings(home);
  Json next = Json::object();
  for (size_t i = 0; i < j.entries().size(); ++i)
    if (j.entries()[i].first != key) next.set(j.entries()[i].first, j.entries()[i].second);
  write_settings(home, next);
}

std::string Env::modules_dir(const std::string& project_root) const {
  if (modules.empty()) return path_join(project_root, "vela_modules");
  if (modules[0] == '/' || modules[0] == '\\' ||
      (modules.size() > 1 && modules[1] == ':'))
    return modules;
  return path_join(project_root, modules);
}

}  // namespace pkg
}  // namespace vela
