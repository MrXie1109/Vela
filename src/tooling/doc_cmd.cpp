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

// 定义上面紧挨着的注释块。`# ===` 之前是摘要，之后是形式化说明:
//   # 'T -- 类型参数说明
//   # x: Int -- 参数说明
//   # return: Bool -- 返回值说明
struct FormalDoc {
  std::string summary;
  std::vector<std::pair<std::string, std::string>> type_params;
  std::map<std::string, std::string> param_docs;
  std::string returns_doc;
};

std::string trim_ws(const std::string& s) {
  size_t b = 0, e = s.size();
  while (b < e && (s[b] == ' ' || s[b] == '\t' || s[b] == '\r')) ++b;
  while (e > b && (s[e - 1] == ' ' || s[e - 1] == '\t' || s[e - 1] == '\r')) --e;
  return s.substr(b, e - b);
}

FormalDoc doc_above(const std::vector<std::string>& lines, int line) {
  FormalDoc d;
  if (line <= 1 || (size_t)(line - 1) > lines.size()) return d;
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
  size_t sep = block.size();
  for (size_t k = 0; k < block.size(); ++k)
    if (trim_ws(block[k]) == "===") { sep = k; break; }
  for (size_t k = 0; k < sep; ++k) {
    if (k) d.summary += "\n";
    d.summary += block[k];
  }
  while (!d.summary.empty() && (d.summary.back() == '\n' || d.summary.back() == '\r'))
    d.summary.pop_back();
  if (sep == block.size()) return d;
  for (size_t k = sep + 1; k < block.size(); ++k) {
    std::string t = trim_ws(block[k]);
    size_t dash = t.find(" --");
    if (dash == std::string::npos) continue;
    std::string left = trim_ws(t.substr(0, dash));
    std::string desc = trim_ws(t.substr(dash + 3));
    if (left.rfind("return:", 0) == 0) {
      d.returns_doc = desc;
    } else if (!left.empty() && left[0] == '\'') {
      d.type_params.emplace_back(left.substr(1), desc);
    } else {
      size_t c = left.find(':');
      if (c != std::string::npos)
        d.param_docs[trim_ws(left.substr(0, c))] = desc;
    }
  }
  return d;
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
  auto doc_fields = [](pkg::Json& e, const FormalDoc& fd) {
    e.set("summary", pkg::Json::string(fd.summary));
    e.set("returns_doc", pkg::Json::string(fd.returns_doc));
    pkg::Json tps = pkg::Json::array();
    for (const auto& tp : fd.type_params) {
      pkg::Json o = pkg::Json::object();
      o.set("name", pkg::Json::string(tp.first));
      o.set("doc", pkg::Json::string(tp.second));
      tps.push(o);
    }
    e.set("type_params", tps);
  };
  auto def_json = [&](const Definition& def, const FormalDoc& fd) {
    pkg::Json o = pkg::Json::object();
    o.set("line", pkg::Json::integer((int64_t)def.line));
    pkg::Json params = pkg::Json::array();
    for (size_t i = 0; i < def.params.size(); ++i) {
      pkg::Json p = pkg::Json::object();
      p.set("name", pkg::Json::string(def.params[i]));
      p.set("type", pkg::Json::string(i < def.param_types.size() ? def.param_types[i] : ""));
      const bool has_default = i < def.param_defaults.size() && def.param_defaults[i] != nullptr;
      p.set("default", pkg::Json::boolean(has_default));
      auto di = fd.param_docs.find(def.params[i]);
      p.set("doc", pkg::Json::string(di == fd.param_docs.end() ? "" : di->second));
      params.push(p);
    }
    o.set("params", params);
    o.set("vararg", pkg::Json::string(def.vararg));
    o.set("kwarg", pkg::Json::string(def.kwarg));
    o.set("returns", pkg::Json::string(def.return_type));
    doc_fields(o, fd);
    return o;
  };
  pkg::Json arr = pkg::Json::array();
  for (size_t k = 0; k < prog.exports.size(); ++k) {
    const std::string& name = prog.exports[k];
    pkg::Json e = pkg::Json::object();
    e.set("name", pkg::Json::string(name));

    std::vector<const Definition*> defs;
    for (size_t d = 0; d < prog.defs.size(); ++d)
      if (prog.defs[d].name == name) defs.push_back(&prog.defs[d]);
    const Definition* def = defs.empty() ? nullptr : defs.back();
    if (def) {
      e.set("kind", pkg::Json::string(def->is_fn ? "fn" : "value"));
      FormalDoc fd = doc_above(lines, def->line);
      e.set("line", pkg::Json::integer((int64_t)def->line));
      pkg::Json params = pkg::Json::array();
      for (size_t i = 0; i < def->params.size(); ++i) {
        pkg::Json p = pkg::Json::object();
        p.set("name", pkg::Json::string(def->params[i]));
        p.set("type", pkg::Json::string(i < def->param_types.size() ? def->param_types[i] : ""));
        const bool has_default = i < def->param_defaults.size() && def->param_defaults[i] != nullptr;
        p.set("default", pkg::Json::boolean(has_default));
        auto di = fd.param_docs.find(def->params[i]);
        p.set("doc", pkg::Json::string(di == fd.param_docs.end() ? "" : di->second));
        params.push(p);
      }
      e.set("params", params);
      e.set("vararg", pkg::Json::string(def->vararg));
      e.set("kwarg", pkg::Json::string(def->kwarg));
      e.set("returns", pkg::Json::string(def->return_type));
      doc_fields(e, fd);
      if (defs.size() > 1) {
        pkg::Json ov = pkg::Json::array();
        for (const Definition* d : defs) {
          FormalDoc ofd = doc_above(lines, d->line);
          ov.push(def_json(*d, ofd));
        }
        e.set("overloads", ov);
      }
    } else {
      const TypeDef* td = nullptr;
      bool is_type = false, is_ctor = false;
      for (size_t t = 0; t < prog.types.size(); ++t) {
        if (prog.types[t].name == name) { is_type = true; td = &prog.types[t]; }
        if (!prog.types[t].is_record) {
          for (size_t v = 0; v < prog.types[t].variants.size(); ++v)
            if (prog.types[t].variants[v] == name) is_ctor = true;
        }
      }
      e.set("kind", pkg::Json::string(is_type ? "type"
                                             : (is_ctor ? "value" : "unknown")));
      if (td) {
        int tline = 0;
        for (size_t i = 0; i < lines.size(); ++i) {
          std::string t = lines[i];
          size_t b = 0;
          while (b < t.size() && (t[b] == ' ' || t[b] == '\t')) ++b;
          if (t.compare(b, 5, "type ") != 0) continue;
          size_t j = b + 5;
          while (j < t.size() && (t[j] == ' ' || t[j] == '\t')) ++j;
          if (t.compare(j, td->name.size(), td->name) == 0 &&
              (j + td->name.size() == t.size() ||
               !(std::isalnum((unsigned char)t[j + td->name.size()]) ||
                 t[j + td->name.size()] == '_'))) {
            tline = (int)i + 1;
            break;
          }
        }
        FormalDoc fd = doc_above(lines, tline);
        e.set("line", pkg::Json::integer((int64_t)tline));
        doc_fields(e, fd);
      }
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
