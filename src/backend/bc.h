#pragma once
/**
 * \file backend/bc.h
 * \brief Vela 字节码。这是编译器 (bc_compile.cpp) 与虚拟机 (bc_vm.cpp) 之间唯一的契约,
 * 改一次两边都得跟着动, 所以先定死。
 * ============================ 设计决定 ============================
 * 1. 栈机形态: 一个操作数栈 (VM 全局, std::vector<VP>) + 一个调用帧栈
 * (std::vector<Frame>, 堆上)。帧里只放 {代码下标, ip, 环境指针}, 不放值 ——
 * 值全在操作数栈上。挂起一个执行体 = 把 (栈区间, 帧区间) 从栈上摘下来存好。
 * 2. 局部变量不进栈槽, 进环境链 (value.h 的 EnvP)。理由只有一个: 块顶层
 * `name = expr` 的绑定里存的是 shared_future<VP>, 不是 VP。要槽就得给槽配
 * 一张 future 表, 等于把环境链重写一遍。所以:
 * 参数   -> env_extend(env, param, v)
 * 局部   -> env_extend(env, name, v) / env_extend_fut(env, name, fut)  // 后者是异步提交
 * 取值   -> env_lookup(env, name)    // 这里才 force, 也是唯一会等的地方
 * BcFn 里没有"局部槽数", 只有参数个数。要加槽是以后的事, 现在别留空字段。
 * 3. 池: 每个模块共用同一个进程级代码库 (见 BcModule::Base), 这样导入的模块
 * 也能用同一套下标, 闭包只要记住函数下标。
 * 常量池 consts: 只放 Float 之类不能内联进操作数的值 (按位去重)
 * 名字池 names : 变量名/运算符/字符串字面量, 去重
 * 字段池 fields: record 字段名, **不去重** —— MkRec/MkUpd 的操作数是
 * "起始下标 + 个数" 的连续区间, 去重会让区间错位
 * 模式池 pats  : Pattern 副本
 * for 描述     : BcForDesc, 分片决策要的静态信息
 * 4. 闭包捕获: 直接用 value.h 的 Fn{name, params, body, env}。字节码函数下标
 * 存在 Value::builtin_id 上; 内建里回调用户函数走 bc_call_value, 也是靠这个
 * 下标找回代码。下标 <0 的闭包不存在了: REPL 也走 bc_eval_chunk 编译成字节码,
 * 树遍历的 call_value 随 eval.cpp 一起删掉了。Fn::body 里的 AST 块现在只剩
 * 调试/缓存用途, 执行路径不读它。
 * 5. match 编译成"线性比较 + 失败跳转", 不是跳转表。原因: 模式可以是构造器、
 * 元组、列表 cons、record、字面量, 没有可索引的判别键。每个分支:
 * TRYMATCH pat, 下一个分支   ; 窥视栈顶, 失败直接跳
 * SETPATENV                  ; 把模式绑定的环境装上
 * \<guard\> JMPF 下一个分支
 * \<body\> POPENV SWAPDROP JMP 汇合
 * 栈上的被匹配值全程留着, 汇合点前由 SWAPDROP 摘掉。
 * 6. 尾调用: 尾位置的 Call 编成 TAILCALL / TAILCALLC, 直接覆盖 frames.back()
 * (代码下标/ip/环境), 栈不涨。穿过 if / match / 无绑定块传播"尾位置"。
 * 不是只认自递归 —— 任何被调者都是真尾调用, 比树遍历版的窄口径更强。
 * 7. 隐式并行: ASYNCBIND 提交线程池并在环境里存 future; 池线程 (t_in_task)
 * 上同一个 opcode 走同步路径, 防止线程池自我等待。
 * 8. 执行核心是**一个**平坦循环 (bc_vm.cpp 的 VM::run): fetch -> decode ->
 * execute, 每次只处理 frames.back() 的一条指令。任何"要等一个子表达式算完
 * 再往下做"的地方 —— 函数调用、块、绑定右值、模式绑定、裸表达式语句、for
 * 的一轮 —— 都不递归: 压一帧, 把"回来该干什么"记在新帧的 hook 上, 然后
 * return 回主循环。帧返回时 do_return 按 hook 分派收尾 (值压栈 / 绑名字 /
 * 匹配模式 / 推进 for)。
 * 这么做的原因不是性能, 是可挂起: 执行状态必须全在 (stack, frames) 这两个
 * 堆上的 vector 里, 不能躺在 C++ 调用栈上 —— 否则挂起时没法保存和恢复。
 * hook 和 sp_base 一样属于外层: 尾调用复用帧时只换 code/ip/env, 不换它们。
 * 仍然会用到 C 栈的只剩两处, 且都是"边界"而不是"执行路径":
 * 内建回调用户闭包 (bc_call_value 起新 VM, 内建签名里没有 VM);
 * 分片 (每片一个新 VM, 每片自己就是一个可挂起的执行体)。
 * ==================================================================
 */

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "ast.h"
#include "checker.h"
#include "value.h"

