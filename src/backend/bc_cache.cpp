/**
 * \file backend/bc_cache.cpp
 * \brief 编译缓存: BcModule 编译产物的序列化、键、命中判定、落盘。
 * ============================ 为什么长这样 ============================
 * 1. 缓存单位是**段**, 不是模块。g_base 是进程级共享代码库, 主程序和它导入的
 * 模块往同一份里追加, 函数下标全局唯一。所以一个文件编译完留下的东西是:
 * "六张池里从 mark 到 size 的那一段" + defs + imports (+ exports)。
 * 命中时把这一段追加进 g_base, 并按下标差 (delta) 改写操作数 —— 效果和
 * 再编译一遍完全一样, 只是跳过了 lex/parse/check/compile。
 * 2. 操作数改写表是从 bc.h 的指令契约直接抄的, 不是猜的:
 * PushF                                           a -> consts
 * PushS/Load/Field/Bin/Un/CallConst/TailCallConst  a -> names
 * TryModField                                     a,b,c -> names
 * MkRec/MkUpd                                     a -> fields (b = 区间长度)
 * MakeFn/RunBlk/Discard                           a -> funcs
 * AsyncBind/SyncBind/JoinBind                     a -> names, b -> funcs
 * PatBind                                         a -> pats,  b -> funcs
 * TryMatch                                        a -> pats (b 是代码内偏移)
 * ForMapP/ForMapI                                 a -> fordescs
 * Jmp/JmpF/JmpT                                   a 是代码内偏移, 不动
 * Call/TailCall                                   a 是参数个数, 不动
 * ForDesc 里 pat -> pats, guard/body -> funcs。defs 里 func -> funcs。
 * 3. AST 也要存。BcFn::ast 是 Fn::body 的来源, 闭包值 (MakeFn) 会带着它。
 * 执行不读这棵树了 (求值器已删, 闭包一律按 builtin_id 跑字节码), 但 Fn 上
 * 这个字段还在, 缓存里不带它的话 "缓存命中" 和 "现场编译" 出来的值长得不
 * 一样 —— 这种差异以后迟早咬人, 索性照存。所以 Expr / Block / Pattern 一并
 * 序列化: 它们是不可变结构, 复制一份语义完全等价。
 * 4. 文件格式: 定长头 + 变长载荷。
 * 0   magic "VELABCRC"
 * 8   u32 format        布局版本, 不匹配 = miss
 * 12   u32 compiler_fp   编译器/VM 契约指纹, 契约一改就 +1
 * 16   u64 payload_len   必须等于文件大小 - 32 (截断检测)
 * 24   u32 crc32         载荷校验
 * 28   u32 reserved (0)
 * 载荷 = 键 (路径 + sha256) + 依赖清单 + 模块段
 * 任何一项对不上、读越界、递归超深, 一律当 miss: 不抛、不崩、不打印。
 * 5. 键: 路径 + 内容 sha256 + kCompilerFp。文件名只用内容哈希 (128 位十六进制),
 * 避免把路径里的特殊字符带进文件名; 路径和完整哈希在载荷里再核一遍。
 * 6. 依赖清单 (format 2 新增)。**自己的内容哈希不足以决定一份编译产物的含义**:
 * 主程序的检查器要看被导入模块的 export (11.6.3), 模块 A 的语义又取决于它
 * import 的 B、C。只按自己的哈希命中, 就会出现"主程序不变、模块删掉一个
 * export、命中后跳过检查器"这种事 —— 同一个程序冷跑报 type, 热跑报 runtime,
 * 违反 12.7.6 (命中与未命中的行为必须完全一致)。
 * 所以每个条目记一张平铺的依赖表: 每个被导入模块的规范化路径 + 内容 sha256。
 * 递归靠合并实现: 写 A 的条目时, 把 B 条目里已经算好的依赖表并进来, 不用
 * 再递归读文件。命中前逐个读、逐个比对内容哈希, 有一个不同或文件消失就是
 * miss (走完整的 lex/parse/check/compile), 不报错不打印。
 * 目录里另外记着"哪些条目的依赖表已经知道", 本次运行内新编出来的模块用它
 * 补位; 依赖表收不齐的条目干脆不写 (半张表比没有表更糟)。
 * ==================================================================
 */

#include "bc_cache.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <ctime>
#include <cstdlib>
#if defined(_WIN32)
#include <sys/stat.h>
#else
#include <sys/stat.h>
#if defined(__APPLE__)
#include <climits>
#include <mach-o/dyld.h>
#endif
#endif
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <system_error>
#include <vector>

#include "bc_internal.h"
#include "vela_hash.h"

namespace fs = std::filesystem;

bool g_cache_off = false;

namespace {

// ---------------- 格式常量 ----------------

const char kMagic[8] = {'V', 'E', 'L', 'A', 'B', 'C', 'R', 'C'};

// 布局版本。字段顺序/含义一改就 +1, 老文件自然失效。
//   2: 载荷里加了依赖清单 (路径 + 内容 sha256, 平铺递归), 命中前要核对。
//   3: ForDesc 去掉 static_cost / callee (静态代价分析已删), 字段少了两个。
//   8: ForDesc 增加 effect (纯副作用 for 不构造结果 List)。
constexpr uint32_t kFormat = 8;

// 编译器指纹, 进缓存键。三条来源, 缺一不可:
//
// 1. **布局常量** —— 改 Instr 的字段/大小/偏移、加一个 Op、改 ForDesc 布局,
//    这些自动变。不改它就会读出错的字节码。
//
// 2. **构建指纹 VELA_BUILD_FP** —— Makefile 对所有 .cpp/.h 算的内容哈希。
//    这条是补前两条的漏: 布局没变但**行为**变了的改动(改语法规则、加检查器
//    诊断、改运行时语义), 前两条都看不出来。
//
//    踩过三次才知道要加: 改 ForDesc 没改序列化、改语法没 bump 版本号、加
//    checker 诊断没 bump —— 症状都一样, "新文件跑得对, 跑过的文件命中缓存,
//    缓存里是旧编译器的结论", 于是改动没生效被伪装成一切正常。
//
// 3. **手工版本号 kCompilerVersion**(bc.h) —— 上面两条都漏时的最后兜底:
//    比如只改了内嵌在字符串里的一段逻辑, 布局和源文件都没动(几乎不可能,
//    但万一)。改它就是改 kCompilerFp。
constexpr uint32_t fnv1a(const char* s) {
  uint32_t h = 2166136261u;
  while (*s) {
    h ^= (uint32_t)(unsigned char)*s++;
    h *= 16777619u;
  }
  return h;
}

constexpr uint32_t kCompilerFp =
    kCompilerVersion ^ (uint32_t)sizeof(Instr) ^ (uint32_t)offsetof(Instr, line) ^
    (uint32_t)offsetof(Instr, imm) ^ (uint32_t)sizeof(ForDesc) ^
    (uint32_t)Op::Ret ^ fnv1a(VELA_BUILD_FP);

constexpr size_t   kHeaderLen = 32;
constexpr uint64_t kMaxFile = 64ull * 1024ull * 1024ull;
constexpr int      kMaxDepth = 200;
constexpr size_t   kNameHex = 32;   // 文件名里用 128 位哈希

// --explain / 统计
BcCacheResult g_last = BcCacheResult::Miss;
long          g_mod_hits = 0;
long          g_mod_misses = 0;
long          g_last_deps = 0;   // 主文件条目里记了几个依赖文件

// ---------------- 平台: 可执行文件路径 ----------------

#if defined(_WIN32)
// 只声明这一个符号, 不引 windows.h —— 那头的 min/max 宏和 -Wall 噪音不值得。
extern "C" __declspec(dllimport) unsigned long __stdcall
GetModuleFileNameA(void* hmod, char* buf, unsigned long size);
#elif defined(__linux__)
#include <unistd.h>
#endif

// 文件的修改时间 (Unix 秒)。读不到返回 0 —— 调用方把 0 当"不知道"。
//
// 用系统 API 而不是 std::filesystem: C++17 的 file_time_type 到 system_clock
// 没有标准转换, 那段"减 now 加 now"的写法在跨平台上有坑。这里只要个秒级
// 时间戳, 平台各调一行更省事。
long long file_mtime_seconds(const std::string& path) {
#if defined(_WIN32)
  // GetFileAttributesA 拿不到时间, 用 _stat64 —— MSVC 和 MinGW 都有。
  struct _stat64 st;
  if (_stat64(path.c_str(), &st) != 0) return 0;
  return (long long)st.st_mtime;
#else
  struct stat st;
  if (stat(path.c_str(), &st) != 0) return 0;
  return (long long)st.st_mtime;
#endif
}

std::string exe_path() {
#if defined(_WIN32)
  char buf[4096];
  unsigned long n = GetModuleFileNameA(nullptr, buf, (unsigned long)sizeof buf);
  if (n > 0 && n < sizeof buf) return std::string(buf, (size_t)n);
#elif defined(__linux__)
  char buf[4096];
  ssize_t n = readlink("/proc/self/exe", buf, sizeof buf);
  if (n > 0 && (size_t)n < sizeof buf) return std::string(buf, (size_t)n);
#elif defined(__APPLE__)
  uint32_t size = 0;
  _NSGetExecutablePath(nullptr, &size);
  if (size > 0) {
    std::string buf(size, '\0');
    if (_NSGetExecutablePath(&buf[0], &size) == 0) {
      char resolved[PATH_MAX];
      return realpath(buf.c_str(), resolved) ? std::string(resolved) : buf;
    }
  }
#endif
  return std::string();
}

// ---------------- 写 ----------------

struct Writer {
  std::string buf;

