/**
 * \file tooling/fmt_cmd.cpp
 * \brief `vela fmt [PATH...] [--check] [--json]`: 空白卫生型格式化器 (v1)。
 *
 * 规则 (保守版, 只动空白, 不改结构、不改换行、不重排):
 *   1. 行尾空白 (空格 / 制表符) 去掉; 换行风格跟随文件原有的 (第一处换行是
 *      CRLF 就输出 CRLF, 否则 LF) —— 不替用户跨平台转换。
 *   2. 缩进原样保留 (几个空格、制表符都不动) —— 缩进承载块结构, v1 不重新算层级。
 *   3. 行内、字符串与注释之外的连续空白 (空格 / 制表符) 压成一个空格;
 *      但紧挨 `#` 注释之前的那段空白原样保留 (行内注释的列对齐不动)。
 *      字符串 ("..."、b"..."、f"...") 与 `#` 之后的注释内容原样保留。
 *   4. 含 f-string 的行不做第 3 条 (其余照做): 插值的 {} 里可以再嵌引号, 逐行
 *      扫描器不猜这种嵌套, 整行行内空白原样保留。
 *   5. 连续的空行压成一行; 文件开头、结尾的空行去掉。
 *   6. 非空文件以且仅以一个换行结尾; 空白文件归一成空文件。
 *
 * 不动的东西: 不增删任何 token, 不在二元运算符/逗号两侧加空格, 不把单行拆多行
 * 或反之, 不碰注释文字 (除非行尾空白)、不碰字符串内容、不重排 import/export。
 * 因此格式化前后的 token 流相同, 程序行为不变; 且规则都是幂等的 (再跑一遍不变)。
 *
 * 用法:
 *   vela fmt [PATH...]          就地改写; 默认范围是包根 (包外为当前目录) 递归 *.vela,
 *                               跳过 vela_modules / .vela-env / build / .git / node_modules
 *   vela fmt --check [PATH...]  不写文件; 需要改的文件打 `would reformat <path>`,
 *                               有需要改的退出 1, 全干净退出 0
 *   --json                      只输出 {"files","changed","changed_files":[...]}
 *
 * 退出码: 0 成功 (--check 时=不需要改); 1 读不了文件或 --check 有文件需要改; 2 用法错误。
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

std::string display_path(const std::string& p) {
  std::error_code ec;
  const fs::path rel = fs::relative(fs::path(p), fs::current_path(), ec);
  if (ec || rel.empty()) return p;
  const std::string s = rel.generic_string();
  if (s.rfind("..", 0) == 0) return p;
  return s;
}

bool is_ident_char(char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
}

// 从 start 开始扫一行 (还没进字符串/注释): 行内是否有 f-string 的开头 f"。
// 和词法一致: f 紧贴双引号, 且 f 前面不是标识符字符 (否则那是标识符以 f 结尾
// 后面跟普通字符串, 比如 of"..." 这种写法不存在但别猜错)。
bool has_fstring(const std::string& line, size_t start) {
  bool in_str = false;
  for (size_t i = start; i < line.size(); ++i) {
    const char c = line[i];
    if (in_str) {
      if (c == '\\') { ++i; continue; }
      if (c == '"') in_str = false;
      continue;
    }
    if (c == '#') return false;
    if (c == '"') { in_str = true; continue; }
    if (c == 'f' && i + 1 < line.size() && line[i + 1] == '"' &&
        (i == start || !is_ident_char(line[i - 1])))
      return true;
  }
  return false;
}

void rstrip(std::string& s) {
  while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.pop_back();
}

// 一行 (已 rstrip) 的格式化。
std::string format_line(const std::string& line) {
  size_t i = 0;
  const size_t n = line.size();
  while (i < n && (line[i] == ' ' || line[i] == '\t')) ++i;
  const std::string indent = line.substr(0, i);
  if (i == n) return std::string();            // 空白行
  if (has_fstring(line, i)) return indent + line.substr(i);

  std::string out = indent;
  bool in_str = false;
  while (i < n) {
    const char c = line[i];
    if (in_str) {
      out += c;
      if (c == '\\' && i + 1 < n) { out += line[i + 1]; i += 2; continue; }
      if (c == '"') in_str = false;
      ++i;
      continue;
    }
    if (c == '"') { in_str = true; out += c; ++i; continue; }
    if (c == '#') { out += line.substr(i); break; }     // 注释原文照抄
    if (c == ' ' || c == '\t') {
      const size_t run_start = i;
      while (i < n && (line[i] == ' ' || line[i] == '\t')) ++i;
      if (i < n && line[i] == '#') {
        // 行内注释前的空白原样保留 —— 那通常是列对齐, 有自己的排版用途。
        out += line.substr(run_start, i - run_start);
      } else {
        out += ' ';
      }
      continue;
    }
    out += c;
    ++i;
  }
  return out;
}

std::string format_source(const std::string& src) {
  // 换行风格跟随文件原有: 第一处 '\n' 前面是 '\r' 就输出 CRLF, 否则 LF。
  // 不在这一层替用户跨平台转换 —— 这个仓库的 *.vela 在 .gitattributes 里
  // 固定 CRLF, 强行统一成 LF 会把几百个文件的工作区内容改掉。
  std::string eol = "\n";
  {
    const size_t nl = src.find('\n');
    if (nl != std::string::npos && nl > 0 && src[nl - 1] == '\r') eol = "\r\n";
  }

  std::vector<std::string> lines;
  std::string cur;
  for (size_t i = 0; i < src.size(); ++i) {
    if (src[i] == '\n') {
      lines.push_back(cur);
      cur.clear();
    } else {
      cur += src[i];
    }
  }
  if (!cur.empty()) lines.push_back(cur);

  std::vector<std::string> out;
  for (size_t k = 0; k < lines.size(); ++k) {
    std::string l = lines[k];
    rstrip(l);
    l = format_line(l);
    if (l.empty() && (out.empty() || out.back().empty())) continue;   // 开头 / 连续空行
    out.push_back(l);
  }
  while (!out.empty() && out.back().empty()) out.pop_back();

  std::string res;
  for (size_t k = 0; k < out.size(); ++k) {
    res += out[k];
    res += eol;
  }
  return res;   // 空文件 (或只有空白) 得到空串
}

}  // namespace

int cmd_fmt(int argc, char** argv) {
  bool check = false, json = false;
  std::vector<std::string> paths;
  for (int i = 2; i < argc; ++i) {
    const std::string a = argv[i];
    if (a == "--check") check = true;
    else if (a == "--json") json = true;
    else if (a.size() > 1 && a[0] == '-') return pkg::pkg_usage("unknown option for `fmt`: " + a);
    else paths.push_back(a);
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

  int changed = 0, io_err = 0;
  pkg::Json changed_arr = pkg::Json::array();
  for (size_t i = 0; i < files.size(); ++i) {
    std::ifstream in(files[i].c_str(), std::ios::binary);
    if (!in) {
      ++io_err;
      if (!json) std::cerr << "vela: cannot read " << files[i] << "\n";
      continue;
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    const std::string src = ss.str();
    const std::string dst = format_source(src);
    if (dst == src) continue;
    ++changed;
    const std::string disp = display_path(pkg::normalize(files[i]));
    changed_arr.push(pkg::Json::string(disp));
    if (!check) {
      // --json 只改输出形态, 不改变"写不写文件": 默认照样原地改写。
      std::ofstream out(files[i].c_str(), std::ios::binary | std::ios::trunc);
      out << dst;
      if (!out) {
        ++io_err;
        if (!json) std::cerr << "vela: cannot write " << files[i] << "\n";
        continue;
      }
    }
    if (json) continue;
    if (check) std::cout << "would reformat " << disp << "\n";
    else std::cout << "formatted " << disp << "\n";
  }

  if (json) {
    pkg::Json root = pkg::Json::object();
    root.set("files", pkg::Json::integer((int64_t)files.size()));
    root.set("changed", pkg::Json::integer((int64_t)changed));
    root.set("changed_files", changed_arr);
    std::cout << root.dump(2) << "\n";
  } else if (check) {
    if (changed == 0 && io_err == 0)
      std::cout << "ok: " << files.size() << " file(s) already formatted\n";
    else
      std::cout << files.size() << " file(s) checked, " << changed << " need formatting\n";
  } else {
    std::cout << files.size() << " file(s) checked, " << changed << " reformatted\n";
  }
  if (io_err) return 1;
  return (check && changed > 0) ? 1 : 0;
}

}  // namespace tooling
}  // namespace vela
