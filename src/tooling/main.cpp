/**
 * \file tooling/main.cpp
 * \brief Vela 命令行入口。
 * vela                                 进 REPL (交互式, 逐段字节码)
 * vela <file.vela>                    执行文件, 默认引擎 (字节码)
 * vela lex <file.vela>                打印 token 流, 调试用
 * vela --version
 * 规矩: 程序本身的输出走 stdout, 所有诊断走 stderr。验收器只比 stdout。
 */

#include <cstdio>
#include <exception>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#include "bc_cache.h"
#include "builtins.h"
#include "diag.h"
#include "lexer.h"
#include "pkg/error.h"
#include "pkg_cmd.h"
#include "repl.h"
#include "runtime.h"
#include "tool_cmd.h"
#include "value.h"

// ---------------------------- 双引擎 ----------------------------
//
// 默认引擎是字节码 (bc_run_file)。和树遍历 (run_file) 的双引擎对拍在
// tools/dual.py, 17 个用例逐字节一致之后才切的默认。树遍历保留为参考实现,
// 所以只能显式 --vm 打开, 不碰默认路径。
//
// 难点是链接: src/bc.cpp 正在被拆成 bc_compile.cpp / bc_vm.cpp, 拆到一半时
// 链接期可能根本没有 bc_run_file。这里用弱符号声明兜底 —— 链接到就用, 链接
// 不到这个符号的值就是空, --vm 报 "尚未就绪" 并退出 2, 其余功能一概不受影响。
//
// 故意不 include "bc.h": 那个头正是拆分中要动的东西, 这里只需要一个签名。
// 签名哪天变了也安全: 名字对不上 = 弱符号没定义 = 走 "尚未就绪" 分支。
//
// 必须留在全局作用域: 放进下面的匿名 namespace 会变成内部链接, 弱符号就没意义了。
#if defined(__GNUC__) || defined(__clang__)
#define VELA_WEAK __attribute__((weak))
#else
#define VELA_WEAK
#endif

extern int bc_run_file(const std::string& path) VELA_WEAK;

