/**
 * \file backend/bc_compile.cpp
 * \brief Vela 字节码编译器。
 * 设计要点。当年它们是一条一条对着树遍历求值器定的, 那份实现已经删了
 * (eval.cpp); 现在这里是唯一一份语义, 不用再和谁对齐。
 * 1. 隐式并行: 块顶层的 `name = expr` 提交线程池, 绑定里存 shared_future,
 * 取用时 env_lookup 里 get() 才等。池内线程 (t_in_task) 走同步路径。
 * 2. 尾调用: 尾位置上的 Call 编译成 TailCall, 复用当前帧, 栈不涨。
 * 3. 集合并行分片: for 的 map 形态照搬 eval_for 的决策逻辑 (阈值/代价/
 * 副作用一票否决/顺序拼回)。
 * 4. `<-` 解包: Ok(x) 取 x, Err(e) 立刻报错。
 * 5. 大写名字未绑定即构造 ADT。
 * 6. 模块限定名 a.b 落到内建表的 "a.b"。
 * 本文件只管 "AST -> 编译产物"; 执行侧 (值栈、帧栈、指令分派、模块加载) 在
 * bc_vm.cpp, 两边共享的只有 bc_internal.h 里那三样东西。
 * 闭包仍然用 value.h 的 Fn + EnvP 链, 但多存一个东西: Value::builtin_id 在
 * tag==Fn 时被拿来装字节码函数下标。内建回调用户函数 (bc_call_value) 靠的
 * 就是这个下标 —— 有了它, 回调不必回到树遍历。
 */

#include "bc_internal.h"
#include <cstdio>

#include <algorithm>
#include <cstring>
#include <set>
#include <mutex>
#include <sstream>
#include <unordered_map>

// ---------------- 编译器 ----------------

namespace {

struct Compiler {
  std::shared_ptr<BcModule::Base> b;
  // 正在编译的文件。每个函数记一份, 运行时报告调用栈才有东西可说。
  std::string                     src_file;
  std::vector<BcModule::TopDef>   defs;
  int    cur = -1;
  // 正在编的这个定义的名字。`extern "lib"` 要靠它找符号 —— 符号名和 Vela
  // 名字是同一个, 这样 C 侧不用再起一套映射。
  std::string cur_fn_name;
  size_t instrs = 0;
  int    first_func = 0;
  // `?>` 生成的临时环境名与占位实参的绑定名栈。
  int    pipe_gen = 0;
  std::vector<std::string> pipe_holes;

  // --- 池 ---
  std::unordered_map<std::string, int> name_ix;
  std::unordered_map<uint64_t, int>    const_ix;

  explicit Compiler(std::shared_ptr<BcModule::Base> base) : b(std::move(base)) {
    first_func = (int)b->funcs.size();
  }

  int add_name(const std::string& s) {
    auto it = name_ix.find(s);
    if (it != name_ix.end()) return it->second;
    int id = (int)b->names.size();
    b->names.push_back(s);
    name_ix.emplace(s, id);
    return id;
  }

  int add_float(double f) {
    uint64_t bits = 0;
    static_assert(sizeof(double) == sizeof(uint64_t), "double is 64-bit");
    std::memcpy(&bits, &f, sizeof(bits));
    auto it = const_ix.find(bits);
    if (it != const_ix.end()) return it->second;
    int id = (int)b->consts.size();
    b->consts.push_back(mk_float(f));
    const_ix.emplace(bits, id);
    return id;
  }

  int add_pat(const Pattern& p) {
    b->pats.push_back(p);
    return (int)b->pats.size() - 1;
  }

  int add_for(const ForDesc& d) {
    b->fordescs.push_back(d);
    return (int)b->fordescs.size() - 1;
  }

  // --- 发射 ---
  int cur_line = 0;   // 最近一次进入的 AST 节点的行号

  int emit(Op op, int a = 0, int bb = 0, int c = 0, int64_t imm = 0) {
    Instr in;
    in.line = cur_line;
    in.op = op;
    in.a = a;
    in.b = bb;
    in.c = c;
    in.imm = imm;
    std::vector<Instr>& code = b->funcs[(size_t)cur].code;
    code.push_back(in);
    instrs++;
    return (int)code.size() - 1;
  }

  int here() const { return (int)b->funcs[(size_t)cur].code.size(); }

  void patch(int at, int target) { b->funcs[(size_t)cur].code[(size_t)at].a = target; }

  int new_func(const std::string& name, std::vector<std::string> params,
               std::shared_ptr<Block> ast, int line,
               std::vector<std::string> ptypes = {},
               std::string rtype = std::string()) {
    BcFn f;
    f.name = name;
    f.file = src_file;
    f.params = std::move(params);
    f.param_types = std::move(ptypes);
    f.ret_type = std::move(rtype);
    f.ast = std::move(ast);
    f.line = line;
    b->funcs.push_back(std::move(f));
    return (int)b->funcs.size() - 1;
  }

  // 把形参的默认值表达式编成子代码, 连同 *args / **kw 的名字写进函数元信息。
  void set_params_meta(int f, const std::vector<ExprPtr>& defaults,
                       const std::string& vararg, const std::string& kwarg) {
    std::vector<int> ds;
    ds.reserve(defaults.size());
    for (size_t k = 0; k < defaults.size(); ++k) {
      if (!defaults[k]) { ds.push_back(-1); continue; }
      ds.push_back(subexpr(defaults[k], defaults[k]->line));
    }
    b->funcs[(size_t)f].param_defaults = std::move(ds);
    b->funcs[(size_t)f].vararg = vararg;
    b->funcs[(size_t)f].kwarg = kwarg;
  }

