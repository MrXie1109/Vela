/**
 * \file tooling/manage_cmd.cpp
 * \brief 维护类子命令: `vela why`、`vela outdated`、`vela doctor`、
 *        `vela cache list|prune|verify`。
 *
 * 共同点: 它们都不改项目源码 / 锁文件 (cache prune / verify --repair 只动缓存)。
 *   - why:      重新求解一遍 (走和 install 同一套缓存), 把选中版本的约束与来源链
 *               打出来。求解结果现在带每个包的约束来源 (ResolvedPackage::constraints)。
 *   - outdated: 锁里的每个 git 包, 问远端 tags 有没有比锁里版本更新的; 只报告,
 *               不重写锁 (升级是 `vela update` 的事, 跨约束要先把 vela.json 改宽)。
 *   - doctor:   环境体检。FAIL 只留给"基本功能坏了"; 缺 git / 缺 C 编译器 / 锁过期
 *               这些是 warn (只影响一部分场景), --strict 时 warn 也算不通过。
 *   - cache:    git 包缓存 (~/.vela/cache/git)、native 构建产物 (~/.vela/build/pkg)、
 *               编译缓存 (可执行文件旁边的 build/cache) 的查看、清理与校验。
 *               prune 只删"删了也没损失"的东西: 源文件已经不在的编译缓存条目、
 *               损坏条目、以及可重建的 native 产物; git 缓存要显式 --git 才动。
 */
#include "tool_cmd.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <queue>
#include <set>
#include <string>
#include <system_error>
#include <vector>

#include "bc_cache.h"
#include "pkg/env.h"
#include "pkg/error.h"
#include "pkg/fsutil.h"
#include "pkg/gitcmd.h"
#include "pkg/json.h"
#include "pkg/lockfile.h"
#include "pkg/manifest.h"
#include "pkg/project.h"
#include "pkg/resolve.h"
#include "pkg_cmd.h"