namespace {

const char* const kVersion = "vela 0.3.0";

const char* const kUsage =
    "usage:\n"
    "  vela                                 interactive session (bytecode)\n"
    "  vela <file.vela>                     run a file (bytecode engine by default)\n"
    "  vela lex <file.vela>                 dump the token stream (debug)\n"
    "  vela check [FILE...] [--json]        compile without running; report diagnostics\n"
    "  vela test [PATH...] [-k SUBSTR] [--list] [--json]\n"
    "                                       run test_* functions in *_test.vela\n"
    "  vela env                            print current project information\n"
    "  vela env --show                      show the effective settings\n"
    "  vela init [import-path]              write vela.json for a new package\n"
    "  vela add <path>[@constraint] [--path DIR]  add a dependency\n"
    "  vela native add FILE... [--include DIR] [--define NAME[=V]] [--link LIB]\n"
    "                                       register native C sources and rebuild\n"
    "  vela remove <path>                   drop a dependency\n"
    "  vela install                         install exactly what vela.lock pins\n"
    "  vela update                          re-solve and rewrite the lock\n"
    "  vela list                            print resolved packages\n"
    "  vela tree                            print the dependency tree\n"
    "  vela vendor                          install and mark vela_modules/ as vendored\n"
    "  vela verify                          check the project against the spec\n"
    "  vela why <import-path>               explain which constraints pulled a package in\n"
    "  vela outdated [--json]               list git packages newer than vela.lock pins\n"
    "  vela doctor [--json] [--strict]      check the toolchain, directories and vela.lock\n"
    "  vela cache list|prune|verify [...]   inspect, prune or verify the caches\n"
    "  vela doc [PATH...] [--no-open] [--json]  serve HTML library docs on a free port and open browser\n"
    "  vela bench [PATH...] [-k SUBSTR] [--reps N] [--warmup N] [--json]\n"
    "                                       time bench_* functions in *_bench.vela\n"
    "  vela fmt [PATH...] [--check] [--json] [--config FILE]\n"
    "                                       format Vela source; options also in .vela-format.json\n"
    "  vela --version                       print version\n"
    "\n"
    "  --explain    may appear anywhere; writes scheduling stats to stderr\n"
    "  --no-cache   bypass the compile cache (for A/B comparison)\n"
    "";

// 参数问题统一走这里: 打到 stderr, 退出码 2。
int usage(const std::string& why) {
  if (!why.empty()) std::cerr << "vela: " << why << '\n';
  std::cerr << kUsage;
  return 2;
}

std::string read_source(const std::string& path) {
  std::ifstream in(path.c_str(), std::ios::binary);
  if (!in) throw VelaError("cannot open '" + path + "'");
  std::ostringstream buf;
  buf << in.rdbuf();
  if (in.bad()) throw VelaError("cannot read '" + path + "'");
  return buf.str();
}

// ---------------------------- 引擎分发 ----------------------------

enum class Engine { TreeWalk, Vm };

bool vm_engine_linked() {
  // 弱符号未定义时取到的就是空地址, 不能拿它去调。
  return bc_run_file != nullptr;
}

int run_with_engine(Engine e, const std::string& path) {
  // 树遍历引擎已经整份删掉了; 字节码是唯一引擎, 也是 REPL 的引擎 (bc_eval_chunk)。
  (void)e;
  if (!vm_engine_linked()) {
    std::cerr << "vela: bytecode engine not linked in this build\n";
    return 2;
  }
  return bc_run_file(path);
}

const char* kind_name(Token::K k) {
  switch (k) {
    case Token::K::Int:     return "INT";
    case Token::K::Float:   return "FLOAT";
    case Token::K::Str:     return "STR";
    case Token::K::Bytes:   return "BYTES";
    case Token::K::Ident:   return "IDENT";
    case Token::K::TypeName: return "TYPE";
    case Token::K::TypeVar: return "TYPEVAR";
    case Token::K::Kw:      return "KW";
    case Token::K::Op:      return "OP";
    case Token::K::Newline: return "NEWLINE";
    case Token::K::Indent:  return "INDENT";
    case Token::K::Dedent:  return "DEDENT";
    case Token::K::Eof:     return "EOF";
  }
  return "?";
}

// token 原文里可能有换行和制表符, 一行一个打出来先转义。
std::string escape(const std::string& s) {
  std::string out;
  out.reserve(s.size() + 8);
  for (std::string::size_type i = 0; i < s.size(); ++i) {
    unsigned char c = static_cast<unsigned char>(s[i]);
    switch (c) {
      case '\\': out += "\\\\"; break;
      case '\n': out += "\\n";  break;
      case '\t': out += "\\t";  break;
      case '\r': out += "\\r";  break;
      case '"':  out += "\\\""; break;
      default:
        if (c < 0x20 || c == 0x7f) {
          char buf[8];
          std::snprintf(buf, sizeof buf, "\\x%02x", static_cast<unsigned>(c));
          out += buf;
        } else {
          out += static_cast<char>(c);
        }
    }
  }
  return out;
}

int cmd_lex(const std::string& path) {
  const std::string src = read_source(path);
  const std::vector<Token> toks = lex(src, path);
  for (std::vector<Token>::size_type i = 0; i < toks.size(); ++i) {
    const Token& t = toks[i];
    std::cout << t.line << '\t' << kind_name(t.kind) << '\t' << escape(t.text) << '\n';
  }
  return 0;
}

}  // namespace

namespace vela {
namespace pkg {
int pkg_usage(const std::string& why) { return usage(why); }
}  // namespace pkg
}  // namespace vela

