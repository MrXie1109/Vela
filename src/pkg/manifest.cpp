#include "pkg/manifest.h"

#include <fstream>
#include <set>
#include <sstream>
#include <cctype>

#include "pkg/error.h"

namespace vela {
namespace pkg {
namespace {

const char* const kTopKeys[] = {"name", "version", "entry", "description",
                                "dependencies", "native"};
const char* const kDepKeys[] = {"tag", "rev", "path"};
const char* const kNativeKeys[] = {"sources", "include", "defines", "links",
                                   "release"};

void only_keys(const Json& obj, const char* const* allowed, size_t n,
               const std::string& where, const std::string& file) {
  for (size_t i = 0; i < obj.entries().size(); ++i) {
    const std::string& k = obj.entries()[i].first;
    bool ok = false;
    for (size_t j = 0; j < n; ++j)
      if (k == allowed[j]) ok = true;
    if (!ok) pkg_fail(file + ": " + where + ": unknown field \"" + k + "\"");
  }
}

const Json& need(const Json& obj, const char* key, const std::string& where,
                 const std::string& file) {
  const Json* v = obj.find(key);
  if (!v) pkg_fail(file + ": " + where + ": missing required field \"" + key + "\"");
  return *v;
}

std::string need_str(const Json& obj, const char* key, const std::string& where,
                     const std::string& file) {
  const Json& v = need(obj, key, where, file);
  if (!v.is_str())
    pkg_fail(file + ": " + where + ": \"" + key + "\" must be a string");
  return v.as_str();
}

std::vector<std::string> str_list(const Json& obj, const char* key,
                                  const std::string& where,
                                  const std::string& file) {
  std::vector<std::string> out;
  const Json* v = obj.find(key);
  if (!v) return out;
  if (!v->is_arr())
    pkg_fail(file + ": " + where + ": \"" + key + "\" must be an array");
  for (size_t i = 0; i < v->items().size(); ++i) {
    if (!v->items()[i].is_str())
      pkg_fail(file + ": " + where + ": \"" + key + "\" must contain strings");
    out.push_back(v->items()[i].as_str());
  }
  return out;
}

// 相对路径里不许出现能跳出仓库的段。绝对路径直接拒绝 —— 规范 §3.3 说的是
// "解析到仓库内部", 绝对路径根本不在讨论范围内。
void check_inside(const std::string& p, const std::string& where,
                  const std::string& file) {
  if (p.empty()) pkg_fail(file + ": " + where + ": path is empty");
  if (p[0] == '/' || (p.size() > 1 && p[1] == ':'))
    pkg_fail(file + ": " + where + ": \"" + p + "\" must be relative to the package root");
  size_t i = 0;
  while (i <= p.size()) {
    const size_t slash = p.find_first_of("/\\", i);
    const std::string seg =
        p.substr(i, slash == std::string::npos ? std::string::npos : slash - i);
    if (seg == "..")
      pkg_fail(file + ": " + where + ": \"" + p + "\" escapes the package root");
    if (slash == std::string::npos) break;
    i = slash + 1;
  }
}

}  // namespace

bool valid_import_path(const std::string& p) {
  if (p.empty()) return false;
  if (p[0] == '/' || p[0] == '.' || p[0] == '-') return false;
  size_t segs = 0;
  size_t i = 0;
  bool host_has_dot = false;
  while (i <= p.size()) {
    const size_t slash = p.find('/', i);
    const std::string seg =
        p.substr(i, slash == std::string::npos ? std::string::npos : slash - i);
    if (seg.empty()) return false;
    if (seg == "." || seg == "..") return false;
    if (segs == 0) host_has_dot = seg.find('.') != std::string::npos;
    ++segs;
    if (slash == std::string::npos) break;
    i = slash + 1;
  }
  return segs >= 2 && host_has_dot;
}

Manifest Manifest::load(const std::string& path) {
  std::ifstream in(path.c_str(), std::ios::binary);
  if (!in) pkg_fail("cannot open '" + path + "'");
  std::ostringstream buf;
  buf << in.rdbuf();
  if (in.bad()) pkg_fail("cannot read '" + path + "'");
  const Json j = Json::parse(buf.str(), path);
  return from_json(j, path);
}

Manifest Manifest::from_json(const Json& j, const std::string& file) {
  if (!j.is_obj()) pkg_fail(file + ": the document must be a JSON object");
  only_keys(j, kTopKeys, sizeof kTopKeys / sizeof kTopKeys[0], "vela.json", file);

  Manifest m;
  m.raw = j;
  m.name = need_str(j, "name", "vela.json", file);
  if (!valid_import_path(m.name))
    pkg_fail(file + ": \"name\" is not an import path: \"" + m.name + "\"");

  m.version_text = need_str(j, "version", "vela.json", file);
  m.version = Version::parse(m.version_text);
  if (!m.version.ok())
    pkg_fail(file + ": \"version\" is not MAJOR.MINOR.PATCH: \"" + m.version_text + "\"");

  m.entry = need_str(j, "entry", "vela.json", file);
  check_inside(m.entry, "\"entry\"", file);

  const Json* desc = j.find("description");
  if (desc) {
    if (!desc->is_str()) pkg_fail(file + ": \"description\" must be a string");
    m.description = desc->as_str();
  }

  const Json* deps = j.find("dependencies");
  if (deps) {
    if (!deps->is_obj()) pkg_fail(file + ": \"dependencies\" must be an object");
    for (size_t i = 0; i < deps->entries().size(); ++i) {
      const std::string& dn = deps->entries()[i].first;
      const Json& dv = deps->entries()[i].second;
      if (!dv.is_obj())
        pkg_fail(file + ": dependency \"" + dn + "\" must be an object");
      only_keys(dv, kDepKeys, sizeof kDepKeys / sizeof kDepKeys[0],
                "dependency \"" + dn + "\"", file);
      int seen = 0;
      for (size_t k = 0; k < sizeof kDepKeys / sizeof kDepKeys[0]; ++k)
        if (dv.has(kDepKeys[k])) ++seen;
      if (seen != 1)
        pkg_fail(file + ": dependency \"" + dn +
                 "\" must use exactly one of tag / rev / path");
      Dependency d;
      d.name = dn;
      if (const Json* t = dv.find("tag")) {
        if (!t->is_str()) pkg_fail(file + ": dependency \"" + dn + "\": \"tag\" must be a string");
        d.kind = DepKind::Tag;
        d.value = t->as_str();
      } else if (const Json* r = dv.find("rev")) {
        if (!r->is_str()) pkg_fail(file + ": dependency \"" + dn + "\": \"rev\" must be a string");
        d.kind = DepKind::Rev;
        d.value = r->as_str();
      } else {
        const Json* p = dv.find("path");
        if (!p->is_str()) pkg_fail(file + ": dependency \"" + dn + "\": \"path\" must be a string");
        d.kind = DepKind::Path;
        d.value = p->as_str();
      }
      if (d.kind == DepKind::Tag) {
        // 约束在这里就解析一次, 免得求解阶段才发现写错。path 依赖的名字
        // 可以是相对路径, 别的来源必须是导入路径。
        if (!Constraint::parse(d.value).ok())
          pkg_fail(file + ": dependency \"" + dn + "\": " + Constraint::parse(d.value).why());
        if (!valid_import_path(dn))
          pkg_fail(file + ": dependency name is not an import path: \"" + dn + "\"");
      } else if (d.kind == DepKind::Rev) {
        if (!valid_import_path(dn))
          pkg_fail(file + ": dependency name is not an import path: \"" + dn + "\"");
      }
      m.deps.push_back(d);
    }
  }

  const Json* nat = j.find("native");
  if (nat) {
    if (!nat->is_obj()) pkg_fail(file + ": \"native\" must be an object");
    only_keys(*nat, kNativeKeys, sizeof kNativeKeys / sizeof kNativeKeys[0],
              "\"native\"", file);
    m.native.present = true;
    m.native.sources = str_list(*nat, "sources", "\"native\"", file);
    m.native.include = str_list(*nat, "include", "\"native\"", file);
    m.native.defines = str_list(*nat, "defines", "\"native\"", file);
    m.native.links = str_list(*nat, "links", "\"native\"", file);
    for (size_t i = 0; i < m.native.sources.size(); ++i) {
      check_inside(m.native.sources[i], "\"native.sources\"", file);
      if (m.native.sources[i].size() < 3 ||
          m.native.sources[i].compare(m.native.sources[i].size() - 2, 2, ".c") != 0)
        pkg_fail(file + ": \"native.sources\": \"" + m.native.sources[i] +
                 "\" is not a .c file");
    }
    for (size_t i = 0; i < m.native.include.size(); ++i)
      check_inside(m.native.include[i], "\"native.include\"", file);

    if (const Json* rel = nat->find("release")) {
      if (!rel->is_obj()) pkg_fail(file + ": \"native.release\" must be an object");
      const Json* assets = rel->find("assets");
      if (!assets || !assets->is_obj())
        pkg_fail(file + ": \"native.release\" needs an \"assets\" object");
      for (size_t i = 0; i < assets->entries().size(); ++i) {
        const std::string& plat = assets->entries()[i].first;
        const Json& a = assets->entries()[i].second;
        if (!a.is_obj())
          pkg_fail(file + ": \"native.release.assets." + plat + "\" must be an object");
        if (const Json* extra = a.find("sha256")) {
          if (!extra->is_str())
            pkg_fail(file + ": \"native.release.assets." + plat + "\".sha256 must be a string");
        }
        NativeAsset na;
        na.url = need_str(a, "url", "\"native.release.assets." + plat + "\"", file);
        if (const Json* sum = a.find("sha256")) na.sha256 = sum->as_str();
        m.native.assets[plat] = na;
      }
    }
    if (m.native.sources.empty() && m.native.assets.empty())
      pkg_fail(file + ": \"native\" gives neither sources nor release assets");
  }

  return m;
}

void Manifest::check_identity(const std::string& expect_name) const {
  if (expect_name.empty()) return;
  bool same = name.size() == expect_name.size();
  for (size_t i = 0; same && i < name.size(); ++i)
    same = std::tolower((unsigned char)name[i]) ==
           std::tolower((unsigned char)expect_name[i]);
  if (!same)
    pkg_fail("package name mismatch: vela.json says \"" + name +
             "\" but it was installed from \"" + expect_name +
             "\" (spec 18.3.2: a fork must change \"name\")");
}

const Dependency* Manifest::find_dep(const std::string& n) const {
  for (size_t i = 0; i < deps.size(); ++i)
    if (deps[i].name == n) return &deps[i];
  return nullptr;
}

}  // namespace pkg
}  // namespace vela
