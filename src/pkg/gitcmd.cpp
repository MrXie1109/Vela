#include "pkg/gitcmd.h"

#include <cstdio>
#include <cstdlib>

#include "pkg/error.h"

namespace vela {
namespace pkg {
namespace {

// 参数里可能出现 URL、路径、提交号。统一用双引号包住, 再把内部的引号和
// 反斜杠转义 —— 这些字符串全部来自清单或我们自己的拼接, 不会有换行。
std::string quote(const std::string& s) {
  std::string out = "\"";
  for (size_t i = 0; i < s.size(); ++i) {
    if (s[i] == '"' || s[i] == '\\') out.push_back('\\');
    out.push_back(s[i]);
  }
  out.push_back('"');
  return out;
}

}  // namespace

int git_run(const std::vector<std::string>& args, std::string* out,
            const std::string& cwd) {
  std::string cmd;
  if (!cwd.empty()) {
#if defined(_WIN32)
    cmd = "cd /d " + quote(cwd) + " && ";
#else
    cmd = "cd " + quote(cwd) + " && ";
#endif
  }
  cmd += "git";
  for (size_t i = 0; i < args.size(); ++i) cmd += " " + quote(args[i]);
  // stderr 并进 stdout: 失败时用户要看到的是 git 自己那句话, 不是我们的转述。
  cmd += " 2>&1";

#if defined(_WIN32)
  std::FILE* f = _popen(cmd.c_str(), "r");
#else
  std::FILE* f = popen(cmd.c_str(), "r");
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

bool git_available() {
  static int cached = -1;
  if (cached < 0) {
    std::string out;
    cached = (git_run({"--version"}, &out) == 0) ? 1 : 0;
  }
  return cached == 1;
}

}  // namespace pkg
}  // namespace vela
