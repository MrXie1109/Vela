/**
 * \file infra/loader.cpp
 * \brief 模块路径工具 + 标准库定位。
 * 这个文件曾经是一整份树遍历的模块加载器: 读文件 -> lex/parse -> 用 eval() 把
 * 定义绑进模块环境 -> 挑 export。求值器删掉之后, 加载器只剩字节码那一份
 * (bc_vm.cpp 的 load_module_file / load_module_ex), 于是树遍历版本整份删了 ——
 * 同一个 import 只有一条路径, 也就不会再有"两个引擎对同一程序给不同结果"。
 * 留下的是加载器自己也要用、又和执行引擎无关的东西: 路径归一化、文件存在性、
 * 模块目录、标准库目录。注意 bc_vm.cpp 里还有一份 norm_path / file_exists /
 * trim_ws 的内联副本, 改动语义时两处要一起改 (那边是"虚拟机的私有小工具",
 * 这里是对外的 loader.h 接口)。
 * load_module / load_module_from 保留成转发: 它们的参数表 (从哪个文件 import、
 * alias、点名导入) 就是字节码加载器 bc_import 的参数表, 这里不再碰源码。
 */

#include "loader.h"

#include <cstdio>
#include <cstdlib>
#include <cctype>
#include <fstream>
#include <string>
#include <vector>

#if defined(_WIN32)
#include <windows.h>
#else
#include <dirent.h>
#include <unistd.h>   // readlink
#if defined(__APPLE__)
#include <climits>
#include <mach-o/dyld.h>
#endif
#endif

#include "bc.h"

namespace {

// 反斜杠统一成 /, 折掉 "." and ".."。Windows 下 C:\a\b 与 C:/a/b 是同一个键。
std::string norm_path(const std::string& p) {
  std::string s = p;
  for (size_t k = 0; k < s.size(); ++k)
    if (s[k] == '\\') s[k] = '/';

  std::string drive;
  bool abs = false;
  if (s.size() >= 2 && std::isalpha((unsigned char)s[0]) && s[1] == ':') {
    drive = s.substr(0, 2);
    s = s.substr(2);
    abs = true;
  }
  if (!s.empty() && s[0] == '/') abs = true;

  std::vector<std::string> parts;
  size_t i = 0;
  while (i <= s.size()) {
    size_t j = s.find('/', i);
    std::string seg = s.substr(i, j == std::string::npos ? std::string::npos : j - i);
    i = (j == std::string::npos) ? s.size() + 1 : j + 1;
    if (seg.empty() || seg == ".") continue;
    if (seg == "..") {
      if (!parts.empty() && parts.back() != "..") {
        parts.pop_back();
      } else if (!abs) {
        parts.push_back("..");
      }
      continue;
    }
    parts.push_back(seg);
  }

  std::string out = drive;
  if (abs) out += "/";
  for (size_t k = 0; k < parts.size(); ++k) {
    if (k) out += "/";
    out += parts[k];
  }
  if (out.empty()) out = ".";
  return out;
}

// 标准库目录探测: 只看 dir/std 下有没有任意 .vela 文件, 不写死某个模块名。
// 这样 std.core 合并、增删模块都不需要再改加载器。
bool dir_has_stdlib(const std::string& dir) {
  std::string base = dir + "/std";
#if defined(_WIN32)
  WIN32_FIND_DATAA fd;
  std::string pat = base + "/*.vela";
  HANDLE h = FindFirstFileA(pat.c_str(), &fd);
  if (h == INVALID_HANDLE_VALUE) return false;
  bool found = false;
  do {
    if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) { found = true; break; }
  } while (FindNextFileA(h, &fd));
  FindClose(h);
  return found;
#else
  DIR* d = opendir(base.c_str());
  if (!d) return false;
  bool found = false;
  while (struct dirent* e = readdir(d)) {
    std::string name = e->d_name;
    if (name.size() > 5 && name.compare(name.size() - 5, 5, ".vela") == 0) {
      found = true;
      break;
    }
  }
  closedir(d);
  return found;
#endif
}

}  // namespace