/// 编译器的代码生成版本。**改动 bc_compile.cpp 里的任何语义, 必须把它 +1**,
/// 否则编译缓存会继续用旧逻辑产出的字节码 —— 编译器的 bug 修好了却看不到效果,
/// 因为命中的是缓存。
// 缓存键的一部分。**任何改变编译结果或诊断的改动都必须 bump 它。**
//
// 踩过三次: 改 ForDesc 没改序列化、改语法没 bump、加 checker 诊断没 bump。
// 症状都一样 —— 直接跑新文件是对的, 但跑过的文件命中缓存, 缓存里存的是
// **旧 checker 的结论**(字节码 + 没有那条诊断), 于是"新代码没生效"被伪装成
// "一切正常"。
//
// 判定标准: 如果你改了下面任何一样, 就必须 +1。
//   - 字节码指令集、结构布局、缓存序列化格式
//   - 词法/语法规则
//   - 检查器的任何判定或诊断
//   - 运行时的可观察行为
constexpr unsigned kCompilerVersion = 24;

// ---------------- 指令 ----------------

/// 栈效果注释里 [a b] 表示栈上自底向上是 a、b, 箭头右边是执行后的栈。
enum class Op : uint8_t {
  Nil,            // [] -> [nil]
  True,           // [] -> [true]
  False,          // [] -> [false]
  PushI,          // [] -> [Int imm]
  PushF,          // [] -> [Float consts[a]]
  PushS,          // [] -> [Str names[a]]
  Load,           // [] -> [v]       env -> globals -> 大写开头构造空 ADT -> 报错
  Call,           // [a1..an fn] -> [r]       实参先求值, 被调者最后
  TailCall,       // [a1..an fn] -> []      覆盖当前帧, 不再返回本条指令之后
  CallConst,      // [a1..an] -> [r]        a=名字; 未绑定且大写 -> 构造 ADT
  TailCallConst,  // [a1..an] -> []         同上, 尾位置版本
  Bin,            // [l r] -> [l op r]      a=运算符 b=行号
  Un,             // [v] -> [op v]          a=运算符 b=行号
  Jmp,            // [] -> []               ip = a
  JmpF,           // [c] -> []              假则 ip = a
  JmpT,           // [c] -> []              真则 ip = a
  ToTruth,        // [v] -> [bool]
  MkList,         // [v1..vn] -> [List]     a=n
  MkTuple,        // [v1..vn] -> [Tuple]    a=n
  MkRange,        // [lo hi] -> [List]      lo..hi 闭区间
  MkMap0,         // [] -> [Map]            空 {} 当累积起点
  MkMap,          // [k1 v1 ...] -> [Map]   a=键值对数
  MkRec,          // [v1..vn] -> [Record]   a=fields 起始 b=n
  MkUpd,          // [base v1..vn] -> [Record]   a=fields 起始 b=n
  Field,          // [obj] -> [v]           a=字段名
  TryModField,    // [] -> [] 或 [v]        a=模块 b=字段 c=拼接名 imm=命中目标
  Index,          // [obj idx] -> [v]
  MakeFn,         // [] -> [Fn]             a=函数下标, 捕获当前环境
  RunBlk,         // [] -> [v]              a=函数下标, 压一帧在当前环境里跑
  AsyncBind,      // [] -> []               a=名字 b=代码; 存 shared_future
  ArgFork,        // [] -> [v]              a=代码; 一个实参的试跑点, 超时挂起
  SyncBind,       // [] -> []               同步求值后绑定
  JoinBind,       // [] -> []               同步求值, Ok 解包 / Err 抛错
  PatBind,        // [] -> []               a=模式 b=代码; 绑定模式
  Discard,        // [] -> []               a=代码; 求值后丢掉 (块中间的裸表达式)
  TryMatch,       // [v] -> [v]             a=模式 b=失败目标; 窥视栈顶
  SetPatEnv,      // [] -> []               装上一次 TryMatch 绑出来的环境
  PushEnv,        // [] -> []               保存环境
  PopEnv,         // [] -> []               恢复环境
  ThrowMatch,     // [v] -> (抛错)          一个分支都没匹配上
  SwapDrop,       // [x y] -> [y]
  ForMapP,        // [src] -> [List]        a=for 描述; map 形态, 可切片并行
  ForMapI,        // [src acc] -> [acc]     a=for 描述; from 形态, 串行累积
  Ret,            // [v] -> []              弹出帧, 值交给调用者
  TypeOf,         // [v] -> [类型值]        type(v): 先 force, 再取值的类型
  EnterLoop,      // [] -> []               压一层循环变量表(嵌套 while 用栈保存)
  LeaveLoop,      // [] -> []               弹出这一层
  Rebind,         // [v] -> [v]             a=名字; 写进当前循环表, 值留在栈上
  Try,            // [v] -> [v] 或返回      e?: Ok(x) 取 x, 否则整个值从当前函数返回
  MkRangeObj,     // [lo hi] -> [Range]     惰性区间, 不建表
  LoadExtern,     // [] -> [Fn]             dlopen + dlsym, 名字和路径在常量里
  Yield,          // [] -> []               提前结束本时间片, 下一轮从下一条继续
  Break,          // [] -> []              跳出最近的 for
  Continue,       // [] -> []              跳到最近的 for 的下一轮
  CallKw,         // 带关键字/展开实参的调用
  TailCallKw,
  CallConstKw,
  TailCallConstKw,
  MethodCall,     // [recv, args...] -> [v]  a=argc b=成员名 c=接收者变量名(-1)
  MkSet0,         // [] -> [Set]
  MkSet,          // [v1..vn] -> [Set]       a=n
  Contract,       // [cond] -> []            a=失败消息 (names); 假则抛 ContractError
  PipeBranch,     // [v] -> []              a=Ok 载荷绑定名 b=Err 目标 c=普通值目标
  SyncWall,       // [] -> [nil]            全局屏障: 等此前 navis/IO 全部完成
  TypeLit,        // [] -> [TypeVal]        a=names 下标; 函数类型值
  ForceAt,        // [] -> []               a=从栈顶往下的深度; 就地 force
  Drop            // [v] -> []              丢弃栈顶
};