  void compile_call_kw(const ExprPtr& e, bool tail) {
    const int npos = (int)e->args.size();
    const bool has_star = (bool)e->star_arg;
    const bool has_dstar = (bool)e->dstar_arg;
    const bool fork = npos >= 2;
    for (size_t k = 0; k < e->args.size(); ++k) {
      if (fork) {
        int sub = subexpr(e->args[k], e->args[k] ? e->args[k]->line : 0);
        emit(Op::ArgFork, sub);
      } else {
        compile_expr(e->args[k], false);
      }
    }
    if (has_star) compile_expr(e->star_arg, false);
    for (size_t k = 0; k < e->kw_args.size(); ++k)
      compile_expr(e->kw_args[k].second, false);
    if (has_dstar) compile_expr(e->dstar_arg, false);
    std::string names;
    for (size_t k = 0; k < e->kw_args.size(); ++k) {
      if (k) names += ",";
      names += e->kw_args[k].first;
    }
    const int kwi = names.empty() ? -1 : add_name(names);
    int64_t imm = (int64_t)e->kw_args.size();
    if (has_star) imm |= ((int64_t)1 << 32);
    if (has_dstar) imm |= ((int64_t)1 << 33);
    if (e->lhs && e->lhs->kind == NK::Var) {
      emit(tail ? Op::TailCallConstKw : Op::CallConstKw, add_name(e->lhs->s), npos, kwi, imm);
    } else {
      compile_expr(e->lhs, false);
      emit(tail ? Op::TailCallKw : Op::CallKw, 0, npos, kwi, imm);
    }
  }

  // 一个表达式包成 0 元代码对象 (绑定的右值、guard 都要能单独跑)。
  int subexpr(const ExprPtr& e, int line) {
    int sub = new_func("", {}, nullptr, line);
    int save = cur;
    cur = sub;
    compile_expr(e, true);
    emit(Op::Ret);
    cur = save;
    return sub;
  }

  // ---------------- 块 ----------------

  // contract 非空时, 在块的开头注入 requires、在尾部注入 ensures 检查。
  // ensures 里的 `retval` 是函数结果: 先把原尾部结果同步绑定为 retval,
  // 再求值后置条件; 条件通过后把 retval 作为函数返回值。
  void compile_block(const Block& blk, int fidx, const Definition* contract = nullptr) {
    int save = cur;
    cur = fidx;
    // `-> Nil` 的函数不取尾表达式的值: 尾表达式照常求值(副作用保留)，结果丢弃，
    // 函数返回 Nil。这样 `f() -> Nil = ...; print(...)` 不再要求在末尾补 Nil。
    const bool nil_ret = contract && contract->return_type == "Nil";
    auto discard_tail = [&]() {
      if (!blk.tail) return;
      int tsub = subexpr(blk.tail, blk.tail->line);
      emit(Op::Discard, tsub);
    };
    if (contract) {
      for (size_t k = 0; k < contract->requires_exprs.size(); ++k) {
        const ExprPtr& cond = contract->requires_exprs[k];
        compile_expr(cond, false);
        cur_line = cond ? cond->line : contract->line;
        emit(Op::Contract,
             add_name("precondition of " + contract->name + " failed"));
      }
    }
    for (size_t k = 0; k < blk.binds.size(); ++k) {
      const BindItem& item = blk.binds[k];
      int sub = subexpr(item.ex, item.ex ? item.ex->line : 0);
      if (item.pat.k == Pattern::K::Var) {
        int n = add_name(item.pat.name);
        if (item.is_join) emit(Op::JoinBind, n, sub);
        else emit(Op::AsyncBind, n, sub);
      } else if (item.pat.k == Pattern::K::Wild) {
        // `_ <- x` 也是 `<-`: 丢掉值, 但仍然要等。只有 `_ = x` 才是不等的 Discard。
        if (item.is_join) {
          emit(Op::PatBind, add_pat(item.pat), sub);
        } else {
          emit(Op::Discard, sub);
        }
      } else {
        int p = add_pat(item.pat);
        emit(Op::PatBind, p, sub);
      }
    }
    if (contract && contract->ensures_expr) {
      int sub;
      if (nil_ret) {
        discard_tail();
        // retval 是 Nil: 尾表达式的值已经丢弃，后置条件看到的是 Nil。
        sub = new_func("", {}, nullptr, contract->line);
        int save2 = cur;
        cur = sub;
        emit(Op::Nil);
        emit(Op::Ret);
        cur = save2;
      } else if (blk.tail) {
        sub = subexpr(blk.tail, blk.tail->line);
      } else {
        sub = new_func("", {}, nullptr, contract->line);
        int save2 = cur;
        cur = sub;
        emit(Op::Nil);
        emit(Op::Ret);
        cur = save2;
      }
      emit(Op::SyncBind, add_name("retval"), sub);
      compile_expr(contract->ensures_expr, false);
      cur_line = contract->ensures_expr->line;
      emit(Op::Contract,
           add_name("postcondition of " + contract->name + " failed"));
      emit(Op::Load, add_name("retval"));
    } else if (blk.tail) {
      if (nil_ret) {
        discard_tail();
        emit(Op::Nil);
      } else {
        compile_expr(blk.tail, true);
      }
    } else {
      emit(Op::Nil);
    }
    emit(Op::Ret);
    cur = save;
  }