namespace vela {
namespace tooling {
namespace {

namespace fs = std::filesystem;

std::string fmt_bytes(uint64_t n) {
  char buf[48];
  if (n < 1024) {
    std::snprintf(buf, sizeof buf, "%llu B", (unsigned long long)n);
  } else if (n < 1024ULL * 1024) {
    std::snprintf(buf, sizeof buf, "%.1f KB", (double)n / 1024.0);
  } else if (n < 1024ULL * 1024 * 1024) {
    std::snprintf(buf, sizeof buf, "%.1f MB", (double)n / (1024.0 * 1024.0));
  } else {
    std::snprintf(buf, sizeof buf, "%.2f GB", (double)n / (1024.0 * 1024.0 * 1024.0));
  }
  return buf;
}

uint64_t file_size_or_zero(const std::string& p) {
  std::error_code ec;
  const uintmax_t s = fs::file_size(fs::path(p), ec);
  return ec ? 0 : (uint64_t)s;
}

// 目录下所有普通文件的总字节数 (递归)。目录不存在给 0, 不报错。
uint64_t dir_bytes(const std::string& dir) {
  std::error_code ec;
  fs::recursive_directory_iterator it(fs::path(dir), fs::directory_options::skip_permission_denied, ec);
  fs::recursive_directory_iterator end;
  uint64_t total = 0;
  for (; !ec && it != end; it.increment(ec)) {
    std::error_code fec;
    if (!it->is_regular_file(fec) || fec) continue;
    const uintmax_t sz = it->file_size(fec);
    if (!fec) total += (uint64_t)sz;
  }
  return total;
}

// 目录的下一层条目 (排序)。不存在给空。
std::vector<std::string> list_dir(const std::string& dir) {
  std::vector<std::string> out;
  std::error_code ec;
  fs::directory_iterator it(fs::path(dir), fs::directory_options::skip_permission_denied, ec);
  fs::directory_iterator end;
  for (; !ec && it != end; it.increment(ec)) out.push_back(it->path().generic_string());
  std::sort(out.begin(), out.end());
  return out;
}

// 递归收集以 ext 结尾的普通文件 (排序)。
std::vector<std::string> list_files_ext(const std::string& dir, const std::string& ext) {
  std::vector<std::string> out;
  std::error_code ec;
  fs::recursive_directory_iterator it(fs::path(dir), fs::directory_options::skip_permission_denied, ec);
  fs::recursive_directory_iterator end;
  for (; !ec && it != end; it.increment(ec)) {
    std::error_code fec;
    if (!it->is_regular_file(fec) || fec) continue;
    if (it->path().extension() == ext) out.push_back(it->path().generic_string());
  }
  std::sort(out.begin(), out.end());
  return out;
}

// git 包缓存不是平铺的: cache_key 把 https://github.com/o/r.git 落成
// <cache>/git/github.com/o/r.git (本地路径才是 local-xxxxxxxx.git 这种平铺名)。
// 所以按目录名以 .git 结尾找, 找到就不再往里钻。
std::vector<std::string> list_git_repos(const std::string& dir) {
  std::vector<std::string> out;
  std::error_code ec;
  fs::recursive_directory_iterator it(fs::path(dir), fs::directory_options::skip_permission_denied, ec);
  fs::recursive_directory_iterator end;
  for (; !ec && it != end; it.increment(ec)) {
    std::error_code sec;
    if (!it->is_directory(sec) || sec) continue;
    const std::string p = it->path().generic_string();
    if (p.size() >= 4 && p.compare(p.size() - 4, 4, ".git") == 0) {
      out.push_back(p);
      it.disable_recursion_pending();
    }
  }
  std::sort(out.begin(), out.end());
  return out;
}

}  // namespace

// ============================================================ why

int cmd_why(int argc, char** argv) {
  if (argc != 3) return pkg::pkg_usage("`why` takes exactly one import path");
  const std::string want = argv[2];
  const std::string root = pkg::require_project_root();
  const pkg::Manifest m = pkg::load_manifest(root);
  const pkg::ResolveResult r = pkg::resolve_project(root, m);

  const pkg::ResolvedPackage* hit = nullptr;
  for (size_t i = 0; i < r.packages.size(); ++i)
    if (r.packages[i].name == want) hit = &r.packages[i];
  if (!hit) pkg::pkg_fail("\"" + want + "\" is not in the dependency graph (try `vela list`)");

  std::cout << hit->name << " " << hit->version << "  (" << hit->source << ")\n";
  for (size_t i = 0; i < hit->constraints.size(); ++i)
    std::cout << "  " << hit->constraints[i].first << "  (required by "
              << hit->constraints[i].second << ")\n";

  // 从根出发沿已求解的 deps 做 BFS, 找一条到 want 的链 (最短的那条)。
  // 根的直接依赖是 "<root>" 的孩子; 没被任何包依赖到的包不会有链。
  std::map<std::string, std::string> parent;
  std::map<std::string, std::vector<std::string>> kids;
  for (size_t i = 0; i < m.deps.size(); ++i) kids["<root>"].push_back(m.deps[i].name);
  for (size_t i = 0; i < r.packages.size(); ++i) kids[r.packages[i].name] = r.packages[i].deps;
  std::queue<std::string> q;
  std::set<std::string> seen;
  q.push("<root>");
  seen.insert("<root>");
  while (!q.empty()) {
    const std::string cur = q.front();
    q.pop();
    std::map<std::string, std::vector<std::string>>::const_iterator kt = kids.find(cur);
    if (kt == kids.end()) continue;
    for (size_t i = 0; i < kt->second.size(); ++i) {
      const std::string& nx = kt->second[i];
      if (seen.count(nx)) continue;
      seen.insert(nx);
      parent[nx] = cur;
      q.push(nx);
    }
  }
  if (parent.count(want)) {
    std::vector<std::string> chain;
    for (std::string cur = want; !cur.empty(); cur = parent.count(cur) ? parent[cur] : std::string())
      chain.push_back(cur);
    std::reverse(chain.begin(), chain.end());
    std::cout << "  chain: ";
    for (size_t i = 0; i < chain.size(); ++i) {
      if (i) std::cout << " -> ";
      std::cout << chain[i];
    }
    std::cout << "\n";
  }
  return 0;
}

// ============================================================ outdated

int cmd_outdated(int argc, char** argv) {
  bool json = false;
  for (int i = 2; i < argc; ++i) {
    const std::string a = argv[i];
    if (a == "--json") {
      json = true;
    } else {
      return pkg::pkg_usage("unknown argument for `outdated`: " + a);
    }
  }
  const std::string root = pkg::require_project_root();
  const std::string lp = pkg::lock_path(root);
  if (!pkg::is_file(lp)) pkg::pkg_fail("no vela.lock yet; run `vela install`");
  const pkg::LockFile lf = pkg::LockFile::load(lp);

  struct Row {
    std::string name, current, latest, source;
  };
  std::vector<Row> rows;
  int checked = 0;
  for (size_t i = 0; i < lf.packages.size(); ++i) {
    const pkg::LockedPackage& p = lf.packages[i];
    if (p.source.rfind("git+", 0) != 0) continue;
    const std::string url = p.source.substr(4);
    const std::vector<pkg::Candidate> cands = pkg::candidates_of(url);
    ++checked;
    const pkg::Candidate* best = nullptr;
    for (size_t k = 0; k < cands.size(); ++k)
      if (p.version < cands[k].version) best = &cands[k];
    if (best) rows.push_back(Row{p.name, p.version_text, best->version_text, p.source});
  }

  if (json) {
    pkg::Json out = pkg::Json::object();
    pkg::Json arr = pkg::Json::array();
    for (size_t i = 0; i < rows.size(); ++i) {
      pkg::Json o = pkg::Json::object();
      o.set("name", pkg::Json::string(rows[i].name));
      o.set("current", pkg::Json::string(rows[i].current));
      o.set("latest", pkg::Json::string(rows[i].latest));
      o.set("source", pkg::Json::string(rows[i].source));
      arr.push(o);
    }
    out.set("checked", pkg::Json::integer((int64_t)checked));
    out.set("outdated", arr);
    std::cout << out.dump(2) << "\n";
  } else if (rows.empty()) {
    std::cout << "all up to date (" << checked << " git package(s) checked)\n";
  } else {
    for (size_t i = 0; i < rows.size(); ++i)
      std::cout << rows[i].name << " " << rows[i].current << " -> " << rows[i].latest << "  ("
                << rows[i].source << ")\n";
  }
  return 0;
}

// ============================================================ doctor

namespace {

struct Check {
  std::string name;
  std::string status;   // ok / warn / fail
  std::string detail;
};

void print_checks(const std::vector<Check>& cs, bool json, bool strict, int& code) {
  int okn = 0, warnn = 0, failn = 0;
  for (size_t i = 0; i < cs.size(); ++i) {
    if (cs[i].status == "ok") ++okn;
    else if (cs[i].status == "warn") ++warnn;
    else ++failn;
  }
  code = (failn > 0 || (strict && warnn > 0)) ? 1 : 0;
  if (json) {
    pkg::Json out = pkg::Json::object();
    out.set("ok", pkg::Json::boolean(code == 0));
    pkg::Json arr = pkg::Json::array();
    for (size_t i = 0; i < cs.size(); ++i) {
      pkg::Json o = pkg::Json::object();
      o.set("name", pkg::Json::string(cs[i].name));
      o.set("status", pkg::Json::string(cs[i].status));
      o.set("detail", pkg::Json::string(cs[i].detail));
      arr.push(o);
    }
    out.set("checks", arr);
    std::cout << out.dump(2) << "\n";
    return;
  }
  for (size_t i = 0; i < cs.size(); ++i) {
    std::string tag = cs[i].status == "ok" ? "ok  " : (cs[i].status == "warn" ? "warn" : "FAIL");
    std::cout << tag << " " << cs[i].name << ": " << cs[i].detail << "\n";
  }
  std::cout << okn << " ok, " << warnn << " warn, " << failn << " fail\n";
}

bool probe_writable(const std::string& dir, const std::string& name) {
  pkg::mkdir_p(dir);
  const std::string probe = pkg::path_join(dir, name);
  {
    std::ofstream f(probe.c_str(), std::ios::binary | std::ios::trunc);
    if (!f) return false;
    f << "probe";
    if (!f.good()) return false;
  }
  std::remove(probe.c_str());
  return true;
}

}  // namespace

int cmd_doctor(int argc, char** argv) {
  bool json = false;
  bool strict = false;
  for (int i = 2; i < argc; ++i) {
    const std::string a = argv[i];
    if (a == "--json") json = true;
    else if (a == "--strict") strict = true;
    else return pkg::pkg_usage("unknown option for `doctor`: " + a);
  }

  std::vector<Check> cs;
  const pkg::Env& env = pkg::Env::get();

#if defined(_WIN32)
  cs.push_back(Check{"platform", "ok", "windows"});
#elif defined(__APPLE__)
  cs.push_back(Check{"platform", "ok", "macos"});
#else
  cs.push_back(Check{"platform", "ok", "linux"});
#endif

  if (pkg::git_available())
    cs.push_back(Check{"git", "ok", "found in PATH"});
  else
    cs.push_back(Check{"git", "warn", "not found in PATH; git dependencies and `vela outdated` need it"});

  {
#if defined(_WIN32)
    const std::string cmd = "\"" + env.cc + "\" --version >NUL 2>NUL";
#else
    const std::string cmd = "\"" + env.cc + "\" --version >/dev/null 2>&1";
#endif
    const int rc = std::system(cmd.c_str());
    if (rc == 0)
      cs.push_back(Check{"c compiler", "ok", env.cc});
    else
      cs.push_back(Check{"c compiler", "warn",
                         "not runnable: \"" + env.cc + "\" (VELA_CC); native packages built from source need it"});
  }

  // 三个目录: 建得出来、写得进去才算好。probe 文件用完即删。
  struct DirCheck {
    const char* name;
    std::string dir;
  };
  const DirCheck dirs[] = {{"vela home", env.home}, {"cache dir", env.cache}, {"build dir", env.build}};
  for (size_t i = 0; i < 3; ++i) {
    try {
      if (probe_writable(dirs[i].dir, ".vela-doctor-probe"))
        cs.push_back(Check{dirs[i].name, "ok", dirs[i].dir + " (writable)"});
      else
        cs.push_back(Check{dirs[i].name, "fail", dirs[i].dir + " is not writable"});
    } catch (const pkg::PkgError& e) {
      cs.push_back(Check{dirs[i].name, "fail", dirs[i].dir + ": " + e.what()});
    }
  }

  if (env.offline) cs.push_back(Check{"offline", "ok", "VELA_OFFLINE=1 (only the cache is used)"});

  // 包状态: 不在包里不是问题, 一行说明; 在包里就查锁与清单是否一致。
  const std::string root = pkg::project_root_of(".");
  if (root.empty()) {
    cs.push_back(Check{"package", "ok", "not inside a package (no vela.json above the current directory)"});
  } else {
    try {
      const pkg::Manifest m = pkg::load_manifest(root);
      cs.push_back(Check{"package", "ok", m.name + " " + m.version_text});
      const std::string lp = pkg::lock_path(root);
      if (!pkg::is_file(lp)) {
        cs.push_back(Check{"lock file", "warn", "no vela.lock yet; run `vela install`"});
      } else {
        const pkg::LockFile lf = pkg::LockFile::load(lp);
        std::vector<std::string> want, got, added, removed;
        for (size_t i = 0; i < m.deps.size(); ++i) want.push_back(m.deps[i].name);
        for (size_t i = 0; i < lf.packages.size(); ++i) got.push_back(lf.packages[i].name);
        std::sort(want.begin(), want.end());
        std::sort(got.begin(), got.end());
        std::set_difference(want.begin(), want.end(), got.begin(), got.end(), std::back_inserter(added));
        std::set_difference(got.begin(), got.end(), want.begin(), want.end(), std::back_inserter(removed));
        if (added.empty() && removed.empty()) {
          cs.push_back(Check{"lock file", "ok", "vela.lock matches vela.json (" +
                                                    std::to_string(lf.packages.size()) + " package(s))"});
        } else {
          std::string why = "vela.lock is out of date:";
          for (size_t i = 0; i < added.size(); ++i) why += " +" + added[i];
          for (size_t i = 0; i < removed.size(); ++i) why += " -" + removed[i];
          why += "; run `vela update`";
          cs.push_back(Check{"lock file", "warn", why});
        }
      }
    } catch (const pkg::PkgError& e) {
      cs.push_back(Check{"package", "fail", e.what()});
    }
  }

  int code = 0;
  print_checks(cs, json, strict, code);
  return code;
}

// ============================================================ cache

namespace {

// 删一个文件或整棵目录。Windows 上 git 的对象文件是只读的, 直接 remove_all
// 会半途失败留下一个残目录 —— 先去掉只读位再删一遍。返回最终是否删干净了。
bool force_remove(const std::string& path, bool whole_dir) {
  std::error_code ec;
  if (whole_dir) {
    fs::remove_all(fs::path(path), ec);
    if (!ec && !fs::exists(fs::path(path), ec)) return true;
    std::error_code e2;
    fs::recursive_directory_iterator it(fs::path(path), fs::directory_options::skip_permission_denied, e2);
    fs::recursive_directory_iterator end;
    for (; !e2 && it != end; it.increment(e2)) {
      std::error_code pec;
      fs::permissions(it->path(), fs::perms::owner_all, fs::perm_options::add, pec);
    }
    std::error_code e3;
    fs::permissions(fs::path(path), fs::perms::owner_all, fs::perm_options::add, e3);
    fs::remove_all(fs::path(path), ec);
  } else {
    fs::permissions(fs::path(path), fs::perms::owner_all, fs::perm_options::add, ec);
    std::error_code e2;
    fs::remove(fs::path(path), ec);
    if (ec) {
      std::error_code e3;
      fs::remove_all(fs::path(path), e3);
    }
  }
  std::error_code e4;
  return !fs::exists(fs::path(path), e4);
}

std::string compile_cache_dir() { return bc_cache_dir(); }
std::string git_cache_dir() { return pkg::path_join(pkg::Env::get().cache, "git"); }
std::string native_build_dir() { return pkg::path_join(pkg::Env::get().build, "pkg"); }

}  // namespace

int cmd_cache(int argc, char** argv) {
  if (argc < 3) return pkg::pkg_usage("`cache` needs a subcommand: list, prune or verify");
  const std::string sub = argv[2];
  if (sub != "list" && sub != "prune" && sub != "verify")
    return pkg::pkg_usage("unknown `cache` subcommand: " + sub + " (expected list, prune or verify)");
  bool json = false, dry = false, git = false, repair = false;
  for (int i = 3; i < argc; ++i) {
    const std::string a = argv[i];
    if (a == "--json") json = true;
    else if (sub == "prune" && a == "--dry-run") dry = true;
    else if (sub == "prune" && a == "--git") git = true;
    else if (sub == "verify" && a == "--repair") repair = true;
    else return pkg::pkg_usage("unknown argument for `cache " + sub + "`: " + a);
  }

  const std::string cdir = compile_cache_dir();
  const std::string gdir = git_cache_dir();
  const std::string bdir = native_build_dir();
  const std::string env_cache = pkg::Env::get().cache;
  const std::string env_build = pkg::Env::get().build;

  // ---------------------------------------------------------- list
  if (sub == "list") {
    const std::vector<std::string> vbcs = list_files_ext(cdir, ".vbc");
    uint64_t cbytes = 0;
    for (size_t i = 0; i < vbcs.size(); ++i) cbytes += file_size_or_zero(vbcs[i]);

    const std::vector<std::string> git_entries = list_git_repos(gdir);
    uint64_t gbytes = 0;
    const size_t gpkgs = git_entries.size();
    for (size_t i = 0; i < git_entries.size(); ++i) gbytes += dir_bytes(git_entries[i]);

    const std::vector<std::string> nat_entries = list_dir(bdir);
    uint64_t nbytes = 0;
    for (size_t i = 0; i < nat_entries.size(); ++i) nbytes += dir_bytes(nat_entries[i]);

    if (json) {
      pkg::Json out = pkg::Json::object();
      pkg::Json g = pkg::Json::object();
      g.set("path", pkg::Json::string(gdir));
      g.set("packages", pkg::Json::integer((int64_t)gpkgs));
      g.set("bytes", pkg::Json::integer((int64_t)gbytes));
      pkg::Json n = pkg::Json::object();
      n.set("path", pkg::Json::string(bdir));
      n.set("entries", pkg::Json::integer((int64_t)nat_entries.size()));
      n.set("bytes", pkg::Json::integer((int64_t)nbytes));
      pkg::Json c = pkg::Json::object();
      c.set("path", pkg::Json::string(cdir));
      c.set("entries", pkg::Json::integer((int64_t)vbcs.size()));
      c.set("bytes", pkg::Json::integer((int64_t)cbytes));
      out.set("git_cache", g);
      out.set("native_build", n);
      out.set("compile_cache", c);
      std::cout << out.dump(2) << "\n";
    } else {
      std::cout << "git packages   " << gdir << "  " << gpkgs << " package(s)  " << fmt_bytes(gbytes) << "\n";
      std::cout << "native builds  " << bdir << "  " << nat_entries.size() << " item(s)  "
                << fmt_bytes(nbytes) << "\n";
      std::cout << "compile cache  " << cdir << "  " << vbcs.size() << " entry(ies)  "
                << fmt_bytes(cbytes) << "\n";
    }
    return 0;
  }

  // ---------------------------------------------------------- prune
  if (sub == "prune") {
    struct Item {
      std::string kind, path;
      uint64_t bytes;
      bool whole_dir;
    };
    std::vector<Item> items;

    // 编译缓存里源文件已经不在的条目 + 损坏条目。以**当前目录**为准判断
    // 路径是否还在 (缓存键里的路径就是编译时的写法, 相对路径相对当时的 cwd)。
    const std::vector<std::string> vbcs = list_files_ext(cdir, ".vbc");
    for (size_t i = 0; i < vbcs.size(); ++i) {
      const std::string src = bc_cache_entry_source(vbcs[i]);
      if (!src.empty() && pkg::is_file(src)) continue;
      items.push_back(Item{"compile", vbcs[i], file_size_or_zero(vbcs[i]), false});
    }
    // native 产物: 可重建 (install 时重新编译或下载), 默认清掉。
    const std::vector<std::string> nat_entries = list_dir(bdir);
    for (size_t i = 0; i < nat_entries.size(); ++i)
      items.push_back(Item{"native", nat_entries[i], dir_bytes(nat_entries[i]), true});
    // git 包缓存: 删了要重新 clone, 只有 --git 才动。
    if (git) {
      const std::vector<std::string> git_entries = list_git_repos(gdir);
      for (size_t i = 0; i < git_entries.size(); ++i)
        items.push_back(Item{"git", git_entries[i], dir_bytes(git_entries[i]), true});
    }

    uint64_t freed = 0;
    std::vector<Item> gone;
    for (size_t i = 0; i < items.size(); ++i) {
      const bool ok = dry ? true : force_remove(items[i].path, items[i].whole_dir);
      if (!ok) continue;   // 删不掉的 (占用 / 权限) 不算进结果
      gone.push_back(items[i]);
      freed += items[i].bytes;
    }

    if (json) {
      pkg::Json out = pkg::Json::object();
      out.set("dry_run", pkg::Json::boolean(dry));
      out.set("pruned", pkg::Json::integer((int64_t)gone.size()));
      out.set("freed_bytes", pkg::Json::integer((int64_t)freed));
      pkg::Json arr = pkg::Json::array();
      for (size_t i = 0; i < gone.size(); ++i) {
        pkg::Json o = pkg::Json::object();
        o.set("kind", pkg::Json::string(gone[i].kind));
        o.set("path", pkg::Json::string(gone[i].path));
        o.set("bytes", pkg::Json::integer((int64_t)gone[i].bytes));
        arr.push(o);
      }
      out.set("items", arr);
      std::cout << out.dump(2) << "\n";
    } else if (gone.empty()) {
      std::cout << "nothing to prune\n";
    } else {
      for (size_t i = 0; i < gone.size(); ++i)
        std::cout << (dry ? "would remove " : "removed ") << gone[i].kind << " " << gone[i].path
                  << " (" << fmt_bytes(gone[i].bytes) << ")\n";
      std::cout << (dry ? "would prune " : "pruned ") << gone.size() << " item(s), "
                << fmt_bytes(freed) << "\n";
    }
    return 0;
  }

  // ---------------------------------------------------------- verify
  int checked = 0;
  struct Broken {
    std::string path, why;
    bool whole_dir;
  };
  std::vector<Broken> broken;

  const std::vector<std::string> vbcs = list_files_ext(cdir, ".vbc");
  for (size_t i = 0; i < vbcs.size(); ++i) {
    ++checked;
    if (bc_cache_entry_source(vbcs[i]).empty())
      broken.push_back(Broken{vbcs[i], "corrupt or not a vela bytecode cache record", false});
  }
  const std::vector<std::string> git_entries = list_git_repos(gdir);
  for (size_t i = 0; i < git_entries.size(); ++i) {
    ++checked;
    if (!pkg::is_file(pkg::path_join(git_entries[i], "HEAD")) ||
        !pkg::is_dir(pkg::path_join(git_entries[i], "objects")))
      broken.push_back(Broken{git_entries[i], "git repository cache entry is missing HEAD or objects", true});
  }
  const std::vector<std::string> nat_entries = list_dir(bdir);
  for (size_t i = 0; i < nat_entries.size(); ++i) {
    std::error_code ec;
    if (!fs::is_regular_file(fs::path(nat_entries[i]), ec) || ec) continue;
    ++checked;
    std::ifstream f(nat_entries[i].c_str(), std::ios::binary);
    if (!f) broken.push_back(Broken{nat_entries[i], "unreadable native build artifact", false});
  }

  int repaired = 0;
  if (repair) {
    for (size_t i = 0; i < broken.size(); ++i)
      if (force_remove(broken[i].path, broken[i].whole_dir)) ++repaired;
  }
  const bool ok = repair ? repaired == (int)broken.size() : broken.empty();

  if (json) {
    pkg::Json out = pkg::Json::object();
    out.set("ok", pkg::Json::boolean(ok));
    out.set("checked", pkg::Json::integer((int64_t)checked));
    out.set("repaired", pkg::Json::integer((int64_t)repaired));
    pkg::Json arr = pkg::Json::array();
    for (size_t i = 0; i < broken.size(); ++i) {
      pkg::Json o = pkg::Json::object();
      o.set("path", pkg::Json::string(broken[i].path));
      o.set("why", pkg::Json::string(broken[i].why));
      arr.push(o);
    }
    out.set("broken", arr);
    std::cout << out.dump(2) << "\n";
  } else {
    for (size_t i = 0; i < broken.size(); ++i)
      std::cout << "broken: " << broken[i].path << ": " << broken[i].why << "\n";
    if (broken.empty())
      std::cout << "ok: " << checked << " cache entry(ies) checked\n";
    else if (repair)
      std::cout << "repaired: removed " << repaired << " of " << broken.size()
                << " broken entry(ies), " << checked << " checked\n";
    else
      std::cout << broken.size() << " broken of " << checked
                << " entry(ies); run `vela cache verify --repair` to remove them\n";
  }
  return ok ? 0 : 1;
}

}  // namespace tooling
}  // namespace vela