/// 单条指令。int32 操作数都在池里, int64 留给内联整数常量。
struct Instr {
  Op      op   = Op::Nil;
  int32_t a    = 0;
  int32_t b    = 0;
  int32_t c    = 0;
  int32_t line = 0;   // 源行号: 运行时错误要靠它定位
  int64_t imm  = 0;
};

/// 一个代码对象: 函数体 / lambda 体 / 块 / 绑定的右值, 都是它。
/// 编译产物的"函数表"就是这些的数组。
struct BcFn {
  std::string              name;    // 具名函数才有名字 (自身注入 + 尾调用计时)
  // 这个函数是在哪个文件里写的。运行时报告调用栈要靠它 —— 一个进程里主程序
  // 和导入的模块共用同一张函数表, 光看下标分不出谁是谁。
  std::string              file;
  std::vector<std::string> params;  // 形参名, 顺序即入栈顺序
  std::vector<int>         param_defaults;  // 默认值子代码下标 (-1 = 无)
  std::string              vararg;          // *args 名字
  std::string              kwarg;           // **kw 名字
  // 形参的类型标注, 与 params 等长, 空串 = 没标注。重载解析用它挑实现。
  std::vector<std::string> param_types;   // 与 params 等长, 空串 = 没标注
  std::string              ret_type;      // 返回类型的标注, 空串 = 没标注
  std::shared_ptr<Block>   ast;     // 编译时的 AST 块; 执行不读它, 留给调试/缓存
  std::vector<Instr>       code;
  int                      line = 0;
  // 非空表示这是个外部函数: 体是 `extern "path"`, 没有字节码。调用时走
  // dlopen + dlsym, 符号名就是 name。
  std::string              extern_path;
  // C 侧的符号名。默认等于 name; 名字被别的库占了(如 libm 的 sin)时用
  // `extern "lib" "other_sym"` 换一个。
  std::string              extern_symbol;
  // 标了 slow: 调用会阻塞, 要放到 worker 线程跑。
  bool                     extern_slow = false;
};

