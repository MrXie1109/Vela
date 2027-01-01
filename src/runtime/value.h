#pragma once

#include "runtime/bigint.h"

// Value 在全局命名空间(历史原因), BigInt 在 vela:: 里。用一个别名把两者接上,
// 免得每处都写 vela::BigInt。
using vela::BigInt;
/**
 * \file runtime/value.h
 * \brief Vela 运行时值表示。所有值是不可变的 shared_ptr, 没有原地修改。
 */

#include <atomic>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>
#include <future>
#include <stdexcept>

#include "vp_pool.h"

enum class Tag {
  Nil, Int, Float, Bool, Str,
  List, Tuple, Adt, Record, Map,
  Fn, Builtin,
  // 超出 int64 的整数。**用户看不见这个 tag** —— tag_type_name 把它报成
  // "Int", 算术自动在两种表示之间切换。出现它只意味着"这个数 int64 装不下",
  // 不是"这是另一种类型"。
  BigInt,
  // 未就绪: 值还没算出来, 里面挂着一个 future。
  // 读它的地方先 force(), 不读它的地方(比如 for 里丢掉的返回值)就不用等。
  Pending,
  // 类型值: type(v) 的返回, 也是 Int / Str / ... 写在值位置时的样子。
  // s 是类型名; builtin_id 指向对应的转换内建(Str/Int/Float/Bool 才有, 其余 -1),
  // 所以它同时是可调用值。加在末尾: 前面的编号不动。
  TypeVal,
  // 惰性整数区间: `1..10` 不带方括号时的样子。左边端点是 items[0], 右边是
  // items[1], 闭区间。它不物化成 List —— `for x in 1..10` 直接按索引走。
  // 加在末尾: 前面的编号不动。
  Range,
  // 字节串: 内容是不可变字节序列, 存在 s 里。
  Bytes,
  // 集合: 和 Map 共用持久化哈希 trie, hamt 里每个键映射到 Nil。
  // 加在末尾: 前面的编号不动。
  Set
};

struct Value;
using VP = std::shared_ptr<Value>;

/// 持久化哈希 trie 的节点。实现在 value.cpp。
struct HamtNode;
using HamtP = std::shared_ptr<const HamtNode>;


struct Expr;
struct Block;

struct Env;
using EnvP = std::shared_ptr<Env>;

/// 用户闭包。体一律是块: 只有尾表达式时 binds 为空。
struct Fn {
  std::string              name;    // 具名函数才能做尾调用优化, lambda 是空
  std::vector<std::string> params;
  // 默认值: 与 params 等长; 下标是该默认值表达式的字节码函数号, -1 = 没有。
  std::vector<int>         param_defaults;
  std::string              vararg;   // *args 的名字, 空 = 没有
  std::string              kwarg;    // **kw 的名字, 空 = 没有
  // 参数的**类型标注**, 与 params 等长, 空串表示没标注(任何类型都行)。
  // 重载解析靠它 —— 没标注的参数在匹配时算"永远接受"。
  std::vector<std::string> param_types;   // 与 params 等长, 空串 = 没标注
  std::string              ret_type;      // 返回类型的标注, 空串 = 没标注
  std::shared_ptr<Block>   body;
  // 这个实现自己的字节码下标。**不能借用 VP 上的 builtin_id** —— 重载时
  // 那个是重载集头的下标, 换成别的实现后下标就不对了。
  int                      code = -1;
  EnvP                     env;
  // 重载: 同一名字的其它实现。非空时这个 Fn 是个**重载集**, 调用它要按
  // 实参挑一个(见 pick_overload)。自己也算候选之一。
  std::vector<std::shared_ptr<Fn>> overloads;
  // 定义所在的源文件。标准库是用 Vela 源码写的, 它的 assert 该指向 <std:map>
  // 而不是用户文件 —— 否则报错行号会把用户带到错误的地方。
  std::string              src_file;
  // 非空表示这是个外部函数: 体是 `extern "path"`, body 里没有字节码。
  // 调用时走 dlopen + dlsym, 符号名就是 name。
  std::string              extern_path;
  std::string              extern_symbol;
  bool                     extern_slow = false;
};

extern std::string g_src_file;   // 定义在 value.cpp, 诊断用

