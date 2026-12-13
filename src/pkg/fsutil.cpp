#include "pkg/fsutil.h"

#include <cstdio>
#include <cstring>
#include <string>

#include "pkg/error.h"

#if defined(_WIN32)
#include <direct.h>
#include <windows.h>
#else
#include <dirent.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#endif

namespace vela {
namespace pkg {
namespace {

char sep() {
#if defined(_WIN32)
  return '\\';
#else
  return '/';
#endif
}

}  // namespace

std::string trim_newlines(const std::string& s) {
  size_t b = 0, e = s.size();
  while (b < e && (s[b] == ' ' || s[b] == '\t' || s[b] == '\r' || s[b] == '\n')) ++b;
  while (e > b && (s[e - 1] == ' ' || s[e - 1] == '\t' || s[e - 1] == '\r' || s[e - 1] == '\n')) --e;
  return s.substr(b, e - b);
}

std::string path_join(const std::string& a, const std::string& b) {
  if (a.empty()) return b;
  if (b.empty()) return a;
  const char last = a[a.size() - 1];
  if (last == '/' || last == '\\') return a + b;
  return a + sep() + b;
}

std::string dir_name(const std::string& p) {
  const size_t k = p.find_last_of("/\\");
  if (k == std::string::npos) return std::string();
  if (k == 0) return p.substr(0, 1);
  return p.substr(0, k);
}

std::string base_name(const std::string& p) {
  const size_t k = p.find_last_of("/\\");
  if (k == std::string::npos) return p;
  return p.substr(k + 1);
}

std::string absolute(const std::string& p) {
  if (p.empty()) return p;
  if (p == ".") {
    // 少一层 "./" 的噪音: 后面拿它拼路径, 结果会印进诊断里。
#if defined(_WIN32)
    char cwd[MAX_PATH];
    return _getcwd(cwd, (int)sizeof cwd) ? std::string(cwd) : p;
#else
    char cwd[4096];
    return getcwd(cwd, sizeof cwd) ? std::string(cwd) : p;
#endif
  }
  if (p[0] == '/' || p[0] == '\\') return p;
#if defined(_WIN32)
  if (p.size() > 1 && p[1] == ':') return p;
  char buf[MAX_PATH];
  if (_getcwd(buf, (int)sizeof buf)) return path_join(buf, p);
#else
  char buf[4096];
  if (getcwd(buf, sizeof buf)) return path_join(buf, p);
#endif
  return p;
}

std::string normalize(const std::string& p) {
  std::string s = p;
  for (size_t i = 0; i < s.size(); ++i)
    if (s[i] == '\\') s[i] = '/';
  std::string prefix;
  if (s.size() > 1 && s[1] == ':') {
    prefix = s.substr(0, 2);
    s = s.substr(2);
  }
  const bool abs = !s.empty() && s[0] == '/';
  std::vector<std::string> segs;
  size_t i = 0;
  while (i <= s.size()) {
    const size_t slash = s.find('/', i);
    const std::string seg = s.substr(i, slash == std::string::npos ? std::string::npos : slash - i);
    if (seg == "..") {
      if (!segs.empty() && segs.back() != "..") segs.pop_back();
      else if (!abs) segs.push_back("..");
    } else if (!seg.empty() && seg != ".") {
      segs.push_back(seg);
    }
    if (slash == std::string::npos) break;
    i = slash + 1;
  }
  std::string out = prefix;
  if (abs) out += '/';
  for (size_t k = 0; k < segs.size(); ++k) {
    if (k) out += '/';
    out += segs[k];
  }
  if (out.empty()) out = ".";
  return out;
}

bool exists(const std::string& p) {
#if defined(_WIN32)
  return GetFileAttributesA(p.c_str()) != INVALID_FILE_ATTRIBUTES;
#else
  struct stat st;
  return stat(p.c_str(), &st) == 0;
#endif
}

bool is_dir(const std::string& p) {
#if defined(_WIN32)
  const DWORD a = GetFileAttributesA(p.c_str());
  return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
#else
  struct stat st;
  return stat(p.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
#endif
}

bool is_file(const std::string& p) {
#if defined(_WIN32)
  const DWORD a = GetFileAttributesA(p.c_str());
  return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
#else
  struct stat st;
  return stat(p.c_str(), &st) == 0 && S_ISREG(st.st_mode);
#endif
}

void mkdir_p(const std::string& p) {
  if (p.empty() || is_dir(p)) return;
  const std::string parent = dir_name(p);
  if (!parent.empty() && parent != p) mkdir_p(parent);
#if defined(_WIN32)
  _mkdir(p.c_str());
#else
  mkdir(p.c_str(), 0755);
#endif
}

std::string read_file(const std::string& p) {
  std::FILE* f = std::fopen(p.c_str(), "rb");
  if (!f) pkg_fail("cannot open '" + p + "'");
  std::string out;
  char buf[65536];
  size_t n;
  while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) out.append(buf, n);
  const bool bad = std::ferror(f) != 0;
  std::fclose(f);
  if (bad) pkg_fail("cannot read '" + p + "'");
  return out;
}

void write_file(const std::string& p, const std::string& data) {
  const std::string parent = dir_name(p);
  if (!parent.empty()) mkdir_p(parent);
  std::FILE* f = std::fopen(p.c_str(), "wb");
  if (!f) pkg_fail("cannot write '" + p + "'");
  const size_t n = std::fwrite(data.data(), 1, data.size(), f);
  const bool bad = n != data.size() || std::ferror(f) != 0;
  std::fclose(f);
  if (bad) pkg_fail("cannot write '" + p + "'");
}

void remove_all(const std::string& p) {
  if (!exists(p)) return;
  if (is_dir(p)) {
#if defined(_WIN32)
    WIN32_FIND_DATAA fd;
    const std::string pat = path_join(p, "*");
    HANDLE h = FindFirstFileA(pat.c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
      do {
        const std::string name = fd.cFileName;
        if (name == "." || name == "..") continue;
        remove_all(path_join(p, name));
      } while (FindNextFileA(h, &fd));
      FindClose(h);
    }
    _rmdir(p.c_str());
#else
    DIR* d = opendir(p.c_str());
    if (d) {
      struct dirent* e;
      while ((e = readdir(d)) != nullptr) {
        const std::string name = e->d_name;
        if (name == "." || name == "..") continue;
        remove_all(path_join(p, name));
      }
      closedir(d);
    }
    rmdir(p.c_str());
#endif
    return;
  }
  std::remove(p.c_str());
}

void copy_tree(const std::string& from, const std::string& to) {
  if (is_dir(from)) {
    mkdir_p(to);
#if defined(_WIN32)
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(path_join(from, "*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
      const std::string name = fd.cFileName;
      if (name == "." || name == "..") continue;
      copy_tree(path_join(from, name), path_join(to, name));
    } while (FindNextFileA(h, &fd));
    FindClose(h);
#else
    DIR* d = opendir(from.c_str());
    if (!d) return;
    struct dirent* e;
    while ((e = readdir(d)) != nullptr) {
      const std::string name = e->d_name;
      if (name == "." || name == "..") continue;
      copy_tree(path_join(from, name), path_join(to, name));
    }
    closedir(d);
#endif
    return;
  }
  write_file(to, read_file(from));
}

std::vector<std::string> walk_files(const std::string& root) {
  std::vector<std::string> out;
#if defined(_WIN32)
  WIN32_FIND_DATAA fd;
  HANDLE h = FindFirstFileA(path_join(root, "*").c_str(), &fd);
  if (h == INVALID_HANDLE_VALUE) return out;
  do {
    const std::string name = fd.cFileName;
    if (name == "." || name == "..") continue;
    const std::string full = path_join(root, name);
    if (is_dir(full)) {
      const std::vector<std::string> sub = walk_files(full);
      for (size_t i = 0; i < sub.size(); ++i) out.push_back(name + "/" + sub[i]);
    } else {
      out.push_back(name);
    }
  } while (FindNextFileA(h, &fd));
  FindClose(h);
#else
  DIR* d = opendir(root.c_str());
  if (!d) return out;
  struct dirent* e;
  while ((e = readdir(d)) != nullptr) {
    const std::string name = e->d_name;
    if (name == "." || name == "..") continue;
    const std::string full = path_join(root, name);
    if (is_dir(full)) {
      const std::vector<std::string> sub = walk_files(full);
      for (size_t i = 0; i < sub.size(); ++i) out.push_back(name + "/" + sub[i]);
    } else {
      out.push_back(name);
    }
  }
  closedir(d);
#endif
  return out;
}

}  // namespace pkg
}  // namespace vela
