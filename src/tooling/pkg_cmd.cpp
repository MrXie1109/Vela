#include "tooling/pkg_cmd.h"

#include <algorithm>
#include <cstdio>
#include <iterator>
#include <set>
#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>
#include <filesystem>

#include "pkg/env.h"
#include "pkg/error.h"
#include "pkg/fsutil.h"
#include "pkg/json.h"
#include "pkg/lockfile.h"
#include "pkg/manifest.h"
#include "pkg/project.h"
#include "pkg/resolve.h"
#include "pkg/native.h"
#include "pkg/source.h"

namespace vela {
namespace pkg {
namespace {

const char* const kManifest = "vela.json";

void append_unique_json(Json& obj, const std::string& key, const std::string& value) {
  Json arr = Json::array();
  const Json* old = obj.find(key);
  bool exists = false;
  if (old && old->is_arr()) {
    for (size_t i = 0; i < old->items().size(); ++i) {
      const Json& it = old->items()[i];
      if (!it.is_str()) continue;
      if (it.as_str() == value) exists = true;
      arr.push(Json::string(it.as_str()));
    }
  }
  if (!exists) arr.push(Json::string(value));
  obj.set(key, arr);
}

// 从 git remote 猜导入路径。猜到了就不用让用户记这个格式; 猜不到也不拦。
std::string guess_import_path() {
  std::string url;
#if defined(_WIN32)
  std::FILE* f = _popen("git config --get remote.origin.url 2>NUL", "r");
#else
  std::FILE* f = popen("git config --get remote.origin.url 2>/dev/null", "r");
#endif
  if (f) {
    char buf[1024];
    if (std::fgets(buf, (int)sizeof buf, f)) url = buf;
#if defined(_WIN32)
    _pclose(f);
#else
    pclose(f);
#endif
  }
  while (!url.empty() && (url.back() == '\n' || url.back() == '\r' || url.back() == ' '))
    url.pop_back();
  if (url.empty()) return std::string();

  // git@host:owner/repo.git -> host/owner/repo
  // https://host/owner/repo.git -> 同上
  std::string s = url;
  const size_t at = s.find('@');
  if (at != std::string::npos && s.find("://") == std::string::npos) {
    s = s.substr(at + 1);
    const size_t colon = s.find(':');
    if (colon != std::string::npos) s[colon] = '/';
  } else {
    const size_t scheme = s.find("://");
    if (scheme != std::string::npos) s = s.substr(scheme + 3);
  }
  if (s.size() > 4 && s.compare(s.size() - 4, 4, ".git") == 0) s = s.substr(0, s.size() - 4);
  if (!valid_import_path(s)) return std::string();
  return s;
}

// install 之前把锁和清单对一遍。规范 §10.3: 不一致要报出差异, 不许静默重解。
void check_lock_matches(const Manifest& m, const LockFile& lf) {
  std::vector<std::string> want, got;
  for (size_t i = 0; i < m.deps.size(); ++i) want.push_back(m.deps[i].name);
  for (size_t i = 0; i < lf.packages.size(); ++i) got.push_back(lf.packages[i].name);
  std::sort(want.begin(), want.end());
  std::sort(got.begin(), got.end());

  std::vector<std::string> added, removed;
  std::set_difference(want.begin(), want.end(), got.begin(), got.end(),
                      std::back_inserter(added));
  std::set_difference(got.begin(), got.end(), want.begin(), want.end(),
                      std::back_inserter(removed));
  if (added.empty() && removed.empty()) return;

  std::string why = "vela.lock is out of date:";
  for (size_t i = 0; i < added.size(); ++i) why += "\n  + " + added[i];
  for (size_t i = 0; i < removed.size(); ++i) why += "\n  - " + removed[i];
  why += "\nrun `vela update` to re-solve";
  pkg_fail(why);
}

bool banned_binary_rel(const std::string& rel) {
  const size_t dot = rel.find_last_of('.');
  if (dot == std::string::npos) return false;
  std::string ext = rel.substr(dot);
  for (size_t i = 0; i < ext.size(); ++i)
    if (ext[i] >= 'A' && ext[i] <= 'Z') ext[i] = (char)(ext[i] - 'A' + 'a');
  return ext == ".so" || ext == ".dll" || ext == ".dylib" || ext == ".o" || ext == ".a";
}

void reject_binary_artifacts(const std::string& dir, const std::string& name) {
  const std::vector<std::string> files = walk_files(dir);
  for (size_t i = 0; i < files.size(); ++i)
    if (banned_binary_rel(files[i]))
      pkg_fail("package \"" + name + "\" contains a forbidden binary artifact: " + files[i]);
}

// Rebuild the install plan straight from vela.lock. A lockfile is the
// reproducibility boundary: `vela install` must not ask the resolver again.
ResolveResult resolve_from_lock(const std::string& root, const LockFile& lf) {
  ResolveResult r;
  for (size_t i = 0; i < lf.packages.size(); ++i) {
    const LockedPackage& lp = lf.packages[i];
    ResolvedPackage p;
    p.name = lp.name;
    p.version = lp.version_text;
    p.source = lp.source;
    p.commit = lp.commit;
    p.deps = lp.deps;
    if (lp.source.compare(0, 5, "path:") == 0) {
      const std::string d = lp.source.substr(5);
      const bool abs = (!d.empty() && (d[0] == '/' || d[0] == '\\')) ||
                       (d.size() > 1 && d[1] == ':');
      p.dir = normalize(abs ? d : path_join(root, d));
    } else if (lp.source.compare(0, 4, "git+") == 0) {
      p.url = lp.source.substr(4);
    }
    r.packages.push_back(p);
  }
  return r;
}

void materialize(const std::string& project_root, const ResolveResult& r) {
  const std::string dest_root = Env::get().modules_dir(project_root);
  mkdir_p(dest_root);
  for (size_t i = 0; i < r.packages.size(); ++i) {
    const ResolvedPackage& p = r.packages[i];
    const std::string dest = normalize(path_join(dest_root, p.name));
    mkdir_p(dir_name(dest));
    if (!p.commit.empty()) {
      // git 来源: 从缓存里的裸仓库导出到 vela_modules。
      remove_all(dest);
      export_tree(p.url, p.commit, dest);
      reject_binary_artifacts(dest, p.name);
    } else {
      const std::string src = normalize(p.dir);
      if (src == dest || dest.compare(0, src.size() + 1, src + "/") == 0) continue;
      reject_binary_artifacts(src, p.name);
      remove_all(dest);
      copy_tree(src, dest);
    }
    // native 段: 编/下载产物, 并把产物路径写进包目录里的元数据。
    // 运行期 `extern "pkg:..."` 就是读这个文件 —— 那时候已经没有求解结果了。
    const std::string pkg_manifest = path_join(dest, "vela.json");
    if (is_file(pkg_manifest)) {
      const Manifest pm = Manifest::load(pkg_manifest);
      std::string artifact = ensure_native(pm, p.name, p.url, p.commit, dest);
      Json meta = Json::object();
      meta.set("name", Json::string(p.name));
      meta.set("version", Json::string(p.version));
      if (!p.commit.empty()) meta.set("commit", Json::string(p.commit));
      if (!artifact.empty()) meta.set("artifact", Json::string(artifact));
      write_file(path_join(dest, ".vela-pkg.json"), meta.dump(2) + "\n");
    }
    std::cout << "  installed " << p.name << " " << p.version << "\n";
  }
}

// Build root-project native sources and copy the SDK header into each native
// source directory so editors resolve `#include "vela.h"` with no setup.
void materialize_root_native(const std::string& root, const Manifest& m) {
  const std::vector<std::string> sources = native_sources(m, root);
  if (sources.empty() && m.native.assets.empty()) return;
  const std::string artifact = ensure_native(m, m.name, "", "", root);
  Json meta = Json::object();
  meta.set("name", Json::string(m.name));
  meta.set("version", Json::string(m.version_text));
  meta.set("artifact", Json::string(artifact));
  write_file(path_join(root, ".vela-pkg.json"), meta.dump(2) + "\n");

  const std::string inc = sdk_include_dir();
  const std::string header = path_join(inc, "vela.h");
  const std::string header_text = read_file(header);
  std::set<std::string> dirs;
  for (size_t i = 0; i < sources.size(); ++i) {
    const std::string src = normalize(path_join(root, sources[i]));
    const std::string dir = dir_name(src);
    if (!dir.empty()) dirs.insert(dir);
  }
  for (std::set<std::string>::const_iterator it = dirs.begin(); it != dirs.end(); ++it)
    write_file(path_join(*it, "vela.h"), header_text);
}

int solve_and_install(const std::string& root) {
  const Manifest m = load_manifest(root);
  const ResolveResult r = resolve_project(root, m);
  LockFile lf = to_lock(r);
  lf.save(lock_path(root));
  materialize(root, r);
  const Manifest rm = load_manifest(root);
  materialize_root_native(root, rm);
  return 0;
}

// `vela add <import-path>[@constraint] [--path DIR]`
int cmd_add_impl(const std::string& arg, const std::string& path_opt) {
  const std::string root = require_project_root();
  Manifest m = load_manifest(root);

  std::string name = arg;
  std::string constraint;
  const size_t at = arg.find('@');
  if (at != std::string::npos) {
    name = arg.substr(0, at);
    constraint = arg.substr(at + 1);
  }
  if (!valid_import_path(name))
    pkg_fail("\"" + name + "\" is not an import path (expected host/owner/repo)");

  Json dep = Json::object();
  if (!path_opt.empty()) {
    dep.set("path", Json::string(path_opt));
    // path 依赖就地校验一次: 目录、清单、名字都对上才写进 vela.json。
    const std::string dir = is_dir(path_opt) ? path_opt : path_join(root, path_opt);
    if (!is_dir(dir)) pkg_fail("no such directory \"" + dir + "\"");
    Manifest dm = Manifest::load(path_join(dir, "vela.json"));
    dm.check_identity(name);
  } else {
    if (constraint.empty()) constraint = "*";
    if (!Constraint::parse(constraint).ok())
      pkg_fail("bad constraint \"" + constraint + "\": " + Constraint::parse(constraint).why());
    dep.set("tag", Json::string(constraint));
  }

  Json deps = m.raw.find("dependencies") ? *m.raw.find("dependencies") : Json::object();
  deps.set(name, dep);
  Json next = m.raw;
  next.set("dependencies", deps);
  const std::string mp = manifest_path(root);
  const std::string lp = lock_path(root);
  const std::string old_manifest = read_file(mp);
  const bool had_lock = is_file(lp);
  const std::string old_lock = had_lock ? read_file(lp) : std::string();
  write_file(mp, next.dump(2) + "\n");
  try {
    Env::probe_mirrors();
    std::cout << "added " << name << "\n";
    return solve_and_install(root);
  } catch (...) {
    // A failed resolve/materialize must not leave a half-added dependency.
    write_file(mp, old_manifest);
    if (had_lock) write_file(lp, old_lock);
    else std::remove(lp.c_str());
    throw;
  }
}

int cmd_remove_impl(const std::string& name) {
  const std::string root = require_project_root();
  Manifest m = load_manifest(root);
  const Json* deps = m.raw.find("dependencies");
  if (!deps || !deps->has(name)) pkg_fail("no dependency \"" + name + "\" in vela.json");
  Json next_deps = Json::object();
  for (size_t i = 0; i < deps->entries().size(); ++i)
    if (deps->entries()[i].first != name)
      next_deps.set(deps->entries()[i].first, deps->entries()[i].second);
  Json next = m.raw;
  next.set("dependencies", next_deps);
  write_file(manifest_path(root), next.dump(2) + "\n");
  std::cout << "removed " << name << "\n";
  return 0;
}

}  // namespace

int cmd_install(int argc, char** argv) {
  (void)argc;
  (void)argv;
  Env::probe_mirrors();      // 没配镜像又给了候选时, 先测速择优
  const std::string root = require_project_root();
  const Manifest m = load_manifest(root);
  const std::string lp = lock_path(root);
  const bool have_lock = is_file(lp);

  if (have_lock) {
    const LockFile lf = LockFile::load(lp);
    check_lock_matches(m, lf);
    const ResolveResult r = resolve_from_lock(root, lf);
    materialize(root, r);
    materialize_root_native(root, m);
    return 0;
  }

  const ResolveResult r = resolve_project(root, m);
  LockFile lf = to_lock(r);
  lf.save(lp);
  std::cout << "wrote " << lp << "\n";
  materialize(root, r);
  materialize_root_native(root, m);
  return 0;
}

void prepare_project_native() {
  const std::string root = project_root_of(".");
  if (root.empty()) return;
  const Manifest m = load_manifest(root);
  materialize_root_native(root, m);
}

int cmd_update(int argc, char** argv) {
  (void)argc;
  (void)argv;
  Env::probe_mirrors();
  const std::string root = require_project_root();
  return solve_and_install(root);
}

int cmd_add(int argc, char** argv) {
  // vela add <import-path>[@constraint] [--path DIR]
  std::string arg;
  std::string path_opt;
  for (int i = 2; i < argc; ++i) {
    const std::string a = argv[i];
    if (a == "--path") {
      if (i + 1 >= argc) return pkg_usage("`add --path` needs a directory");
      path_opt = argv[++i];
    } else if (arg.empty()) {
      arg = a;
    } else {
      return pkg_usage("`add` takes one import path");
    }
  }
  if (arg.empty()) return pkg_usage("`add` takes one import path");
  return cmd_add_impl(arg, path_opt);
}

int cmd_remove(int argc, char** argv) {
  (void)argc;
  return cmd_remove_impl(argv[2]);
}

int cmd_native(int argc, char** argv) {
  if (argc < 3 || std::string(argv[2]) != "add")
    return pkg_usage("usage: vela native add FILE.c... [--include DIR] [--define NAME[=VALUE]] [--link LIB]");
  std::vector<std::string> sources, includes, defines, links;
  for (int i = 3; i < argc; ++i) {
    const std::string a = argv[i];
    if (a == "--include" || a == "--define" || a == "--link") {
      if (i + 1 >= argc) return pkg_usage("`native add " + a + "` needs a value");
      const std::string v = argv[++i];
      (a == "--include" ? includes : a == "--define" ? defines : links).push_back(v);
    } else if (a.size() > 1 && a[0] == '-') {
      return pkg_usage("unknown option for `native add`: " + a);
    } else {
      sources.push_back(a);
    }
  }
  if (sources.empty()) return pkg_usage("`native add` needs at least one C source file");
  const std::string root = require_project_root();
  const Manifest m = load_manifest(root);
  Json next = m.raw;
  Json native = (next.find("native") && next.find("native")->is_obj())
                    ? *next.find("native") : Json::object();
  const std::filesystem::path root_abs = std::filesystem::absolute(root);
  for (size_t i = 0; i < sources.size(); ++i) {
    std::filesystem::path src = std::filesystem::absolute(sources[i]);
    std::error_code ec;
    if (!std::filesystem::is_regular_file(src, ec))
      pkg_fail("no such C source file: " + sources[i]);
    std::filesystem::path rel = std::filesystem::relative(src, root_abs, ec);
    std::string stored = ec ? sources[i] : rel.generic_string();
    append_unique_json(native, "sources", stored);
  }
  for (size_t i = 0; i < includes.size(); ++i)
    append_unique_json(native, "include", includes[i]);
  for (size_t i = 0; i < defines.size(); ++i)
    append_unique_json(native, "defines", defines[i]);
  for (size_t i = 0; i < links.size(); ++i)
    append_unique_json(native, "links", links[i]);
  next.set("native", native);
  const std::string old_manifest = read_file(manifest_path(root));
  write_file(manifest_path(root), next.dump(2) + "\n");
  try {
    solve_and_install(root);
  } catch (...) {
    write_file(manifest_path(root), old_manifest);
    throw;
  }
  std::cout << "added native source(s)\n";
  return 0;
}

// `vela tree`: 从锁文件还原依赖树。锁里只有扁平的包和它们的依赖名, 树是
// 按依赖关系重新折出来的 —— 同一个包在多处出现就标注 (重复), 不展开两次。
static void print_tree(const LockFile& lf, const std::string& name, int depth,
                       std::vector<std::string>* seen) {
  const LockedPackage* p = lf.find(name);
  std::string line(static_cast<size_t>(depth) * 2, ' ');
  line += name;
  if (!p) {
    line += " (missing from vela.lock)";
    std::cout << line << "\n";
    return;
  }
  line += " " + p->version_text;
  bool again = false;
  for (size_t i = 0; i < seen->size(); ++i)
    if ((*seen)[i] == name) again = true;
  if (again) {
    std::cout << line << " (*)\n";
    return;
  }
  std::cout << line << "\n";
  seen->push_back(name);
  for (size_t i = 0; i < p->deps.size(); ++i)
    print_tree(lf, p->deps[i], depth + 1, seen);
}

int cmd_tree(int argc, char** argv) {
  (void)argc;
  (void)argv;
  const std::string root = require_project_root();
  const std::string lp = lock_path(root);
  if (!is_file(lp)) pkg_fail("no vela.lock yet; run `vela install`");
  const LockFile lf = LockFile::load(lp);
  const Manifest m = load_manifest(root);
  std::cout << m.name << " " << m.version_text << "\n";
  std::vector<std::string> seen;
  for (size_t i = 0; i < m.deps.size(); ++i) print_tree(lf, m.deps[i].name, 1, &seen);
  return 0;
}

// `vela verify`: 按规范把项目自己检查一遍。它不改任何东西。
int cmd_verify(int argc, char** argv) {
  (void)argc;
  (void)argv;
  const std::string root = require_project_root();
  const Manifest m = load_manifest(root);
  const std::string lp = lock_path(root);
  if (!is_file(lp)) pkg_fail("no vela.lock yet; run `vela install`");
  const LockFile lf = LockFile::load(lp);
  check_lock_matches(m, lf);

  const std::string dest_root = Env::get().modules_dir(root);
  for (size_t i = 0; i < lf.packages.size(); ++i) {
    const LockedPackage& p = lf.packages[i];
    const std::string dir = path_join(dest_root, p.name);
    if (!is_dir(dir))
      pkg_fail("package \"" + p.name + "\" is not installed (expected " + dir +
               "); run `vela install`");
    const std::string mp = path_join(dir, "vela.json");
    if (!is_file(mp)) pkg_fail("package \"" + p.name + "\": " + mp + " is missing");
    const Manifest im = Manifest::load(mp);
    im.check_identity(p.name);
    if (im.version_text != p.version_text)
      pkg_fail("package \"" + p.name + "\": installed version is " + im.version_text +
               " but vela.lock pins " + p.version_text);
  }
  std::cout << "ok: " << m.name << " " << m.version_text << ", " << lf.packages.size()
            << " package(s) verified\n";
  return 0;
}

// `vela vendor`: 依赖已经平铺在 vela_modules 里了, 这一步只是把"要提交它们"
// 这件事说清楚, 顺带确认它们真的是锁里的那批。
int cmd_vendor(int argc, char** argv) {
  const int rc = cmd_install(argc, argv);
  if (rc != 0) return rc;
  const std::string root = require_project_root();
  const LockFile lf = LockFile::load(lock_path(root));
  std::cout << "vendored " << lf.packages.size() << " package(s) into "
            << Env::get().modules_dir(root) << "\n";
  return 0;
}

int cmd_list(int argc, char** argv) {
  (void)argc;
  (void)argv;
  const std::string root = require_project_root();
  const std::string lp = lock_path(root);
  if (!is_file(lp)) pkg_fail("no vela.lock yet; run `vela install`");
  const LockFile lf = LockFile::load(lp);
  for (size_t i = 0; i < lf.packages.size(); ++i) {
    const LockedPackage& p = lf.packages[i];
    std::cout << p.name << " " << p.version_text << "  (" << p.source << ")\n";
  }
  return 0;
}

// `vela env [DIR]` —— 建一个虚拟环境。默认建在项目根的 .vela-env。
// 环境目录里有 vela-env.json 标记; 之后从项目里跑 vela, 往上找就能找到它,
// 缓存、编译产物和设置都落在这个目录里, 依赖模块仍然装进项目的 vela_modules。
int cmd_env(int argc, char** argv) {
  if (argc == 2 || (argc == 3 && argv[2][0] != '-')) {
    const std::string root = require_project_root();
    const Manifest m = load_manifest(root);
    std::cout << "name: " << m.name << "\n";
    std::cout << "version: " << m.version_text << "\n";
    std::cout << "entry: " << m.entry << "\n";
    if (!m.description.empty()) std::cout << "description: " << m.description << "\n";
    std::cout << "root: " << normalize(absolute(root)) << "\n";
    std::cout << "dependencies (" << m.deps.size() << "):\n";
    for (size_t i = 0; i < m.deps.size(); ++i) {
      const Dependency& d = m.deps[i];
      std::cout << "  " << d.name << " ";
      if (d.kind == DepKind::Tag) std::cout << d.value;
      else if (d.kind == DepKind::Rev) std::cout << "rev " << d.value;
      else std::cout << "path " << d.value;
      std::cout << "\n";
    }
    const std::string lp = lock_path(root);
    if (is_file(lp)) {
      const LockFile lf = LockFile::load(lp);
      std::cout << "locked (" << lf.packages.size() << "):\n";
      for (size_t i = 0; i < lf.packages.size(); ++i)
        std::cout << "  " << lf.packages[i].name << " " << lf.packages[i].version_text
                  << " (" << lf.packages[i].source << ")\n";
    } else {
      std::cout << "locked (0): no vela.lock\n";
    }
    return 0;
  }
  if (argc == 3 && std::string(argv[2]) == "--show") {
    const Env& e = Env::get();
    const std::vector<std::pair<std::string, std::string>> rows = e.listing();
    for (size_t i = 0; i < rows.size(); ++i)
      std::cout << rows[i].first << "=" << rows[i].second << '\n';
    return 0;
  }
  if (argc == 4 && std::string(argv[2]) == "-w") {
    const std::string kv = argv[3];
    const size_t eq = kv.find('=');
    if (eq == std::string::npos) return pkg_usage("`env -w` takes KEY=VALUE");
    Env::write_setting(kv.substr(0, eq), kv.substr(eq + 1));
    return 0;
  }
  if (argc == 4 && std::string(argv[2]) == "-u") {
    Env::unset_setting(argv[3]);
    return 0;
  }
  return pkg_usage("usage: vela env [DIR] | vela env --show | vela env -w KEY=VALUE | vela env -u KEY");
}

int cmd_init(int argc, char** argv) {
  const std::string here = absolute(".");
  const std::string path = path_join(here, kManifest);
  if (exists(path)) pkg_fail("'" + path + "' already exists; not overwriting it");

  std::string name = argc >= 3 ? argv[2] : guess_import_path();
  if (name.empty()) {
    // 猜不出来就给一个明确要改的名字, 而不是假装猜对了。
    pkg_fail("cannot derive an import path from the git remote; pass one explicitly: "
             "vela init <host/owner/repo>");
  }
  if (!valid_import_path(name))
    pkg_fail("\"" + name + "\" is not an import path (expected host/owner/repo)");

  std::string leaf = name;
  const size_t slash = leaf.find_last_of('/');
  if (slash != std::string::npos) leaf = leaf.substr(slash + 1);
  const std::string entry = "src/" + leaf + ".vela";

  Json m = Json::object();
  m.set("name", Json::string(name));
  m.set("version", Json::string("0.1.0"));
  m.set("entry", Json::string(entry));
  m.set("description", Json::string(""));
  Json deps = Json::object();
  m.set("dependencies", deps);
  write_file(path, m.dump(2) + "\n");

  const std::string entry_path = path_join(here, entry);
  if (!exists(entry_path)) write_file(entry_path, "# " + name + "\n");

  std::cout << "created " << path << '\n';
  std::cout << "  name    " << name << '\n';
  std::cout << "  version 0.1.0\n";
  std::cout << "  entry   " << entry << '\n';
  return 0;
}

}  // namespace pkg
}  // namespace vela