/// 进入一个函数时切换诊断用的源文件, 离开时自动复原。
struct SrcFileGuard {
  std::string saved_;
  bool        active_ = false;
  explicit SrcFileGuard(const std::string& f) {
    if (!f.empty()) {
      saved_ = g_src_file;
      g_src_file = f;
      active_ = true;
    }
  }
  ~SrcFileGuard() {
    if (active_) g_src_file = saved_;
  }
  SrcFileGuard(const SrcFileGuard&) = delete;
  SrcFileGuard& operator=(const SrcFileGuard&) = delete;
};

/// 存活值计数。用来验证成环的环境真的被回收了, 而不是"设计上不会成环"。
extern std::atomic<long> g_live_values;
extern thread_local long t_live_delta;
/// 把当前线程登记进存活值计数器。线程池的 worker 起来时要调, 否则
/// 17_gc 那条"存活值回到基线"的断言会因为没计数而对不上。
void live_register_thread();

struct Value {
  Value() { g_live_values.fetch_add(1, std::memory_order_relaxed); }
  ~Value() { g_live_values.fetch_sub(1, std::memory_order_relaxed); }

  // 只有 Tag::Pending 用; 其余情况为空
  std::shared_ptr<std::shared_future<VP>> pend;

  Tag  tag = Tag::Nil;
  int64_t  i = 0;
  double   f = 0.0;
  bool     b = false;

  std::shared_ptr<BigInt> big;                    // 只在 Tag::BigInt 上用
  std::string s;                                  // Str; Adt/Fn 的名字
  std::vector<VP> items;                          // List / Tuple / Adt 的参数
  std::vector<std::pair<std::string, VP>> fields; // Record, 保持声明顺序
  std::vector<std::pair<VP, VP>> entries;         // Map, 插入顺序
  // Map 的键索引, 惰性建。只在键全是 Int / Str / Bool 时建得起来 —— 别的
  // 类型没有稳定的哈希, 混进来就整个放弃, 退回线性扫。
  //
  // 不可变值上放一个缓存字段是安全的: 它只影响"怎么找", 不影响"找到什么"。
  // Map 的真正存储: 持久化哈希 trie。map.set 只复制路径, 不复制全表。
  // 和 entries 同时存在: entries 负责"顺序"(迭代/显示), trie 负责"查找"。
  HamtP hamt;
  // entries 是"从 trie 展开一次"的缓存。只 set 不遍历的代码永远不付这笔钱。
  mutable bool entries_ready = false;

  std::shared_ptr<Fn> fn;
  int builtin_id = -1;
};

/// ---- 构造 ----

/// 值构造。每个都是一次堆分配 —— 所以它们在热路径上的调用次数值得盯着。
/// 分配一个空 Value。走池化分配器 (见 vp_pool.h): 每个整数结果都要一个 Value,
/// malloc/free 在这个频率上就是主要开销。
VP mk_value();

VP mk_nil();
VP mk_int(int64_t v);
/// 造一个大整数。值落在 int64 范围内时**自动降级**成普通 Int —— 大数运算
/// 的结果常常又变回小数字(比如 10^20 / 10^10), 不降级的话它会永远是大数。
VP mk_bigint(const BigInt& v);
/// 取整数。大数落在 int64 范围内给值; 超出或不是整数就是诊断。
int64_t as_int(const VP& v);
/// 是不是整数(Int 或 BigInt)。
bool is_int(const VP& v);
VP mk_float(double v);
VP mk_bool(bool v);
VP mk_str(const std::string& v);
/// 字节串字面量 / 序列化结果的载体。内容是原始字节, 可以含 NUL。
VP mk_bytes(const std::string& v);
VP mk_list(std::vector<VP> xs);
VP mk_tuple(std::vector<VP> xs);

