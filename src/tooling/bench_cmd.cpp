/**
 * \file tooling/bench_cmd.cpp
 * \brief `vela bench`: 跑基准文件里的 bench_* 函数并计时。
 *
 * 约定 (和测试同一套命名约定, 没有新语法):
 *   - 基准文件是 *_bench.vela, 默认在项目根 (包外为当前目录) 的 bench/ 下递归找;
 *     没有 bench/ 就看根目录下一层的 *_bench.vela。显式给文件就找那个文件里的
 *     bench_*; 显式给目录就递归找目录里的 *_bench.vela。
 *   - 文件当模块加载 (导入照跑、顶层定义按顺序绑定、不跑 main), 顶层定义里名字
 *     以 bench_ 开头的零参函数是基准, 按定义顺序执行。
 *   - 每个基准: 先空跑 --warmup 次 (默认 3, 不计时), 再计 --reps 次 (默认 30)。
 *     一次"迭代"就是通过 bc_call_value 调一次这个函数 —— 所以读数包含一次
 *     字节码调用 + 新建 VM 的固定开销; 被测的活要明显大于它才有意义。
 *     报告 min / median / max, 单位纳秒。
 *
 * 计时用 std::chrono::steady_clock (单调时钟), 和 --explain 的 wall 同一个来源。
 * 只报告、不设门槛: 回归对比由外部把 --json 的输出存成基线自行比较。
 *
 * 输出: 人读走 stdout, 失败诊断走 stderr。--json 时 stdout 只有一份 JSON
 * (基准函数自己写到 stdout 的东西改道到 stderr, 和 vela test --json 一样)。
 *
 * 退出码: 全部跑完 0; 有套件加载失败 / 带形参的 bench_* / 没找到基准 / 一个也没跑
 * 1; 用法错误 2。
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

void collect_bench(const std::string& dir, std::vector<std::string>& out) {
  std::vector<std::string> found;
  std::error_code ec;
  fs::recursive_directory_iterator it(fs::path(dir), fs::directory_options::skip_permission_denied, ec);
  fs::recursive_directory_iterator end;
  for (; !ec && it != end; it.increment(ec)) {
    std::error_code fec;
    if (!it->is_regular_file(fec) || fec) continue;
    const fs::path& p = it->path();
    if (p.extension() == ".vela" && ends_with(p.filename().string(), "_bench.vela"))
      found.push_back(p.generic_string());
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

Failure failure_of(const std::exception& e, const std::string& suite) {
  Failure f;
  const VelaError* ve = dynamic_cast<const VelaError*>(&e);
  if (ve) {
    BcDiag d = bc_split_diag(e.what(), ve->kind);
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

pkg::Json failure_json(const Failure& f) {
  pkg::Json o = pkg::Json::object();
  o.set("file", pkg::Json::string(f.file));
  o.set("line", pkg::Json::integer((int64_t)f.line));
  o.set("col", pkg::Json::null());
  o.set("kind", pkg::Json::string(f.kind));
  o.set("message", pkg::Json::string(f.message));
  return o;
}

struct BenchResult {
  std::string suite;
  std::string name;
  bool        ok = false;
  long long   min_ns = 0, median_ns = 0, max_ns = 0;
  int         reps = 0;
  Failure     err;
};

bool parse_positive(const std::string& s, std::string* why) {
  if (s.empty()) { *why = "empty"; return false; }
  long long v = 0;
  for (size_t i = 0; i < s.size(); ++i) {
    if (s[i] < '0' || s[i] > '9') { *why = "not a non-negative integer"; return false; }
    v = v * 10 + (s[i] - '0');
    if (v > 100000000LL) { *why = "too large"; return false; }
  }
  if (v <= 0) { *why = "must be >= 1"; return false; }
  return true;
}

}  // namespace

int cmd_bench(int argc, char** argv) {
  bool json = false;
  std::string filter;
  int reps = 30, warmup = 3;
  std::vector<std::string> paths;
  for (int i = 2; i < argc; ++i) {
    const std::string a = argv[i];
    if (a == "--json") {
      json = true;
    } else if (a == "-k") {
      if (i + 1 >= argc) return pkg::pkg_usage("`bench -k` needs a substring");
      filter = argv[++i];
    } else if (a == "--reps" || a == "--warmup") {
      if (i + 1 >= argc) return pkg::pkg_usage("`bench " + a + "` needs a positive integer");
      std::string why;
      if (!parse_positive(argv[i + 1], &why))
        return pkg::pkg_usage("`bench " + a + "` needs a positive integer (got \"" +
                              std::string(argv[i + 1]) + "\": " + why + ")");
      int v = 0;
      for (size_t k = 0; argv[i + 1][k]; ++k) v = v * 10 + (argv[i + 1][k] - '0');
      if (a == "--reps") reps = v;
      else warmup = v;
      ++i;
    } else if (a.size() > 1 && a[0] == '-') {
      return pkg::pkg_usage("unknown option for `bench`: " + a);
    } else {
      paths.push_back(a);
    }
  }

  // ---------------- 发现基准文件 ----------------
  std::vector<std::string> raw;
  if (paths.empty()) {
    const std::string root = pkg::project_root_of(".");
    const std::string base = root.empty() ? std::string(".") : root;
    const std::string bench_dir = pkg::path_join(base, "bench");
    std::error_code ec;
    if (fs::is_directory(bench_dir, ec) && !ec) {
      collect_bench(bench_dir, raw);
    } else {
      fs::directory_iterator it(base, ec), end;
      for (; !ec && it != end; it.increment(ec)) {
        std::error_code fec;
        if (!it->is_regular_file(fec) || fec) continue;
        const fs::path& p = it->path();
        if (p.extension() == ".vela" && ends_with(p.filename().string(), "_bench.vela"))
          raw.push_back(p.generic_string());
      }
      std::sort(raw.begin(), raw.end());
    }
  } else {
    for (size_t i = 0; i < paths.size(); ++i) {
      std::error_code ec;
      if (fs::is_directory(paths[i], ec) && !ec)
        collect_bench(paths[i], raw);
      else if (fs::is_regular_file(paths[i], ec) && !ec)
        raw.push_back(paths[i]);
      else {
        std::cerr << "vela: no such file or directory: " << paths[i] << "\n";
        return 1;
      }
    }
  }
  std::vector<std::string> suites, keys;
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
    std::cerr << "vela: no benchmarks found\n";
    return 1;
  }

  std::vector<BenchResult> results;
  int okn = 0, badn = 0;
  auto add_bad = [&](const std::string& suite, const std::string& name, const Failure& f) {
    BenchResult br;
    br.suite = suite;
    br.name = name;
    br.ok = false;
    br.err = f;
    results.push_back(br);
    ++badn;
    if (!json) diag_emit(f.kind, f.file, f.line, f.message);
  };

  for (size_t s = 0; s < suites.size(); ++s) {
    const std::string& suite = suites[s];
    std::vector<BcTestCase> fns;
    try {
      fns = bc_load_bench_suite(suite);
    } catch (const std::exception& e) {
      Failure f = failure_of(e, suite);
      diag_clear_stack();
      add_bad(suite, "<load>", f);
      if (!json) std::cout << "  FAIL <load>\n";
      continue;
    }
    if (!json) std::cout << suite << "\n";
    for (size_t c = 0; c < fns.size(); ++c) {
      const BcTestCase& tc = fns[c];
      if (!filter.empty() && tc.name.find(filter) == std::string::npos &&
          suite.find(filter) == std::string::npos)
        continue;
      if (tc.params > 0) {
        Failure f;
        f.file = suite;
        f.kind = "type";
        f.message = "benchmark function `" + tc.name + "` takes " + std::to_string(tc.params) +
                    " parameter(s); benchmarks take none";
        add_bad(suite, tc.name, f);
        if (!json) std::cout << "  FAIL " << tc.name << "\n";
        continue;
      }
      BenchResult br;
      br.suite = suite;
      br.name = tc.name;
      br.reps = reps;
      StdoutToStderr redirect;
      if (json) redirect.begin();
      try {
        for (int w = 0; w < warmup; ++w) (void)bc_call_value(tc.fn, std::vector<VP>());
        std::vector<long long> ns;
        ns.reserve((size_t)reps);
        for (int r = 0; r < reps; ++r) {
          const auto t0 = std::chrono::steady_clock::now();
          (void)bc_call_value(tc.fn, std::vector<VP>());
          const auto t1 = std::chrono::steady_clock::now();
          ns.push_back((long long)std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count());
        }
        io_drain();
        std::sort(ns.begin(), ns.end());
        br.min_ns = ns.front();
        br.median_ns = ns[ns.size() / 2];
        br.max_ns = ns.back();
        br.ok = true;
      } catch (const std::exception& e) {
        br.ok = false;
        br.err = failure_of(e, suite);
      }
      redirect.end();
      if (!br.ok) {
        diag_clear_stack();   // 栈被这次失败登记过; 下面按模式处理
        if (!json) diag_emit(br.err.kind, br.err.file, br.err.line, br.err.message);
        ++badn;
        if (!json) std::cout << "  FAIL " << tc.name << "\n";
      } else {
        ++okn;
        if (!json)
          std::cout << "  bench " << tc.name << ": min " << br.min_ns << " ns  median "
                    << br.median_ns << " ns  max " << br.max_ns << " ns  (" << reps << " reps)\n";
      }
      results.push_back(br);
    }
  }

  const bool ok = (badn == 0 && okn > 0);
  if (json) {
    pkg::Json root = pkg::Json::object();
    root.set("ok", pkg::Json::boolean(ok));
    root.set("reps", pkg::Json::integer((int64_t)reps));
    root.set("warmup", pkg::Json::integer((int64_t)warmup));
    root.set("passed", pkg::Json::integer((int64_t)okn));
    root.set("failed", pkg::Json::integer((int64_t)badn));
    pkg::Json arr = pkg::Json::array();
    for (size_t i = 0; i < results.size(); ++i) {
      const BenchResult& br = results[i];
      pkg::Json o = pkg::Json::object();
      o.set("suite", pkg::Json::string(br.suite));
      o.set("name", pkg::Json::string(br.name));
      o.set("ok", pkg::Json::boolean(br.ok));
      if (br.ok) {
        o.set("reps", pkg::Json::integer((int64_t)br.reps));
        o.set("min_ns", pkg::Json::integer(br.min_ns));
        o.set("median_ns", pkg::Json::integer(br.median_ns));
        o.set("max_ns", pkg::Json::integer(br.max_ns));
      } else {
        o.set("error", failure_json(br.err));
      }
      arr.push(o);
    }
    root.set("benches", arr);
    std::cout << root.dump(2) << "\n";
  } else if (okn == 0 && badn == 0) {
    std::cerr << "vela: no benchmarks ran" << (filter.empty() ? "" : " (filter: " + filter + ")") << "\n";
    return 1;
  } else {
    std::cout << (okn + badn) << " benchmark(s): " << okn << " ok, " << badn << " failed\n";
  }
  return ok ? 0 : 1;
}

}  // namespace tooling
}  // namespace vela
