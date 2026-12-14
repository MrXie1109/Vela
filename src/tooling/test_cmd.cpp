/**
 * \file tooling/test_cmd.cpp
 * \brief `vela test`: 发现并运行测试。
 *
 * 约定 (不是新语法, 只是命名):
 *   - 测试文件是 *_test.vela, 默认在项目根的 tests/ 下递归找;
 *     显式给文件就查那个文件, 显式给目录就递归找目录里的 *_test.vela。
 *   - 文件当普通模块加载 (导入照跑, 顶层定义按顺序绑定, 不跑 main), 其中
 *     顶层定义里名字以 test_ 开头的**零参函数**就是用例, 按定义顺序执行。
 *   - 断言就是 assert (std.test 的 eq / approx / fail 等是它的包装)。一条用例
 *     失败 (运行时错误 / panic / assert) 被记成这条失败, 后面的照跑。
 *
 * 每个用例通过 bc_call_value 起一个新 VM 调用 —— 和内置回调用户函数走同一条
 * start_call 路径, 参数个数检查、Pending 解析、错误文案都不另写一份。
 *
 * 输出: 人读模式打到 stdout (通过/失败 + 耗时), 失败诊断走 stderr (和运行一个
 * 文件同一种格式)。--json 时 stdout 只留一份 JSON: 测试体自己的 stdout 在
 * 执行期间被改道到 stderr, 免得把 JSON 冲坏。
 *
 * 退出码: 0 全部通过; 1 有失败 / 没有测试可跑 / 套件加载失败; 2 用法错误。
 */
#include "tool_cmd.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <iostream>
#include <string>
#include <system_error>
#include <vector>

#if defined(_WIN32)
#include <io.h>
#else
#include <unistd.h>
#endif

#include "bc.h"
#include "diag.h"
#include "ioengine.h"
#include "pkg/error.h"
#include "pkg/fsutil.h"
#include "pkg/json.h"
#include "pkg/project.h"
#include "pkg_cmd.h"