  // 把块内联到当前函数, 不发 Ret。while 的体走这条 —— 块要是被编译成独立
  // 函数(RunBlk), 它的绑定就落在子帧里, 循环作用域看不见, 条件永远读旧值。
  //
  // 绑定一律 SyncBind: 发射是异步的, 下一轮判断条件时新值可能还没落地。
  void compile_block_inline(const Block& blk) {
    for (size_t k = 0; k < blk.binds.size(); ++k) {
      const BindItem& item = blk.binds[k];
      int sub = subexpr(item.ex, item.ex ? item.ex->line : 0);
      if (item.pat.k == Pattern::K::Var) {
        emit(Op::SyncBind, add_name(item.pat.name), sub);
      } else {
        emit(Op::PatBind, add_pat(item.pat), sub);
      }
    }
    if (blk.tail) compile_expr(blk.tail, false);
    else emit(Op::Nil);
  }

  // ---------------- 表达式 ----------------

  void compile_expr(const ExprPtr& e, bool tail) {
    if (!e) {
      emit(Op::Nil);
      return;
    }
    cur_line = e->line;   // 之后发射的指令都归这一行
    switch (e->kind) {
      case NK::Nil:
        emit(Op::Nil);
        break;

      case NK::Int:
        if (!e->s.empty()) {
          // 大数字面量: 造一个常量进池, 用 PushF 加载(它就是"从常量池取第 a 个")
          BigInt bi;
          big_parse(e->s, bi);
          b->consts.push_back(mk_bigint(bi));
          emit(Op::PushF, (int)b->consts.size() - 1);
        } else {
          emit(Op::PushI, 0, 0, 0, e->i);
        }
        break;

      case NK::Float:
        emit(Op::PushF, add_float(e->f));
        break;

      case NK::Str:
        emit(Op::PushS, add_name(e->s));
        break;

      case NK::Bytes: {
        b->consts.push_back(mk_bytes(e->s));
        emit(Op::PushF, (int)b->consts.size() - 1);
        break;
      }

      case NK::Bool:
        emit(e->b ? Op::True : Op::False);
        break;

      case NK::Var:
        emit(Op::Load, add_name(e->s));
        break;

      case NK::Call: {
        if (!e->kw_args.empty() || e->star_arg || e->dstar_arg) {
          compile_call_kw(e, tail);
          break;
        }
        // `recv.name(args...)` 统一走 MethodCall: 运行时先看 recv 有没有
        // 字段 name (模块函数/函数字段就是普通字段调用), 没有再按方法解析。
        if (e->lhs && e->lhs->kind == NK::Field && e->lhs->lhs) {
          const ExprPtr& recv = e->lhs->lhs;
          compile_expr(recv, false);
          for (size_t k = 0; k < e->args.size(); ++k) compile_expr(e->args[k], false);
          int name_idx = add_name(e->lhs->s);
          int var_idx = recv->kind == NK::Var ? add_name(recv->s) : -1;
          emit(Op::MethodCall, (int)e->args.size(), name_idx, var_idx);
          break;
        }
        // 类型是**一等对象**: `Int` 本身就是个值, 所以 `Int()` 是合法的零参数
        // 调用, 得到这个类型的零值。在编译期就折成常量 —— 运行期再走一次
        // 转换内建的调用只是绕远路。
        if (e->args.empty() && e->lhs && e->lhs->kind == NK::Var) {
          const std::string& n = e->lhs->s;
          if (n == "Int")   { emit(Op::PushI, 0, 0, 0, 0); break; }
          if (n == "Float") { emit(Op::PushF, add_float(0.0)); break; }
          if (n == "Str")   { emit(Op::PushS, add_name(std::string())); break; }
          if (n == "Bool")  { emit(Op::False); break; }
          if (n == "Nil")   { emit(Op::Nil); break; }
          if (n == "List")  { emit(Op::MkList, 0); break; }
          if (n == "Map")   { emit(Op::MkMap0); break; }
          if (n == "Set")   { emit(Op::MkSet0); break; }
        }
        int argc = (int)e->args.size();
        // 求值顺序: 实参先, 被调者后 —— 沿用求值器定下的顺序。
        //
        // 多实参时每个实参都是一个 fork 点 (ARG_FORK): 执行到什么程度算"值得
        // 交出去"由运行期 5ms 实测决定, 编译器只标出"这里可以并发求值"。
        // 单实参不标 —— 一个实参没有可以跟它并行的第二份, 标了只是白压一帧。
        // 顺序语义不靠调度: 挂起的实参在栈上留一个 Pending, Call 按位置 force。
        const bool fork = argc >= 2;
        for (size_t k = 0; k < e->args.size(); ++k) {
          if (fork) {
            int sub = subexpr(e->args[k], e->args[k] ? e->args[k]->line : 0);
            emit(Op::ArgFork, sub);
          } else {
            compile_expr(e->args[k], false);
          }
        }
        if (e->lhs && e->lhs->kind == NK::Var) {
          emit(tail ? Op::TailCallConst : Op::CallConst, add_name(e->lhs->s), argc);
        } else {
          compile_expr(e->lhs, false);
          emit(tail ? Op::TailCall : Op::Call, argc);
        }
        break;
      }

      case NK::Bin: {
        if (e->s == "&&") {
          compile_expr(e->lhs, false);
          int jt = emit(Op::JmpT, 0);
          emit(Op::False);
          int je = emit(Op::Jmp, 0);
          patch(jt, here());
          compile_expr(e->rhs, false);
          emit(Op::ToTruth);
          patch(je, here());
          break;
        }
        if (e->s == "||") {
          compile_expr(e->lhs, false);
          int jf = emit(Op::JmpF, 0);
          emit(Op::True);
          int je = emit(Op::Jmp, 0);
          patch(jf, here());
          compile_expr(e->rhs, false);
          emit(Op::ToTruth);
          patch(je, here());
          break;
        }
        {
          int lv = (e->lhs && e->lhs->kind == NK::Var) ? add_name(e->lhs->s) : -1;
          int rv = (e->rhs && e->rhs->kind == NK::Var) ? add_name(e->rhs->s) : -1;
          compile_expr(e->lhs, false);
          compile_expr(e->rhs, false);
          emit(Op::Bin, add_name(e->s), e->line, lv, rv);
        }
        break;
      }

      case NK::Un: {
        int v = (e->lhs && e->lhs->kind == NK::Var) ? add_name(e->lhs->s) : -1;
        compile_expr(e->lhs, false);
        emit(Op::Un, add_name(e->s), e->line, v);
        break;
      }

      case NK::Assign: {
        // while 的单行体: `j = j + 1` 是个绑定, 但它的值同时是这一轮的结果,
        // 所以绑定之后把值留在栈上(Op::Rebind 就是这么实现的)。
        compile_expr(e->rhs, false);
        emit(Op::Rebind, add_name(e->s), e->line);
        break;
      }

      case NK::While: {
        // 栈上始终留着"当前值": 初值 Nil, 每轮被 body 的值换掉,
        // 条件假时它就是结果(最后一轮的值, 一轮没跑则是 Nil)。
        //
        //   [Nil]
        //  loop:  <cond> ; JmpF end     -> [r]
        //         <body> ; SwapDrop     -> [body]
        //         Jmp loop
        //  end:                         -> [r]
        // 循环作用域: PushEnv 只在**进入循环前**做一次, 体内所有绑定都 extend
        // 在同一层上, 所以下一轮的条件看得见它们; 跳出循环时 PopEnv 一次性
        // 丢掉整层 —— 外层的 i 一个字节都不变。
        //
        // 每轮都 PopEnv 是错的: 那样绑定当轮就被丢弃, 条件永远读到外层的旧值,
        // 循环退化成死循环。
        emit(Op::PushEnv);
        // 循环变量: `i = while i < 3, i = i => i + 1` 里的 `i = i`。
        // 初值在**进入循环前**算一次, 绑进循环层; 外层那个 i 不动。
        for (size_t k = 0; k < e->clauses.size(); ++k) {
          int sub = subexpr(e->clauses[k].src, e->clauses[k].src ? e->clauses[k].src->line : 0);
          emit(Op::SyncBind, add_name(e->clauses[k].pat.name), sub);
        }
        emit(Op::Nil, e->line);          // [r]
        int loop = here();
        compile_expr(e->lhs, false);     // [r, c]
        int jf = emit(Op::JmpF, 0);      // [r]
        // 体自己再包一层作用域: 体内 `x = ...` 的绑定活到这一轮结束,
        // 下一轮看不见 —— 只有 `, i = i` 声明过的循环变量才跨轮。
        // 这就是"while 碰不了未声明的外层变量"的落地方式。
        emit(Op::PushEnv);
        if (e->rhs && e->rhs->kind == NK::BlockLit && e->rhs->body)
          compile_block_inline(*e->rhs->body);   // [r, v]
        else
          compile_expr(e->rhs, false);
        emit(Op::PopEnv);
        // 步进的结果绑回同名变量(单变量时就是它本身; 多变量按元组解构由
        // 求值方处理), 值留在栈上当作这一轮的结果。
        for (size_t k = e->clauses.size(); k-- > 0;)
          emit(Op::Rebind, add_name(e->clauses[k].pat.name), e->line);
        emit(Op::SwapDrop, e->line);     // [v]
        emit(Op::Jmp, loop);
        patch(jf, here());
        emit(Op::PopEnv);
        break;
      }

      case NK::Lambda: {
        int f = new_func("", e->params, e->body, e->line);
        set_params_meta(f, e->param_defaults, e->vararg, e->kwarg);
        if (e->body) compile_block(*e->body, f);
        else {
          int save = cur;
          cur = f;
          emit(Op::Nil);
          emit(Op::Ret);
          cur = save;
        }
        emit(Op::MakeFn, f);
        break;
      }

      case NK::Match: {
        // <scrut> 留在栈上, 每个分支只窥视; 命中后 SwapDrop 把它去掉。
        compile_expr(e->lhs, false);
        std::vector<int> ends;
        for (size_t k = 0; k < e->arms.size(); ++k) {
          const MatchArm& arm = e->arms[k];
          int p = add_pat(arm.pat);
          int tf = emit(Op::TryMatch, p, 0);
          emit(Op::PushEnv);
          emit(Op::SetPatEnv);
          int jg = -1;
          if (arm.guard) {
            compile_expr(arm.guard, false);
            jg = emit(Op::JmpF, 0);
          }
          compile_expr(arm.body, tail);
          emit(Op::PopEnv);
          emit(Op::SwapDrop);
          ends.push_back(emit(Op::Jmp, 0));
          int nxt = here();
          if (jg >= 0) patch(jg, nxt);
          b->funcs[(size_t)cur].code[(size_t)tf].b = nxt;
        }
        emit(Op::ThrowMatch);
        int end = here();
        for (size_t k = 0; k < ends.size(); ++k) patch(ends[k], end);
        break;
      }

      case NK::For: {
        if (e->clauses.empty()) fail("for requires a clause");
        const ForClause& head = e->clauses[0];
        const ForClause* from = nullptr;
        for (size_t k = 1; k < e->clauses.size(); ++k)
          if (e->clauses[k].is_from) from = &e->clauses[k];

        ForDesc d;
        d.pat = add_pat(head.pat);
        d.guard = head.guard ? subexpr(head.guard, head.guard->line) : -1;
        d.body = subexpr(e->third, e->third ? e->third->line : 0);
        d.has_from = from ? 1 : 0;
        if (from) d.from_name = from->pat.name;
        // 多个 `in` 子句是并行迭代(zip): 每个源一个模式, 长度取最短。
        d.n_srcs = 0;
        for (size_t k = 0; k < e->clauses.size(); ++k) {
          if (e->clauses[k].is_from) continue;
          if (d.n_srcs == 0) d.pat = add_pat(e->clauses[k].pat);
          else d.extra_pats.push_back(add_pat(e->clauses[k].pat));
          d.n_srcs += 1;
        }
        // 分片不再由编译期决定: 该不该拆只看运行期的 5ms 实测 (VM::for_advance
        // 的探针)。编译器在这里只交出"这一圈跑什么"。
        // 所有 in 源按顺序压栈, VM 从栈上取 n_srcs 个。
        for (size_t k = 0; k < e->clauses.size(); ++k)
          if (!e->clauses[k].is_from) compile_expr(e->clauses[k].src, false);
        if (from) compile_expr(from->src, false);
        emit(from ? Op::ForMapI : Op::ForMapP, add_for(d));
        break;
      }

      case NK::If: {
        compile_expr(e->lhs, false);
        int jf = emit(Op::JmpF, 0);
        compile_expr(e->rhs, tail);
        int je = emit(Op::Jmp, 0);
        patch(jf, here());
        compile_expr(e->third, tail);
        patch(je, here());
        break;
      }

      case NK::List: {
        for (size_t k = 0; k < e->args.size(); ++k) compile_expr(e->args[k], false);
        emit(Op::MkList, (int)e->args.size());
        break;
      }

      case NK::Range: {
        compile_expr(e->lhs, false);
        compile_expr(e->rhs, false);
        emit(Op::MkRange);
        break;
      }

      case NK::Extern: {
        int path = add_name(e->s);
        // 符号名: 写了就用写的, 没写就用这个定义自己的名字。
        std::string sym = cur_fn_name;
        if (!e->args.empty() && e->args[0] && e->args[0]->kind == NK::Str)
          sym = e->args[0]->s;
        bool slow = false;
        for (auto& a : e->args)
          if (a && a->kind == NK::Bool && a->b) slow = true;
        // LoadExtern: a = 符号名, b = 路径, c = slow
        emit(Op::LoadExtern, add_name(sym), path, slow ? 1 : 0);
        break;
      }

      case NK::RangeObj: {
        compile_expr(e->lhs, false);
        compile_expr(e->rhs, false);
        emit(Op::MkRangeObj);
        break;
      }

      case NK::Tuple: {
        for (size_t k = 0; k < e->args.size(); ++k) compile_expr(e->args[k], false);
        emit(Op::MkTuple, (int)e->args.size());
        break;
      }

      case NK::MapLit: {
        // 键值交替压栈, MkMap 弹 2n 个建表
        const size_t pairs = e->args.size() / 2;
        if (pairs == 0) { emit(Op::MkMap0); break; }
        for (auto& a : e->args) compile_expr(a, false);
        emit(Op::MkMap, (int)pairs);
        break;
      }

      case NK::SetLit: {
        if (e->args.empty()) { emit(Op::MkSet0); break; }
        for (auto& a : e->args) compile_expr(a, false);
        emit(Op::MkSet, (int)e->args.size());
        break;
      }

      case NK::Record: {
        if (e->fields.empty()) {
          emit(Op::MkMap0);   // 防御: parse_paren 不允许空 record
          break;
        }
        // 字段名**先全部 push**, 再编译值 —— 不能交替。
        //
        // MkRec/MkUpd 的操作数是字段池里的**连续区间**, 而 compile_expr 递归
        // 时(嵌套的 record / with)会往同一个池里 push。交替着来区间就被插进
        // 去的名字污染, 取出来的是别人的字段名。
        int start = (int)b->fields.size();
        for (size_t k = 0; k < e->fields.size(); ++k)
          b->fields.push_back(e->fields[k].first);
        for (size_t k = 0; k < e->fields.size(); ++k)
          compile_expr(e->fields[k].second, false);
        emit(Op::MkRec, start, (int)e->fields.size());
        break;
      }

      case NK::Update: {
        compile_expr(e->lhs, false);
        // 同 MkRec: 名字先全 push, 值后编译。
        int start = (int)b->fields.size();
        for (size_t k = 0; k < e->fields.size(); ++k)
          b->fields.push_back(e->fields[k].first);
        for (size_t k = 0; k < e->fields.size(); ++k)
          compile_expr(e->fields[k].second, false);
        emit(Op::MkUpd, start, (int)e->fields.size());
        break;
      }

      case NK::Field: {
        int fname = add_name(e->s);
        int try_at = -1;
        if (e->lhs && e->lhs->kind == NK::Var) {
          std::string base = e->lhs->s;
          int bname = add_name(base);
          int full = add_name(base + "." + e->s);
          try_at = emit(Op::TryModField, bname, fname, full);
        }
        compile_expr(e->lhs, false);
        emit(Op::Field, fname);
        if (try_at >= 0) b->funcs[(size_t)cur].code[(size_t)try_at].imm = here();
        break;
      }

      case NK::Index: {
        int v = (e->lhs && e->lhs->kind == NK::Var) ? add_name(e->lhs->s) : -1;
        compile_expr(e->lhs, false);
        compile_expr(e->rhs, false);
        emit(Op::Index, 0, 0, v);
        break;
      }

      case NK::Yield:    emit(Op::Yield); break;
      case NK::SyncWall: emit(Op::SyncWall); break;
      case NK::TypeLit:  emit(Op::TypeLit, add_name(e->s)); break;
      case NK::Break:    emit(Op::Break); break;
      case NK::Continue: emit(Op::Continue); break;

      case NK::Try: {
        compile_expr(e->lhs, false);
        emit(Op::Try);
        break;
      }

      case NK::PipeBind: {
        // `lhs ?> rhsCall`:
        //   lhs = Ok(x) -> 绑定临时 x, 编译 rhsCall 的占位实参加载 x
        //   lhs = Err(e) -> 直接以原 Err 值结束整个 bind (短路, 不调 rhs)
        //   lhs = 普通值 -> 绑定原值, rhsCall 直接用普通值
        std::string lhs_nm = "$pipe_lhs$" + std::to_string(++pipe_gen);
        std::string ok_nm = "$pipe_ok$" + std::to_string(pipe_gen);
        int lhs_idx = add_name(lhs_nm);
        int ok_idx = add_name(ok_nm);
        int sub = subexpr(e->lhs, e->lhs ? e->lhs->line : e->line);
        emit(Op::SyncBind, lhs_idx, sub);
        emit(Op::Load, lhs_idx);
        int br = emit(Op::PipeBranch, ok_idx, 0, 0);
        // Ok 路径
        pipe_holes.push_back(ok_nm);
        compile_expr(e->rhs, false);
        pipe_holes.pop_back();
        int jok = emit(Op::Jmp, 0);
        // 普通值路径
        int raw_target = here();
        b->funcs[(size_t)cur].code[(size_t)br].c = raw_target;
        pipe_holes.push_back(lhs_nm);
        compile_expr(e->rhs, false);
        pipe_holes.pop_back();
        int jraw = emit(Op::Jmp, 0);
        // Err 路径: 原样返回原 Err 值, 后续 `?>` 继续短路或最终结束链。
        int err_target = here();
        b->funcs[(size_t)cur].code[(size_t)br].b = err_target;
        emit(Op::Load, lhs_idx);
        int end = here();
        patch(jok, end);
        patch(jraw, end);
        break;
      }

      case NK::PipeHole: {
        if (pipe_holes.empty()) fail("internal: pipe hole outside `?>`");
        emit(Op::Load, add_name(pipe_holes.back()));
        break;
      }

      case NK::TypeOf: {
        // type(v): 被查询的表达式照常求值, 值的类型在运行时才定
        // (静态推出来的可能比值的真相粗)。
        compile_expr(e->lhs, false);
        emit(Op::TypeOf);
        break;
      }

      case NK::BlockLit: {
        if (!e->body) {
          emit(Op::Nil);
          break;
        }
        if (e->body->binds.empty()) {
          compile_expr(e->body->tail, tail);   // 没有绑定就不必单开一帧
          break;
        }
        int f = new_func("", {}, e->body, e->line);
        compile_block(*e->body, f);
        emit(Op::RunBlk, f);
        break;
      }
    }
  }

