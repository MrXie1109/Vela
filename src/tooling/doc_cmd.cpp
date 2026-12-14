/**
 * \file tooling/doc_cmd.cpp
 * \brief `vela doc [PATH...] [--json]`: 从源码导出每个模块的公开接口 —— 导出
 *        名字、签名 (参数名/类型/默认值、*args、...kwargs、返回类型) 和函数上方
 *        紧邻的 `#` 注释。不执行代码, 只 lex + parse。
 *
 * 为什么是"注释摘要 + 签名"而不是一套文档注释语法: Vela 的注释就是 `#`, 标准库
 * 一直把说明写在函数正上方。工具直接读那段注释, 已有的代码不用改一个字节。
 *
 * --json 输出一个符号索引, 给编辑器/文档站消费:
 *   {
 *     "modules": [
 *       {"file": "lib/std/list.vela", "module": "list",
 *        "exports": [
 *          {"name": "map", "kind": "fn", "line": 37,
 *           "params": [{"name": "xs", "type": "List('T)", "default": false}, ...],
 *           "vararg": "", "kwarg": "", "returns": "List('U)",
 *           "summary": "..."}
 *        ]}
 *     ],
 *     "errors": [{"file": "...", "kind": "syntax", "message": "..."}]
 *   }
 *
 * kind: fn (函数定义) / value (非函数顶层定义) / type (类型定义) / unknown
 * (export 了但文件里找不到定义 —— 比如转导出, 交给使用方自己判断)。
 * 类型文本就是源码标注的原样 (没有标注是空串)。`default` 表示该形参有默认值。
 *
 * 不带 --json 时打人读的清单 (每个导出一行签名 + 摘要首行), 诊断走 stderr。
 * 有文件解析失败时退出 1 (其余文件照常输出); 用法错误退出 2。
 */
#include "tool_cmd.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <system_error>
#include <vector>

#include "ast.h"
#include "diag.h"
#include "lexer.h"
#include "parser.h"
#include "pkg/fsutil.h"
#include "pkg/json.h"
#include "pkg/project.h"
#include "pkg_cmd.h"

