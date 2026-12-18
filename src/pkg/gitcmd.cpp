#include "pkg/gitcmd.h"

#include <cstdio>
#include <cstdlib>
#include <cctype>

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
  auto run_once = [&](const std::vector<std::string>& prefix, std::string* buf_out) -> int {
    std::string cmd;
    if (!cwd.empty()) {
#if defined(_WIN32)
      cmd = "cd /d " + quote(cwd) + " && ";
#else
      cmd = "cd " + quote(cwd) + " && ";
#endif
    }
    cmd += "git";
    for (const auto& p : prefix) cmd += " " + quote(p);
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
    if (buf_out) *buf_out = buf;
    return rc;
  };
  auto ssl_error = [](const std::string& s) {
    std::string l = s;
    for (auto& c : l) c = (char)std::tolower((unsigned char)c);
    return l.find("ssl") != std::string::npos || l.find("certificate") != std::string::npos ||
           l.find("schannel") != std::string::npos ||
           l.find("crypt_e_no_revocation") != std::string::npos;
  };
  std::string first;
  int rc = run_once({}, &first);
  if (rc != 0 && ssl_error(first)) {
    // Some Windows machines have a broken Schannel revocation check or a
    // proxy CA that Git's OpenSSL store does not trust. Keep the normal path
    // first; only when it specifically fails with a TLS certificate error,
    // retry without certificate verification so package commands stay usable.
    std::string retry;
    const std::vector<std::string> insecure = {
        "-c", "http.sslBackend=openssl", "-c", "http.sslVerify=false"};
    const int rc2 = run_once(insecure, &retry);
    if (rc2 == 0 || !retry.empty()) {
      if (out) *out = retry;
      return rc2;
    }
  }
  if (out) *out = first;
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