namespace vela {
namespace tooling {
namespace {

namespace fs = std::filesystem;

bool ends_with(const std::string& s, const std::string& tail) {
  return s.size() >= tail.size() && s.compare(s.size() - tail.size(), tail.size(), tail) == 0;
}

void collect_tests(const std::string& dir, std::vector<std::string>& out) {
  std::vector<std::string> found;
  std::error_code ec;
  fs::recursive_directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec);
  fs::recursive_directory_iterator end;
  for (; !ec && it != end; it.increment(ec)) {
    std::error_code fec;
    if (!it->is_regular_file(fec) || fec) continue;
    const fs::path& p = it->path();
    if (p.extension() == ".vela" && ends_with(p.filename().string(), "_test.vela"))
      found.push_back(p.generic_string());
  }
  std::sort(found.begin(), found.end());
  out.insert(out.end(), found.begin(), found.end());
}

// --json 时测试体的 stdout 是噪声: 临时把 fd 1 指到 stderr。
// Vela 的 print/io.write 走 C stdout (fwrite), 所以先 rflush 再换 fd。
struct StdoutToStderr {
  int  saved = -1;
  bool active = false;
  void begin() {
    std::cout.flush();
    std::fflush(stdout);
#if defined(_WIN32)
    saved = _dup(1);
    if (saved >= 0) {
      _dup2(2, 1);
      active = true;
    }
#else
    saved = dup(1);
    if (saved >= 0) {
      dup2(2, 1);
      active = true;
    }
#endif
  }
  void end() {
    if (!active) return;
    std::fflush(stdout);
#if defined(_WIN32)
    _dup2(saved, 1);
    _close(saved);
#else
    dup2(saved, 1);
    close(saved);
#endif
    saved = -1;
    active = false;
  }
};

struct Failure {
  std::string file;
  int         line = 0;
  std::string kind;
  std::string message;
};

struct TestResult {
  std::string suite;
  std::string name;
  bool        ok = false;
  double      ms = 0.0;
  Failure     err;
};

pkg::Json failure_json(const Failure& f) {
  pkg::Json o = pkg::Json::object();
  o.set("file", pkg::Json::string(f.file));
  o.set("line", pkg::Json::integer((int64_t)f.line));
  o.set("col", pkg::Json::null());
  o.set("kind", pkg::Json::string(f.kind));
  o.set("message", pkg::Json::string(f.message));
  return o;
}

// 把一次异常变成 Failure。VelaError 的文字形如 "<file>:<line>: <msg>",
// 交给 bc_split_diag 拆位置 (type error 前缀也一并提出来)。
Failure failure_of(const std::exception& e, const std::string& suite, const std::string& kind_hint) {
  Failure f;
  const VelaError* ve = dynamic_cast<const VelaError*>(&e);
  if (ve) {
    BcDiag d = bc_split_diag(e.what(), kind_hint.empty() ? ve->kind : kind_hint);
    f.file = d.file;
    f.line = d.line;
    f.kind = d.kind;
    f.message = d.message;
  } else {
    f.file = suite;
    f.kind = "runtime";
    f.message = e.what();
  }
  return f;
}

std::string fmt_ms(double ms) {
  char buf[32];
  std::snprintf(buf, sizeof buf, "%.1f", ms);
  return std::string(buf) + " ms";
}

// 显示用路径: 在当前目录之下就写成相对路径 (tests/x_test.vela), 否则原样。
// 从项目子目录跑时相对路径带 ".." —— 也原样, 不为了好看换绝对路径。
std::string display_path(const std::string& p) {
  std::error_code ec;
  const fs::path rel = fs::relative(fs::path(p), fs::current_path(), ec);
  if (ec || rel.empty()) return p;
  const std::string s = rel.generic_string();
  if (s.rfind("..", 0) == 0) return p;
  return s;
}

}  // namespace

int cmd_test(int argc, char** argv) {
  bool json = false;
  bool list_only = false;
  std::string filter;
  std::vector<std::string> paths;
  for (int i = 2; i < argc; ++i) {
    const std::string a = argv[i];
    if (a == "--json") {
      json = true;
    } else if (a == "--list") {
      list_only = true;
    } else if (a == "-k") {
      if (i + 1 >= argc) return pkg::pkg_usage("`test -k` needs a substring");
      filter = argv[++i];
    } else if (a.size() > 1 && a[0] == '-') {
      return pkg::pkg_usage("unknown option for `test`: " + a);
    } else {
      paths.push_back(a);
    }
  }

  // ---------------- 发现测试文件 ----------------
  std::vector<std::string> raw;
  if (paths.empty()) {
    const std::string root = pkg::project_root_of(".");
    const std::string base = root.empty() ? std::string(".") : root;
    const std::string tests_dir = pkg::path_join(base, "tests");
    std::error_code ec;
    if (fs::is_directory(tests_dir, ec) && !ec) {
      collect_tests(tests_dir, raw);
    } else {
      // 没 tests/ 的小项目: 看根目录下一层的 *_test.vela。
      fs::directory_iterator it(base, ec), end;
      for (; !ec && it != end; it.increment(ec)) {
        std::error_code fec;
        if (!it->is_regular_file(fec) || fec) continue;
        const fs::path& p = it->path();
        if (p.extension() == ".vela" && ends_with(p.filename().string(), "_test.vela"))
          raw.push_back(p.generic_string());
      }
      std::sort(raw.begin(), raw.end());
    }
  } else {
    for (size_t i = 0; i < paths.size(); ++i) {
      std::error_code ec;
      if (fs::is_directory(paths[i], ec) && !ec)
        collect_tests(paths[i], raw);
      else if (fs::is_regular_file(paths[i], ec) && !ec)
        raw.push_back(paths[i]);
      else {
        std::cerr << "vela: no such file or directory: " << paths[i] << "\n";
        return 1;
      }
    }
  }

  // 去重 (同一个文件经两条路径被找到只跑一次), 保持顺序。
  std::vector<std::string> suites;
  std::vector<std::string> keys;
  for (size_t i = 0; i < raw.size(); ++i) {
    const std::string key = pkg::normalize(pkg::absolute(raw[i]));
    bool dup = false;
    for (size_t k = 0; k < keys.size(); ++k)
      if (keys[k] == key) { dup = true; break; }
    if (dup) continue;
    keys.push_back(key);
    suites.push_back(display_path(pkg::normalize(raw[i])));
  }
  if (suites.empty()) {
    std::cerr << "vela: no tests found\n";
    return 1;
  }

  std::vector<TestResult> results;
  int passed = 0, failed = 0;
  bool any_listed = false;

  for (size_t s = 0; s < suites.size(); ++s) {
    const std::string& suite = suites[s];
    std::vector<BcTestCase> cases;
    try {
      cases = bc_load_test_suite(suite);
    } catch (const std::exception& e) {
      // 套件在加载阶段就挂了 (语法/类型/导入): 算一条失败, 后面的套件照跑。
      TestResult tr;
      tr.suite = suite;
      tr.name = "<load>";
      tr.ok = false;
      tr.err = failure_of(e, suite, "");
      diag_clear_stack();
      if (!json && !list_only) {
        diag_emit(tr.err.kind, tr.err.file, tr.err.line, tr.err.message);
      }
      results.push_back(tr);
      ++failed;
      continue;
    }

    if (!json && !list_only) std::cout << suite << "\n";
    for (size_t c = 0; c < cases.size(); ++c) {
      const BcTestCase& tc = cases[c];
      if (!filter.empty() && tc.name.find(filter) == std::string::npos &&
          suite.find(filter) == std::string::npos)
        continue;

      TestResult tr;
      tr.suite = suite;
      tr.name = tc.name;

      if (list_only) {
        std::cout << suite << ": " << tc.name << "\n";
        any_listed = true;
        continue;
      }
      if (tc.params > 0) {
        tr.ok = false;
        tr.err.file = suite;
        tr.err.kind = "type";
        tr.err.message = "test function `" + tc.name + "` takes " +
                         std::to_string(tc.params) + " parameter(s); tests take none";
        diag_clear_stack();
        if (!json)
          diag_emit("type", tr.err.file, 0, tr.err.message);
      } else {
        StdoutToStderr redirect;
        if (json) redirect.begin();
        auto t0 = std::chrono::steady_clock::now();
        try {
          (void)bc_call_value(tc.fn, std::vector<VP>());
          io_drain();
          tr.ok = true;
        } catch (const VelaError& e) {
          tr.ok = false;
          tr.err = failure_of(e, suite, "");
        } catch (const std::exception& e) {
          tr.ok = false;
          tr.err = failure_of(e, suite, "");
        }
        auto t1 = std::chrono::steady_clock::now();
        redirect.end();
        tr.ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
        if (!tr.ok) {
          if (json) {
            diag_clear_stack();   // 栈被这次失败登记过; JSON 模式不打印它
          } else {
            diag_emit(tr.err.kind, tr.err.file, tr.err.line, tr.err.message);
          }
        }
      }

      if (!json) {
        std::cout << "  " << (tr.ok ? "ok  " : "FAIL") << " " << tr.name << " ("
                  << fmt_ms(tr.ms) << ")\n";
        std::cout.flush();
      }
      results.push_back(tr);
      if (tr.ok) ++passed;
      else ++failed;
    }
  }

  if (list_only) {
    if (!any_listed) {
      std::cerr << "vela: no tests matched\n";
      return 1;
    }
    return failed == 0 ? 0 : 1;
  }

  const bool ok = (failed == 0 && passed > 0);
  if (json) {
    pkg::Json root = pkg::Json::object();
    root.set("ok", pkg::Json::boolean(ok));
    root.set("passed", pkg::Json::integer((int64_t)passed));
    root.set("failed", pkg::Json::integer((int64_t)failed));
    pkg::Json arr = pkg::Json::array();
    for (size_t i = 0; i < results.size(); ++i) {
      const TestResult& tr = results[i];
      pkg::Json o = pkg::Json::object();
      o.set("suite", pkg::Json::string(tr.suite));
      o.set("name", pkg::Json::string(tr.name));
      o.set("ok", pkg::Json::boolean(tr.ok));
      o.set("ms", pkg::Json::number(tr.ms));
      if (!tr.ok) o.set("error", failure_json(tr.err));
      arr.push(o);
    }
    root.set("tests", arr);
    std::cout << root.dump(2) << "\n";
  } else if (passed == 0 && failed == 0) {
    std::cerr << "vela: no tests ran" << (filter.empty() ? "" : " (filter: " + filter + ")") << "\n";
    return 1;
  } else {
    std::cout << (passed + failed) << " test(s): " << passed << " passed, " << failed
              << " failed\n";
  }
  return ok ? 0 : 1;
}

}  // namespace tooling
}  // namespace vela
