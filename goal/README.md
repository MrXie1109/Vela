# 验收用例

```
groups/     九组正例，一组一个文件，期望输出内联在文件末尾
programs/   负例（必须被拒的）和共用模块
manual/     要 stdin 的手工用例，不进自动验收
navis/      并行基准
run.py      跑全部
```

## 为什么是"一组一个文件"

一个用例一个文件的话，加一个特性就多一个 `60_xxx.vela`。63 个文件平铺在一起，
每加一样东西都更乱。

现在按主题收成九组：

| 组 | 覆盖 |
|---|---|
| `syntax` | 绑定、表达式、块边界、or-pattern、`*` 前缀 |
| `types` | 类型标注、联合类型、Bool/Float、泛型、数值相等 |
| `data` | List/Tuple/Record、zip、闭包捕获、模块 |
| `control` | `while` 作用域、汇合的位置、深递归 |
| `parallel` | 隐式并行、分片、GC、缓存、栈、执行体池 |
| `io` | 文件读写、异步提交、目录列举、切分 |
| `stdlib` | list/string/map/math/json/fs 的每个公共函数 |
| `bigint` | 整数溢出、大数运算、Karatsuba |
| `errors` | 错误值、前向引用、词法诊断、内建遮蔽 |

每组文件的结构一样：

```vela
# 组说明

case_xxx() =
  ...
  print("  xxx")

main() =
  *case_xxx()
  print("组名 ok")

# --- 期望输出 ---
#   xxx
# 组名 ok
```

## 加一个用例

在对应的组文件里加一个 `case_yyy()`，在 `main()` 里加一行 `*case_yyy()`，
再往末尾的期望段补该 case 打印的行。

**只动一个文件。**

## 负例单独放

`programs/` 下是必须失败的那些（`*_bad.vela` + 同名 `.fail`），以及几个共用模块。

负例不能和正例合到同一个文件：一个文件里第一条错误就中止，后面的跑不到。
`.fail` 里写 stderr 必须包含的子串。

## 三种期望

| 标记 | 含义 |
|---|---|
| `# --- 期望输出 ---` | stdout 必须逐字相等 |
| `# --- 期望失败 ---` | 必须非零退出，stderr 含这里的每一行 |
| `# --- 期望 explain ---` | `--explain` 的 stderr 含这里的每一行 |

后两种只出现在 `programs/` 下的负例里。

## 跑

```sh
VELA=build/vela.exe python goal/run.py          # 全部
VELA=build/vela.exe python goal/run.py syntax   # 只跑名字带 syntax 的
```

`tools/verify_clean.sh` 会在干净检出上跑这一套，那才是"全绿"的定义。

## 写用例的约定

- 组文件里的 `case_*()` 只做断言和打印，不依赖外部状态
- 打印用缩进两格的短名（`  syntax-01`），末尾一行是组名 + ok
- 期望输出和实际输出必须逐字一致，改代码就要改期望
- 耗时断言用宽松阈值（"明显快于串行"而不是具体毫秒数）—— 有背景负载的
  机器上 100ms 的 sleep 会跑到 130ms
