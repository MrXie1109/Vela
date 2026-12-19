#include "pkg/native.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

#include "loader.h"
#include "pkg/env.h"
#include "pkg/error.h"
#include "pkg/fsutil.h"

namespace vela {
namespace pkg {
namespace {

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

std::string include_dir() {
  if (is_file(path_join(VELA_INCLUDE_DIR, "vela.h"))) return VELA_INCLUDE_DIR;
  const std::string exe = executable_dir();
  if (!exe.empty()) {
    const std::string direct = path_join(exe, "include");
    if (is_file(path_join(direct, "vela.h"))) return direct;
    const std::string parent = path_join(path_join(exe, ".."), "include");
    if (is_file(path_join(parent, "vela.h"))) return parent;
  }
  return VELA_INCLUDE_DIR;
}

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

bool skip_dir(const std::string& name) {
  return name == ".git" || name == "build" || name == "vela_modules" ||
         name == ".vela-env" || name == "dist" || name == "third_party" ||
         name == "node_modules" || name == ".venv" || name == "__pycache__";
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
  const size_t slash = import_path.find_last_of('/');
  const std::string leaf = slash == std::string::npos ? import_path : import_path.substr(slash + 1);
  const std::string dir = path_join(
      path_join(Env::get().build, "pkg"),
      path_join(key, path_join(commit.empty() ? "path" : commit,
                               path_join(platform_key(), abi_fingerprint()))));
  return path_join(dir, "libvela_" + leaf + shared_lib_ext());
}

std::vector<std::string> native_sources(const std::string& pkg_dir) {
  std::vector<std::string> out;
  std::error_code ec;
  const std::filesystem::path root(pkg_dir);
  if (!std::filesystem::is_directory(root, ec) || ec) return out;
  std::filesystem::recursive_directory_iterator it(
      root, std::filesystem::directory_options::skip_permission_denied, ec), end;
  for (; !ec && it != end; it.increment(ec)) {
    if (it->is_directory(ec)) {
      if (skip_dir(it->path().filename().string())) it.disable_recursion_pending();
      continue;
    }
    if (!it->is_regular_file(ec) || it->path().extension() != ".c") continue;
    std::error_code rec;
    std::string rel = std::filesystem::relative(it->path(), root, rec).generic_string();
    if (!rec && !rel.empty()) out.push_back(rel);
  }
  std::sort(out.begin(), out.end());
  return out;
}

std::string ensure_native(const Manifest& m, const std::string& import_path,
                          const std::string& commit, const std::string& pkg_dir) {
  const std::vector<std::string> sources = native_sources(pkg_dir);
  if (sources.empty()) return std::string();

  const std::string out = artifact_path(import_path, commit);
  if (is_file(out)) {
    bool stale = false;
    std::error_code te;
    const auto out_time = std::filesystem::last_write_time(out, te);
    if (te) {
      stale = true;
    } else {
      auto check = [&](const std::filesystem::path& p) {
        std::error_code ce;
        const auto t = std::filesystem::last_write_time(p, ce);
        if (!ce && t > out_time) stale = true;
      };
      check(std::filesystem::path(include_dir()) / "vela.h");
      for (size_t i = 0; i < sources.size(); ++i)
        check(std::filesystem::path(pkg_dir) / sources[i]);
    }
    if (!stale) return out;
  }

  mkdir_p(dir_name(out));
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