/// for 的编译期描述。现在只剩"这一圈要跑什么", 不再有 static_cost ——
/// 快/慢不再由编译期推断, 只由 5ms 实测决定 (见 VM::run_for)。
struct ForDesc {
  int         pat   = -1;      // 头子句模式
  // 多 `in` 子句: 每个源一个模式, 并行迭代(zip), 长度取最短。
  // n_pats == 1 时就用 pat, extra_pats 为空。
  std::vector<int> extra_pats;
  int         n_srcs = 1;
  int         guard = -1;      // 可空
  int         body  = -1;      // 体
  int         has_from = 0;
  std::string from_name;       // from 形态的累积变量名
  bool        effect = false;  // 结果被丢弃的 map 形态: 不构造结果 List
};

/// ---------------- 编译产物 ----------------

struct BcModule {
  // 进程级共享代码库。主程序和它导入的模块往同一份里追加, 函数下标全局唯一,
  // 闭包 (Value::builtin_id) 只要记住下标就能找回自己的代码。
  struct Base {
    std::vector<BcFn>        funcs;     // 函数表
    std::vector<VP>          consts;    // 常量池
    std::vector<std::string> names;     // 名字池 (含字符串字面量)
    std::vector<std::string> fields;    // 字段名池: 不去重, MkRec/MkUpd 按连续区间取
    std::vector<Pattern>     pats;      // 模式池
    std::vector<ForDesc>     fordescs;  // for 描述池
  };
  std::shared_ptr<Base> base;

  // 顶层定义, 顺序即 run_file 的绑定顺序。
  // 一个 ADT 类型和它的构造子。运行时靠它把"值的构造子名"翻译成"类型名" ——
  // 迭代协议要按类型分派(见 as_iterable / g_iter_by_ctor), 而值身上只带
  // 构造子(Node), 不带类型名(Tree)。
  struct TypeInfo {
    std::string              name;      // Tree
    std::vector<std::string> variants;  // [Leaf, Node]
  };
  std::vector<TypeInfo> types;

  // 具名 Record 类型: 运行时按类型名打 tag、登记 this 方法、转换匿名 record。
  struct RecordInfo {
    std::string              name;      // Point
    std::vector<std::string> fields;    // 字段名
  };
  std::vector<RecordInfo> records;

  struct TopDef {
    std::string name;
    bool        is_fn = false;
    int         func  = -1;
    // 迭代协议的实现: `iter(x: Tree)` 的这个定义实现的类型是 Tree。
    // 空串表示不是 iter。同名 iter 可以有多个, 靠这个字段区分 —— 注册时
    // 各登记到自己的构造子上。
    std::string iter_for;
  };
  std::vector<TopDef>     defs;
  std::vector<ImportDecl> imports;
  int         main_def = -1;
  std::string file;              // 源文件路径, 解析相对导入的基准

  // 统计 (--explain 用)
  int    first_func = 0;
  size_t instrs     = 0;
  size_t nfuncs     = 0;
};

// ---------------- 接口 ----------------

/// AST -> 字节码模块。file 只用于解析相对导入路径。
std::shared_ptr<BcModule> bc_compile(const Program& prog,
                                     const std::string& file = std::string());

/// 执行模块, 返回 main 的返回值。没有 main 时打错误并返回 nullptr。
VP bc_run(const std::shared_ptr<BcModule>& m);

/// run_file 的等价替换: 读文件/解析/类型检查/建全局表/跑 main/--explain 输出。
int bc_run_file(const std::string& path);

/// 调用一个可调用值 (字节码闭包 / 内建 / 类型值 / ADT 构造器)。
///
/// 存在的理由只有一个: 内建的签名是 VP(const std::vector<VP>&), 没有 VM 上下文,
/// 所以 list.map / filter / sort_by 这类"要回调用户函数"的内建需要一个不依赖
/// 调用方的入口。内部起一个自己的 VM 实例跑闭包, 和普通调用走同一条 start_call
/// 路径 —— 返回值的形态、参数个数检查、错误文案都不另写一份。
///
/// 可重入: 在 VM 执行途中调用 (内建回调) 是唯一的用法, 也是安全的 —— 见实现。
VP bc_call_value(const VP& fn, const std::vector<VP>& args);

/// 反汇编, 调试和报告指令数用。
std::string bc_disasm(const std::shared_ptr<BcModule>& m);

