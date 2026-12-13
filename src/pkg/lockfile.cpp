#include "pkg/lockfile.h"

#include <algorithm>
#include <fstream>
#include <sstream>

#include "pkg/error.h"
#include "pkg/json.h"

namespace vela {
namespace pkg {
namespace {

const char* const kPkgKeys[] = {"name", "version", "source", "commit", "deps"};
const char* const kTopKeys[] = {"version", "packages"};

std::string need_str(const Json& o, const char* k, const std::string& where,
                     const std::string& file) {
  const Json* v = o.find(k);
  if (!v) pkg_fail(file + ": " + where + ": missing field \"" + k + "\"");
  if (!v->is_str()) pkg_fail(file + ": " + where + ": \"" + k + "\" must be a string");
  return v->as_str();
}

}  // namespace

LockFile LockFile::load(const std::string& path) {
  std::ifstream in(path.c_str(), std::ios::binary);
  if (!in) pkg_fail("cannot open '" + path + "'");
  std::ostringstream buf;
  buf << in.rdbuf();
  if (in.bad()) pkg_fail("cannot read '" + path + "'");
  const Json j = Json::parse(buf.str(), path);

  if (!j.is_obj()) pkg_fail(path + ": the document must be a JSON object");
  for (size_t i = 0; i < j.entries().size(); ++i) {
    const std::string& k = j.entries()[i].first;
    bool ok = false;
    for (size_t n = 0; n < sizeof kTopKeys / sizeof kTopKeys[0]; ++n)
      if (k == kTopKeys[n]) ok = true;
    if (!ok) pkg_fail(path + ": unknown field \"" + k + "\"");
  }
  const Json* ver = j.find("version");
  if (!ver || !ver->is_num() || !ver->is_int() || ver->as_int() != 1)
    pkg_fail(path + ": unsupported lock version (expected 1)");

  LockFile lf;
  const Json* pkgs = j.find("packages");
  if (!pkgs) return lf;
  if (!pkgs->is_arr()) pkg_fail(path + ": \"packages\" must be an array");

  for (size_t i = 0; i < pkgs->items().size(); ++i) {
    const Json& p = pkgs->items()[i];
    const std::string where = "packages[" + std::to_string(i) + "]";
    if (!p.is_obj()) pkg_fail(path + ": " + where + " must be an object");
    for (size_t k = 0; k < p.entries().size(); ++k) {
      const std::string& key = p.entries()[k].first;
      bool ok = false;
      for (size_t n = 0; n < sizeof kPkgKeys / sizeof kPkgKeys[0]; ++n)
        if (key == kPkgKeys[n]) ok = true;
      if (!ok) pkg_fail(path + ": " + where + ": unknown field \"" + key + "\"");
    }
    LockedPackage lp;
    lp.name = need_str(p, "name", where, path);
    lp.version_text = need_str(p, "version", where, path);
    lp.version = Version::parse(lp.version_text);
    if (!lp.version.ok())
      pkg_fail(path + ": " + where + ": bad version \"" + lp.version_text + "\"");
    lp.source = need_str(p, "source", where, path);
    const Json* c = p.find("commit");
    if (c) {
      if (!c->is_str()) pkg_fail(path + ": " + where + ": \"commit\" must be a string");
      lp.commit = c->as_str();
    }
    if (const Json* d = p.find("deps")) {
      if (!d->is_arr()) pkg_fail(path + ": " + where + ": \"deps\" must be an array");
      for (size_t k = 0; k < d->items().size(); ++k) {
        if (!d->items()[k].is_str())
          pkg_fail(path + ": " + where + ": \"deps\" must contain strings");
        lp.deps.push_back(d->items()[k].as_str());
      }
    }
    if (lf.find(lp.name))
      pkg_fail(path + ": duplicate package \"" + lp.name + "\"");
    lf.packages.push_back(lp);
  }
  return lf;
}

void LockFile::save(const std::string& path) const {
  Json root = Json::object();
  root.set("version", Json::integer(1));
  Json arr = Json::array();
  for (size_t i = 0; i < packages.size(); ++i) {
    const LockedPackage& p = packages[i];
    Json o = Json::object();
    o.set("name", Json::string(p.name));
    o.set("version", Json::string(p.version_text));
    o.set("source", Json::string(p.source));
    if (!p.commit.empty()) o.set("commit", Json::string(p.commit));
    Json deps = Json::array();
    for (size_t k = 0; k < p.deps.size(); ++k) deps.push(Json::string(p.deps[k]));
    o.set("deps", deps);
    arr.push(o);
  }
  root.set("packages", arr);

  std::ofstream out(path.c_str(), std::ios::binary | std::ios::trunc);
  if (!out) pkg_fail("cannot write '" + path + "'");
  out << root.dump(2) << "\n";
  if (out.bad()) pkg_fail("cannot write '" + path + "'");
}

void LockFile::sort_by_name() {
  std::sort(packages.begin(), packages.end(),
            [](const LockedPackage& a, const LockedPackage& b) { return a.name < b.name; });
}

const LockedPackage* LockFile::find(const std::string& name) const {
  for (size_t i = 0; i < packages.size(); ++i)
    if (packages[i].name == name) return &packages[i];
  return nullptr;
}

}  // namespace pkg
}  // namespace vela