  void compile_program(const Program& prog) {
    src_file = prog.file;
    for (size_t k = 0; k < prog.defs.size(); ++k) {
      const Definition& def = prog.defs[k];
      BcModule::TopDef td;
      td.name = def.name;
      td.is_fn = def.is_fn;
      // 体就是 `extern "path"`: 不编字节码, 记下路径交运行期处理。
      //
      // 换行写法 (`f(a) =` 然后缩进的 `extern ...`) 会被解析成只有一个尾
      // 表达式的 BlockLit。那和同一行写的是同一个东西, 这里剥掉那层壳 ——
      // 否则函数会正常编译, 然后返回一个"extern 函数值", 调用方看到的是
      // <fn> 而不是结果。
      ExprPtr extern_body = def.body;
      if (extern_body && extern_body->kind == NK::BlockLit && extern_body->body &&
          extern_body->body->binds.empty() && extern_body->body->tail &&
          extern_body->body->tail->kind == NK::Extern)
        extern_body = extern_body->body->tail;
      if (def.is_fn && extern_body && extern_body->kind == NK::Extern) {
        if (!def.requires_exprs.empty() || def.ensures_expr)
          fail("extern functions cannot have contracts: " + def.name);
        int f = new_func(def.name, def.params, nullptr, def.line, def.param_types,
                         def.return_type);
        b->funcs[f].extern_path = extern_body->s;
        b->funcs[f].extern_symbol =
            (!extern_body->args.empty() && extern_body->args[0]->kind == NK::Str)
                ? extern_body->args[0]->s
                : def.name;
        for (auto& arg : extern_body->args)
          if (arg && arg->kind == NK::Bool && arg->b) b->funcs[f].extern_slow = true;
        td.func = f;
        defs.push_back(td);
        continue;
      }
      if (def.is_fn) {
        std::shared_ptr<Block> blk;
        if (def.body && def.body->kind == NK::BlockLit) blk = def.body->body;
        else {
          blk = std::make_shared<Block>();
          blk->tail = def.body;
        }
        int f = new_func(def.name, def.params, blk, def.line, def.param_types,
                         def.return_type);
        set_params_meta(f, def.param_defaults, def.vararg, def.kwarg);
        cur_fn_name = def.name;
        compile_block(*blk, f, &def);
        cur_fn_name.clear();
        td.func = f;
      } else {
        // 非尾调用: 这一帧是顶层代码本身 (REPL 的裸表达式), 报错时它就是
        // 调用栈的第一层 <module>。尾调用会把它换成被调函数, 顶层那一行就
        // 从栈里消失, 用户看不出"这句话是从哪儿开始的"。
        int f = new_func("", {}, nullptr, def.line, {}, def.return_type);
        int save = cur;
        cur = f;
        // 值位置上的 extern 也要知道这条定义叫什么 —— 符号名默认就取它。
        cur_fn_name = def.name;
        compile_expr(def.body, false);
        cur_fn_name.clear();
        emit(Op::Ret);
        cur = save;
        td.func = f;
      }
      defs.push_back(td);
    }
  }

