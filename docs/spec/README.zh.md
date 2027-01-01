# Vela 语言规范

本目录是 Vela 的**规范性文档**。每个文件是一章，条款按 `章.节.条` 编号，
可以用「见 5.2.3」这样的引用定位。

每章有两份文件：`X.md` 是英文主版，`X.zh.md` 是中文版。两者条款编号相同、
信息量一致；两份说法不一致时，以英文版为准。

## 约定

- 「必须」「不得」是**要求**：不满足就是实现不符合本规范。
- 「应当」「不应当」是**建议**：可以偏离，但要有理由。
- 「可以」是**许可**：不构成要求。
- 标着「示例」的代码不是规范的一部分，只是帮助理解；示例都实际跑过。
- 词法、语法部分用 EBNF 记法，约定见第 4 章。

## 目录

| 章 | 内容 | 英文版 | 中文版 |
|---|---|---|---|
| 0 | 前言、设计取向 | [en](00-foreword.md) | [zh](00-foreword.zh.md) |
| 1 | 本规范覆盖什么 | [en](01-scope.md) | [zh](01-scope.zh.md) |
| 2 | 规范性引用 | [en](02-normative-references.md) | [zh](02-normative-references.zh.md) |
| 3 | 术语与定义 | [en](03-terms.md) | [zh](03-terms.zh.md) |
| 4 | 记法约定 | [en](04-notation.md) | [zh](04-notation.zh.md) |
| 5 | 词法结构 | [en](05-lexical.md) | [zh](05-lexical.zh.md) |
| 6 | 语法 | [en](06-syntax.md) | [zh](06-syntax.zh.md) |
| 7 | 类型系统 | [en](07-types.md) | [zh](07-types.zh.md) |
| 8 | 表达式语义 | [en](08-expressions.md) | [zh](08-expressions.zh.md) |
| 9 | 声明与绑定 | [en](09-bindings.md) | [zh](09-bindings.zh.md) |
| 10 | 模式匹配 | [en](10-patterns.md) | [zh](10-patterns.zh.md) |
| 11 | 模块系统 | [en](11-modules.md) | [zh](11-modules.zh.md) |
| 12 | 求值模型 | [en](12-evaluation.md) | [zh](12-evaluation.zh.md) |
| 13 | 并发与并行 | [en](13-concurrency.md) | [zh](13-concurrency.zh.md) |
| 14 | I/O 模型 | [en](14-io.md) | [zh](14-io.zh.md) |
| 15 | 诊断信息 | [en](15-diagnostics.md) | [zh](15-diagnostics.zh.md) |
| 16 | 标准库 | [en](16-stdlib.md) | [zh](16-stdlib.zh.md) |
| 17 | 语法汇总 | [en](17-grammar-summary.md) | [zh](17-grammar-summary.zh.md) |
| 18 | 包管理 | [en](18-packages.md) | [zh](18-packages.zh.md) |

逐模块的标准库参考在 [../stdlib/README.md](../stdlib/README.md)。

## 版本与状态

规范与实现仍有已知差异，审计以 `docs/proposals/audit-*.md` 为准；规范里的
console 示例会对 `build/vela.exe` 实际运行验证。

几处最近变动（老读者注意）：

- **汇合**从 `x <- e` 改为前缀 `*`（`x = *e`），且 `*` **不再解包** `Ok`/`Err`
  ——解包是 `match` 的事（9.3）
- **静态代价分析**整套删除；5 毫秒是「一次最多占多久」的上限，不是并行判据；
  计算型和阻塞型走两条不同的并行路径（12.5.2）
- **树遍历引擎**已删除，字节码是唯一引擎；REPL 也走它
- **`if`** 缺 `else` 时等价于 `else nil`（6.8.5）
- **联合类型** `Int | Str` 真参与检查（7.9）
- **诊断**改成 Python traceback 的形状：`Traceback (most recent call last):`
  头、每帧一行 `File "x", line N, in fn` 加源码行、最后 `RuntimeError: msg`。
  静态错误没有头，只有位置、源码行和 `TypeError: msg` / `NameError: msg`。旧的 `error[kind]:`
  前缀作废（15.2）
- **`Map`** 是持久化哈希 trie；`core.set` 只复制一条路径，遍历顺序是 trie 的
  顺序而不是插入顺序（16.5.6）

## 面向使用者的文档

规范是给实现者看的。想学这门语言，先读 [../language.md](../language.md)
（英文版 [../language.zh.md](../language.zh.md)）。

