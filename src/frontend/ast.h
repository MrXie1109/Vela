#pragma once
/**
 * \file frontend/ast.h
 * \brief 语法树。类型标注保留完整结构(见 TypeRef), 运行时不用, 但启动检查器要。
 */

#include <cstdint>
#include <memory>
#include <string>
#include <vector>
#include "value.h"

struct Expr;
struct Block;
struct TypeRef;
using ExprPtr = std::shared_ptr<Expr>;
using TypeRefP = std::shared_ptr<TypeRef>;

/// ---------- 模式 ----------

struct Pattern {
  enum class K { Wild, Var, Lit, Ctor, Tuple, Record, List, Cons } k = K::Wild;
  std::string name;                                     // Var / Ctor
  VP          lit;                                      // Lit
  std::vector<Pattern> subs;                            // Ctor / Tuple / List
  std::vector<std::pair<std::string, Pattern>> fields;  // Record
  std::shared_ptr<Pattern> tail;                        // Cons: [h | tail]
};

// ---------- 表达式 ----------

/// 兼容期新加的形态(都追加在末尾, 不动前面已有的编号, 免得别处的
/// 位置假设失效):
///   While   lhs = 条件,  rhs = 体(单个表达式, 或 BlockLit)
///   TypeOf  lhs = 被查询的表达式          (type(a))
///   Assign  s   = 目标名,  rhs = 右侧表达式 (while 体里的 i = i + 1)
/// Assign 只承载 `名字 = 表达式` 这一种形态: Vela 的表达式层本来没有赋值,
/// while 的体是单表达式, 所以这条新形态单独立一个节点, 不去滥用 Bin。
enum class NK {
  Nil, Int, Float, Str, Bool,
  Var, Call, Bin, Un,
  Lambda, Match, For, If,
  List, Range, Tuple, Record, Update, MapLit, SetLit,
  Field, Index, BlockLit,
  While, TypeOf, Assign,
  Try,         // e?  —— 失败就把这个值从当前函数返回
  RangeObj,    // 1..10 不带方括号: 惰性区间, 不是 List
  Extern,      // extern "libfoo.so" —— 外部函数, 符号名取定义名
  Yield,       // yield —— 提前交还本时间片的剩余部分
  Break, Continue,  // 只对 for 有意义; 不产生值
  Bytes,            // b"..." 字节串字面量; s 里是原始字节
  PipeBind,    // lhs ?> rhsCall: lhs 为 Ok 时解包传给 rhs；Err 短路；普通值原样传
  PipeHole,    // rhsCall 的第一个实参占位; 由 PipeBind 填入解包后的值
  SyncWall,    // syncwall 全局屏障语句, 返回 nil
  TypeLit      // 一等函数类型表达式 Fn / Fn(...) / Fn -> ... / Fn(...) -> ...
};

struct ForClause {
  Pattern pat;
  ExprPtr src;
  ExprPtr guard;      // 可空
  bool     is_from = false;
};

struct MatchArm {
  Pattern pat;
  ExprPtr guard;      // 可空
  ExprPtr body;
};

struct Expr {
  NK kind = NK::Nil;
  int  line = 0;

  int64_t     i = 0;
  double      f = 0.0;
  bool        b = false;
  std::string s;                      // Str / Var 名 / 字段名 / 运算符
                                      // Un 的运算符: "-" "!" 以及前缀汇合的 "*"

  std::vector<ExprPtr> args;          // Call 实参 / List / Tuple 元素
  ExprPtr lhs, rhs, third;            // Bin(lhs,rhs) / If(cond,then,else) / Field(lhs) 等

  std::vector<std::string> params;    // Lambda 形参
  std::vector<ExprPtr> param_defaults;   // Lambda 形参默认值, 与 params 等长
  std::string vararg, kwarg;          // Lambda 的 *args / **kw 名
  std::vector<std::pair<std::string, ExprPtr>> kw_args;  // Call: 关键字参数
  ExprPtr star_arg, dstar_arg;        // Call: ...xs / **kw
  std::shared_ptr<Block> body;        // Lambda 体(块)

  std::vector<MatchArm> arms;
  std::vector<ForClause> clauses;     // For 的子句; For 的体放在 third
  std::vector<std::pair<std::string, ExprPtr>> fields;  // Record / Update
};