  void u8(uint8_t v) { buf.push_back((char)v); }
  void u32(uint32_t v) {
    for (int i = 0; i < 4; ++i) buf.push_back((char)((v >> (8 * i)) & 0xFFu));
  }
  void i32(int32_t v) { u32((uint32_t)v); }
  void u64(uint64_t v) {
    for (int i = 0; i < 8; ++i) buf.push_back((char)((v >> (8 * i)) & 0xFFu));
  }
  void i64(int64_t v) { u64((uint64_t)v); }
  void f64(double v) {
    uint64_t bits = 0;
    std::memcpy(&bits, &v, sizeof bits);
    u64(bits);
  }
  void raw(const void* p, size_t n) { buf.append(static_cast<const char*>(p), n); }
  void str(const std::string& s) {
    u32((uint32_t)s.size());
    raw(s.data(), s.size());
  }
};

// ---------------- 读 ----------------

struct Reader {
  const unsigned char* p = nullptr;
  size_t n = 0;
  size_t at = 0;
  bool   ok = true;
  int    depth = 0;

  bool left(size_t k) const { return ok && at <= n && n - at >= k; }

  uint8_t u8() {
    if (!left(1)) { ok = false; return 0; }
    return p[at++];
  }
  uint32_t u32() {
    if (!left(4)) { ok = false; return 0; }
    uint32_t v = (uint32_t)p[at] | ((uint32_t)p[at + 1] << 8) |
                 ((uint32_t)p[at + 2] << 16) | ((uint32_t)p[at + 3] << 24);
    at += 4;
    return v;
  }
  int32_t i32() { return (int32_t)u32(); }
  uint64_t u64() {
    uint64_t lo = u32();
    uint64_t hi = u32();
    return lo | (hi << 32);
  }
  int64_t i64() { return (int64_t)u64(); }
  double f64() {
    uint64_t bits = u64();
    double v = 0.0;
    std::memcpy(&v, &bits, sizeof v);
    return v;
  }
  void raw(void* dst, size_t k) {
    if (!left(k)) { ok = false; std::memset(dst, 0, k); return; }
    std::memcpy(dst, p + at, k);
    at += k;
  }
  std::string str() {
    std::string s;
    uint32_t len = u32();
    if (!left((size_t)len)) { ok = false; return s; }
    s.assign(reinterpret_cast<const char*>(p + at), (size_t)len);
    at += len;
    return s;
  }
  // 递归入口都先过它: 深度超限就判定损坏, 不给栈溢出留路。
  bool enter() {
    if (!ok) return false;
    if (++depth > kMaxDepth) { ok = false; return false; }
    return true;
  }
  void leave() { --depth; }
};

// ---------------- 依赖清单 ----------------

// 一个依赖 = 规范化路径 + 内容 sha256。存的是**记录时**的内容哈希, 命中前拿
// 当前文件重新算一遍比对 —— 这就是"内容变了就失效"的全部实现。
struct Dep {
  std::string   path;
  unsigned char dig[32] = {0};
};

void put_deps(Writer& w, const std::vector<Dep>& deps) {
  w.u32((uint32_t)deps.size());
  for (size_t i = 0; i < deps.size(); ++i) {
    w.str(deps[i].path);
    w.raw(deps[i].dig, sizeof deps[i].dig);
  }
}

bool get_deps(Reader& r, std::vector<Dep>& out) {
  uint32_t n = r.u32();
  if (!r.ok) return false;
  // 每个条目至少 "u32 空路径 + 32 字节哈希"; 先按这个下限验一遍长度再 reserve,
  // 免得一个坏数字让我们分配一大块内存。
  if (!r.left((size_t)n * 36u)) return false;
  out.clear();
  out.reserve(n < 65536u ? n : 0);
  for (uint32_t i = 0; i < n; ++i) {
    Dep d;
    d.path = r.str();
    r.raw(d.dig, sizeof d.dig);
    if (!r.ok) return false;
    out.push_back(std::move(d));
  }
  return true;
}

// ---------------- 值 / 模式 / 表达式 / 块 ----------------

bool put_pattern(Writer& w, const Pattern& p);
bool get_pattern(Reader& r, Pattern& p);
bool put_expr(Writer& w, const ExprPtr& e);
bool get_expr(Reader& r, ExprPtr& e);
bool put_block(Writer& w, const Block& b);
bool get_block(Reader& r, Block& b);

// 池里只可能出现这五种标量。别的 tag 出现说明约定破了 —— 返回 false,
// 整块不缓存 (宁可慢一次, 不可错一次)。
bool put_value(Writer& w, const VP& v) {
  if (!v) return false;
  switch (v->tag) {
    case Tag::Nil:   w.u8(1); break;
    case Tag::Int:   w.u8(2); w.i64(v->i); break;
    case Tag::Float: w.u8(3); w.f64(v->f); break;
    case Tag::Bool:  w.u8(4); w.u8(v->b ? 1 : 0); break;
    case Tag::Str:   w.u8(5); w.str(v->s); break;
    case Tag::BigInt:
      if (!v->big) return false;
      w.u8(6);
      w.str(big_to_string(*v->big));
      break;
    default:         return false;
  }
  return true;
}

bool get_value(Reader& r, VP& out) {
  uint8_t tag = r.u8();
  if (!r.ok) return false;
  switch (tag) {
    case 1: out = mk_nil(); break;
    case 2: out = mk_int(r.i64()); break;
    case 3: out = mk_float(r.f64()); break;
    case 4: out = mk_bool(r.u8() != 0); break;
    case 6: {
      std::string d = r.str();
      if (!r.ok) return false;
      BigInt bi;
      if (!big_parse(d, bi)) return false;
      out = mk_bigint(bi);
      break;
    }
    case 5: out = mk_str(r.str()); break;
    default: return false;
  }
  return r.ok;
}

bool put_pattern(Writer& w, const Pattern& p) {
  w.u8((uint8_t)p.k);
  w.str(p.name);
  if (p.k == Pattern::K::Lit && !put_value(w, p.lit)) return false;
  w.u32((uint32_t)p.subs.size());
  for (size_t i = 0; i < p.subs.size(); ++i)
    if (!put_pattern(w, p.subs[i])) return false;
  w.u32((uint32_t)p.fields.size());
  for (size_t i = 0; i < p.fields.size(); ++i) {
    w.str(p.fields[i].first);
    if (!put_pattern(w, p.fields[i].second)) return false;
  }
  w.u8(p.tail ? 1 : 0);
  if (p.tail && !put_pattern(w, *p.tail)) return false;
  return true;
}

bool get_pattern(Reader& r, Pattern& p) {
  if (!r.enter()) return false;
  bool ok = true;
  do {
    uint8_t k = r.u8();
    if (!r.ok || k > (uint8_t)Pattern::K::Cons) { ok = false; break; }
    p.k = (Pattern::K)k;
    p.name = r.str();
    if (!r.ok) { ok = false; break; }
    if (p.k == Pattern::K::Lit && !get_value(r, p.lit)) { ok = false; break; }

    uint32_t ns = r.u32();
    if (!r.left((size_t)ns)) { ok = false; break; }
    p.subs.clear();
    p.subs.reserve(ns < 65536u ? ns : 0);
    for (uint32_t i = 0; i < ns && ok; ++i) {
      Pattern sub;
      ok = get_pattern(r, sub);
      if (ok) p.subs.push_back(std::move(sub));
    }
    if (!ok) break;

    uint32_t nf = r.u32();
    if (!r.left((size_t)nf)) { ok = false; break; }
    p.fields.clear();
    p.fields.reserve(nf < 65536u ? nf : 0);
    for (uint32_t i = 0; i < nf && ok; ++i) {
      std::string nm = r.str();
      Pattern sub;
      ok = r.ok && get_pattern(r, sub);
      if (ok) p.fields.push_back(std::make_pair(nm, std::move(sub)));
    }
    if (!ok) break;

    uint8_t has_tail = r.u8();
    if (!r.ok) { ok = false; break; }
    if (has_tail) {
      p.tail = std::make_shared<Pattern>();
      ok = get_pattern(r, *p.tail);
    }
  } while (false);
  r.leave();
  return ok;
}

bool put_block(Writer& w, const Block& b) {
  w.u32((uint32_t)b.binds.size());
  for (size_t i = 0; i < b.binds.size(); ++i) {
    if (!put_pattern(w, b.binds[i].pat)) return false;
    w.u8(b.binds[i].is_join ? 1 : 0);
    if (!put_expr(w, b.binds[i].ex)) return false;
  }
  return put_expr(w, b.tail);
}

bool get_block(Reader& r, Block& b) {
  if (!r.enter()) return false;
  bool ok = true;
  do {
    uint32_t nb = r.u32();
    if (!r.left((size_t)nb)) { ok = false; break; }
    b.binds.clear();
    b.binds.reserve(nb < 65536u ? nb : 0);
    for (uint32_t i = 0; i < nb && ok; ++i) {
      BindItem item;
      ok = get_pattern(r, item.pat);
      if (!ok) break;
      item.is_join = r.u8() != 0;
      if (!r.ok) { ok = false; break; }
      ok = get_expr(r, item.ex);
      if (!ok) break;
      b.binds.push_back(std::move(item));
    }
    if (!ok) break;
    ok = get_expr(r, b.tail);
  } while (false);
  r.leave();
  return ok;
}

bool put_expr(Writer& w, const ExprPtr& e) {
  w.u8(e ? 1 : 0);
  if (!e) return true;
  w.u8((uint8_t)e->kind);
  w.i32(e->line);
  w.i64(e->i);
  w.f64(e->f);
  w.u8(e->b ? 1 : 0);
  w.str(e->s);
  w.u32((uint32_t)e->args.size());
  for (size_t i = 0; i < e->args.size(); ++i)
    if (!put_expr(w, e->args[i])) return false;
  if (!put_expr(w, e->lhs)) return false;
  if (!put_expr(w, e->rhs)) return false;
  if (!put_expr(w, e->third)) return false;
  w.u32((uint32_t)e->params.size());
  for (size_t i = 0; i < e->params.size(); ++i) w.str(e->params[i]);
  w.u8(e->body ? 1 : 0);
  if (e->body && !put_block(w, *e->body)) return false;
  w.u32((uint32_t)e->arms.size());
  for (size_t i = 0; i < e->arms.size(); ++i) {
    if (!put_pattern(w, e->arms[i].pat)) return false;
    if (!put_expr(w, e->arms[i].guard)) return false;
    if (!put_expr(w, e->arms[i].body)) return false;
  }
  w.u32((uint32_t)e->clauses.size());
  for (size_t i = 0; i < e->clauses.size(); ++i) {
    if (!put_pattern(w, e->clauses[i].pat)) return false;
    if (!put_expr(w, e->clauses[i].src)) return false;
    if (!put_expr(w, e->clauses[i].guard)) return false;
    w.u8(e->clauses[i].is_from ? 1 : 0);
  }
  w.u32((uint32_t)e->fields.size());
  for (size_t i = 0; i < e->fields.size(); ++i) {
    w.str(e->fields[i].first);
    if (!put_expr(w, e->fields[i].second)) return false;
  }
  w.u32((uint32_t)e->param_defaults.size());
  for (size_t i = 0; i < e->param_defaults.size(); ++i)
    if (!put_expr(w, e->param_defaults[i])) return false;
  w.str(e->vararg);
  w.str(e->kwarg);
  w.u32((uint32_t)e->kw_args.size());
  for (size_t i = 0; i < e->kw_args.size(); ++i) {
    w.str(e->kw_args[i].first);
    if (!put_expr(w, e->kw_args[i].second)) return false;
  }
  if (!put_expr(w, e->star_arg)) return false;
  if (!put_expr(w, e->dstar_arg)) return false;
  return true;
}

bool get_expr(Reader& r, ExprPtr& e) {
  uint8_t present = r.u8();
  if (!r.ok) return false;
  if (!present) { e.reset(); return true; }
  if (!e) e = std::make_shared<Expr>();
  if (!r.enter()) return false;
  bool ok = true;
  do {
    uint8_t k = r.u8();
    if (!r.ok || k > (uint8_t)NK::PipeHole) { ok = false; break; }
    e->kind = (NK)k;
    e->line = r.i32();
    e->i = r.i64();
    e->f = r.f64();
    e->b = r.u8() != 0;
    e->s = r.str();
    if (!r.ok) { ok = false; break; }

    uint32_t na = r.u32();
    if (!r.left((size_t)na)) { ok = false; break; }
    e->args.clear();
    e->args.reserve(na < 65536u ? na : 0);
    for (uint32_t i = 0; i < na && ok; ++i) {
      auto sub = std::make_shared<Expr>();
      ok = get_expr(r, sub);
      if (ok) e->args.push_back(std::move(sub));
    }
    if (!ok) break;

    ok = get_expr(r, e->lhs);
    if (!ok) break;
    ok = get_expr(r, e->rhs);
    if (!ok) break;
    ok = get_expr(r, e->third);
    if (!ok) break;

    uint32_t np = r.u32();
    if (!r.left((size_t)np)) { ok = false; break; }
    e->params.clear();
    e->params.reserve(np < 65536u ? np : 0);
    for (uint32_t i = 0; i < np && ok; ++i) {
      e->params.push_back(r.str());
      ok = r.ok;
    }
    if (!ok) break;

    uint8_t has_body = r.u8();
    if (!r.ok) { ok = false; break; }
    if (has_body) {
      e->body = std::make_shared<Block>();
      ok = get_block(r, *e->body);
      if (!ok) break;
    }

    uint32_t narms = r.u32();
    if (!r.left((size_t)narms)) { ok = false; break; }
    e->arms.clear();
    e->arms.reserve(narms < 65536u ? narms : 0);
    for (uint32_t i = 0; i < narms && ok; ++i) {
      MatchArm arm;
      ok = get_pattern(r, arm.pat);
      if (!ok) break;
      ok = get_expr(r, arm.guard);
      if (!ok) break;
      ok = get_expr(r, arm.body);
      if (!ok) break;
      e->arms.push_back(std::move(arm));
    }
    if (!ok) break;

    uint32_t ncl = r.u32();
    if (!r.left((size_t)ncl)) { ok = false; break; }
    e->clauses.clear();
    e->clauses.reserve(ncl < 65536u ? ncl : 0);
    for (uint32_t i = 0; i < ncl && ok; ++i) {
      ForClause c;
      ok = get_pattern(r, c.pat);
      if (!ok) break;
      ok = get_expr(r, c.src);
      if (!ok) break;
      ok = get_expr(r, c.guard);
      if (!ok) break;
      c.is_from = r.u8() != 0;
      if (!r.ok) { ok = false; break; }
      e->clauses.push_back(std::move(c));
    }
    if (!ok) break;

    uint32_t nf = r.u32();
    if (!r.left((size_t)nf)) { ok = false; break; }
    e->fields.clear();
    e->fields.reserve(nf < 65536u ? nf : 0);
    for (uint32_t i = 0; i < nf && ok; ++i) {
      std::string nm = r.str();
      auto sub = std::make_shared<Expr>();
      ok = r.ok && get_expr(r, sub);
      if (ok) e->fields.push_back(std::make_pair(nm, std::move(sub)));
    }
    if (!ok) break;
    {
      uint32_t nd = r.u32();
      if (!r.ok || !r.left((size_t)nd)) { ok = false; break; }
      e->param_defaults.clear();
      for (uint32_t i = 0; i < nd && ok; ++i) {
        auto sub = std::make_shared<Expr>();
        ok = get_expr(r, sub);
        if (ok) e->param_defaults.push_back(std::move(sub));
      }
      if (!ok) break;
      e->vararg = r.str();
      e->kwarg = r.str();
      if (!r.ok) { ok = false; break; }
      uint32_t nk = r.u32();
      if (!r.ok || !r.left((size_t)nk)) { ok = false; break; }
      e->kw_args.clear();
      for (uint32_t i = 0; i < nk && ok; ++i) {
        std::string nm = r.str();
        auto sub = std::make_shared<Expr>();
        ok = r.ok && get_expr(r, sub);
        if (ok) e->kw_args.emplace_back(std::move(nm), std::move(sub));
      }
      if (!ok) break;
      ok = get_expr(r, e->star_arg);
      if (!ok) break;
      ok = get_expr(r, e->dstar_arg);
    }
  } while (false);
  r.leave();
  return ok;
}

// ---------------- 段: 一次编译追加的那一段 ----------------

struct Rec {
  uint32_t    created_at = 0;   // 条目写入时刻 (Unix 秒), 只用于诊断和主动过期
  std::string path;   // 键里的源文件路径
  std::string hash;   // 键里的内容哈希 (hex)
  std::string file;   // BcModule::file
  std::vector<Dep> deps;   // 依赖清单 (已逐个核对过内容哈希)
  int         main_def = -1;
  uint64_t    instrs = 0;
  BcPoolMark  mark;
  std::vector<BcModule::TypeInfo> types;
  std::vector<BcModule::TopDef> defs;
  std::vector<ImportDecl>       imports;
  std::vector<std::string>      exports;
  std::vector<BcModule::RecordInfo> records;
  std::vector<VP>               consts;
  std::vector<std::string>      names;
  std::vector<std::string>      fields;
  std::vector<Pattern>          pats;
  std::vector<ForDesc>          fordescs;
  std::vector<BcFn>             funcs;
};

// 落盘时要看的那部分元信息 (来自活的 BcModule, 不拷贝)。
struct Meta {
  std::string file;
  int         main_def = -1;
  uint64_t    instrs = 0;
  const std::vector<BcModule::TopDef>* defs = nullptr;
  const std::vector<ImportDecl>*       imports = nullptr;
  const std::vector<std::string>*      exports = nullptr;
  const std::vector<BcModule::RecordInfo>* records = nullptr;
  const std::vector<BcModule::TypeInfo>* types = nullptr;
};

bool put_instr(Writer& w, const Instr& in) {
  if ((uint8_t)in.op > (uint8_t)Op::PipeBranch) return false;
  w.u8((uint8_t)in.op);
  w.i32(in.a);
  w.i32(in.b);
  w.i32(in.c);
  w.i32(in.line);
  w.i64(in.imm);
  return true;
}

bool get_instr(Reader& r, Instr& in) {
  uint8_t op = r.u8();
  if (!r.ok || op > (uint8_t)Op::PipeBranch) return false;
  in.op = (Op)op;
  in.a = r.i32();
  in.b = r.i32();
  in.c = r.i32();
  in.line = r.i32();
  in.imm = r.i64();
  return r.ok;
}

bool put_unit(Writer& w, const std::shared_ptr<BcModule::Base>& base, const BcPoolMark& mark,
              const Meta& meta) {
  if (!base || !meta.defs || !meta.imports || !meta.exports) return false;
  if (mark.funcs > base->funcs.size() || mark.consts > base->consts.size() ||
      mark.names > base->names.size() || mark.fields > base->fields.size() ||
      mark.pats > base->pats.size() || mark.fordescs > base->fordescs.size())
    return false;

  w.str(meta.file);
  w.i32(meta.main_def);
  w.u64(meta.instrs);

  // 六张池的段起点。读回来时用 (当前池大小 - 段起点) 算下标差。
  w.u32((uint32_t)mark.funcs);
  w.u32((uint32_t)mark.consts);
  w.u32((uint32_t)mark.names);
  w.u32((uint32_t)mark.fields);
  w.u32((uint32_t)mark.pats);
  w.u32((uint32_t)mark.fordescs);

  w.u32((uint32_t)meta.defs->size());
  for (size_t i = 0; i < meta.defs->size(); ++i) {
    w.str((*meta.defs)[i].name);
    w.u8((*meta.defs)[i].is_fn ? 1 : 0);
    w.i32((*meta.defs)[i].func);
  }

  w.u32((uint32_t)meta.imports->size());
  for (size_t i = 0; i < meta.imports->size(); ++i) {
    const ImportDecl& imp = (*meta.imports)[i];
    w.str(imp.module);
    w.str(imp.alias);
    w.u32((uint32_t)imp.names.size());
    for (size_t k = 0; k < imp.names.size(); ++k) w.str(imp.names[k]);
  }

  w.u32((uint32_t)meta.exports->size());
  for (size_t i = 0; i < meta.exports->size(); ++i) w.str((*meta.exports)[i]);

  const size_t nrec = meta.records ? meta.records->size() : 0;
  w.u32((uint32_t)nrec);
  for (size_t i = 0; i < nrec; ++i) {
    const BcModule::RecordInfo& ri = (*meta.records)[i];
    w.str(ri.name);
    w.u32((uint32_t)ri.fields.size());
    for (size_t k = 0; k < ri.fields.size(); ++k) w.str(ri.fields[k]);
  }

  const size_t nty = meta.types ? meta.types->size() : 0;
  w.u32((uint32_t)nty);
  for (size_t i = 0; i < nty; ++i) {
    const BcModule::TypeInfo& ti = (*meta.types)[i];
    w.str(ti.name);
    w.u32((uint32_t)ti.variants.size());
    for (size_t k = 0; k < ti.variants.size(); ++k) w.str(ti.variants[k]);
  }

  w.u32((uint32_t)(base->consts.size() - mark.consts));
  for (size_t i = mark.consts; i < base->consts.size(); ++i)
    if (!put_value(w, base->consts[i])) return false;

  w.u32((uint32_t)(base->names.size() - mark.names));
  for (size_t i = mark.names; i < base->names.size(); ++i) w.str(base->names[i]);

  w.u32((uint32_t)(base->fields.size() - mark.fields));
  for (size_t i = mark.fields; i < base->fields.size(); ++i) w.str(base->fields[i]);

  w.u32((uint32_t)(base->pats.size() - mark.pats));
  for (size_t i = mark.pats; i < base->pats.size(); ++i)
    if (!put_pattern(w, base->pats[i])) return false;

  w.u32((uint32_t)(base->fordescs.size() - mark.fordescs));
  for (size_t i = mark.fordescs; i < base->fordescs.size(); ++i) {
    const ForDesc& d = base->fordescs[i];
    w.i32(d.pat);
    w.i32(d.guard);
    w.i32(d.body);
    w.u8(d.has_from ? 1 : 0);
    w.str(d.from_name);
    // 多 `in` 子句(zip)的两个字段。漏了它们, 缓存命中时 n_srcs 会读成 0,
    // 于是 for 一个源都不压栈 —— 症状是 "undefined name", 而现场编译是对的。
    w.u32((uint32_t)d.n_srcs);
    w.u32((uint32_t)d.extra_pats.size());
    for (int pid : d.extra_pats) w.i32(pid);
    w.u8(d.effect ? 1 : 0);
  }

  w.u32((uint32_t)(base->funcs.size() - mark.funcs));
  for (size_t i = mark.funcs; i < base->funcs.size(); ++i) {
    const BcFn& f = base->funcs[i];
    w.str(f.name);
    w.str(f.file);
    w.u32((uint32_t)f.params.size());
    for (size_t k = 0; k < f.params.size(); ++k) w.str(f.params[k]);
    // 类型标注: 重载分派靠它。漏了这两行的话, 从缓存加载的函数全都"没有
    // 标注", 挑重载时会退化成按顺序选第一个 —— 缓存命中与否行为不一致。
    w.u32((uint32_t)f.param_types.size());
    for (size_t k = 0; k < f.param_types.size(); ++k) w.str(f.param_types[k]);
    w.str(f.ret_type);
    w.u32((uint32_t)f.param_defaults.size());
    for (size_t k = 0; k < f.param_defaults.size(); ++k) w.i32(f.param_defaults[k]);
    w.str(f.vararg);
    w.str(f.kwarg);
    // 外部函数 (body 是 `extern "path"`) 没有字节码, 全部信息就这两个字段。
    // 漏掉它们, 缓存命中后 extern_path 是空的, 调用就退化成"什么都不做" ——
    // 冷跑对热跑错, 最难查的那种。
    w.str(f.extern_path);
    w.str(f.extern_symbol);
    w.u8(f.extern_slow ? 1 : 0);
    w.i32(f.line);
    w.u8(f.ast ? 1 : 0);
    if (f.ast && !put_block(w, *f.ast)) return false;
    w.u32((uint32_t)f.code.size());
    for (size_t k = 0; k < f.code.size(); ++k)
      if (!put_instr(w, f.code[k])) return false;
  }
  return true;
}

bool get_unit(Reader& r, Rec& rec) {
  rec.file = r.str();
  rec.main_def = r.i32();
  rec.instrs = r.u64();
  rec.mark.funcs = r.u32();
  rec.mark.consts = r.u32();
  rec.mark.names = r.u32();
  rec.mark.fields = r.u32();
  rec.mark.pats = r.u32();
  rec.mark.fordescs = r.u32();
  if (!r.ok) return false;

  uint32_t nd = r.u32();
  if (!r.left((size_t)nd)) return false;
  rec.defs.clear();
  rec.defs.reserve(nd < 65536u ? nd : 0);
  for (uint32_t i = 0; i < nd; ++i) {
    BcModule::TopDef td;
    td.name = r.str();
    td.is_fn = r.u8() != 0;
    td.func = r.i32();
    if (!r.ok) return false;
    rec.defs.push_back(td);
  }

  uint32_t ni = r.u32();
  if (!r.left((size_t)ni)) return false;
  rec.imports.clear();
  rec.imports.reserve(ni < 65536u ? ni : 0);
  for (uint32_t i = 0; i < ni; ++i) {
    ImportDecl imp;
    imp.module = r.str();
    imp.alias = r.str();
    uint32_t nn = r.u32();
    if (!r.ok || !r.left((size_t)nn)) return false;
    for (uint32_t k = 0; k < nn; ++k) {
      imp.names.push_back(r.str());
      if (!r.ok) return false;
    }
    rec.imports.push_back(std::move(imp));
  }

  uint32_t ne = r.u32();
  if (!r.left((size_t)ne)) return false;
  rec.exports.clear();
  rec.exports.reserve(ne < 65536u ? ne : 0);
  for (uint32_t i = 0; i < ne; ++i) {
    rec.exports.push_back(r.str());
    if (!r.ok) return false;
  }

  uint32_t nr = r.u32();
  if (!r.left((size_t)nr)) return false;
  rec.records.clear();
  rec.records.reserve(nr < 65536u ? nr : 0);
  for (uint32_t i = 0; i < nr; ++i) {
    BcModule::RecordInfo ri;
    ri.name = r.str();
    uint32_t nfld = r.u32();
    if (!r.ok || !r.left((size_t)nfld)) return false;
    for (uint32_t k = 0; k < nfld; ++k) {
      ri.fields.push_back(r.str());
      if (!r.ok) return false;
    }
    rec.records.push_back(std::move(ri));
  }

  uint32_t nty = r.u32();
  if (!r.left((size_t)nty)) return false;
  rec.types.clear();
  rec.types.reserve(nty < 65536u ? nty : 0);
  for (uint32_t i = 0; i < nty; ++i) {
    BcModule::TypeInfo ti;
    ti.name = r.str();
    uint32_t nv = r.u32();
    if (!r.ok || !r.left((size_t)nv)) return false;
    for (uint32_t k = 0; k < nv; ++k) {
      ti.variants.push_back(r.str());
      if (!r.ok) return false;
    }
    rec.types.push_back(std::move(ti));
  }

  uint32_t nc = r.u32();
  if (!r.left((size_t)nc)) return false;
  rec.consts.clear();
  rec.consts.reserve(nc < 65536u ? nc : 0);
  for (uint32_t i = 0; i < nc; ++i) {
    VP v;
    if (!get_value(r, v)) return false;
    rec.consts.push_back(std::move(v));
  }

  uint32_t nn2 = r.u32();
  if (!r.left((size_t)nn2)) return false;
  rec.names.clear();
  rec.names.reserve(nn2 < 65536u ? nn2 : 0);
  for (uint32_t i = 0; i < nn2; ++i) {
    rec.names.push_back(r.str());
    if (!r.ok) return false;
  }

  uint32_t nfl = r.u32();
  if (!r.left((size_t)nfl)) return false;
  rec.fields.clear();
  rec.fields.reserve(nfl < 65536u ? nfl : 0);
  for (uint32_t i = 0; i < nfl; ++i) {
    rec.fields.push_back(r.str());
    if (!r.ok) return false;
  }

  uint32_t npat = r.u32();
  if (!r.left((size_t)npat)) return false;
  rec.pats.clear();
  rec.pats.reserve(npat < 65536u ? npat : 0);
  for (uint32_t i = 0; i < npat; ++i) {
    Pattern p;
    if (!get_pattern(r, p)) return false;
    rec.pats.push_back(std::move(p));
  }

  uint32_t nfor = r.u32();
  if (!r.left((size_t)nfor)) return false;
  rec.fordescs.clear();
  rec.fordescs.reserve(nfor < 65536u ? nfor : 0);
  for (uint32_t i = 0; i < nfor; ++i) {
    ForDesc d;
    d.pat = r.i32();
    d.guard = r.i32();
    d.body = r.i32();
    d.has_from = r.u8() != 0;
    d.from_name = r.str();
    d.n_srcs = (int)r.u32();
    uint32_t nxp = r.u32();
    if (!r.left((size_t)nxp)) return false;
    d.extra_pats.reserve(nxp);
    for (uint32_t e = 0; e < nxp; ++e) d.extra_pats.push_back(r.i32());
    d.effect = r.u8() != 0;
    if (!r.ok) return false;
    rec.fordescs.push_back(std::move(d));
  }

  uint32_t nfn = r.u32();
  if (!r.left((size_t)nfn)) return false;
  rec.funcs.clear();
  rec.funcs.reserve(nfn < 65536u ? nfn : 0);
  for (uint32_t i = 0; i < nfn; ++i) {
    BcFn f;
    f.name = r.str();
    f.file = r.str();
    if (!r.ok) return false;
    uint32_t np = r.u32();
    if (!r.ok || !r.left((size_t)np)) return false;
    for (uint32_t k = 0; k < np; ++k) {
      f.params.push_back(r.str());
      if (!r.ok) return false;
    }
    uint32_t npt = r.u32();
    if (!r.ok || !r.left((size_t)npt)) return false;
    for (uint32_t k = 0; k < npt; ++k) {
      f.param_types.push_back(r.str());
      if (!r.ok) return false;
    }
    f.ret_type = r.str();
    if (!r.ok) return false;
    {
      uint32_t nd = r.u32();
      if (!r.ok || !r.left((size_t)nd)) return false;
      f.param_defaults.resize(nd);
      for (uint32_t k = 0; k < nd; ++k) f.param_defaults[k] = r.i32();
      f.vararg = r.str();
      f.kwarg = r.str();
      if (!r.ok) return false;
    }
    f.extern_path = r.str();
    if (!r.ok) return false;
    f.extern_symbol = r.str();
    if (!r.ok) return false;
    f.extern_slow = r.u8() != 0;
    if (!r.ok) return false;
    f.line = r.i32();
    uint8_t has_ast = r.u8();
    if (!r.ok) return false;
    if (has_ast) {
      auto blk = std::make_shared<Block>();
      if (!get_block(r, *blk)) return false;
      f.ast = blk;
    }
    uint32_t ncode = r.u32();
    if (!r.left((size_t)ncode)) return false;
    f.code.resize(ncode);
    for (uint32_t k = 0; k < ncode; ++k)
      if (!get_instr(r, f.code[k])) return false;
    rec.funcs.push_back(std::move(f));
  }
  return r.ok;
}

// ---------------- 下标差 ----------------

void remap_instr(Instr& in, int df, int dc, int dn, int dfl, int dp, int dd) {
  switch (in.op) {
    case Op::PushF:
      in.a += dc;
      break;
    case Op::PushS:
    case Op::Load:
    case Op::Field:
    case Op::Bin:
    case Op::Un:
    case Op::CallConst:
    case Op::TailCallConst:
      in.a += dn;
      break;
    case Op::TryModField:
      in.a += dn;
      in.b += dn;
      in.c += dn;
      break;
    case Op::LoadExtern:
      in.a += dn;
      in.b += dn;
      break;
    case Op::CallConstKw:
    case Op::TailCallConstKw:
      in.a += dn;
      if (in.c >= 0) in.c += dn;
      break;
    case Op::CallKw:
    case Op::TailCallKw:
      if (in.c >= 0) in.c += dn;
      break;
    case Op::MethodCall:
      in.b += dn;
      if (in.c >= 0) in.c += dn;
      break;
    case Op::MkRec:
    case Op::MkUpd:
      in.a += dfl;
      break;
    case Op::MakeFn:
    case Op::RunBlk:
    case Op::Discard:
    case Op::ArgFork:
      in.a += df;
      break;
    case Op::AsyncBind:
    case Op::SyncBind:
    case Op::JoinBind:
      in.a += dn;
      in.b += df;
      break;
    case Op::PipeBranch:
      in.a += dn;
      break;
    case Op::PatBind:
      in.a += dp;
      in.b += df;
      break;
    case Op::TryMatch:
      in.a += dp;   // b 是代码内偏移
      break;
    case Op::ForMapP:
    case Op::ForMapI:
      in.a += dd;
      break;
    default:
      // Jmp/JmpF/JmpT 的 a 是代码内偏移; Call/TailCall 的 a 是参数个数;
      // PushI 只有 imm; 其余不带下标。
      break;
  }
}

// 改写之后逐个验一遍: 下标必须落在新池的范围内。这一步把"校验和没抓到但
// 语义上已经错位"的文件也挡在命中之外 —— 宁可 miss, 不许野指针。
bool indices_ok(const Rec& rec, size_t nf, size_t nc, size_t nn, size_t nfl, size_t np,
                size_t nfd) {
  for (size_t i = 0; i < rec.funcs.size(); ++i) {
    const std::vector<Instr>& code = rec.funcs[i].code;
    for (size_t k = 0; k < code.size(); ++k) {
      const Instr& in = code[k];
      long a = in.a, b = in.b, c = in.c;
      switch (in.op) {
        case Op::PushF:
          if (a < 0 || (size_t)a >= nc) return false;
          break;
        case Op::PushS:
        case Op::Load:
        case Op::Field:
        case Op::Bin:
        case Op::Un:
        case Op::CallConst:
        case Op::TailCallConst:
          if (a < 0 || (size_t)a >= nn) return false;
          break;
        case Op::TryModField:
          if (a < 0 || (size_t)a >= nn) return false;
          if (b < 0 || (size_t)b >= nn) return false;
          if (c < 0 || (size_t)c >= nn) return false;
          break;
        case Op::LoadExtern:
          if (a < 0 || (size_t)a >= nn) return false;
          if (b < 0 || (size_t)b >= nn) return false;
          break;
        case Op::CallConstKw:
        case Op::TailCallConstKw:
          if (a < 0 || (size_t)a >= nn) return false;
          if (c >= 0 && (size_t)c >= nn) return false;
          break;
        case Op::CallKw:
        case Op::TailCallKw:
          if (c >= 0 && (size_t)c >= nn) return false;
          break;
        case Op::MethodCall:
          if (b < 0 || (size_t)b >= nn) return false;
          if (c >= 0 && (size_t)c >= nn) return false;
          break;
        case Op::MkRec:
        case Op::MkUpd:
          if (a < 0 || (size_t)a >= nfl) return false;
          if (b < 0 || (size_t)a + (size_t)b > nfl) return false;
          break;
        case Op::MakeFn:
        case Op::RunBlk:
        case Op::Discard:
        case Op::ArgFork:
          if (a < 0 || (size_t)a >= nf) return false;
          break;
        case Op::AsyncBind:
        case Op::SyncBind:
        case Op::JoinBind:
          if (a < 0 || (size_t)a >= nn) return false;
          if (b < 0 || (size_t)b >= nf) return false;
          break;
        case Op::PipeBranch:
          if (a < 0 || (size_t)a >= nn) return false;
          break;
        case Op::PatBind:
          if (a < 0 || (size_t)a >= np) return false;
          if (b < 0 || (size_t)b >= nf) return false;
          break;
        case Op::TryMatch:
          if (a < 0 || (size_t)a >= np) return false;
          break;
        case Op::ForMapP:
        case Op::ForMapI:
          if (a < 0 || (size_t)a >= nfd) return false;
          break;
        default:
          break;
      }
    }
  }
  for (size_t i = 0; i < rec.fordescs.size(); ++i) {
    const ForDesc& d = rec.fordescs[i];
    if (d.pat < 0 || (size_t)d.pat >= np) return false;
    if (d.guard >= 0 && (size_t)d.guard >= nf) return false;
    if (d.body < 0 || (size_t)d.body >= nf) return false;
  }
  for (size_t i = 0; i < rec.defs.size(); ++i) {
    if (rec.defs[i].func < 0) continue;
    if ((size_t)rec.defs[i].func >= nf) return false;
  }
  return true;
}

// 把 rec 的段按下标差并进 g_base。调用方持 g_compile_mu。
// 失败 = 什么都不改 (先算好再整体追加)。
bool apply(Rec& rec) {
  if (!g_base) return false;
  const size_t nf = g_base->funcs.size();
  const size_t nc = g_base->consts.size();
  const size_t nn = g_base->names.size();
  const size_t nfl = g_base->fields.size();
  const size_t np = g_base->pats.size();
  const size_t nfd = g_base->fordescs.size();

  int df = (int)nf - (int)rec.mark.funcs;
  int dc = (int)nc - (int)rec.mark.consts;
  int dn = (int)nn - (int)rec.mark.names;
  int dfl = (int)nfl - (int)rec.mark.fields;
  int dp = (int)np - (int)rec.mark.pats;
  int dd = (int)nfd - (int)rec.mark.fordescs;

  for (size_t i = 0; i < rec.funcs.size(); ++i) {
    std::vector<Instr>& code = rec.funcs[i].code;
    for (size_t k = 0; k < code.size(); ++k)
      remap_instr(code[k], df, dc, dn, dfl, dp, dd);
  }
  for (size_t i = 0; i < rec.fordescs.size(); ++i) {
    ForDesc& d = rec.fordescs[i];
    if (d.pat >= 0) d.pat += dp;
    if (d.guard >= 0) d.guard += df;
    if (d.body >= 0) d.body += df;
    for (auto& pid : d.extra_pats)
      if (pid >= 0) pid += dp;
  }
  for (size_t i = 0; i < rec.funcs.size(); ++i)
    for (size_t k = 0; k < rec.funcs[i].param_defaults.size(); ++k)
      if (rec.funcs[i].param_defaults[k] >= 0)
        rec.funcs[i].param_defaults[k] += df;
  for (size_t i = 0; i < rec.defs.size(); ++i)
    if (rec.defs[i].func >= 0) rec.defs[i].func += df;

  if (!indices_ok(rec, nf + rec.funcs.size(), nc + rec.consts.size(), nn + rec.names.size(),
                  nfl + rec.fields.size(), np + rec.pats.size(), nfd + rec.fordescs.size()))
    return false;

  for (size_t i = 0; i < rec.consts.size(); ++i) g_base->consts.push_back(std::move(rec.consts[i]));
  for (size_t i = 0; i < rec.names.size(); ++i) g_base->names.push_back(std::move(rec.names[i]));
  for (size_t i = 0; i < rec.fields.size(); ++i) g_base->fields.push_back(std::move(rec.fields[i]));
  for (size_t i = 0; i < rec.pats.size(); ++i) g_base->pats.push_back(std::move(rec.pats[i]));
  for (size_t i = 0; i < rec.fordescs.size(); ++i)
    g_base->fordescs.push_back(std::move(rec.fordescs[i]));
  for (size_t i = 0; i < rec.funcs.size(); ++i) g_base->funcs.push_back(std::move(rec.funcs[i]));
  return true;
}

// ---------------- 文件 ----------------

bool read_file_bytes(const std::string& path, std::string& out) {
  std::ifstream in(path.c_str(), std::ios::binary);
  if (!in) return false;
  in.seekg(0, std::ios::end);
  std::streamoff sz = in.tellg();
  if (sz < 0 || (uint64_t)sz > kMaxFile || (uint64_t)sz < kHeaderLen) return false;
  in.seekg(0, std::ios::beg);
  out.resize((size_t)sz);
  in.read(&out[0], (std::streamsize)sz);
  return in.good() || in.eof();
}

bool write_file_bytes(const std::string& path, const std::string& bytes) {
  std::error_code ec;
  fs::create_directories(fs::path(path).parent_path(), ec);
  if (ec) return false;

  const std::string tmp = path + ".tmp";
  {
    std::ofstream out(tmp.c_str(), std::ios::binary | std::ios::trunc);
    if (!out) return false;
    out.write(bytes.data(), (std::streamsize)bytes.size());
    out.flush();
    if (!out.good()) {
      out.close();
      fs::remove(tmp, ec);
      return false;
    }
  }
  ec.clear();
  fs::rename(tmp, path, ec);
  if (!ec) return true;
  // Windows 上 rename 不覆盖已存在的目标: 先删再rename。
  std::error_code ec2;
  fs::remove(path, ec2);
  ec.clear();
  fs::rename(tmp, path, ec);
  if (ec) {
    fs::remove(tmp, ec2);
    return false;
  }
  return true;
}

uint32_t read_u32(const unsigned char* p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
         ((uint32_t)p[3] << 24);
}

uint64_t read_u64(const unsigned char* p) {
  return (uint64_t)read_u32(p) | ((uint64_t)read_u32(p + 4) << 32);
}

void write_u32(unsigned char* p, uint32_t v) {
  for (int i = 0; i < 4; ++i) p[i] = (unsigned char)((v >> (8 * i)) & 0xFFu);
}

void write_u64(unsigned char* p, uint64_t v) {
  write_u32(p, (uint32_t)(v & 0xFFFFFFFFu));
  write_u32(p + 4, (uint32_t)(v >> 32));
}

// ---------------- 依赖: 路径 / 闭包 / 待落盘队列 ----------------
//
// 这一节只做两件事: 把一个文件"依赖了哪些文件"摊平, 以及在命中前核对它们。
// 不做语法分析 —— 依赖清单是从 import 声明 (编译时看到的那份) 和别的条目里
// 已经算好的表里来的, 不需要再读一遍源码去解析。

// 路径归一化。规则必须和 loader.cpp / bc_vm.cpp 的 norm_path 一致: 依赖表里
// 的路径要和加载器传给 bc_cache_load_module 的 abs 逐字节相同, 否则同一个
// 模块在两处成了两个键, 闭包查不到东西。
std::string norm_path(const std::string& p) {
  std::string s = p;
  for (size_t k = 0; k < s.size(); ++k)
    if (s[k] == '\\') s[k] = '/';

  std::string drive;
  bool abs = false;
  if (s.size() >= 2 && std::isalpha((unsigned char)s[0]) && s[1] == ':') {
    drive = s.substr(0, 2);
    s = s.substr(2);
    abs = true;
  }
  if (!s.empty() && s[0] == '/') abs = true;

  std::vector<std::string> parts;
  size_t i = 0;
  while (i <= s.size()) {
    size_t j = s.find('/', i);
    std::string seg = s.substr(i, j == std::string::npos ? std::string::npos : j - i);
    i = (j == std::string::npos) ? s.size() + 1 : j + 1;
    if (seg.empty() || seg == ".") continue;
    if (seg == "..") {
      if (!parts.empty() && parts.back() != "..") parts.pop_back();
      else if (!abs) parts.push_back("..");
      continue;
    }
    parts.push_back(seg);
  }

  std::string out = drive;
  if (abs) out += "/";
  for (size_t k = 0; k < parts.size(); ++k) {
    if (k) out += "/";
    out += parts[k];
  }
  if (out.empty()) out = ".";
  return out;
}

bool is_abs_path(const std::string& p) {
  if (!p.empty() && p[0] == '/') return true;
  return p.size() >= 2 && std::isalpha((unsigned char)p[0]) && p[1] == ':';
}

// 最后一段没有点号就补 .vela; "util.v2" 这种原样留着。
std::string with_vela_ext(const std::string& spec) {
  std::string s = spec;
  for (size_t k = 0; k < s.size(); ++k)
    if (s[k] == '\\') s[k] = '/';
  size_t slash = s.rfind('/');
  std::string last = (slash == std::string::npos) ? s : s.substr(slash + 1);
  if (last.find('.') != std::string::npos) return s;
  return s + ".vela";
}

std::string dir_of(const std::string& file) {
  std::string p = norm_path(file);
  size_t slash = p.rfind('/');
  if (slash == std::string::npos) return ".";
  std::string dir = p.substr(0, slash);
  if (dir.empty()) return "/";
  return dir;
}

// 读一个源文件的全部字节。和 read_file_bytes 分开: 那个是给缓存文件用的,
// 有 32 字节头的下限; 源文件可能短得多。
bool read_src(const std::string& path, std::string& out) {
  std::ifstream in(path.c_str(), std::ios::binary);
  if (!in) return false;
  in.seekg(0, std::ios::end);
  std::streamoff sz = in.tellg();
  if (sz < 0 || (uint64_t)sz > kMaxFile) return false;
  in.seekg(0, std::ios::beg);
  out.resize((size_t)sz);
  if (sz > 0) in.read(&out[0], (std::streamsize)sz);
  return static_cast<bool>(in) || in.eof();
}

std::string sha_dig(const std::string& src) {
  unsigned char d[32];
  vhash::sha256_digest(src.data(), src.size(), d);
  return std::string(reinterpret_cast<const char*>(d), sizeof d);
}

// import 里的 spec 相对 from_file 所在目录解析成规范化路径; 文件不存在返回空。
std::string resolve_dep(const std::string& from_file, const std::string& spec) {
  std::string p = with_vela_ext(spec);
  std::string full;
  if (is_abs_path(p)) {
    full = norm_path(p);
  } else {
    std::string base = dir_of(from_file);
    if (base.empty()) base = ".";
    full = norm_path(base + "/" + p);
  }
  std::ifstream in(full.c_str(), std::ios::binary);
  if (!in) return std::string();
  return full;
}

// 本次运行里"已经知道"的两张表:
//   g_dep_paths   某个文件的条目里记着的依赖路径 (从磁盘上的条目读出来的)
//   g_dep_imports 某个文件本次编译时看到的 import 清单
// 两张表都只描述文件内容, 一次运行内有效 —— bc_cache_reset_stats 清空。
std::mutex                                      g_dep_mu;
std::map<std::string, std::vector<std::string>> g_dep_paths;
std::map<std::string, std::vector<ImportDecl>>  g_dep_imports;

void note_dep_paths(const std::string& abs, const std::vector<Dep>& deps) {
  std::vector<std::string> ps;
  ps.reserve(deps.size());
  for (size_t i = 0; i < deps.size(); ++i) ps.push_back(deps[i].path);
  std::lock_guard<std::mutex> lk(g_dep_mu);
  g_dep_paths[abs] = std::move(ps);
}

void note_imports(const std::string& abs, const std::vector<ImportDecl>& imports) {
  std::lock_guard<std::mutex> lk(g_dep_mu);
  g_dep_imports[abs] = imports;
}

// 依赖集合的递归展开。memo 接住重复的子树, visiting 挡环 (真成环的话加载器
// 那边会报 circular import, 这里只要别转圈)。
struct DepResolver {
  std::map<std::string, std::vector<std::string>> memo;
  std::set<std::string> visiting;

