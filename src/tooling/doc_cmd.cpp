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
#include <set>
#include <cstdlib>
#include <cstring>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <signal.h>
#include <sys/socket.h>
#include <unistd.h>
#define closesocket close
#endif

#include "ast.h"
#include "diag.h"
#include "lexer.h"
#include "loader.h"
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

// 定义上面紧挨着的注释块。`# ====================` 之前是摘要，之后是形式化说明:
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
    if (trim_ws(block[k]) == "====================") { sep = k; break; }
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
        if (tline > 0 && (size_t)tline <= lines.size())
          e.set("signature", pkg::Json::string(trim_ws(lines[(size_t)tline - 1])));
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

static const char* const kDocHtmlHead = R"HTML(<!doctype html>
<html lang="zh-CN"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Vela Library Reference</title>
<style>
:root{--bg:#f6f8fb;--panel:#fff;--ink:#182230;--muted:#657386;--line:#dfe6ef;--brand:#2457d6;--brand-soft:#eaf0ff;--code:#f3f6fa;--ok:#18794e}
*{box-sizing:border-box}body{margin:0;background:var(--bg);color:var(--ink);font:15px/1.65 system-ui,-apple-system,"Segoe UI","Microsoft YaHei",sans-serif}
a{color:var(--brand);text-decoration:none}a:hover{text-decoration:underline}
header.top{height:58px;display:flex;align-items:center;gap:18px;padding:0 24px;background:var(--panel);border-bottom:1px solid var(--line);position:sticky;top:0;z-index:5}
.brand{font-weight:750;font-size:18px;color:var(--ink);letter-spacing:-.2px}.brand span{color:var(--brand)}.top .sub{color:var(--muted);font-size:13px;flex:1}
.search{width:min(340px,35vw);padding:8px 12px;border:1px solid var(--line);border-radius:8px;background:var(--bg);font:inherit;outline:none}.search:focus{border-color:var(--brand);background:#fff}
.layout{display:grid;grid-template-columns:270px minmax(0,1fr);min-height:calc(100vh - 58px)}
aside{background:var(--panel);border-right:1px solid var(--line);padding:20px 12px 40px;position:sticky;top:58px;height:calc(100vh - 58px);overflow:auto}
.side-title{padding:0 12px 8px;font-size:11px;font-weight:750;letter-spacing:.09em;color:var(--muted);text-transform:uppercase}
.group-block{margin-bottom:5px}.group-head{display:flex;align-items:center;gap:6px;width:100%;padding:8px 12px 4px;border:0;background:none;color:var(--muted);font:inherit;font-size:11px;font-weight:750;letter-spacing:.08em;text-transform:uppercase;cursor:pointer;text-align:left}.group-head:hover{color:var(--ink)}.group-head .caret{display:inline-block;width:10px;font-size:10px;color:var(--muted)}.group-head.collapsed .caret{transform:rotate(-90deg)}.group-items.collapsed{display:none}
.nav-item{display:flex;justify-content:space-between;align-items:center;padding:7px 12px;margin:2px 0;border-radius:7px;color:var(--ink);font-size:14px}.nav-item:hover{background:var(--bg);text-decoration:none}.nav-item.active{background:var(--brand-soft);color:var(--brand);font-weight:650}.count{font-size:11px;color:var(--muted);background:var(--bg);border-radius:9px;padding:1px 7px}.active .count{background:#d8e4ff;color:var(--brand)}
main{padding:34px clamp(22px,5vw,72px) 80px;max-width:1280px;width:100%}
.hero{margin:0 0 26px}.eyebrow{font-size:12px;letter-spacing:.08em;font-weight:750;color:var(--brand);text-transform:uppercase}.hero h1{font-size:34px;line-height:1.2;margin:7px 0 8px;letter-spacing:-.6px}.hero p{color:var(--muted);margin:0;max-width:780px}.meta{display:flex;gap:8px;flex-wrap:wrap;margin-top:14px}.pill{display:inline-flex;align-items:center;gap:5px;font-size:12px;border:1px solid var(--line);background:#fff;border-radius:999px;padding:3px 10px;color:var(--muted)}
.group{margin-top:32px}.group h2{font-size:16px;margin:0 0 12px;padding-bottom:9px;border-bottom:1px solid var(--line);letter-spacing:.01em}
.card{background:var(--panel);border:1px solid var(--line);border-radius:11px;padding:20px 22px;margin:12px 0;box-shadow:0 1px 2px rgba(16,24,40,.03)}
.card h3{margin:0 0 8px;font-size:17px}.card h4{margin:18px 0 4px;font-size:14px;color:var(--muted)}
.sig{font:13px/1.55 ui-monospace,SFMono-Regular,Consolas,"Liberation Mono",monospace;background:var(--code);border:1px solid var(--line);border-radius:7px;padding:9px 12px;overflow:auto;white-space:pre-wrap;word-break:break-word}
.summary{margin:12px 0;color:#2d3b4e}.doc-table{width:100%;border-collapse:collapse;margin:10px 0 0;font-size:14px}.doc-table td{padding:8px 10px;border-top:1px solid var(--line);vertical-align:top}.doc-table td:first-child{width:190px;font-family:ui-monospace,Consolas,monospace;color:var(--ink);overflow-wrap:anywhere}.doc-table td:last-child{color:#405067}.label{display:inline-block;font-size:11px;font-weight:700;border-radius:5px;padding:2px 7px;margin-right:8px;color:var(--brand);background:var(--brand-soft)}
.card.highlight{outline:2px solid var(--brand);outline-offset:2px}.badge{font-size:11px;border-radius:5px;padding:2px 7px;background:var(--code);color:var(--muted);margin-left:8px;font-weight:500}.empty{color:var(--muted);padding:20px 0}.error{background:#fff1f1;border:1px solid #f2c7c7;color:#9b2c2c;border-radius:8px;padding:12px 16px;margin-bottom:16px}.overload{border-top:1px dashed var(--line);margin-top:14px;padding-top:14px}.muted{color:var(--muted)}
footer{padding:24px 0;color:var(--muted);font-size:12px;margin-top:40px;border-top:1px solid var(--line)}
@media(max-width:800px){.layout{grid-template-columns:1fr}aside{position:static;height:auto;border-right:0;border-bottom:1px solid var(--line);display:flex;overflow-x:auto;gap:4px;padding:10px}.side-title{display:none}.nav-item{white-space:nowrap}.top .sub{display:none}.search{width:min(220px,45vw)}main{padding:24px 16px}}
</style></head><body>
<header class="top"><a class="brand" href="#/core"><span>Vela</span> Library Reference</a><span class="sub">Generated from the formal documentation comments</span><input id="search" class="search" placeholder="Search modules, functions, types..."></header>
<div class="layout"><aside><div class="side-title">Modules</div><nav id="nav"></nav></aside><main id="main"></main></div>
<script>window.__VELA_DOCS__ = )HTML";

static const char* const kDocHtmlScript = R"HTML(;
(function(){
const palette=['#2457d6','#0f766e','#b45309','#7e22ce','#be123c','#0369a1'];
const esc=s=>String(s==null?'':s).replace(/[&<>"']/g,c=>({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[c]));
const modules=window.__VELA_DOCS__.modules||[];
const errors=window.__VELA_DOCS__.errors||[];
let current=null;
function fmtSig(name,d){
  let ps=(d.params||[]).map(p=>p.name+(p.type?': '+p.type:'')+(p.default?' = ...':'')).join(', ');
  if(d.vararg) ps+=(ps?', ':'')+'*'+d.vararg;
  if(d.kwarg) ps+=(ps?', ':'')+'...'+d.kwarg;
  let s=name+'('+ps+')'+(d.returns?' -> '+d.returns:'');
  return s;
}
function cardForDef(name,d,isOverload){
  const tps=(d.type_params||[]).filter(t=>t.doc).map(t=>`<tr><td>'${esc(t.name)}</td><td>${esc(t.doc)}</td></tr>`).join('');
  const ps=(d.params||[]).filter(p=>p.doc).map(p=>`<tr><td>${esc(p.name)}${p.type?' <span class="muted">'+esc(p.type)+'</span>':''}</td><td>${esc(p.doc)}</td></tr>`).join('');
  const ret=d.returns_doc?`<tr><td>return${d.returns?' <span class="muted">'+esc(d.returns)+'</span>':''}</td><td>${esc(d.returns_doc)}</td></tr>`:'';
  const table=tps||ps||ret?`<table class="doc-table">${tps}${ps}${ret}</table>`:'';
  return `${isOverload?'<div class="overload">':''}${isOverload?`<div class="sig">${esc(fmtSig(name,d))}</div>`:''}${d.summary?`<p class="summary">${esc(d.summary)}</p>`:''}${table}${isOverload?'</div>':''}`;
}
function renderModule(mod){
  current=mod;
  document.querySelectorAll('.nav-item').forEach(a=>a.classList.toggle('active',a.dataset.key===mod.key));
  const ex=mod.exports||[];
  const types=ex.filter(e=>e.kind==='type');
  const fns=ex.filter(e=>e.kind==='fn');
  const seen=new Set();
  const uniq=[];
  for(const e of ex){if(e.kind==='fn'&&!seen.has(e.name)){seen.add(e.name);uniq.push(e)}}
  const vals=ex.filter(e=>e.kind==='value'&&e.line);
  let h=`<section class="hero"><div class="eyebrow">${esc(mod.group||'library')}</div><h1>${esc(mod.module)}</h1><p>${esc(mod.file||'')}</p><div class="meta"><span class="pill">${types.length} types</span><span class="pill">${uniq.length} functions</span><span class="pill">${vals.length} values</span></div></section>`;
  if(types.length){h+=`<section class="group"><h2>Types</h2>`;for(const e of types){
    const tps=(e.type_params||[]).filter(t=>t.doc).map(t=>`<tr><td>'${esc(t.name)}</td><td>${esc(t.doc)}</td></tr>`).join('');
    h+=`<article class="card" id="entry-${esc(e.name)}"><h3>${esc(e.name)} <span class="badge">type</span></h3><div class="sig">${esc(e.signature||('type '+e.name))}</div>${e.summary?`<p class="summary">${esc(e.summary)}</p>`:''}${tps?`<table class="doc-table">${tps}</table>`:''}</article>`;
  }h+=`</section>`;}
  if(uniq.length){h+=`<section class="group"><h2>Functions</h2>`;for(const e of uniq){
    h+=`<article class="card" id="entry-${esc(e.name)}"><h3>${esc(e.name)} <span class="badge">function</span></h3>`;
    const ovs=(e.overloads&&e.overloads.length>1)?e.overloads:[e];
    for(const d of ovs){
      h+=`<div class="sig">${esc(fmtSig(e.name,d))}</div>`;
      h+=cardForDef(e.name,d,false);
    }
    h+=`</article>`;
  }h+=`</section>`;}
  if(vals.length){h+=`<section class="group"><h2>Values</h2>`;for(const e of vals){h+=`<article class="card" id="entry-${esc(e.name)}"><h3>${esc(e.name)} <span class="badge">value</span></h3>${e.summary?`<p class="summary">${esc(e.summary)}</p>`:''}</article>`;}h+=`</section>`;}
  if(!types.length&&!uniq.length&&!vals.length) h+=`<p class="empty">No documented exports.</p>`;
  h+=`<footer>vela doc &middot; ${esc(mod.file||'')} &middot; edit the formal comments in the source and restart the server</footer>`;
  document.getElementById('main').innerHTML=h;
}
const collapsedGroups=new Set();
function renderNav(filter){
  const nav=document.getElementById('nav');nav.innerHTML='';
  const f=(filter||'').trim().toLowerCase();
  const groups=new Map();
  for(const m of modules){
    const groupName=m.group||'library';
    if(f && !(groupName+'/'+m.module).toLowerCase().includes(f) && !groupName.toLowerCase().includes(f) && !(m.exports||[]).some(e=>e.name.toLowerCase().includes(f))) continue;
    if(!groups.has(groupName)) groups.set(groupName,[]);
    groups.get(groupName).push(m);
  }
  const names=Array.from(groups.keys()).sort((a,b)=>{
    if(a==='std') return -1; if(b==='std') return 1; return a.localeCompare(b);
  });
  for(const groupName of names){
    const block=document.createElement('div');block.className='group-block';
    const collapsed=collapsedGroups.has(groupName)&&!f;
    const btn=document.createElement('button');btn.type='button';btn.className='group-head'+(collapsed?' collapsed':'');
    btn.innerHTML=`<span class="caret">▾</span><span>${esc(groupName)}</span>`;
    const items=document.createElement('div');items.className='group-items'+(collapsed?' collapsed':'');
    btn.onclick=()=>{if(collapsedGroups.has(groupName))collapsedGroups.delete(groupName);else collapsedGroups.add(groupName);const c=collapsedGroups.has(groupName);btn.classList.toggle('collapsed',c);items.classList.toggle('collapsed',c);};
    for(const m of groups.get(groupName)){
      const a=document.createElement('a');a.className='nav-item';a.href='#/'+encodeURIComponent(m.key||m.module);a.dataset.key=m.key||m.module;
      const cnt=uniqueExports(m).length;
      a.innerHTML=`<span>${esc(m.module)}</span><span class="count">${cnt}</span>`;
      a.onclick=ev=>{ev.preventDefault();const si=document.getElementById('search');if(si&&si.value){si.value='';renderNav('');}location.hash='#/'+encodeURIComponent(m.key||m.module);};
      items.appendChild(a);
    }
    block.appendChild(btn);block.appendChild(items);nav.appendChild(block);
  }
  if(!nav.children.length) nav.innerHTML='<p class="empty" style="padding:10px 12px">No matches</p>';
}
function hashParts(){
  const raw=(location.hash||'').replace(/^#\/?/,'');
  if(!raw) return [];
  return raw.split('/').map(x=>{try{return decodeURIComponent(x)}catch(e){return x}});
}
function uniqueExports(m){
  const out=[],seen=new Set();
  for(const e of (m.exports||[])){
    if(e.kind!=='fn'&&e.kind!=='type'&&e.kind!=='value') continue;
    if(seen.has(e.name)) continue;
    seen.add(e.name); out.push(e);
  }
  return out;
}
function pickModule(parts){
  const want=(parts&&parts[0])||'';
  return modules.find(m=>(m.key||m.module)===want)||modules.find(m=>m.module===want)||modules.find(m=>m.group==='std'&&m.module==='core')||modules.find(m=>m.module==='core')||modules.find(m=>uniqueExports(m).length>0)||modules[0];
}
function renderSearch(q){
  const f=(q||'').trim().toLowerCase();
  if(!f){ show(); return; }
  const res=[];
  for(const m of modules){
    const modMatch=((m.group||'')+'/'+m.module).toLowerCase().includes(f);
    for(const e of uniqueExports(m)){
      const texts=[e.name,e.summary,e.returns_doc];
      const defs=(e.overloads&&e.overloads.length>1)?e.overloads:[e];
      for(const d of defs){
        texts.push(d.summary,d.returns_doc);
        for(const p of (d.params||[])) texts.push(p.name,p.type,p.doc);
        for(const tp of (d.type_params||[])) texts.push(tp.name,tp.doc);
      }
      if(modMatch||texts.some(t=>(t||'').toLowerCase().includes(f))) res.push({m,e});
    }
  }
  const main=document.getElementById('main');
  let h=`<section class="hero"><div class="eyebrow">Search</div><h1>Search results</h1><p>${res.length} match(es) for “${esc(q.trim())}”</p></section>`;
  if(!res.length) h+=`<p class="empty">No matching modules or exports.</p>`;
  for(const item of res){
    const m=item.m,e=item.e;
    h+=`<article class="card"><h3><a href="#/${encodeURIComponent(m.key||m.module)}/${encodeURIComponent(e.name)}">${esc(e.name)}</a> <span class="badge">${esc((m.group||'')+'/'+m.module)}</span><span class="badge">${esc(e.kind)}</span></h3>${e.summary?`<p class="summary">${esc(e.summary)}</p>`:''}</article>`;
  }
  main.innerHTML=h;
}
function show(){
  const parts=hashParts();
  const m=pickModule(parts);
  if(m) renderModule(m); else document.getElementById('main').innerHTML='<p class="empty">No modules found.</p>';
  document.querySelectorAll('.nav-item').forEach(a=>a.classList.toggle('active',a.dataset.key===(m&&(m.key||m.module))));
  if(m&&parts.length>1){
    const el=document.getElementById('entry-'+parts[1]);
    if(el){el.classList.add('highlight'); if(el.scrollIntoView) el.scrollIntoView({block:'start'});}
  }
}
const searchInput=document.getElementById('search');
searchInput.addEventListener('input',ev=>{renderNav(ev.target.value);renderSearch(ev.target.value);});
window.addEventListener('hashchange',show);
renderNav('');show();
})();
</script></body></html>
)HTML";

static void open_browser(const std::string& url) {
#ifdef _WIN32
  std::string cmd = "start \"\" \"" + url + "\" >nul 2>&1";
  std::system(cmd.c_str());
#else
#ifdef __APPLE__
  std::string cmd = "open '" + url + "' >/dev/null 2>&1 &";
#else
  std::string cmd = "xdg-open '" + url + "' >/dev/null 2>&1 &";
#endif
  std::system(cmd.c_str());
#endif
}

static std::string html_escape_json_for_script(std::string s) {
  // Prevent a literal </script> inside a comment/string from closing the tag.
  size_t p = 0;
  while ((p = s.find("</", p)) != std::string::npos) {
    s.replace(p, 2, "<\\/");
    p += 3;
  }
  return s;
}

static bool g_open_browser = true;

static int serve_docs(const std::string& html, const std::string& data_json) {
#ifdef _WIN32
  WSADATA wsa;
  if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
    std::cerr << "vela: cannot initialize winsock\n";
    return 1;
  }
  SOCKET ls = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  if (ls == INVALID_SOCKET) { std::cerr << "vela: cannot create socket\n"; return 1; }
#else
  signal(SIGPIPE, SIG_IGN);
  int ls = socket(AF_INET, SOCK_STREAM, 0);
  if (ls < 0) { std::cerr << "vela: cannot create socket\n"; return 1; }
#endif
  sockaddr_in addr;
  std::memset(&addr, 0, sizeof(addr));
  addr.sin_family = AF_INET;
  addr.sin_port = 0;
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  if (bind(ls, (sockaddr*)&addr, sizeof(addr)) != 0) {
    std::cerr << "vela: cannot bind local documentation server\n";
    return 1;
  }
  socklen_t alen = sizeof(addr);
  if (getsockname(ls, (sockaddr*)&addr, &alen) != 0) {
    std::cerr << "vela: cannot determine server port\n";
    return 1;
  }
  if (listen(ls, 16) != 0) { std::cerr << "vela: cannot listen on documentation server\n"; return 1; }
  const int port = ntohs(addr.sin_port);
  const std::string url = "http://127.0.0.1:" + std::to_string(port) + "/";
  std::cout << "Vela docs: " << url << "\n" << std::flush;
  if (g_open_browser) open_browser(url);

  for (;;) {
#ifdef _WIN32
    SOCKET cs = accept(ls, nullptr, nullptr);
    if (cs == INVALID_SOCKET) continue;
#else
    int cs = accept(ls, nullptr, nullptr);
    if (cs < 0) continue;
#endif
    // Browsers open speculative connections without sending a request yet.
    // Do not let an idle preconnect block the single accept loop forever.
#ifdef _WIN32
    DWORD rcv_timeout = 200;
    setsockopt(cs, SOL_SOCKET, SO_RCVTIMEO, (const char*)&rcv_timeout, sizeof(rcv_timeout));
#else
    struct timeval rcv_timeout;
    rcv_timeout.tv_sec = 0;
    rcv_timeout.tv_usec = 200000;
    setsockopt(cs, SOL_SOCKET, SO_RCVTIMEO, &rcv_timeout, sizeof(rcv_timeout));
#endif
    std::string req;
    bool got_request = false;
    for (;;) {
      char buf[16384];
      int n = recv(cs, buf, sizeof(buf), 0);
      if (n <= 0) break;
      req.append(buf, (size_t)n);
      if (req.find("\r\n\r\n") != std::string::npos || req.size() > 65536) {
        got_request = true;
        break;
      }
    }
    if (!got_request || req.empty()) { closesocket(cs); continue; }
    std::string target = "/";
    size_t sp = req.find(' ');
    if (sp != std::string::npos) {
      size_t sp2 = req.find(' ', sp + 1);
      target = req.substr(sp + 1, sp2 == std::string::npos ? std::string::npos : sp2 - sp - 1);
    }
    const std::string* body = nullptr;
    std::string status = "200 OK";
    std::string ctype = "text/html; charset=utf-8";
    if (target == "/" || target == "/index.html") body = &html;
    else if (target == "/data.json") { body = &data_json; ctype = "application/json; charset=utf-8"; }
    else if (target == "/favicon.ico") { status = "204 No Content"; }
    else { status = "404 Not Found"; ctype = "text/plain; charset=utf-8"; }
    std::string resp = "HTTP/1.1 " + status + "\r\nContent-Type: " + ctype +
                       "\r\nCache-Control: no-store\r\nConnection: close\r\n";
    if (body) resp += "Content-Length: " + std::to_string(body->size()) + "\r\n";
    else if (status.rfind("204", 0) == 0) resp += "Content-Length: 0\r\n";
    resp += "\r\n";
    if (body) resp += *body;
    else if (status.rfind("404", 0) == 0) resp += "Not found\n";
    size_t sent = 0;
    while (sent < resp.size()) {
      int w = send(cs, resp.data() + sent, (int)(resp.size() - sent), 0);
      if (w <= 0) break;
      sent += (size_t)w;
    }
    closesocket(cs);
  }
  return 0;
}

struct DocInput {
  std::string file;
  std::string group;
  std::string module;
};

std::string manifest_name_or(const fs::path& dir) {
  const fs::path mp = dir / "vela.json";
  std::error_code ec;
  if (fs::is_regular_file(mp, ec) && !ec) {
    try {
      std::ifstream in(mp.string().c_str());
      std::ostringstream ss;
      ss << in.rdbuf();
      pkg::Json j = pkg::Json::parse(ss.str(), mp.string());
      const pkg::Json* n = j.find("name");
      if (n && n->is_str() && !n->as_str().empty()) return n->as_str();
    } catch (...) {}
  }
  return dir.filename().generic_string();
}

bool path_under(const fs::path& p, const fs::path& root) {
  std::error_code ec;
  fs::path a = fs::weakly_canonical(p, ec);
  if (ec) a = p;
  fs::path b = fs::weakly_canonical(root, ec);
  if (ec) b = root;
  auto ai = a.begin(), bi = b.begin();
  for (; bi != b.end(); ++bi, ++ai) {
    if (ai == a.end() || *ai != *bi) return false;
  }
  return true;
}

void add_doc_dir(const fs::path& dir, const std::string& group, const fs::path& root,
                 std::vector<DocInput>& out) {
  std::vector<std::string> found;
  collect_vela(dir.string(), found);
  for (const std::string& f : found) {
    std::error_code ec;
    std::string rel = fs::relative(fs::path(f), root, ec).generic_string();
    if (ec || rel.empty() || rel.rfind("..", 0) == 0) rel = fs::path(f).filename().generic_string();
    if (rel.size() >= 5 && rel.compare(rel.size() - 5, 5, ".vela") == 0)
      rel.resize(rel.size() - 5);
    out.push_back({f, group, rel});
  }
}

void scan_installed_packages(const fs::path& mod_dir, std::vector<DocInput>& out) {
  std::error_code ec;
  if (!fs::is_directory(mod_dir, ec) || ec) return;
  std::vector<fs::path> pkg_dirs;
  fs::recursive_directory_iterator it(mod_dir, fs::directory_options::skip_permission_denied, ec);
  fs::recursive_directory_iterator end;
  for (; !ec && it != end; it.increment(ec)) {
    if (it->path().filename() == "vela.json" && fs::is_regular_file(it->path(), ec)) {
      pkg_dirs.push_back(it->path().parent_path());
      it.disable_recursion_pending();
    }
  }
  std::sort(pkg_dirs.begin(), pkg_dirs.end());
  for (const auto& d : pkg_dirs) {
    add_doc_dir(d, manifest_name_or(d), d, out);
  }
}

int cmd_doc(int argc, char** argv) {
  bool json = false, no_open = false, text = false;
  std::vector<std::string> paths;
  for (int i = 2; i < argc; ++i) {
    const std::string a = argv[i];
    if (a == "--json") json = true;
    else if (a == "--no-open") no_open = true;
    else if (a == "--text") text = true;
    else if (a.size() > 1 && a[0] == '-') return pkg::pkg_usage("unknown option for `doc`: " + a);
    else paths.push_back(a);
  }
  (void)no_open;
  std::vector<DocInput> inputs;
  std::error_code ec;
  const std::string std_lib = stdlib_dir();
  const fs::path std_root = std_lib.empty() ? fs::path() : (fs::path(std_lib) / "std");
  if (paths.empty()) {
    if (!std_lib.empty() && fs::is_directory(std_root, ec) && !ec)
      add_doc_dir(std_root, "std", std_root, inputs);
    // Find the nearest project manifest from the current directory.
    fs::path cur = fs::current_path(ec);
    fs::path project;
    for (fs::path d = cur; !d.empty(); d = d.parent_path()) {
      if (fs::is_regular_file(d / "vela.json", ec) && !ec) { project = d; break; }
      if (d == d.parent_path()) break;
    }
    if (!project.empty()) {
      add_doc_dir(project, manifest_name_or(project), project, inputs);
      scan_installed_packages(project / "vela_modules", inputs);
    }
    if (inputs.empty()) paths.push_back(".");
  }
  for (size_t i = 0; i < paths.size(); ++i) {
    const fs::path p(paths[i]);
    if (!fs::exists(p, ec) || ec) {
      std::cerr << "vela: no such file or directory: " << paths[i] << "\n";
      return 1;
    }
    fs::path dir = fs::is_directory(p, ec) && !ec ? p : p.parent_path();
    std::string group = "local";
    fs::path root = dir;
    if (!std_lib.empty() && path_under(dir, std_root)) {
      group = "std";
      root = std_root;
    } else {
      for (fs::path d = dir; !d.empty(); d = d.parent_path()) {
        if (fs::is_regular_file(d / "vela.json", ec) && !ec) {
          group = manifest_name_or(d);
          root = d;
          break;
        }
        if (d == d.parent_path()) break;
      }
    }
    if (fs::is_directory(p, ec) && !ec) add_doc_dir(p, group, root, inputs);
    else {
      std::string rel = fs::relative(p, root, ec).generic_string();
      if (ec || rel.empty() || rel.rfind("..", 0) == 0) rel = p.filename().generic_string();
      if (rel.size() >= 5 && rel.compare(rel.size() - 5, 5, ".vela") == 0) rel.resize(rel.size() - 5);
      inputs.push_back({p.generic_string(), group, rel});
    }
  }
  // De-duplicate (file, group) pairs.
  {
    std::vector<DocInput> uniq;
    std::set<std::string> seen;
    for (const auto& in : inputs) {
      std::error_code c;
      std::string k = in.group + "|" + fs::weakly_canonical(in.file, c).generic_string();
      if (seen.insert(k).second) uniq.push_back(in);
    }
    inputs.swap(uniq);
  }
  pkg::Json root_json = pkg::Json::object();
  pkg::Json modules = pkg::Json::array();
  pkg::Json errors = pkg::Json::array();
  bool any_err = false;
  for (size_t i = 0; i < inputs.size(); ++i) {
    const std::string& file_path = inputs[i].file;
    pkg::Json mod; std::string why, kind;
    if (!build_module(file_path, &mod, &why, &kind)) {
      any_err = true;
      pkg::Json e = pkg::Json::object();
      e.set("file", pkg::Json::string(display_path(file_path)));
      e.set("group", pkg::Json::string(inputs[i].group));
      e.set("module", pkg::Json::string(inputs[i].module));
      e.set("kind", pkg::Json::string(kind));
      e.set("message", pkg::Json::string(why));
      errors.push(e);
      if (text) {
        if (kind == "syntax") diag_from_message(why, "syntax");
        else std::cerr << "vela: " << why << ": " << file_path << "\n";
      } else if (!json) std::cerr << "vela: " << why << ": " << file_path << "\n";
      continue;
    }
    if (text) {
      std::string file = mod.find("file") ? mod.find("file")->as_str() : file_path;
      std::cout << file << "\n";
      const pkg::Json* ex = mod.find("exports");
      if (ex) for (size_t k = 0; k < ex->items().size(); ++k) {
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
          if (e.find("returns") && !e.find("returns")->as_str().empty()) sig += " -> " + e.find("returns")->as_str();
          std::cout << "  " << sig << "\n";
          const std::string sum = first_line(e.find("summary")->as_str());
          if (!sum.empty()) std::cout << "      " << sum << "\n";
        } else {
          std::cout << "  " << (kind == "type" ? "type " : kind == "value" ? "" : "? ") << name << "\n";
        }
      }
    }
    mod.set("group", pkg::Json::string(inputs[i].group));
    mod.set("module", pkg::Json::string(inputs[i].module));
    mod.set("key", pkg::Json::string(inputs[i].group + "/" + inputs[i].module));
    modules.push(mod);
  }
  root_json.set("modules", modules);
  root_json.set("errors", errors);
  if (json) { std::cout << root_json.dump(2) << "\n"; return any_err ? 1 : 0; }
  if (text) return any_err ? 1 : 0;
  const std::string data_json = html_escape_json_for_script(root_json.dump(-1));
  const std::string html = std::string(kDocHtmlHead) + data_json + std::string(kDocHtmlScript);
  // Print the address before opening the browser; `--no-open` is for tests
  // and headless use.
  const std::string config_hint = "";
  (void)config_hint;
  std::string url_holder;
  // serve_docs prints the URL after binding. Browser opening needs the URL, so
  // open it from a tiny helper thread-free callback: bind first inside server?
  // We pass the URL back through a global callback below.
  g_open_browser = !no_open;
  return serve_docs(html, root_json.dump(-1));
}

}  // namespace tooling
}  // namespace vela
