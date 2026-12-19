# Vela

[![CI](https://github.com/MrXie1109/Vela/actions/workflows/ci.yml/badge.svg)](https://github.com/MrXie1109/Vela/actions/workflows/ci.yml)

Vela 是一门函数式语言，它关于并发的全部规则只有一条：

> **`=` 发射，`*` 汇合。**

每个绑定都把右边交出去开始算，程序继续往下走；`*` 是唯一会等的地方。没有线程、
没有锁、没有 `async`，也没有 `await`。

> **AI 说明。** 本仓库的部分内容是在 DeepSeek Harness 中借助 **DeepSeek V4.1 Flash**
> 写成的，其余由人完成。

## 发射与汇合

```vela
import std.time

slow(n: Int) -> Int =
  time.sleep_ms(100)
  n

main() =
  a = slow(1)             # 开始算，不阻塞
  b = slow(2)             # 和第一个同时跑
  print(Str(*a + *b))     # 唯一等待的地方
```

两次 100 毫秒的调用，墙上时钟只花 100 毫秒。

没有 `*` 相连的两个绑定之间没有顺序：它们可以先后跑，也可以同时跑。因为值
不可变，`for` 会按原顺序拼回结果，`print` 按提交顺序落地，程序的输出不依赖调度
的方式。

`*` 表达的是等待，不是数据转换：`r = *fs.read_file(p)` 拿到的仍然是
`Ok(Str)` 或 `Err(Str)`，用 `match` 或 `?` 拆开。

## 语言本身

| | |
| --- | --- |
| 风格 | 缩进式表达式；没有分号，也没有 `return` |
| 值 | `Int`（超出机器字长自动转成任意精度）、`Float`、`Str`、`Bool`、`Nil`、`List`、`Tuple`、`Record`、`Map`、`Range`、`ADT`、`Fn` |
| 类型 | 可写可不写的标注；类型参数从实参推出来；类型是一等值 |
| 模式 | 模式匹配、字面量、构造器、守卫；不检查穷尽性（运行时兜底） |
| 错误 | `Ok` / `Err` 值，`?` 用于提前返回 |
| 模块 | `std.*`、相对路径文件、以及用 `host/owner/repo` 路径导入的包 |
| 包 | `vela.json`、`vela.lock`、git / path 依赖、semver 区间、安装时编译 native C |
| FFI | `extern "path" [symbol] [slow]`，一套 `include/vela.h` 里的 C ABI |
| 工具 | 字节码 VM、REPL、编译缓存、`--explain` 调度统计、`vela check`（只编译不执行、`--json` 诊断）、`vela test` + `std.test`、`vela why` / `vela outdated` / `vela doctor` / `vela cache` / `vela doc --json` / `vela bench` / `vela fmt` |

## 构建

```sh
make -j8                                # 需要 C++20 编译器和 make
build/vela.exe program.vela             # 跑一个文件
build/vela.exe program.vela --explain   # 调度统计打到 stderr
build/vela.exe                          # 不带参数进 REPL
```

`net.*` 用的 HTTP 客户端是随仓库带的静态 libcurl 8.11.1，构建不下载任何东西。

## 测试

```sh
tools/verify_clean.sh
```

把 `HEAD` 导出到临时目录、从零构建，再跑验收用例、编译缓存对比、REPL 检查、
包管理检查、FFI 示例、全部文档示例和规范消息审计。只有退出码 0 才算通过；在脏
工作树里跑绿不算。

## 文档

- [docs/projects.zh.md](docs/projects.zh.md) —— `vela.json` 字段、项目结构与完整 CLI
- [docs/style-guide.zh.md](docs/style-guide.zh.md) / [English](docs/style-guide.md) —— 代码风格与 `vela fmt`
- [docs/language.zh.md](docs/language.zh.md) —— 教程
- [docs/spec/](docs/spec/README.zh.md) —— 带条款编号的规范
- [docs/stdlib/](docs/stdlib/README.zh.md) —— 标准库参考
- [docs/ffi.zh.md](docs/ffi.zh.md) —— 项目内 C 扩展与 FFI C ABI
- [CHANGELOG.md](CHANGELOG.md) —— 发布记录

文档里的每个 `console` 块都是真实的 REPL 记录，由 `doctest/` 生成，所以示例不会
和二进制脱节。

## 仓库

```
src/frontend/   词法、语法、AST、类型检查
src/backend/    字节码编译器、VM、调度器
src/runtime/    值、环境、内建、I/O 引擎、模式匹配
src/infra/      路径、哈希、诊断、模块加载
src/tooling/    CLI、REPL、包管理命令
src/pkg/        包管理：JSON、清单、锁、求解、git、native、环境
src/ext/        标准库的 C 部分，编成 libvela
lib/std/        用 Vela 写的标准库
examples/       FFI 与示例代码
doctest/        文档示例的源文件
goal/           带期望输出的验收用例
bench/          微基准
tools/          检查脚本与干净检出校验器
```

## 许可

Apache License 2.0 —— [LICENSE](LICENSE)。