  std::vector<int> pending_end_;
};

}  // namespace

// ---------------- 编译入口 ----------------

// 把 prog 编进给定代码库, 只交出顶层定义和统计 —— 池的下标表 (name_ix /
// const_ix) 跟着 Compiler 一起结束, 跨模块留下来的只有代码库里的五张池。
BcCompiled bc_compile_into(const Program& prog,
                           const std::shared_ptr<BcModule::Base>& base) {
  Compiler c(base);
  c.compile_program(prog);

  BcCompiled out;
  // 标出哪些定义是迭代协议的实现: 名字是 iter, 且第一个参数标了 ADT 类型。
  {
    std::set<std::string> adt;
    for (const TypeDef& td : prog.types)
      if (!td.is_record) adt.insert(td.name);
    size_t k = 0;
    for (auto& d : out.defs) {
      if (d.name == "iter" && d.is_fn) {
        for (const Definition& src : prog.defs) {
          if (src.name != "iter") continue;
          if (!src.param_types.empty() && adt.count(src.param_types[0])) {
            d.iter_for = src.param_types[0];
            break;
          }
        }
      }
      (void)k;
    }
  }
  for (const TypeDef& td : prog.types) {
    if (td.is_record) {
      BcModule::RecordInfo ri;
      ri.name = td.name;
      ri.fields = td.variants;   // record 解析时把字段名也填在 variants 里
      out.records.push_back(std::move(ri));
      continue;
    }
    BcModule::TypeInfo ti;
    ti.name = td.name;
    ti.variants = td.variants;
    out.types.push_back(std::move(ti));
  }
  out.defs = c.defs;
  out.first_func = c.first_func;
  out.instrs = c.instrs;
  return out;
}