namespace {

int dispatch(int argc, char** argv, Engine engine) {
  // 不带子命令就是进 REPL —— 交互式解释器的常规习惯(同 python / node)。
  if (argc < 2) return cmd_repl();

  const std::string cmd = argv[1];

  if (cmd == "--version" || cmd == "-V" || cmd == "version") {
    std::cout << kVersion << '\n';
    return 0;
  }
  if (cmd == "--help" || cmd == "-h" || cmd == "help") {
    std::cout << kUsage;
    return 0;
  }
  // Every CLI command is native-aware: if the current project has C sources,
  // bring the native artifact up to date before the command runs.
  vela::pkg::prepare_project_native();
  if (cmd == "repl") {
    if (argc != 2) return usage("`repl` takes no arguments");
    return cmd_repl();
  }
  if (cmd == "lex") {
    if (argc != 3) return usage("`lex` takes exactly one file argument");
    return cmd_lex(argv[2]);
  }
  if (cmd == "check") return vela::tooling::cmd_check(argc, argv);
  if (cmd == "test") return vela::tooling::cmd_test(argc, argv);
  if (cmd == "env") return vela::pkg::cmd_env(argc, argv);
  if (cmd == "add") return vela::pkg::cmd_add(argc, argv);
  if (cmd == "native") return vela::pkg::cmd_native(argc, argv);
  if (cmd == "remove") {
    if (argc != 3) return usage("`remove` takes exactly one import path");
    return vela::pkg::cmd_remove(argc, argv);
  }
  if (cmd == "install") {
    if (argc != 2) return usage("`install` takes no arguments");
    return vela::pkg::cmd_install(argc, argv);
  }
  if (cmd == "update") {
    if (argc != 2) return usage("`update` takes no arguments (for now)");
    return vela::pkg::cmd_update(argc, argv);
  }
  if (cmd == "verify") {
    if (argc != 2) return usage("`verify` takes no arguments");
    return vela::pkg::cmd_verify(argc, argv);
  }
  if (cmd == "vendor") {
    if (argc != 2) return usage("`vendor` takes no arguments");
    return vela::pkg::cmd_vendor(argc, argv);
  }
  if (cmd == "tree") {
    if (argc != 2) return usage("`tree` takes no arguments");
    return vela::pkg::cmd_tree(argc, argv);
  }
  if (cmd == "list") {
    if (argc != 2) return usage("`list` takes no arguments");
    return vela::pkg::cmd_list(argc, argv);
  }
  if (cmd == "init") {
    if (argc > 3) return usage("`init` takes at most one import path");
    return vela::pkg::cmd_init(argc, argv);
  }
  if (cmd == "why") return vela::tooling::cmd_why(argc, argv);
  if (cmd == "outdated") return vela::tooling::cmd_outdated(argc, argv);
  if (cmd == "doctor") return vela::tooling::cmd_doctor(argc, argv);
  if (cmd == "cache") return vela::tooling::cmd_cache(argc, argv);
  if (cmd == "doc") return vela::tooling::cmd_doc(argc, argv);
  if (cmd == "bench") return vela::tooling::cmd_bench(argc, argv);
  if (cmd == "fmt") return vela::tooling::cmd_fmt(argc, argv);
  // run 没了: 解释器的常规习惯是文件名直接跟在命令后面 (同 python / node)。
  // 还写 `vela run x.vela` 的脚本会在这里拿到一句明确的话, 而不是"打不开 run"。
  if (cmd == "run")
    return usage("`run` is gone; name the file directly: vela <file.vela>");

  // 文件之后的都是脚本自己的参数 (同 python 的 sys.argv[1:])。
  // 不给出来就等于让语言层看不见 argv —— os.args 只能靠这一条通路。
  // 这里不检查它们像不像 vela 的选项: 解释器自己的开关已在 main 里摘掉了,
  // 剩下的一律归脚本, 它想怎么解释是自己的事。
  std::vector<std::string> script_args;
  for (int i = 2; i < argc; ++i) script_args.push_back(argv[i]);
  set_program_args(script_args);
  return run_with_engine(engine, cmd);
}

}  // namespace

int main(int argc, char** argv) {
  int code = 0;
  // --explain / --no-cache 可以从任意位置出现, 先摘掉再走正常参数解析
  const Engine engine = Engine::Vm;
  std::vector<char*> rest;
  rest.push_back(argv[0]);
  for (int i = 1; i < argc; ++i) {
    const std::string arg = argv[i];
    if (arg == "--explain") {
      g_explain = true;
      continue;
    }
    if (arg == "--vm" || arg == "--tree-walk") {
      std::cerr << "vela: " << arg << " is gone; the bytecode engine is the only one\n";
      return 2;
    }
    if (arg == "--no-cache") {
      // 跳过编译缓存的读写, 拿来做对照: 同一个文件 --no-cache 和默认的 stdout
      // 必须逐字节一样, 不一样就是缓存坏了。
      g_cache_off = true;
      continue;
    }
    rest.push_back(argv[i]);
  }
  argc = (int)rest.size();
  argv = rest.data();
  try {
    code = dispatch(argc, argv, engine);
  } catch (const vela::pkg::PkgError& e) {
    std::cout.flush();
    std::cerr << "vela: " << e.what() << '\n';
    return 1;
  } catch (const VelaError& e) {
    std::cout.flush();
    if (!diag_from_message(e.what(), e.kind)) diag_plain(e.what());
    return 1;
  } catch (const std::exception& e) {
    std::cout.flush();
    std::cerr << "vela: internal: " << e.what() << '\n';
    return 1;
  } catch (...) {
    std::cout.flush();
    std::cerr << "vela: internal: unknown exception\n";
    return 1;
  }
  std::cout.flush();
  return code;
}
