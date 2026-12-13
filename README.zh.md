# Vela

> English: [README.md](README.md)

一门函数式语言：**顺序是你写下来的一个值，不是指望出来的东西**。值不可变，
缩进式表达式，没有线程、没有锁、没有 `async`。

## 全部想法，五行

```console
vela> a = slow()          # 发射：开始算，继续往下走
vela> b = slow()          # 这两件之间没有顺序
vela> *print(Str(a + b))  # 汇合：唯一会等的一行
```

两个没有 `*` 关系的绑定，可以按任意顺序跑，也可以同时跑。`*` 是唯一表达
"在这里等"的构造。这就是全部的并发模型 —— 没有调度器 API 要学，因为根本
没有调度器 API。

它也意味着并行不会改变输出：`for` 按原顺序拼、`print` 按提交顺序发、各分支
之间没有共享可变状态。单核和 32 核出来的字节一样。

## 一段程序

```vela
qsort(xs) =
  n = length(xs)
  if n <= 1 then xs
  else
    p = xs[0]
    l = for x in xs if x < p => x
    r = for x in xs if x > p => x
    append(append(qsort(l), [p]), qsort(r))

main() =
  xs = for i in [1..200000] => (i * 2654435761) % 1000003
  print(Str(length(qsort(xs))))
```

这段里没有一个字提到并行。它用满所有核，而
`build/vela.exe qsort.vela --explain` 会告诉你工作是怎么分的。

## 语言有什么

| | |
|---|---|
| 值 | `Int` `Float` `Str` `Bool` `Nil` `List` `Tuple` `Record` `Map` `Range` `Adt` `Fn` `Builtin` |
| 类型 | 标注可选、写了就检查；`` 'T `` 从实参推；类型是一等对象，返回位置能写类型表达式 |
| `Map` | 持久化哈希 trie —— `get` 和 `set` 都是 O(log32 n) |
| 区间 | `1..10` 惰性，`[1..10]` 是列表 |
| 字符串 | `"hello, ${name}"` |
| 错误 | 是值不是异常；`?` 提前返回，`match` 拆开 |
| 整数 | 装得下就用定长，溢出自动升到任意精度 |

完整的一页： [docs/language.zh.md](docs/language.zh.md)。

## 构建与运行

```sh
make -j8                       # 需要 g++ (C++17) 和 make
build/vela.exe 程序.vela
build/vela.exe 程序.vela --explain   # 调度统计走 stderr
```

不带参数跑 `build/vela.exe` 进 REPL。（`vela` 还没装到 PATH 上。）

HTTP 用 vendored 的静态 libcurl 8.11.1，构建期不下载任何东西。各平台哪些验证
过、哪些没有，见 [docs/portability.md](docs/portability.md)（短答：Windows；
另外两个应该能编）。

## 目录

```
src/frontend/   词法、语法、AST、类型检查
src/backend/    字节码编译与执行 —— 调度器在这里
src/runtime/    值、环境、内建、IO 引擎、模式匹配
src/infra/      路径、哈希、诊断
src/tooling/    命令行、REPL、终端
lib/std/        标准库，用 Vela 自己写（16 个模块，238 个导出）
doctest/        文档里每个示例背后的源码
goal/           验收用例与期望输出
bench/          性能基准
```

C++ 18k 行，Vela 标准库 2.9k 行。

## 文档

- [docs/language.zh.md](docs/language.zh.md) —— 教程，15 节
- [docs/spec/](docs/spec/README.zh.md) —— 语言定义，ISO 风格条款
- [docs/stdlib/](docs/stdlib/README.zh.md) —— 每个函数
- [docs/ffi.zh.md](docs/ffi.zh.md) —— 用 C 写外部函数
- [docs/portability.md](docs/portability.md) —— 平台缺口

文档里每个 `console` 块都是真实的 REPL 会话。它背后的代码在 `doctest/` 里，
`tools/doctest.py` 负责重新生成那段会话 —— 所以示例没法偏离二进制的实际行为。

## 测试

```sh
tools/verify_clean.sh
```

把 `HEAD` 导出到临时目录、从零构建，然后跑文件用例、字节码缓存对拍、REPL
用例和文档里的每一个示例。只有退出码 0 算通过；在脏工作区里跑绿不算。

## 这是怎么做出来的

由 **DeepSeek V4.1 Flash 1017** 在
[**DeepSeek Harness**](https://github.com/deepseek-ai) 里写出来：编译器、
运行时、标准库和这份文档都是模型写的，harness 提供 agent 循环、工具和检查点。

## 许可

Apache License 2.0 —— [LICENSE](LICENSE)。