  // 把一份 import 清单展开成平铺路径表。有一个环节不知道就返回 false。
  bool expand(const std::string& from_file, const std::vector<ImportDecl>& imports,
              std::vector<std::string>& out) {
    bool ok = true;
    std::set<std::string> seen;
    out.clear();
    for (size_t k = 0; k < imports.size(); ++k) {
      const std::string& spec = imports[k].module;
      if (spec.rfind("std.", 0) == 0) continue;   // 内建模块没有文件
      std::string dep = resolve_dep(from_file, spec);
      if (dep.empty()) {                          // 文件没了: 加载器会报错
        ok = false;
        continue;
      }
      if (!seen.insert(dep).second) continue;
      out.push_back(dep);
      std::vector<std::string> sub;
      if (!paths_of(dep, sub)) {
        ok = false;
        continue;
      }
      for (size_t j = 0; j < sub.size(); ++j)
        if (seen.insert(sub[j]).second) out.push_back(sub[j]);
    }
    return ok;
  }

  // abs 的依赖闭包 (不含自己): 优先用它条目里记着的平铺表, 否则用它自己的
  // import 清单现算。两条路都没有 = 不知道它依赖什么。
  bool paths_of(const std::string& abs, std::vector<std::string>& out) {
    auto m = memo.find(abs);
    if (m != memo.end()) {
      out = m->second;
      return true;
    }
    if (!visiting.insert(abs).second) return false;   // 环

    std::vector<std::string> known;
    std::vector<ImportDecl>  imps;
    bool has_known = false, has_imps = false;
    {
      std::lock_guard<std::mutex> lk(g_dep_mu);
      auto p = g_dep_paths.find(abs);
      if (p != g_dep_paths.end()) {
        known = p->second;
        has_known = true;
      }
      auto i = g_dep_imports.find(abs);
      if (i != g_dep_imports.end()) {
        imps = i->second;
        has_imps = true;
      }
    }

    bool ok = false;
    if (has_known) {
      std::set<std::string> seen;
      out.clear();
      for (size_t k = 0; k < known.size(); ++k)
        if (seen.insert(known[k]).second) out.push_back(known[k]);
      ok = true;
    } else if (has_imps) {
      ok = expand(abs, imps, out);
    }

    visiting.erase(abs);
    if (ok) memo[abs] = out;
    return ok;
  }
};

// 路径表 -> 带内容哈希的清单。任何一个文件读不出来就是不完整。
bool seal_deps(const std::vector<std::string>& paths, std::vector<Dep>& out) {
  out.clear();
  out.reserve(paths.size());
  for (size_t i = 0; i < paths.size(); ++i) {
    std::string src;
    if (!read_src(paths[i], src)) return false;
    Dep d;
    d.path = paths[i];
    vhash::sha256_digest(src.data(), src.size(), d.dig);
    out.push_back(std::move(d));
  }
  return true;
}

// 命中前核对: 逐个读、算哈希、比。任何一个不同或文件消失都算没过。
// 依赖还对不对。
//
// 两道闸, 各管各的:
//   1. **内容哈希** —— 权威。内容变了就作废, 和 mtime 无关(改回来又算 "没变")。
//   2. **mtime 快照** —— 兜底。记的是"写缓存那一刻这些文件的修改时间", 现在
//      有人动了文件就作废, 哪怕内容哈希算出来一样。
//
// 为什么两道都要: 哈希是对的就一定是对的, 它管正确性; mtime 管的是"我没
// 算到的地方"。踩过 —— 给 BcFn 加了字段但忘了进序列化, 缓存里存的是残缺
// 的编译结果, 而键完全没变, 于是"第一次跑对、第二次跑错"。那时候如果看
// 一眼 mtime: 源文件(编译器源码)明明比缓存条目新, 立刻就知道该怀疑哪边。
bool deps_current(const std::vector<Dep>& deps, uint32_t created_at) {
  for (size_t i = 0; i < deps.size(); ++i) {
    std::string src;
    if (!read_src(deps[i].path, src)) return false;
    unsigned char got[32];
    vhash::sha256_digest(src.data(), src.size(), got);
    if (std::memcmp(got, deps[i].dig, sizeof got) != 0) return false;
    // mtime 闸: 只对"有明确写入时刻"的条目生效。老条目的 created_at 是 0,
    // 那时还没有这个字段, 拿它比会把一切都判成失效 —— 那种条目让它走哈希。
    if (created_at != 0) {
      long long mt = file_mtime_seconds(deps[i].path);
      if (mt > 0 && (unsigned long long)mt > (unsigned long long)created_at) return false;
    }
  }
  return true;
}

// 编好了但还没落盘的条目。依赖清单要等模块全部加载完才收得齐 (主文件先编译、
// 后加载模块), 所以统一在 bc_cache_commit_main 落盘。
struct Pending {
  bool        is_main = false;
  std::string path;    // 键里的路径
  std::string file;    // 缓存文件名
  std::string dig;     // 源内容 sha256 (32 字节)
  std::vector<ImportDecl> imports;
  std::string unit;    // 已序列化的"段" (put_unit 的字节)
};

std::mutex           g_pend_mu;
std::vector<Pending> g_pending;

void queue_pending(Pending&& p) {
  std::lock_guard<std::mutex> lk(g_pend_mu);
  g_pending.push_back(std::move(p));
}

std::string cache_file_for(const std::string& src) {
  unsigned char digest[32];
  vhash::sha256_digest(src.data(), src.size(), digest);
  std::string hex = vhash::to_hex(digest, sizeof digest);
  return bc_cache_dir() + "/" + hex.substr(0, kNameHex) + ".vbc";
}

// 读盘 + 校验 + 解析。任何一步不对都返回 false (调用方当 miss 处理)。
bool load_record(const std::string& path, const std::string& src, const std::string& file,
                 Rec* rec) {
  std::string raw;
  if (!read_file_bytes(file, raw)) return false;
  const unsigned char* p = reinterpret_cast<const unsigned char*>(raw.data());

  if (std::memcmp(p, kMagic, sizeof kMagic) != 0) return false;
  if (read_u32(p + 8) != kFormat) return false;
  if (read_u32(p + 12) != kCompilerFp) return false;

  const uint32_t created_at = read_u32(p + 28);
  if (rec) rec->created_at = created_at;
  // 太旧的条目当 miss。默认不设上限: 缓存该不该失效由内容决定, 时间只是
  // 额外的一道闸 —— 但有人确实想让"放了一周的编译产物"重来一次。
  if (const char* ma = std::getenv("VELA_CACHE_MAX_AGE")) {
    long long max_age = std::atoll(ma);
    if (max_age > 0) {
      long long age = (long long)::time(nullptr) - (long long)created_at;
      if (age > max_age) return false;
    }
  }
  const uint64_t payload_len = read_u64(p + 16);
  if (payload_len != (uint64_t)raw.size() - kHeaderLen) return false;   // 截断/多尾巴
  const uint32_t crc_want = read_u32(p + 24);
  const unsigned char* payload = p + kHeaderLen;
  if (vhash::crc32(payload, (size_t)payload_len) != crc_want) return false;

  Reader r;
  r.p = payload;
  r.n = (size_t)payload_len;

  rec->path = r.str();
  unsigned char want_hash[32];
  r.raw(want_hash, sizeof want_hash);
  if (!r.ok) return false;

  unsigned char have_hash[32];
  vhash::sha256_digest(src.data(), src.size(), have_hash);
  if (std::memcmp(want_hash, have_hash, sizeof have_hash) != 0) return false;

  // 键的另一半: 路径。同一份内容换个路径跑就是另一个缓存条目。
  if (rec->path != path) return false;

  // 依赖清单: 被导入模块的路径 + 内容哈希。模块改了内容 (哪怕只有 export 名单
  // 变了) 这里就对不上, 整份条目作废。作废 = miss, 不报错不打印。
  if (!get_deps(r, rec->deps)) return false;
  if (!deps_current(rec->deps, rec->created_at)) return false;

  if (!get_unit(r, *rec)) return false;
  if (!r.ok || r.at != r.n) return false;   // 载荷里多出来的字节也算损坏
  return true;
}

// 把段序列化成字节 (落盘时机推迟到 commit, 所以先扣在内存里)。
bool serialize_unit(const std::shared_ptr<BcModule::Base>& base, const BcPoolMark& mark,
                    const Meta& meta, std::string& out) {
  Writer w;
  if (!put_unit(w, base, mark, meta)) return false;
  out = std::move(w.buf);
  return true;
}

// 落盘: 头 + (路径, 内容哈希, 依赖清单, 段)。
bool write_record(const std::string& file, const std::string& path, const std::string& dig,
                  const std::vector<Dep>& deps, const std::string& unit) {
  Writer w;
  w.str(path);
  w.raw(dig.data(), dig.size());
  put_deps(w, deps);
  w.buf += unit;

  std::string out;
  out.resize(kHeaderLen);
  unsigned char* h = reinterpret_cast<unsigned char*>(&out[0]);
  std::memcpy(h, kMagic, sizeof kMagic);
  write_u32(h + 8, kFormat);
  write_u32(h + 12, kCompilerFp);
  write_u64(h + 16, (uint64_t)w.buf.size());
  write_u32(h + 24, vhash::crc32(w.buf.data(), w.buf.size()));
  // 第 28 字节原来是保留位, 现在放**写入时刻**(Unix 秒)。
  //
  // 4 字节够到 2106 年, 而缓存条目本来就活不过一次源码改动, 用它做"这条
  // 有多旧"的判断绰绰有余。真正决定命中与否的还是内容哈希 —— 时间戳不
  // 参与正确性, 只参与"要不要主动丢掉太旧的"。
  write_u32(h + 28, (uint32_t)::time(nullptr));
  out += w.buf;
  return write_file_bytes(file, out);
}

}  // namespace