/// 迭代协议。
///
/// `for x in e` 能遍历什么, 由**这一个函数**说了算 —— 不是散在 VM 里的一串
/// `tag == List || tag == Map`。以后加一种可迭代的形态(范围、生成器、用户
/// 定义的序列), 改这里; 别的代码不用动。
///
/// 当前认得:
///   List  -> 元素
///   Tuple -> 元素(可以是异构的: (1, "a") 迭代出两种类型)
///   Map   -> (键, 值) 二元组, 按插入顺序
///   Str   -> 单个字符(按码点, 不是字节)
///
/// 都不认时, for 会去找用户定义的特殊方法 `__iter__(this) -> List` ——
/// 协议是开放的, 自定义类型实现这个方法就能被遍历。
///
/// 返回 false 表示不满足协议, why 里写清是什么挡住了它 —— 那条消息会原样
/// 出现在 `for` 的报错里。
bool as_iterable(const VP& v, std::vector<VP>& out, std::string& why);
VP mk_adt(const std::string& name, std::vector<VP> args);
VP mk_record(std::vector<std::pair<std::string, VP>> fs);
/// 返回带类型名 tag 的 record 拷贝; 已带同一 tag 时原样返回。
VP retag_record(const VP& v, const std::string& tag);
VP mk_map(std::vector<std::pair<VP, VP>> es);
VP mk_set(std::vector<VP> keys);
/// 惰性整数闭区间 lo..hi。不建表, 迭代时按索引算。
VP mk_range(int64_t lo, int64_t hi);
/// 类型值的"零值": `Int()` 是 0、`Str()` 是 ""。认不出的类型给 nullptr。
VP type_default(const VP& tv);
/// FFI 的函数表 —— VM 在 dlopen 之后把它写进外部库。
struct vela_api;
const vela_api* ffi_api_table();
/// 外部函数最后一次设的错误消息, 没有就 nullptr。
const char* ffi_last_error();
/// 外部库调 vela_yield() / vela_should_yield() 落到这两个上, 实现在 VM 里。
/// 不在 Vela 线程上时: 前者空操作, 后者返回 0。
void ffi_yield_slice();
int  ffi_should_yield();
VP mk_builtin(int id);

/// 类型值。conv 是转换内建的 id (没有就是 -1, 调用时报"不是函数")。
VP mk_typeval(const std::string& name);

/// ---- 取值 ----

/// 判数值 (Int 或 Float)。
bool        is_num(const VP& v);


/// 取浮点。Int 提升; Float 原样; 其余是诊断。
double      as_float(const VP& v);

/// 取字符串。不是 Str 就是诊断。
const std::string& as_str(const VP& v);

/// 真值。**只有 Bool 有真值** —— 这里不做"非空即真"那套, 条件位置只收 Bool
/// (见 8.4)。内建内部需要判断的地方才用它。
bool        truthy(const VP& v);

/// 结构相等。ADT 比名字和参数, Record 比全部字段, Map 比全部键值。
bool  equal(const VP& a, const VP& b);

/// 值的类型, 表示成类型值。Pending 先 force —— type(a) 问的是 a 的值,
/// 不是"还没算出来"这件事本身。内建函数和用户闭包一律给 Fn。
VP type_value_of(const VP& v);

/// 函数值本身的显示形式：小写 `fn(...) -> ...`（表示“这是一个函数值”）；
/// 与 `type_value_of(f)` 的 Type 值大写 `Fn(...) -> ...` 区分开。
std::string fn_value_sig(const VP& v);

// ---- 类型名 ----

/// Tag -> 类型名。错误信息("实际是 List")和标注解析共用同一份映射。
/// ADT 在这里只有 "Adt"; 想拿到具体构造子的名字用值的 s 字段。
const char* tag_type_name(Tag t);

/// 是不是语言内建的基础类型名: Int / Float / Str / Bool / Nil。
/// 这五个名字是规范的一部分, 必须写死; 但"哪些名字算基础类型"这个判断
/// 只该写一处, 否则 parser / checker 里会散出一堆手搓的 || 链。
bool is_builtin_type_name(const std::string& s);

// ---- 内建模块 ----

/// 内建模块统一带 "std." 前缀 (std.list 之类), 整模块不进文件加载器。
/// 判断和剥前缀是同一个事实的两半, 放一起, 免得三处各写一遍 substr(4)。
bool        is_std_module(const std::string& m);
std::string strip_std_prefix(const std::string& m);

/// 打印成 Vela 字面量, 用于 print / 断言失败信息。
std::string repr(const VP& v);

/// 按 UTF-8 码点取第 i 个字符(返回它的字节序列)。i 越界返回空串。
/// 用它可以保证 "<length(s) 个码点>" 和 "<s[i] 取到第 i 个码点>" 是同一个单位。
std::string utf8_char_at(const std::string& s, int64_t i);

/// 取字段, 不存在返回 nullptr。
VP  field_of(const VP& rec, const std::string& name);

/// Map 取/放, 返回新 Map (持久化语义)。
VP  map_get(const VP& m, const VP& k);
bool map_has(const VP& m, const VP& k);
VP  map_set(const VP& m, const VP& k, const VP& v);
VP  map_remove(const VP& m, const VP& k);

// Set 与 Map 共用 HAMT; 这些操作只收 Set (map_get/map_entries 也收 Set)。
VP  mk_set(std::vector<VP> keys);
bool set_has(const VP& s, const VP& k);
VP  set_add(const VP& s, const VP& k);
VP  set_remove(const VP& s, const VP& k);

