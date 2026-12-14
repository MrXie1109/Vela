#include "pkg/source.h"

#include <cstdio>
#include <map>
#include <cstdlib>

#include "pkg/env.h"
#include "pkg/error.h"
#include "pkg/fsutil.h"
#include "pkg/gitcmd.h"
#include "pkg/json.h"

namespace vela {
namespace pkg {
namespace {

// 镜像只换主机前缀: <mirror>/<host>/<path>.git
std::string apply_mirror(const std::string& import_path) {
  const std::string& mirror = Env::get().mirror;
  if (mirror.empty()) return std::string();
  std::string base = mirror;
  while (!base.empty() && base.back() == '/') base.pop_back();
  return base + "/" + import_path + ".git";
}

// 缓存目录名里不能有协议和 .git 后缀, 否则 Windows 上会多出一堆点开头的目录。
std::string cache_key(const std::string& url) {
  std::string s = url;
  const size_t scheme = s.find("://");
  if (scheme != std::string::npos) s = s.substr(scheme + 3);
  if (s.size() > 4 && s.compare(s.size() - 4, 4, ".git") == 0) s = s.substr(0, s.size() - 4);
  // 本地路径 (file:///tmp/x 或 /tmp/x) 用一个稳定的短名, 免得把盘符拼进目录。
  if (!s.empty() && (s[0] == '/' || (s.size() > 1 && s[1] == ':'))) {
    unsigned hash = 5381;
    for (size_t i = 0; i < s.size(); ++i) hash = hash * 33 + static_cast<unsigned char>(s[i]);
    char buf[32];
    std::snprintf(buf, sizeof buf, "local-%08x", hash);
    return buf;
  }
  for (size_t i = 0; i < s.size(); ++i)
    if (s[i] == ':') s[i] = '_';
  return s;
}

std::string ensure_repo(const std::string& url) {
  const std::string dir = repo_cache_dir(url);
  if (is_dir(dir)) return dir;
  if (!git_available()) pkg_fail("git is required to fetch packages but was not found in PATH");
  mkdir_p(dir_name(dir));
  std::string out;
  const int rc = git_run({"init", "--quiet", "--bare", dir}, &out);
  if (rc != 0) pkg_fail("cannot create the cache repository at " + dir + ": " + out);
  return dir;
}

bool is_sha_like(const std::string& s) {
  if (s.size() < 7 || s.size() > 40) return false;
  for (size_t i = 0; i < s.size(); ++i) {
    const char c = s[i];
    const bool hex = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
    if (!hex) return false;
  }
  return true;
}

}  // namespace

std::string url_for(const std::string& import_path) {
  const std::string mirrored = apply_mirror(import_path);
  if (!mirrored.empty()) return mirrored;
  if (import_path.size() > 4 &&
      import_path.compare(import_path.size() - 4, 4, ".git") == 0)
    return "https://" + import_path;
  return "https://" + import_path + ".git";
}

std::string repo_cache_dir(const std::string& url) {
  return path_join(path_join(Env::get().cache, "git"), cache_key(url) + ".git");
}

std::vector<TagRef> list_tags(const std::string& url) {
  std::vector<TagRef> out;
  std::string text;
  const int rc = git_run({"ls-remote", "--tags", url}, &text);
  if (rc != 0)
    pkg_fail("cannot list tags of " + url + ": " + trim_newlines(text));
  // ls-remote 对附注 tag 会给两行: refs/tags/v1.0.0 和 refs/tags/v1.0.0^{}
  // 前者指向标签对象本身, 后者才是提交。锁文件要记的是提交 —— 所以 peeled
  // 行优先, 有它就用它的 SHA 覆盖。
  std::map<std::string, size_t> by_name;
  const std::string prefix = "refs/tags/";
  size_t i = 0;
  while (i < text.size()) {
    size_t eol = text.find('\n', i);
    if (eol == std::string::npos) eol = text.size();
    const std::string line = text.substr(i, eol - i);
    i = eol + 1;
    const size_t tab = line.find('\t');
    if (tab == std::string::npos) continue;
    std::string ref = line.substr(tab + 1);
    const std::string sha = line.substr(0, tab);
    if (ref.compare(0, prefix.size(), prefix) != 0) continue;
    bool peeled = false;
    if (ref.size() > 3 && ref.compare(ref.size() - 3, 3, "^{}") == 0) {
      peeled = true;
      ref = ref.substr(0, ref.size() - 3);
    }
    const std::string name = ref.substr(prefix.size());
    std::map<std::string, size_t>::iterator it = by_name.find(name);
    if (it == by_name.end()) {
      TagRef t;
      t.ref = ref;
      t.name = name;
      t.sha = sha;
      by_name[name] = out.size();
      out.push_back(t);
    } else if (peeled) {
      out[it->second].sha = sha;   // 用 peeled 的提交号覆盖标签对象号
    }
  }
  return out;
}

bool have_commit(const std::string& url, const std::string& commit) {
  const std::string dir = repo_cache_dir(url);
  if (!is_dir(dir)) return false;
  std::string out;
  return git_run({"--git-dir=" + dir, "cat-file", "-e", commit + "^{commit}"}, &out) == 0;
}

void fetch_spec(const std::string& url, const std::string& spec) {
  const std::string dir = ensure_repo(url);
  if (have_commit(url, spec)) return;
  if (Env::get().offline)
    pkg_fail("VELA_OFFLINE=1 but " + spec + " is not in the cache for " + url);

  // 先按 ref 取 (快, 只拉一个); ref 不存在再按提交号取。
  std::string out;
  int rc = git_run({"--git-dir=" + dir, "fetch", "--quiet", "--depth", "1", url, spec}, &out);
  if (rc != 0 && is_sha_like(spec)) {
    rc = git_run({"--git-dir=" + dir, "fetch", "--quiet", "--depth", "1", url,
                  spec.substr(0, spec.size())},
                 &out);
    if (rc == 0) {
      // 取到了对象, 但可能没有对应的 ref; 用 FETCH_HEAD 记下来就够了。
    }
  }
  if (rc != 0) pkg_fail("cannot fetch " + spec + " from " + url + ": " + trim_newlines(out));
  if (!have_commit(url, spec))
    pkg_fail("fetched " + spec + " from " + url + " but it is still not in the cache");
}

std::string show_file(const std::string& url, const std::string& commit,
                      const std::string& path) {
  const std::string dir = repo_cache_dir(url);
  std::string out;
  const int rc = git_run({"--git-dir=" + dir, "show", commit + ":" + path}, &out);
  if (rc != 0) return std::string();
  return out;
}

void export_tree(const std::string& url, const std::string& commit,
                 const std::string& dest) {
  const std::string dir = repo_cache_dir(url);
  mkdir_p(dest);
  std::string out;
  const int rc = git_run({"--git-dir=" + dir, "--work-tree=" + dest,
                          "checkout", "-f", commit, "--", "."},
                         &out);
  if (rc != 0)
    pkg_fail("cannot export " + commit + " into " + dest + ": " + trim_newlines(out));
}

}  // namespace pkg
}  // namespace vela