// ---------------- 对外接口 ----------------

std::string bc_cache_dir() {
  std::string exe = exe_path();
  std::string base;
  if (!exe.empty()) {
    size_t i = exe.find_last_of("/\\");
    if (i != std::string::npos) base = exe.substr(0, i);
  }
  if (base.empty()) base = "build";
  return base + "/cache";
}

BcPoolMark bc_pool_mark() {
  BcPoolMark m;
  if (!g_base) return m;
  std::lock_guard<std::mutex> lk(g_compile_mu);
  m.funcs = g_base->funcs.size();
  m.consts = g_base->consts.size();
  m.names = g_base->names.size();
  m.fields = g_base->fields.size();
  m.pats = g_base->pats.size();
  m.fordescs = g_base->fordescs.size();
  return m;
}

std::shared_ptr<BcModule> bc_cache_load_main(const std::string& path, const std::string& src,
                                             BcCacheResult* res) {
  if (res) *res = BcCacheResult::Miss;
  if (g_cache_off) {
    if (res) *res = BcCacheResult::Off;
    g_last = BcCacheResult::Off;
    return nullptr;
  }
  try {
    const std::string file = cache_file_for(src);
    Rec rec;
    if (!load_record(path, src, file, &rec)) {
      g_last = BcCacheResult::Miss;
      return nullptr;
    }
    size_t first_func = 0;
    {
      std::lock_guard<std::mutex> lk(g_compile_mu);
      if (!g_base) g_base = std::make_shared<BcModule::Base>();
      first_func = g_base->funcs.size();
      if (!apply(rec)) {
        g_last = BcCacheResult::Miss;
        return nullptr;
      }
    }
    auto m = std::make_shared<BcModule>();
    m->base = g_base;
    m->defs = std::move(rec.defs);
    m->imports = std::move(rec.imports);
    m->records = std::move(rec.records);
    m->types = std::move(rec.types);
    m->file = path;   // 用本次的路径, 相对导入的基准才和正常路径一致
    m->first_func = (int)first_func;
    m->instrs = (size_t)rec.instrs;
    m->nfuncs = g_base->funcs.size() - first_func;
    m->main_def = rec.main_def;
    g_last_deps = (long)rec.deps.size();
    if (res) *res = BcCacheResult::Hit;
    g_last = BcCacheResult::Hit;
    return m;
  } catch (...) {
    if (res) *res = BcCacheResult::Miss;
    g_last = BcCacheResult::Miss;
    return nullptr;
  }
}