/// Map 的键值对序列, 按**哈希顺序**。第一次访问时从 trie 展开并缓存。
const std::vector<std::pair<VP, VP>>& map_entries(const VP& v);

// ---- 环境 ----

/// 链式环境。绑定只增不改: 名字重新绑定时新开一个节点挂在链头。
///
/// 节点**不拷父节点**: 老实现是 `e->parent = make_shared<Env>(*this)`, 每绑一个
/// 名字链长 +2 (新节点 + 父节点的副本), 于是 env_lookup 的步数翻倍, 还多一次
/// 名字字符串拷贝 + 一次堆分配。副本和原节点的可观测内容完全一样, 唯一的效果
/// 是浪费。现在链就是"新节点指旧节点", 绑 n 个名字链长 n。
///
/// 值槽分两条路: `val` 是就绪值 (绝大多数), `fut` 只在 AsyncBind 把绑定挂到
/// 别的 navis 上时用。走 `val` 就不能用 shared_future —— 那要建 promise +
/// shared state, 是两次堆分配, 而这是每个绑定、每轮循环都要走一次的地方。
struct Env {
  EnvP parent;
  std::string name;
  VP val;                                       // 就绪值 (fut 为空时有效)
  std::shared_ptr<std::shared_future<VP>> fut;   // 未就绪; 空 = 看 val
};

/// 在 parent 链头挂一个就绪值。parent 为空时相当于新开一条链。
EnvP env_extend(const EnvP& parent, const std::string& n, VP v);

/// 在 parent 链头挂一个未就绪的 future (值在别的 navis 上算)。
EnvP env_extend_fut(const EnvP& parent, const std::string& n,
                    std::shared_future<VP> f);

VP env_lookup(const EnvP& env, const std::string& name);

/// ---- 等待钩子 ----
///
/// 取一个还没算出来的值 = 等一个 future。**等的那一刻不应该白等**: 调度器手里
/// 往往还有别的 navis 排队, 让出 CPU 去跑它们比干坐着强, 而且那是消灭
/// "8 个 nauta 全卡在 get() 上互等" 的唯一办法。
///
/// 但值层不该认识调度器 (依赖方向: runtime -> 值层, 不是反过来)。所以这里留一个
/// 线程局部函数指针: 调度器在"这个线程正在跑 navis"的那段时间里把它装上, 其余
/// 时间是空的, get 就是普通的阻塞等待。值为空 = 没有调度器在管这个线程。
using VelaWaitFn = VP (*)(const std::shared_future<VP>&);
extern thread_local VelaWaitFn t_wait_hook;

/// 等一个 future 的**唯一**入口。所有 future.get() 都从这里走, 否则"等的时候
/// 顺手干活"就只覆盖一半。
VP future_get(const std::shared_future<VP>& f);

// ---- 错误 ----

/// 当前正在求值的源位置。fail() 用它把报错统一成 "file:line: message"。
/// 放在 value.h 而不是 runtime.h, 因为 runtime.h 已经 include 了本文件。
/// 依赖记录。--explain 的依赖图靠它: 求值某个绑定时把读到的名字记下来。
/// 关闭时开销是一次判空。
extern thread_local bool         g_dep_rec;
extern thread_local std::string* g_dep_cur;
extern std::map<std::string, std::vector<std::string>> g_dep_graph;

extern std::string g_src_file;
extern thread_local int g_src_line;
/// 当前正在执行的帧来自哪个文件。VM 在进帧时设、出帧时还原; 比 g_src_file
/// 可靠 —— 后者是"最近一次从外面设的", 函数体跑起来之后就不对了。
/// 空表示不知道, 退回 g_src_file。
extern thread_local const std::string* t_src_file;

struct VelaError : std::runtime_error {
  // kind: syntax / type / runtime, 报错时用来分类显示
  std::string kind;
  explicit VelaError(const std::string& m, std::string k = "runtime")
      : std::runtime_error(m), kind(std::move(k)) {}
};

[[noreturn]] void fail(const std::string& msg);
/// 契约违反。和 fail 一样带当前源码位置, 但异常分类是 "contract",
/// 顶层诊断显示为 ContractError。
[[noreturn]] void fail_contract(const std::string& msg);

/// 把 Pending 解析成真值(递归解到底)。非 Pending 原样返回。
VP force(const VP& v);

/// 包一个"还没算出来"的值。IO 通道用它: 调用方拿到就返回, 谁真需要结果谁等。
VP mk_pending(std::shared_future<VP> f);