std::shared_ptr<BcModule> bc_compile(const Program& prog, const std::string& file) {
  std::lock_guard<std::mutex> lk(g_compile_mu);
  if (!g_base) g_base = std::make_shared<BcModule::Base>();

  BcCompiled c = bc_compile_into(prog, g_base);

  auto m = std::make_shared<BcModule>();
  m->base = g_base;
  m->types = c.types;
  m->records = c.records;
  m->defs = c.defs;
  m->imports = prog.imports;
  m->first_func = c.first_func;
  m->instrs = c.instrs;
  m->nfuncs = g_base->funcs.size() - (size_t)c.first_func;
  m->file = file;
  for (size_t k = 0; k < m->defs.size(); ++k)
    if (m->defs[k].name == "main") m->main_def = (int)k;
  return m;
}

// ---------------- 反汇编 ----------------

namespace {

const char* op_name(Op op) {
  switch (op) {
    // 反汇编用的名字表; 漏几个不致命, 但 -Wswitch 会吵, 给个兜底。
    default: return "?";
    case Op::Nil: return "NIL";
    case Op::True: return "TRUE";
    case Op::False: return "FALSE";
    case Op::PushI: return "PUSHI";
    case Op::PushF: return "PUSHF";
    case Op::PushS: return "PUSHS";
    case Op::Load: return "LOAD";
    case Op::Call: return "CALL";
    case Op::TailCall: return "TAILCALL";
    case Op::CallConst: return "CALLC";
    case Op::TailCallConst: return "TAILCALLC";
    case Op::Bin: return "BIN";
    case Op::Un: return "UN";
    case Op::Jmp: return "JMP";
    case Op::JmpF: return "JMPF";
    case Op::JmpT: return "JMPT";
    case Op::ToTruth: return "TOTRUTH";
    case Op::MkList: return "MKLIST";
    case Op::MkTuple: return "MKTUPLE";
    case Op::MkRange: return "MKRANGE";
    case Op::MkMap0: return "MKMAP0";
    case Op::MkMap:  return "MKMAP";
    case Op::MkSet0: return "MKSET0";
    case Op::MkSet:  return "MKSET";
    case Op::MkRec: return "MKREC";
    case Op::MkUpd: return "MKUPD";
    case Op::Field: return "FIELD";
    case Op::MethodCall: return "METHODCALL";
    case Op::TryModField: return "TRYMODFIELD";
    case Op::Index: return "INDEX";
    case Op::MakeFn: return "MAKEFN";
    case Op::RunBlk: return "RUNBLK";
    case Op::AsyncBind: return "ASYNCBIND";
    case Op::ArgFork: return "ARGFORK";
    case Op::SyncBind: return "SYNCBIND";
    case Op::JoinBind: return "JOINBIND";
    case Op::PatBind: return "PATBIND";
    case Op::Discard: return "DISCARD";
    case Op::TryMatch: return "TRYMATCH";
    case Op::SetPatEnv: return "SETPATENV";
    case Op::PushEnv: return "PUSHENV";
    case Op::PopEnv: return "POPENV";
    case Op::ThrowMatch: return "THROWM";
    case Op::SwapDrop: return "SWAPDROP";
    case Op::ForMapP: return "FORMAPP";
    case Op::ForMapI: return "FORMAPI";
    case Op::Ret: return "RET";
    case Op::TypeOf: return "TYPEOF";
    case Op::EnterLoop: return "ENTERLOOP";
    case Op::LeaveLoop: return "LEAVELOOP";
    case Op::Rebind: return "REBIND";
    case Op::Try: return "TRY";
    case Op::LoadExtern:   return "LOADEXTERN";
    case Op::Yield:        return "YIELD";
    case Op::SyncWall:     return "SYNCWALL";
    case Op::TypeLit:      return "TYPELIT";
    case Op::MkRangeObj: return "MKRANGEOBJ";
    case Op::Break: return "BREAK";
    case Op::Continue: return "CONTINUE";
    case Op::CallKw: return "CALLKW";
    case Op::TailCallKw: return "TAILCALLKW";
    case Op::CallConstKw: return "CALLCONSTKW";
    case Op::TailCallConstKw: return "TAILCALLCONSTKW";
    case Op::Contract: return "CONTRACT";
    case Op::PipeBranch: return "PIPEBRANCH";
  }
  // 走到这里说明 Op 加了新成员而这里没跟着加。别返回 '?' 就完事 ——
  // 反汇编是排查字节码的唯一窗口, 名字对不上等于看不见那条指令。
  return "?";
}

}  // namespace