/// ---------------- 逐段求值 (REPL) ----------------
///
/// REPL 的语义要求和 run_file 完全一样 (同一台 VM、同一套绑定规则), 差别只有一个:
/// 环境是跨行传下去的。所以入口收一个 EnvP, 交回一个(可能被扩展过的) EnvP ——
/// "下一行还能看见上一行"就靠调用方把这个环境存着。
///
/// VM 实例每次新建, 这和 bc_call_value 的规矩一致: 值栈/帧栈不能跨段复用。
/// 能跨段活着的东西只有共享代码库 g_base 和这里传进传出的 EnvP。
struct BcEvalResult {
  VP  value;                      // 表达式形态的值; 定义形态为 nullptr
  EnvP env;                       // 本段跑完的环境 (定义/导入会往里加绑定)
  std::vector<std::string> bound; // 本段新绑的顶层定义名, 按绑定顺序 (不含导入别名)
  // 本段新定义的签名, 类型写成标注文本。REPL 把它累积起来当下一段的"外面
  // 有什么", 否则跨段调用永远查不出类型错 —— 每段只看得到自己。
  std::map<std::string, OuterSig> sigs;
};

/// src 是一段源码: 表达式 (is_def=false) 或定义/导入 (is_def=true)。
/// 编译 -> 新建 VM -> 跑。定义走 bind_defs, 因此递归函数自注入、导入后置绑定
/// 都和批处理路径是同一份实现。
///
/// file 用于诊断和相对导入的基准; 传 "<repl>" 之类时模块按 cwd 解析。
/// 抛 VelaError (语法/类型/运行时错误) —— 调用方负责打印并继续。
BcEvalResult bc_eval_chunk(const std::string& src, const std::string& file,
                           EnvP env, bool is_def,
                           const std::map<std::string, OuterSig>* outer = nullptr);

/// 把一个模块导进环境, 用字节码加载器 (bc_vm.cpp 的 load_module_ex)。
/// loader.h 的 load_module / load_module_from 转发到这里, 不再有第二份加载器。
EnvP bc_import(const std::string& from_file, const std::string& module,
               const std::string& alias, const std::vector<std::string>& only,
               EnvP env);

/// 清模块缓存和「正在加载」栈 (bc_reset 会顺手调它)。
void bc_import_reset();

/// 调度统计。run_file 切过来之后 --explain 的 binds / for 两行从这里取。
struct BcStats {
  long async_binds = 0;
  long sync_binds  = 0;
  long fors        = 0;
  long sharded     = 0;
  long serial      = 0;
  long shards      = 0;
};
BcStats bc_stats();

/// 清掉代码库和模块缓存。批量跑多个文件时用, 单次运行不需要。
void bc_reset();

// ---------------- 只编译不执行 (vela check) ----------------

/// 一条结构化诊断。位置从诊断文字里的 "<file>:<line>:" 拆出来; 没有位置时
/// file 为空、line 为 0 (第 0 行, 不是第 1 行)。只有行号, 没有列 —— 检查器
/// 和词法/语法分析器目前都不带列。
/// kind: "syntax" / "type" / "name" / "load" (导入找不到、越界、循环) / "io" (读不了文件)。
struct BcDiag {
  std::string file;
  int         line = 0;
  std::string kind;
  std::string message;
};

/// 检查 path 及其 import 闭包: path 本身走 lex -> parse -> 类型检查 -> 编译,
/// 导入的模块走 lex -> parse -> 编译 (对应运行时加载器的实际检查程度), 导入
/// 找不到、越界、成环都算诊断。不执行、不跑 main、不读写编译缓存。
/// 诊断逐条追加到 diags, 空表示通过。
/// 返回检查的文件数 (主文件算 1, 每个新碰到的导入模块各算 1)。
int bc_check_file(const std::string& path, std::vector<BcDiag>& diags);

/// "<file>:<line>: <msg>" -> BcDiag。拆不出位置时整体当消息 (file 空, line 0)。
/// "type error: " / "name error: " 前缀会提成 kind=type/name 并从消息里去掉。
BcDiag bc_split_diag(const std::string& what, const std::string& kind);

// ---------------- 测试 (vela test) ----------------

/// 一个待跑的测试: 测试文件顶层定义里名字以 test_ 开头的函数, 按定义顺序。
struct BcTestCase {
  std::string name;
  VP          fn;
  int         params = 0;   // 形参个数; 测试要零参, 非零由调用方报错
};

/// 把 path 当测试模块加载: 跑导入、绑顶层定义 (函数和值), 不跑 main,
/// 返回其中的 test_* 函数。语法/类型/导入错误照常抛 VelaError, 文字和
/// 运行该文件时一样。调用前进程的内建表由本函数自己装。
std::vector<BcTestCase> bc_load_test_suite(const std::string& path);

/// 同 bc_load_test_suite, 但收集的是名字以 bench_ 开头的零参函数 (`vela bench` 用)。
std::vector<BcTestCase> bc_load_bench_suite(const std::string& path);