void bc_cache_store_main(const std::string& path, const std::string& src,
                         const BcPoolMark& mark, const std::shared_ptr<BcModule>& m) {
  if (g_cache_off || !m || !m->base) return;
  try {
    static const std::vector<std::string> kNone;
    Meta meta;
    meta.file = m->file;
    meta.main_def = m->main_def;
    meta.instrs = (uint64_t)m->instrs;
    meta.defs = &m->defs;
    meta.imports = &m->imports;
    meta.exports = &kNone;
    meta.records = &m->records;
    meta.types = &m->types;

    // 段先序列化出来存着: 依赖清单这会儿还不全 (模块没加载), 等 commit。
    Pending p;
    p.is_main = true;
    p.path = path;
    p.file = cache_file_for(src);
    p.dig = sha_dig(src);
    p.imports = m->imports;
    if (!serialize_unit(m->base, mark, meta, p.unit)) return;
    note_imports(path, p.imports);
    queue_pending(std::move(p));
  } catch (...) {
    // 写不进去就算了。缓存是优化, 不是正确性依赖。
  }
}

bool bc_cache_load_module(const std::string& abs, const std::string& src, BcCacheUnit* out) {
  if (g_cache_off || !out) return false;
  try {
    const std::string file = cache_file_for(src);
    Rec rec;
    if (!load_record(abs, src, file, &rec)) {
      ++g_mod_misses;
      return false;
    }
    // 条目里的依赖表是平铺的闭包, 上层 (它 import 的模块/主文件) 直接并进去
    // 就行, 不用再去递归读文件。
    note_dep_paths(abs, rec.deps);
    {
      std::lock_guard<std::mutex> lk(g_compile_mu);
      if (!g_base) g_base = std::make_shared<BcModule::Base>();
      if (!apply(rec)) {
        ++g_mod_misses;
        return false;
      }
    }
    out->defs = std::move(rec.defs);
    out->imports = std::move(rec.imports);
    out->exports = std::move(rec.exports);
    out->records = std::move(rec.records);
    out->types = std::move(rec.types);
    ++g_mod_hits;
    return true;
  } catch (...) {
    ++g_mod_misses;
    return false;
  }
}