/// ---------- 块 ----------

struct BindItem {
  Pattern pat;
  ExprPtr ex;
  bool     is_join = false;   // true 是 <- , false 是 =
  TypeRefP ann;               // 变量标注: `a: Int = 5`, 没有就是 nullptr
};

struct Block {
  std::vector<BindItem> binds;
  ExprPtr tail;
};

/// ---------- 顶层 ----------

struct ImportDecl {
  std::string module;                  // "std.list"
  std::string alias;                   // as 后面的名字, 可空
  std::vector<std::string> names;      // 点名导入, 空表示整模块
};

/// ---------- 类型标注 ----------
///
/// 标注的完整结构。以前只留最后一个原子名, `List(Str)` 在 AST 里等于 `Str`,
/// 检查器只能对容器一律放行; 现在结构在这里, 字符串字段只是它的降级文本
/// (给日志、错误信息和还没迁过来的调用方用)。

struct TypeRef {
  // Var: 标注里的类型参数 'T。它不属于任何声明, 靠单引号认出来;
  // 检查器在每次调用时按实参代一次, 代不出来就报错。
  enum class K { Named, List, Map, Tuple, Record, Fn, Union, Var } k = K::Named;
  std::string name;                                     // Named
  std::vector<TypeRefP> args;                           // List/Map/Tuple 的元素, Fn 的参数
  TypeRefP ret;                                         // Fn 的返回
  bool fn_keyword = false;   // 写成 Fn(...) / Fn -> T (否则是旧的 A -> B)
  bool open_params = false;  // Fn 没写参数表: 任意数量位置/关键字实参, 全 Any
  std::vector<std::pair<std::string, TypeRefP>> fields; // Record
};

struct Definition {
  std::string name;
  std::vector<std::string> params;
  std::vector<ExprPtr> param_defaults;   // 与 params 等长, nullptr = 无默认值
  std::string vararg;                    // *args 名
  std::string kwarg;                     // **kw 名
  std::vector<std::string> param_types;   // 与 params 等长, 空串表示没标注
  std::string return_type;                // 空串表示没标注
  std::vector<TypeRefP> param_type_refs;  // 与 param_types 一一对应, 没标注是 nullptr
  TypeRefP return_ref;                    // 没标注是 nullptr
  bool    is_fn = false;   // 带括号的定义, 零参数也算函数
  // 顶层裸表达式 (`foo(5)`)。它不是定义: 名字空, 值算完就丢, 只留副作用。
  // 和 REPL 的 "__repl_expr" 是同一种东西, 只是那个还要把值显示出来。
  bool    is_expr_stmt = false;
  ExprPtr body;
  // 函数契约。requires 在函数体之前求值, 不成立时抛 ContractError;
  // ensures 在函数体算出结果之后求值, 结果值绑定为 `retval`。
  std::vector<ExprPtr> requires_exprs;
  ExprPtr ensures_expr;
  int line = 0;
};

struct TypeDef {
  std::string name;
  // 类型参数名, 例如 `type Result(T) = Ok(T) | Err(Str)` 里的 T。
  // Vela 是动态类型语言, 运行时不实例化: 它们只给检查器看,
  // 用来让 `Ok(1)` 和 `Ok("s")` 在静态检查时算作同一个构造器。
  std::vector<std::string> params;
  std::vector<std::string> variants;   // ADT 变体名或 record 类型名
  bool is_record = false;
  // record 的字段类型; ADT 每个变体的参数类型(与 variants 等长)。
  std::vector<std::pair<std::string, TypeRefP>> fields;
  std::vector<std::vector<TypeRefP>>            variant_args;
};

struct Program {
  // 源文件路径。运行时报告调用栈要用 —— 函数表是全进程共享的, 每个函数
  // 得知道自己是从哪个文件编译来的。
  std::string              file;
  std::vector<std::string> exports;   // export 声明里的名字, 保序
  std::vector<int>         export_lines;   // 与 exports 等长: 每个名字写在第几行
  std::vector<ImportDecl> imports;
  std::vector<TypeDef>    types;
  std::vector<Definition> defs;
};