std::string bc_disasm(const std::shared_ptr<BcModule>& m) {
  std::ostringstream out;
  if (!m || !m->base) return out.str();
  size_t last = std::min(m->base->funcs.size(), (size_t)m->first_func + m->nfuncs);
  for (size_t f = (size_t)m->first_func; f < last; ++f) {
    const BcFn& fc = m->base->funcs[f];
    out << "== func " << f << " " << (fc.name.empty() ? "<anon>" : fc.name) << "(";
    for (size_t k = 0; k < fc.params.size(); ++k) {
      if (k) out << ", ";
      out << fc.params[k];
    }
    out << ") line " << fc.line << "  [" << fc.code.size() << " instrs]\n";
    for (size_t ip = 0; ip < fc.code.size(); ++ip) {
      const Instr& in = fc.code[ip];
      out << "  " << ip << "\t" << op_name(in.op);
      if (in.imm != 0) out << " " << in.imm;
      switch (in.op) {
        case Op::Load:
        case Op::PushS:
        case Op::Field:
          out << " " << m->base->names[(size_t)in.a];
          break;
        case Op::PushF:
          out << " const#" << in.a;
          break;
        case Op::Bin:
        case Op::Un:
          out << " " << m->base->names[(size_t)in.a] << " (行 " << in.b << ")";
          break;
        case Op::Call:
        case Op::TailCall:
          out << " argc=" << in.a;
          break;
        case Op::CallConst:
        case Op::TailCallConst:
          out << " " << m->base->names[(size_t)in.a] << " argc=" << in.b;
          break;
        case Op::CallKw:
        case Op::TailCallKw:
        case Op::CallConstKw:
        case Op::TailCallConstKw:
          out << " pos=" << in.b << " kw=" << in.c;
          break;
        case Op::Jmp:
        case Op::JmpF:
        case Op::JmpT:
          out << " -> " << in.a;
          break;
        case Op::MakeFn:
        case Op::RunBlk:
          out << " func#" << in.a;
          break;
        case Op::AsyncBind:
        case Op::SyncBind:
        case Op::JoinBind:
          out << " " << m->base->names[(size_t)in.a] << " func#" << in.b;
          break;
        case Op::ArgFork:
          out << " func#" << in.a;
          break;
        case Op::PatBind:
          out << " pat#" << in.a << " func#" << in.b;
          break;
        case Op::Discard:
          out << " func#" << in.a;
          break;
        case Op::TryMatch:
          out << " pat#" << in.a << " -> " << in.b;
          break;
        case Op::TryModField:
          out << " " << m->base->names[(size_t)in.c];
          break;
        case Op::MkRec:
        case Op::MkUpd: {
          out << " n=" << in.b << " [";
          for (int k = 0; k < in.b; ++k) {
            if (k) out << ", ";
            out << m->base->fields[(size_t)in.a + (size_t)k];
          }
          out << "]";
          break;
        }
        case Op::MkList:
        case Op::MkTuple:
          out << " n=" << in.a;
          break;
        case Op::ForMapP:
        case Op::ForMapI: {
          const ForDesc& d = m->base->fordescs[(size_t)in.a];
          out << " for#" << in.a << " pat#" << d.pat << " body=func#" << d.body
              << " guard=" << d.guard;
          break;
        }
        default:
          break;
      }
      out << "\n";
    }
  }
  return out.str();
}