namespace vela {
namespace tooling {
namespace {

namespace fs = std::filesystem;

bool skip_dir_name(const std::string& name) {
  return name == "vela_modules" || name == ".vela-env" || name == "build" || name == ".git" ||
         name == "node_modules";
}

void collect_vela(const std::string& dir, std::vector<std::string>& out) {
  std::vector<std::string> found;
  std::error_code ec;
  fs::recursive_directory_iterator it(fs::path(dir), fs::directory_options::skip_permission_denied, ec);
  fs::recursive_directory_iterator end;
  for (; !ec && it != end; it.increment(ec)) {
    std::error_code sec;
    if (it->is_directory(sec) && !sec) {
      if (skip_dir_name(it->path().filename().string())) it.disable_recursion_pending();
      continue;
    }
    if (!it->is_regular_file(sec) || sec) continue;
    if (it->path().extension() == ".vela") found.push_back(it->path().generic_string());
  }
  std::sort(found.begin(), found.end());
  out.insert(out.end(), found.begin(), found.end());
}

// 显示用路径: 当前目录之下就写相对路径。
std::string display_path(const std::string& p) {
  std::error_code ec;
  const fs::path rel = fs::relative(fs::path(p), fs::current_path(), ec);
  if (ec || rel.empty()) return p;
  const std::string s = rel.generic_string();
  if (s.rfind("..", 0) == 0) return p;
  return s;
}

std::vector<std::string> split_lines(const std::string& src) {
  std::vector<std::string> lines;
  std::string cur;
  for (size_t i = 0; i < src.size(); ++i) {
    if (src[i] == '\n') {
      if (!cur.empty() && cur.back() == '\r') cur.pop_back();
      lines.push_back(cur);
      cur.clear();
    } else {
      cur += src[i];
    }
  }
  if (!cur.empty()) lines.push_back(cur);
  return lines;
}

// 函数定义上面紧挨着的注释块 (行号 line 是 1 起的)。中间隔了空行就没有摘要 ——
// 那通常意味着上面的注释说的是别的东西。
std::string summary_above(const std::vector<std::string>& lines, int line) {
  if (line <= 1 || (size_t)(line - 1) > lines.size()) return std::string();
  std::vector<std::string> block;
  int i = line - 2;
  for (; i >= 0; --i) {
    std::string t = lines[(size_t)i];
    size_t b = 0;
    while (b < t.size() && (t[b] == ' ' || t[b] == '\t')) ++b;
    if (b < t.size() && t[b] == '#') {
      size_t s = b + 1;
      if (s < t.size() && t[s] == ' ') ++s;
      block.push_back(t.substr(s));
      continue;
    }
    break;
  }
  std::reverse(block.begin(), block.end());
  std::string out;
  for (size_t k = 0; k < block.size(); ++k) {
    if (k) out += "\n";
    out += block[k];
  }
  return out;
}

std::string first_line(const std::string& s) {
  const size_t nl = s.find('\n');
  return nl == std::string::npos ? s : s.substr(0, nl);
}

std::string module_name_of(const std::string& file) {
  const size_t slash = file.find_last_of("/\\");
  const std::string base = (slash == std::string::npos) ? file : file.substr(slash + 1);
  const size_t dot = base.find_last_of('.');
  return dot == std::string::npos ? base : base.substr(0, dot);
}

// 从文件里抽模块记录。解析失败返回 false 并填 why/kind。
bool build_module(const std::string& path, pkg::Json* mod, std::string* why, std::string* kind) {
  std::ifstream in(path.c_str(), std::ios::binary);
  if (!in) {
    *why = "cannot open file";
    *kind = "io";
    return false;
  }
  std::ostringstream ss;
  ss << in.rdbuf();
  const std::string src = ss.str();

  Program prog;
  try {
    std::vector<Token> toks = lex(src, path);
    prog = parse(toks, path);
  } catch (const VelaError& e) {
    *why = e.what();
    *kind = "syntax";
    return false;
  }
  const std::vector<std::string> lines = split_lines(src);

  pkg::Json m = pkg::Json::object();
  m.set("file", pkg::Json::string(display_path(path)));
  m.set("module", pkg::Json::string(module_name_of(path)));
  pkg::Json arr = pkg::Json::array();
  for (size_t k = 0; k < prog.exports.size(); ++k) {
    const std::string& name = prog.exports[k];
    pkg::Json e = pkg::Json::object();
    e.set("name", pkg::Json::string(name));

    const Definition* def = nullptr;
    for (size_t d = 0; d < prog.defs.size(); ++d)
      if (prog.defs[d].name == name) def = &prog.defs[d];
    if (def) {
      e.set("kind", pkg::Json::string(def->is_fn ? "fn" : "value"));
      e.set("line", pkg::Json::integer((int64_t)def->line));
      pkg::Json params = pkg::Json::array();
      for (size_t i = 0; i < def->params.size(); ++i) {
        pkg::Json p = pkg::Json::object();
        p.set("name", pkg::Json::string(def->params[i]));
        p.set("type", pkg::Json::string(i < def->param_types.size() ? def->param_types[i] : ""));
        const bool has_default = i < def->param_defaults.size() && def->param_defaults[i] != nullptr;
        p.set("default", pkg::Json::boolean(has_default));
        params.push(p);
      }
      e.set("params", params);
      e.set("vararg", pkg::Json::string(def->vararg));
      e.set("kwarg", pkg::Json::string(def->kwarg));
      e.set("returns", pkg::Json::string(def->return_type));
      e.set("summary", pkg::Json::string(summary_above(lines, def->line)));
    } else {
      bool is_type = false, is_ctor = false;
      for (size_t t = 0; t < prog.types.size(); ++t) {
        if (prog.types[t].name == name) is_type = true;
        if (!prog.types[t].is_record) {
          for (size_t v = 0; v < prog.types[t].variants.size(); ++v)
            if (prog.types[t].variants[v] == name) is_ctor = true;
        }
      }
      e.set("kind", pkg::Json::string(is_type ? "type"
                                             : (is_ctor ? "value" : "unknown")));
    }
    arr.push(e);
  }
  m.set("exports", arr);
  *mod = m;
  return true;
}

}  // namespace

int cmd_doc(int argc, char** argv) {
  bool json = false;
  std::vector<std::string> paths;
  for (int i = 2; i < argc; ++i) {
    const std::string a = argv[i];
    if (a == "--json") {
      json = true;
    } else if (a.size() > 1 && a[0] == '-') {
      return pkg::pkg_usage("unknown option for `doc`: " + a);
    } else {
      paths.push_back(a);
    }
  }

  if (paths.empty()) {
    const std::string root = pkg::project_root_of(".");
    paths.push_back(root.empty() ? std::string(".") : root);
  }

  std::vector<std::string> files;
  for (size_t i = 0; i < paths.size(); ++i) {
    std::error_code ec;
    if (fs::is_directory(fs::path(paths[i]), ec) && !ec)
      collect_vela(paths[i], files);
    else if (fs::is_regular_file(fs::path(paths[i]), ec) && !ec)
      files.push_back(paths[i]);
    else {
      std::cerr << "vela: no such file or directory: " << paths[i] << "\n";
      return 1;
    }
  }

  pkg::Json root = pkg::Json::object();
  pkg::Json modules = pkg::Json::array();
  pkg::Json errors = pkg::Json::array();
  bool any_err = false;

  for (size_t i = 0; i < files.size(); ++i) {
    pkg::Json mod;
    std::string why, kind;
    if (!build_module(files[i], &mod, &why, &kind)) {
      any_err = true;
      pkg::Json e = pkg::Json::object();
      e.set("file", pkg::Json::string(display_path(files[i])));
      e.set("kind", pkg::Json::string(kind));
      e.set("message", pkg::Json::string(why));
      errors.push(e);
      if (!json) {
        if (kind == "syntax") diag_from_message(why, "syntax");
        else std::cerr << "vela: " << why << ": " << files[i] << "\n";
      }
      continue;
    }
    if (!json) {
      std::string file = mod.find("file") ? mod.find("file")->as_str() : files[i];
      std::cout << file << "\n";
      const pkg::Json* ex = mod.find("exports");
      if (ex) {
        for (size_t k = 0; k < ex->items().size(); ++k) {
          const pkg::Json& e = ex->items()[k];
          const std::string name = e.find("name")->as_str();
          const std::string kind = e.find("kind")->as_str();
          if (kind == "fn") {
            std::string sig = name + "(";
            const pkg::Json* ps = e.find("params");
            for (size_t p = 0; ps && p < ps->items().size(); ++p) {
              const pkg::Json& pj = ps->items()[p];
              if (p) sig += ", ";
              sig += pj.find("name")->as_str();
              const std::string& ty = pj.find("type")->as_str();
              if (!ty.empty()) sig += ": " + ty;
              if (pj.find("default") && pj.find("default")->as_bool()) sig += " = ...";
            }
            if (e.find("vararg") && !e.find("vararg")->as_str().empty()) {
              if (sig.back() != '(') sig += ", ";
              sig += "*" + e.find("vararg")->as_str();
            }
            if (e.find("kwarg") && !e.find("kwarg")->as_str().empty()) {
              if (sig.back() != '(') sig += ", ";
              sig += "..." + e.find("kwarg")->as_str();
            }
            sig += ")";
            if (e.find("returns") && !e.find("returns")->as_str().empty())
              sig += " -> " + e.find("returns")->as_str();
            std::cout << "  " << sig << "\n";
            const std::string sum = first_line(e.find("summary")->as_str());
            if (!sum.empty()) std::cout << "      " << sum << "\n";
          } else {
            std::cout << "  " << (kind == "type" ? "type " : kind == "value" ? "" : "? ") << name
                      << "\n";
          }
        }
      }
    }
    modules.push(mod);
  }

  if (json) {
    root.set("modules", modules);
    root.set("errors", errors);
    std::cout << root.dump(2) << "\n";
  }
  return any_err ? 1 : 0;
}

}  // namespace tooling
}  // namespace vela
