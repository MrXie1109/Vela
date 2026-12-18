#include "pkg/resolve.h"

#include <algorithm>
#include <map>

#include "pkg/error.h"
#include "pkg/fsutil.h"
#include "pkg/gitcmd.h"
#include "pkg/json.h"
#include "pkg/source.h"

namespace vela {
namespace pkg {
namespace {

struct Node {
  std::string              name;
  std::vector<std::string> constraint_text;   // 原样保留, 冲突时给用户看
  std::vector<std::string> constraint_from;   // 谁提的
  // 全部来源记录 (tag / rev / path 都记), 只给 `vela why` 看。和上面那份
  // 求解用的分开: 求解的判据只认 tag 约束, 混进目录/提交号会把 match 弄坏。
  std::vector<std::string> why_text;
  std::vector<std::string> why_from;
  bool                     resolved = false;
  Version                  version;
  std::string              version_text;
  std::string              url;
  std::string              commit;
  std::string              dir;               // path 来源
  std::string              source;
  Manifest                 manifest;
};

std::string describe_constraints(const Node& n) {
  std::string s;
  for (size_t i = 0; i < n.constraint_text.size(); ++i) {
    s += "\n    " + n.constraint_text[i] + "  (required by " + n.constraint_from[i] + ")";
  }
  return s;
}

// 远端版本表。同一个包在一次求解里只问一次。
std::map<std::string, std::vector<Candidate>>& candidate_cache() {
  static std::map<std::string, std::vector<Candidate>> m;
  return m;
}

std::vector<Candidate> candidates_cached(const std::string& url) {
  std::map<std::string, std::vector<Candidate>>& c = candidate_cache();
  std::map<std::string, std::vector<Candidate>>::iterator it = c.find(url);
  if (it != c.end()) return it->second;
  std::vector<Candidate> v = candidates_of(url);
  c[url] = v;
  return v;
}

}  // namespace

std::vector<Candidate> candidates_of(const std::string& url) {
  std::vector<Candidate> out;
  const std::vector<TagRef> tags = list_tags(url);
  if (tags.empty()) return out;

  // 每个 tag 各取一次, 但取过一次就进缓存, 后面的求解不再走网络。
  // 想省往返就得先有一次"全部 tag"的抓取, 那在浅克隆下反而更慢 —— 先这样。
  for (size_t i = 0; i < tags.size(); ++i) {
    try {
      fetch_spec(url, tags[i].ref);
    } catch (const PkgError&) {
      continue;
    }
  }

  for (size_t i = 0; i < tags.size(); ++i) {
    const TagRef& t = tags[i];
    const std::string text = show_file(url, t.sha, "vela.json");
    if (text.empty()) continue;
    Manifest m;
    try {
      m = Manifest::from_json(Json::parse(text, t.name + ":vela.json"),
                              url + "@" + t.name + ":vela.json");
    } catch (const PkgError&) {
      continue;   // 这个 tag 上的清单坏了, 跳过它; 别的版本还能用
    }
    Candidate c;
    c.version = m.version;
    c.version_text = m.version_text;
    c.commit = t.sha;
    c.tag = t.name;
    out.push_back(c);
  }
  std::sort(out.begin(), out.end(),
            [](const Candidate& a, const Candidate& b) { return a.version < b.version; });
  return out;
}

ResolveResult resolve_project(const std::string& project_root, const Manifest& root) {
  std::map<std::string, Node> nodes;
  std::vector<std::string> queue;         // 待展开的包名
  std::vector<std::pair<std::string, Dependency>> seeded;   // 名字, 依赖, 来源目录

  // 先把根依赖塞进去。
  struct Item {
    std::string name;
    Dependency  dep;
    std::string from;      // 提出这条依赖的包 (导入路径), 根用 "<root>"
    std::string base_dir;  // path 依赖相对谁
  };
  std::vector<Item> pending;
  for (size_t i = 0; i < root.deps.size(); ++i)
    pending.push_back({root.deps[i].name, root.deps[i], "<root>", project_root});

  int guard = 0;
  while (!pending.empty()) {
    if (++guard > 10000) pkg_fail("dependency resolution did not converge");
    const Item it = pending.back();
    pending.pop_back();

    Node& n = nodes[it.name];
    if (n.name.empty()) n.name = it.name;
    // 来源记录对三种依赖都攒: 约束原文 + 谁提的。tag 的约束是版本区间, path
    // 记目录, rev 记提交号 —— "为什么装了这个" 三种答案都要说得出来。
    n.why_text.push_back(it.dep.value);
    n.why_from.push_back(it.from);

    if (it.dep.kind == DepKind::Path) {
      if (n.resolved) continue;
      const std::string dir = is_dir(it.dep.value)
                                  ? normalize(it.dep.value)
                                  : normalize(path_join(it.base_dir, it.dep.value));
      if (!is_dir(dir))
        pkg_fail("dependency \"" + it.name + "\": no such directory \"" + dir + "\"");
      const std::string mp = path_join(dir, "vela.json");
      if (!is_file(mp))
        pkg_fail("dependency \"" + it.name + "\": " + mp + " is missing");
      Manifest m = Manifest::load(mp);
      m.check_identity(it.name);
      n.resolved = true;
      n.manifest = m;
      n.version = m.version;
      n.version_text = m.version_text;
      n.dir = dir;
      n.source = "path:" + it.dep.value;
      for (size_t k = 0; k < m.deps.size(); ++k)
        pending.push_back({m.deps[k].name, m.deps[k], it.name, dir});
      continue;
    }

    // git 来源: 攒约束, 需要的时候重新选版本。
    if (it.dep.kind == DepKind::Rev) {
      if (!n.resolved) {
        n.url = url_for(it.name);
        fetch_spec(n.url, it.dep.value);
        const std::string text = show_file(n.url, it.dep.value, "vela.json");
        if (text.empty())
          pkg_fail("dependency \"" + it.name + "\": no vela.json at " + it.dep.value);
        n.manifest = Manifest::from_json(Json::parse(text, it.name + ":vela.json"),
                                         n.url + "@" + it.dep.value + ":vela.json");
        n.manifest.check_identity(it.name);
        n.resolved = true;
        n.commit = it.dep.value;
        n.version = n.manifest.version;
        n.version_text = n.manifest.version_text;
        n.source = "git+" + n.url;
        for (size_t k = 0; k < n.manifest.deps.size(); ++k)
          pending.push_back({n.manifest.deps[k].name, n.manifest.deps[k], it.name, ""});
      }
      continue;
    }

    // tag 约束
    n.constraint_text.push_back(it.dep.value);
    n.constraint_from.push_back(it.from);
    if (n.resolved) {
      bool still = true;
      for (size_t k = 0; k < n.constraint_text.size(); ++k)
        if (!Constraint::parse(n.constraint_text[k]).match(n.version)) still = false;
      if (still) continue;
      // 新约束推翻了原来的选择: 清掉重选, 它带来的依赖靠 guard 重新排队。
      n.resolved = false;
    }
    if (n.url.empty()) n.url = url_for(it.name);
    const std::vector<Candidate> cands = candidates_cached(n.url);
    if (cands.empty())
      pkg_fail("package \"" + it.name + "\" has no tagged versions (looked in " + n.url + ")");

    // Flat resolution keeps one version per import path, minimizing the
    // number of installed versions. Among versions satisfying every
    // constraint, prefer the highest (newest) one.
    const Candidate* pick = nullptr;
    for (size_t k = cands.size(); k-- > 0;) {
      bool ok = true;
      for (size_t j = 0; j < n.constraint_text.size(); ++j)
        if (!Constraint::parse(n.constraint_text[j]).match(cands[k].version)) ok = false;
      if (ok) {
        pick = &cands[k];
        break;
      }
    }
    if (!pick) {
      std::string msg = "no version of \"" + it.name + "\" satisfies:" + describe_constraints(n);
      msg += "\n  available:";
      for (size_t k = 0; k < cands.size(); ++k) msg += " " + cands[k].version_text;
      pkg_fail(msg);
    }

    fetch_spec(n.url, pick->commit);
    const std::string text = show_file(n.url, pick->commit, "vela.json");
    if (text.empty())
      pkg_fail("dependency \"" + it.name + "\": no vela.json at " + pick->commit);
    n.manifest = Manifest::from_json(Json::parse(text, it.name + ":vela.json"),
                                     n.url + "@" + pick->tag + ":vela.json");
    n.manifest.check_identity(it.name);
    n.resolved = true;
    n.commit = pick->commit;
    n.version = pick->version;
    n.version_text = pick->version_text;
    n.source = "git+" + n.url;
    n.dir.clear();
    for (size_t k = 0; k < n.manifest.deps.size(); ++k)
      pending.push_back({n.manifest.deps[k].name, n.manifest.deps[k], it.name, ""});
  }

  ResolveResult out;
  for (std::map<std::string, Node>::const_iterator it = nodes.begin(); it != nodes.end(); ++it) {
    const Node& n = it->second;
    if (!n.resolved) continue;
    ResolvedPackage rp;
    rp.name = n.name;
    rp.version = n.version_text;
    rp.source = n.source;
    rp.url = n.url;
    rp.commit = n.commit;
    rp.dir = n.dir;
    for (size_t k = 0; k < n.manifest.deps.size(); ++k)
      rp.deps.push_back(n.manifest.deps[k].name);
    std::sort(rp.deps.begin(), rp.deps.end());
    for (size_t k = 0; k < n.why_text.size(); ++k)
      rp.constraints.push_back({n.why_text[k], n.why_from[k]});
    out.packages.push_back(rp);
  }
  std::sort(out.packages.begin(), out.packages.end(),
            [](const ResolvedPackage& a, const ResolvedPackage& b) { return a.name < b.name; });
  return out;
}

LockFile to_lock(const ResolveResult& r) {
  LockFile lf;
  for (size_t i = 0; i < r.packages.size(); ++i) {
    const ResolvedPackage& p = r.packages[i];
    LockedPackage lp;
    lp.name = p.name;
    lp.version_text = p.version;
    lp.version = Version::parse(p.version);
    lp.source = p.source;
    lp.commit = p.commit;
    lp.deps = p.deps;
    lf.packages.push_back(lp);
  }
  lf.sort_by_name();
  return lf;
}

}  // namespace pkg
}  // namespace vela
