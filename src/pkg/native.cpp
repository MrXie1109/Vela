#include "pkg/native.h"

#include <cstdio>
#include <cstdlib>
#include <algorithm>
#include <filesystem>
#include <map>
#include <vector>

#include "pkg/env.h"
#include "pkg/error.h"
#include "pkg/fsutil.h"
#include "pkg/http.h"
#include "pkg/sha256.h"
#include "loader.h"

namespace vela {
namespace pkg {
namespace {

// 编外部库要 include/vela.h。构建时把源树里的那个路径写死进来; 装好之后
// 它就在可执行文件旁边, 所以运行期再兜一层。
std::string include_dir() {
  if (is_file(path_join(VELA_INCLUDE_DIR, "vela.h"))) return VELA_INCLUDE_DIR;
  const std::string exe = executable_dir();
  if (!exe.empty()) {
    const std::string direct = path_join(exe, "include");
    if (is_file(path_join(direct, "vela.h"))) return direct;
    const std::string parent = path_join(path_join(exe, ".."), "include");
    if (is_file(path_join(parent, "vela.h"))) return parent;
  }
  const std::string beside = path_join(dir_name(pkg::absolute(".")), "include");
  if (is_file(path_join(beside, "vela.h"))) return beside;
  return VELA_INCLUDE_DIR;
}

std::string leaf_of(const std::string& import_path) {
  const size_t k = import_path.find_last_of('/');
  return k == std::string::npos ? import_path : import_path.substr(k + 1);
}

// 命令行的引号规则和 git_run 里那条一样; 这里要拼的是 cc 的参数。
std::string quote(const std::string& s) {
  std::string out = "\"";
  for (size_t i = 0; i < s.size(); ++i) {
    if (s[i] == '"' || s[i] == '\\') out.push_back('\\');
    out.push_back(s[i]);
  }
  out.push_back('"');
  return out;
}

int run_shell(const std::string& cmd, std::string* out) {
#if defined(_WIN32)
  std::FILE* f = _popen((cmd + " 2>&1").c_str(), "r");
#else
  std::FILE* f = popen((cmd + " 2>&1").c_str(), "r");
#endif
  if (!f) return -1;
  std::string buf;
  char tmp[4096];
  size_t n;
  while ((n = std::fread(tmp, 1, sizeof tmp, f)) > 0) buf.append(tmp, n);
#if defined(_WIN32)
  const int rc = _pclose(f);
#else
  const int rc = pclose(f);
#endif
  if (out) *out = buf;
  return rc;
}

// vela.h 变了产物就得重编。用文件内容算一个短指纹 —— 时间戳不可靠 (检出
// 一遍全刷新), 大小又太粗。
std::string abi_fingerprint() {
  static std::string cached;
  if (!cached.empty()) return cached;
  const std::string header = path_join(include_dir(), "vela.h");
  unsigned h = 2166136261u;
  if (is_file(header)) {
    const std::string text = read_file(header);
    for (size_t i = 0; i < text.size(); ++i) {
      h ^= static_cast<unsigned char>(text[i]);
      h *= 16777619u;
    }
  }
  char buf[16];
  std::snprintf(buf, sizeof buf, "%08x", h);
  cached = buf;
  return cached;
}

}  // namespace

std::string platform_key() {
#if defined(_WIN32)
  const std::string os = "windows";
#elif defined(__APPLE__)
  const std::string os = "darwin";
#else
  const std::string os = "linux";
#endif
#if defined(__aarch64__) || defined(_M_ARM64)
  return os + "-arm64";
#else
  return os + "-x64";
#endif
}

std::string shared_lib_ext() {
#if defined(_WIN32)
  return ".dll";
#elif defined(__APPLE__)
  return ".dylib";
#else
  return ".so";
#endif
}

std::string artifact_path(const std::string& import_path, const std::string& commit) {
  std::string key = import_path;
  for (size_t i = 0; i < key.size(); ++i)
    if (key[i] == '/') key[i] = '_';
  const std::string dir = path_join(
      path_join(Env::get().build, "pkg"),
      path_join(key, path_join(commit.empty() ? "path" : commit,
                               path_join(platform_key(), abi_fingerprint()))));
  return path_join(dir, "libvela_" + leaf_of(import_path) + shared_lib_ext());
}

namespace {

bool skip_native_dir(const std::string& name) {
  return name == ".git" || name == "build" || name == "vela_modules" ||
         name == ".vela-env" || name == "dist" || name == "third_party" ||
         name == "node_modules" || name == ".venv" || name == "__pycache__";
}

}  // namespace

std::vector<std::string> native_sources(const Manifest& m, const std::string& pkg_dir) {
  std::vector<std::string> out;
  for (size_t i = 0; i < m.native.sources.size(); ++i) {
    std::string s = m.native.sources[i];
    for (size_t k = 0; k < s.size(); ++k) if (s[k] == '\\') s[k] = '/';
    if (std::find(out.begin(), out.end(), s) == out.end()) out.push_back(s);
  }
  std::error_code ec;
  const std::filesystem::path root(pkg_dir);
  if (!std::filesystem::is_directory(root, ec) || ec) return out;
  std::vector<std::string> found;
  std::filesystem::recursive_directory_iterator it(
      root, std::filesystem::directory_options::skip_permission_denied, ec), end;
  for (; !ec && it != end; it.increment(ec)) {
    if (it->is_directory(ec)) {
      if (skip_native_dir(it->path().filename().string())) it.disable_recursion_pending();
      continue;
    }
    if (!it->is_regular_file(ec) || it->path().extension() != ".c") continue;
    std::error_code rec;
    std::string rel = std::filesystem::relative(it->path(), root, rec).generic_string();
    if (!rec && !rel.empty()) found.push_back(rel);
  }
  std::sort(found.begin(), found.end());
  for (size_t i = 0; i < found.size(); ++i)
    if (std::find(out.begin(), out.end(), found[i]) == out.end()) out.push_back(found[i]);
  return out;
}

std::string ensure_native(const Manifest& m, const std::string& import_path,
                          const std::string& url, const std::string& commit,
                          const std::string& pkg_dir) {
  (void)url;
  const std::vector<std::string> sources = native_sources(m, pkg_dir);
  if (sources.empty() && m.native.assets.empty()) return std::string();

  const std::string out = artifact_path(import_path, commit);
  // Path/root sources have no commit and can change between installs.
  if (is_file(out)) {
    if (!commit.empty()) return out;
    std::error_code te;
    const auto out_time = std::filesystem::last_write_time(out, te);
    bool stale = te ? true : false;
    if (!te) {
      auto check_stale = [&](const std::filesystem::path& p) {
        std::error_code ce;
        const auto t = std::filesystem::last_write_time(p, ce);
        if (!ce && t > out_time) stale = true;
      };
      check_stale(std::filesystem::path(include_dir()) / "vela.h");
      for (size_t i = 0; i < sources.size(); ++i)
        check_stale(std::filesystem::path(pkg_dir) / sources[i]);
    }
    if (!stale) return out;
  }

  // 规范 §6.2: 先试 release 里的预编译产物, 失败再回落到本地编译。
  const std::map<std::string, NativeAsset>::const_iterator asset =
      m.native.assets.find(platform_key());
  if (asset != m.native.assets.end()) {
    if (Env::get().offline)
      pkg_fail("VELA_OFFLINE=1 but package \"" + import_path + "\" needs its release asset");
    std::string body, err;
    if (!http_get(asset->second.url, &body, &err)) {
      if (sources.empty())
        pkg_fail("package \"" + import_path + "\": cannot download " + asset->second.url +
                 ": " + err);
      // 有源就回落编译, 下载失败不算致命。
    } else {
      if (!asset->second.sha256.empty()) {
        const std::string got = sha256_hex(body);
        if (got != asset->second.sha256) {
          pkg_fail("package \"" + import_path + "\": sha256 mismatch for " +
                   asset->second.url + "\n  expected " + asset->second.sha256 +
                   "\n  got      " + got);
        }
      }
      mkdir_p(dir_name(out));
      write_file(out, body);
      return out;
    }
  }

  if (sources.empty())
    pkg_fail("package \"" + import_path +
             "\": no release asset for " + platform_key() + " and no sources to build from");

  mkdir_p(dir_name(out));
  // 编译器名字不加引号: cmd.exe 会把整个首令牌当成字面量, `"cc" -std=...`
  // 报的是 "'cc" -std=c11 ...' 不是内部或外部命令"。带空格的路径极少见,
  // 那种情况由 VELA_CC 自己带引号解决。
  std::string cmd = Env::get().cc + " -std=c11 -O2 -shared";
#if !defined(_WIN32)
  cmd += " -fPIC";
#endif
  cmd += " -I" + quote(include_dir());
  for (size_t i = 0; i < m.native.include.size(); ++i)
    cmd += " -I" + quote(path_join(pkg_dir, m.native.include[i]));
  for (size_t i = 0; i < m.native.defines.size(); ++i)
    cmd += " -D" + quote(m.native.defines[i]);
  cmd += " -o " + quote(out);
  for (size_t i = 0; i < sources.size(); ++i)
    cmd += " " + quote(path_join(pkg_dir, sources[i]));
  for (size_t i = 0; i < m.native.links.size(); ++i)
    cmd += " -l" + quote(m.native.links[i]);

  std::string log;
  const int rc = run_shell(cmd, &log);
  if (rc != 0) {
    remove_all(out);
    pkg_fail("package \"" + import_path + "\": native build failed\n  " + trim_newlines(log));
  }
  if (!is_file(out)) pkg_fail("package \"" + import_path + "\": native build produced no " + out);
  return out;
}

std::string sdk_include_dir() { return include_dir(); }

}  // namespace pkg
}  // namespace vela
