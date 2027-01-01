/**
 * \file tooling/check_cmd.cpp
 * \brief `vela check`: 只编译不执行 (lex -> parse -> 类型检查 -> 编译到字节码),
 *        把主文件和它的整条 import 闭包过一遍。
 *
 * 为什么要有它: `vela <file>` 是唯一的检查入口, 而它检查完就真的开始跑了 ——
 * 语法/类型错误要等到"文件已经开始执行"才暴露, CI 里也分不清"没编过"和
 * "跑挂了"。这里不建环境、不跑 main、不读写编译缓存, 只回答"能不能编出来"。
 *
 * 诊断来源: BcDiag。人读模式照运行时的样子打到 stderr (diag_emit); --json
 * 模式 stdout 只留一份 JSON, 每条含 file/line/col/severity/kind/message。
 * 列号目前没有 (词法/语法/检查器都只带行), 字段保留并恒为 null —— 以后诊断
 * 带上列, 消费方的代码不用改。
 *
 * 退出码: 0 通过; 1 有诊断; 2 用法错误 (照 18.11.3)。
 */
#include "tool_cmd.h"

#include <algorithm>
#include <filesystem>
#include <iostream>
#include <string>
#include <system_error>
#include <vector>

#include "bc.h"
#include "diag.h"
#include "pkg/error.h"
#include "pkg/fsutil.h"
#include "pkg/json.h"
#include "pkg/manifest.h"
#include "pkg/project.h"
#include "pkg_cmd.h"

namespace vela {
namespace tooling {
namespace {

namespace fs = std::filesystem;

// 目录参数: 递归收集其中的 *.vela, 按路径排序 —— 同一棵树的检查顺序和
// 诊断顺序每次都一样。
void collect_vela(const std::string& dir, std::vector<std::string>& out) {
  std::vector<std::string> found;
  std::error_code ec;
  fs::recursive_directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec);
  fs::recursive_directory_iterator end;
  for (; !ec && it != end; it.increment(ec)) {
    std::error_code fec;
    if (!it->is_regular_file(fec) || fec) continue;
    if (it->path().extension() == ".vela") found.push_back(it->path().generic_string());
  }
  std::sort(found.begin(), found.end());
  out.insert(out.end(), found.begin(), found.end());
}

// 人读: syntax -> SyntaxError, type -> TypeError, name -> NameError, load / io -> Error (没有调用栈
// 头, 它们本来就不发生在某次执行里)。
void print_diag(const BcDiag& d) {
  diag_emit(d.kind, d.file, d.line, d.message);
}

}  // namespace

int cmd_check(int argc, char** argv) {
  bool json = false;
  std::vector<std::string> files;
  for (int i = 2; i < argc; ++i) {
    const std::string a = argv[i];
    if (a == "--json") {
      json = true;
      continue;
    }
    if (a.size() > 1 && a[0] == '-') return pkg::pkg_usage("unknown option for `check`: " + a);
    files.push_back(a);
  }

  // 无参数: 检查当前包的入口 (vela.json 的 entry)。不在包里就是用法错误 ——
  // 猜一个文件来查比说清楚更糟。
  if (files.empty()) {
    const std::string root = pkg::project_root_of(".");
    if (root.empty()) return pkg::pkg_usage("`check` needs a file (or run it inside a package)");
    const pkg::Manifest m = pkg::load_manifest(root);
    files.push_back(pkg::path_join(root, m.entry));
  }

  std::vector<std::string> targets;
  for (size_t i = 0; i < files.size(); ++i) {
    std::error_code ec;
    if (fs::is_directory(files[i], ec) && !ec)
      collect_vela(files[i], targets);
    else
      targets.push_back(files[i]);
  }
  if (targets.empty()) {
    std::cerr << "vela: no .vela files to check\n";
    return 1;
  }

  std::vector<BcDiag> diags;
  int modules = 0;
  for (size_t i = 0; i < targets.size(); ++i) {
    try {
      modules += bc_check_file(targets[i], diags);
    } catch (const pkg::PkgError& e) {
      diags.push_back(BcDiag{targets[i], 0, "load", e.what()});
    } catch (const VelaError& e) {
      diags.push_back(bc_split_diag(e.what(), e.kind));
    }
  }

  if (json) {
    pkg::Json root = pkg::Json::object();
    root.set("ok", pkg::Json::boolean(diags.empty()));
    root.set("files", pkg::Json::integer((int64_t)targets.size()));
    root.set("modules", pkg::Json::integer((int64_t)modules));
    pkg::Json arr = pkg::Json::array();
    for (size_t i = 0; i < diags.size(); ++i) {
      const BcDiag& d = diags[i];
      pkg::Json o = pkg::Json::object();
      o.set("file", pkg::Json::string(d.file));
      o.set("line", pkg::Json::integer((int64_t)d.line));
      o.set("col", pkg::Json::null());   // 保留: 诊断目前不带列号
      o.set("severity", pkg::Json::string("error"));
      o.set("kind", pkg::Json::string(d.kind));
      o.set("message", pkg::Json::string(d.message));
      arr.push(o);
    }
    root.set("diagnostics", arr);
    std::cout << root.dump(2) << "\n";
  } else {
    for (size_t i = 0; i < diags.size(); ++i) print_diag(diags[i]);
    if (diags.empty()) {
      std::cout << "ok: " << targets.size() << " file(s), " << modules << " module(s) checked\n";
    } else {
      std::cerr << "vela: check failed: " << diags.size() << " diagnostic(s) in "
                << targets.size() << " file(s)\n";
    }
  }
  return diags.empty() ? 0 : 1;
}

}  // namespace tooling
}  // namespace vela