// 可执行文件所在目录。找不到就返回空 (调用方会跳过这一级候选)。
// 放在匿名命名空间外面: 头文件里声明了它, 内部链接的版本会和那条声明
// 变成两个不同实体, 调用处就歧义了。
std::string executable_dir() {
#if defined(_WIN32)
  char buf[MAX_PATH];
  DWORD n = GetModuleFileNameA(nullptr, buf, (DWORD)sizeof(buf));
  if (n == 0 || n >= sizeof(buf)) return std::string();
  std::string p(buf, n);
  size_t pos = p.find_last_of("/\\");
  if (pos == std::string::npos) return std::string();
  return p.substr(0, pos);
#elif defined(__linux__)
  char buf[4096];
  ssize_t n = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
  if (n <= 0) return std::string();
  buf[n] = 0;
  std::string p(buf);
  size_t pos = p.find_last_of('/');
  if (pos == std::string::npos) return std::string();
  return p.substr(0, pos);
#elif defined(__APPLE__)
  uint32_t size = 0;
  _NSGetExecutablePath(nullptr, &size);
  if (size == 0) return std::string();
  std::string buf(size, '\0');
  if (_NSGetExecutablePath(&buf[0], &size) != 0) return std::string();
  char resolved[PATH_MAX];
  std::string p = realpath(buf.c_str(), resolved) ? std::string(resolved) : buf;
  size_t pos = p.find_last_of('/');
  if (pos == std::string::npos) return std::string();
  return p.substr(0, pos);
#else
  return std::string();
#endif
}

// ---- 标准库目录 --------------------------------------------------------
//
// 标准库是普通 .vela 文件, 不是编译进二进制的东西。加载器只负责"去哪里找",
// 不负责"里面有什么"。想换一份标准库, 设 VELA_STDLIB 就行。
//
// 搜索顺序: VELA_STDLIB -> 可执行文件同级 / 上一级 / 上两级 lib -> 编译期默认。
std::string stdlib_dir() {
  static std::string cached;
  static bool done = false;
  if (done) return cached;
  done = true;

  std::vector<std::string> tried;

  const char* env = std::getenv("VELA_STDLIB");
  if (env && *env) {
    std::string d = norm_path(env);
    tried.push_back(d);
    if (dir_has_stdlib(d)) { cached = d; return cached; }
  }

  std::string exe = executable_dir();
  if (!exe.empty()) {
    std::vector<std::string> cands = {exe + "/lib", exe + "/../lib", exe + "/../../lib"};
    for (auto& d : cands) {
      std::string nd = norm_path(d);
      tried.push_back(nd);
      if (dir_has_stdlib(nd)) { cached = nd; return cached; }
    }
  }

  std::string def = norm_path(std::string(VELA_SOURCE_LIB));
  tried.push_back(def);
  if (dir_has_stdlib(def)) { cached = def; return cached; }

  if (std::getenv("VELA_STDLIB_DEBUG")) {
    std::fprintf(stderr, "[stdlib] tried:");
    for (auto& t : tried) std::fprintf(stderr, " %s", t.c_str());
    std::fprintf(stderr, "\n");
  }
  cached = "";
  return cached;
}

bool is_builtin_module(const std::string& module) {
  return is_std_module(module);
}

std::string module_dir_of(const std::string& file) {
  std::string p = norm_path(file);
  size_t slash = p.rfind('/');
  if (slash == std::string::npos) return ".";
  std::string dir = p.substr(0, slash);
  if (dir.empty()) return "/";
  return dir;
}

EnvP load_module(const std::string& path, const std::string& alias, const EnvP& env) {
  return bc_import(std::string(), path, alias, std::vector<std::string>(), env);
}

EnvP load_module_from(const std::string& from_file,
                      const std::string& module_path,
                      const std::string& alias,
                      const std::vector<std::string>& only,
                      const EnvP& env) {
  return bc_import(from_file, module_path, alias, only, env);
}

void loader_reset() { bc_import_reset(); }