void bc_cache_store_module(const std::string& abs, const std::string& src,
                           const BcPoolMark& mark, const BcCacheUnit& unit) {
  if (g_cache_off) return;
  try {
    if (!g_base) return;
    Meta meta;
    meta.file = abs;
    meta.main_def = -1;
    meta.instrs = 0;
    meta.defs = &unit.defs;
    meta.imports = &unit.imports;
    meta.exports = &unit.exports;
    meta.records = &unit.records;
    meta.types = &unit.types;

    Pending p;
    p.is_main = false;
    p.path = abs;
    p.file = cache_file_for(src);
    p.dig = sha_dig(src);
    p.imports = unit.imports;
    if (!serialize_unit(g_base, mark, meta, p.unit)) return;
    note_imports(abs, p.imports);
    queue_pending(std::move(p));
  } catch (...) {
  }
}

void bc_cache_commit_main() {
  std::vector<Pending> pend;
  {
    std::lock_guard<std::mutex> lk(g_pend_mu);
    pend.swap(g_pending);
  }
  if (g_cache_off) return;

  // 一次运行内共享: 模块之间会互相复用展开结果。
  DepResolver rs;
  for (size_t i = 0; i < pend.size(); ++i) {
    const Pending& p = pend[i];
    try {
      std::vector<std::string> paths;
      std::vector<Dep> deps;
      // 依赖清单收不齐 (某个文件读不到、某个模块这次既没编也没缓存) 就不写。
      // 半张表比没有表更糟: 漏掉的那个依赖变了, 条目照样会命中。
      if (!rs.paths_of(p.path, paths)) continue;
      if (!seal_deps(paths, deps)) continue;
      if (!write_record(p.file, p.path, p.dig, deps, p.unit)) continue;
      note_dep_paths(p.path, deps);
      if (p.is_main) g_last_deps = (long)deps.size();
    } catch (...) {
      // 一条写不进去不影响别的。
    }
  }
}

BcCacheResult bc_cache_last() { return g_last; }
long bc_cache_module_hits() { return g_mod_hits; }
long bc_cache_module_misses() { return g_mod_misses; }
long bc_cache_last_deps() { return g_last_deps; }

const char* bc_cache_result_name(BcCacheResult r) {
  switch (r) {
    case BcCacheResult::Hit:  return "hit";
    case BcCacheResult::Miss: return "miss";
    case BcCacheResult::Off:  return "off";
  }
  return "?";
}

void bc_cache_reset_stats() {
  g_last = BcCacheResult::Miss;
  g_mod_hits = 0;
  g_mod_misses = 0;
  g_last_deps = 0;
  // 上一次运行没落盘的条目和两张依赖表都作废: 文件内容可能已经变了。
  {
    std::lock_guard<std::mutex> lk(g_pend_mu);
    g_pending.clear();
  }
  {
    std::lock_guard<std::mutex> lk(g_dep_mu);
    g_dep_paths.clear();
    g_dep_imports.clear();
  }
}

std::string bc_cache_entry_source(const std::string& path) {
  std::string raw;
  if (!read_file_bytes(path, raw)) return std::string();
  if (raw.size() < kHeaderLen) return std::string();
  const unsigned char* p = reinterpret_cast<const unsigned char*>(raw.data());
  if (std::memcmp(p, kMagic, sizeof kMagic) != 0) return std::string();
  if (read_u32(p + 8) != kFormat) return std::string();
  // 这里故意不比 kCompilerFp: 那是"命中与否"的条件, 不是"条目是否完好"的条件。
  const uint64_t payload_len = read_u64(p + 16);
  if (payload_len != (uint64_t)raw.size() - kHeaderLen) return std::string();
  const uint32_t crc_want = read_u32(p + 24);
  const unsigned char* payload = p + kHeaderLen;
  if (vhash::crc32(payload, (size_t)payload_len) != crc_want) return std::string();
  Reader r;
  r.p = payload;
  r.n = (size_t)payload_len;
  std::string src = r.str();
  if (!r.ok) return std::string();
  return src;
}
