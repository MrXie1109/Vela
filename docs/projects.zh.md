# Vela 项目与 CLI

本文是给项目作者看的：`vela.json` 有哪些字段、常用 CLI 怎么用、带动原生 C
代码的项目如何从创建到运行。

## 项目结构

```text
mydemo/
  vela.json          项目清单（必须有）
  vela.lock          依赖锁文件（由 vela install/add/update 生成）
  src/mydemo.vela    入口源码（路径由 vela.json 的 entry 指定）
  c/demo.c           可选的 C 原生代码
  vela_modules/      安装后的第三方依赖（自动生成）
```

`vela.json` 固定位于项目根；Vela 从当前目录向上查找它。没有 `vela.json` 的目录
不是项目，`vela install/add/update/verify/tree/list/why` 会拒绝执行。

## vela.json 字段

顶层只允许下面这些字段，拼错或未知字段会直接报错：

| 字段 | 类型 | 必填 | 含义 |
| --- | --- | --- | --- |
| `name` | string | 是 | 导入路径，通常形如 `github.com/owner/repo`；包内 `vela.json` 的名字必须与依赖声明一致 |
| `version` | string | 是 | 语义化版本 `MAJOR.MINOR.PATCH`，可带预发布后缀，如 `1.2.0-rc1` |
| `entry` | string | 是 | 项目入口文件，相对项目根，例如 `src/mydemo.vela` |
| `description` | string | 否 | 一行描述，`vela list` 等命令会显示 |
| `dependencies` | object | 否 | 依赖表，键是导入路径，值是来源对象 |
| `native` | object | 否 | 原生编译参数和可选的预编译产物；C 源文件本身自动发现 |

### dependencies

每个依赖的值必须恰好是以下三种来源之一：

```json
{
  "dependencies": {
    "github.com/acme/json": { "tag": "^1.2.0" },
    "github.com/acme/util": { "rev": "9b3f0c2d4e5f..." },
    "../local": { "path": "../local" }
  }
}
```

- `tag`：版本约束。省略约束时 `vela add` 写入 `*`。
- `rev`：固定到某个 git 提交。
- `path`：本地目录，不拉取；相对路径相对于声明它的项目根解析。

约束写法：`1.2.0`/`^1.2.0`（>=1.2.0 且 <2.0.0）、`~1.2.0`（>=1.2.0 且 <1.3.0）、
`>=1.2.0`、`>1.2.0`、`<=2.0.0`、`<2.0.0`、`=1.2.0`、`*`；空格分隔表示同时满足。

解析会尽量让同一导入路径只保留一个版本，并在所有满足约束的版本中选最高版本；
没有共同版本报错，不会并排安装多个版本。

### native

项目中的 `.c` 文件会自动发现并编译（递归扫描项目根，跳过 `.git`、`build`、
`vela_modules`、`.vela-env`、`dist`、`third_party`、`node_modules`、`.venv`）。
只把 `c/demo.c` 放进项目即可，不需要改 `vela.json`。`native` 字段只用于额外的
编译选项、显式源文件或预编译产物；显式 `sources` 会和自动发现的文件合并。

```json
{
  "native": {
    "sources": ["c/demo.c"],
    "include": ["c"],
    "defines": ["DEMO_FAST=1"],
    "links": ["m"]
  }
}
```

| 字段 | 类型 | 含义 |
| --- | --- | --- |
| `sources` | string[] | 额外显式声明的 C 源文件（自动发现的 `.c` 已包含） |
| `include` | string[] | 额外的 `-I` 目录，相对项目根 |
| `defines` | string[] | 额外的 `-D` 定义 |
| `links` | string[] | 额外的系统库名，每个生成 `-l<name>` |
| `release.assets` | object | 可选的预编译产物表，按平台键给出 `url` 和可选 `sha256` |

平台键是 `windows-x64`、`linux-x64`、`linux-arm64`、`darwin-arm64`、`darwin-x64`。

`native` 不接收任意命令行参数，编译器命令由这些结构化字段生成。没有 C 编译器
时，声明了 `native.sources` 的安装会失败并说明原因。

## 带动原生 C 的项目

项目根直接放 C 文件即可，不需要拆成另一个仓库：

```vela
# src/mydemo.vela
export add

add(a: Int, b: Int) -> Int =
  extern "pkg:native" "vela_add"
```

```c
/* c/demo.c */
#include "vela.h"

VELA_DEFINE_API();

VELA_FN(vela_add) {
  int64_t a, b;
  if (!vela_int_fits(ARG(0), &a) || !vela_int_fits(ARG(1), &b)) {
    vela_set_error("vela_add: arguments must fit in int64");
    return NULL;
  }
  return vela_mk_int(a + b);
}
```

在项目根直接运行（所有 CLI 命令都会在项目有 C 源时自动构建原生部分）：

```sh
vela src/main.vela
```

自动构建会：

- 编译根项目的 `native.sources`；
- 把当前 Vela 的 `include/vela.h` 自动复制到每个 native 源文件所在目录，IDE
  能直接识别 `#include "vela.h"`；
- 在项目根写入 `.vela-pkg.json`，使 `extern "pkg:native"` 解析到本地产物；
- 根项目和 `path` 来源的 C 源按源文件/`vela.h` 修改时间增量编译，改 C 后自动重建。

第三方包中的 `extern "pkg:native"` 解析到该包自己安装时生成的产物。阻塞型外部
函数在 Vela 声明末尾加 `slow`：

```vela
fetch(url: Str) -> Ok(Str) | Err(Str) =
  extern "pkg:native" "vela_fetch" slow
```

完整 C ABI 见 [ffi.zh.md](ffi.zh.md)。

## CLI

所有命令在项目根或任意子目录运行；退出码 `0` 成功，`1` 项目/运行错误，`2` 参数
用法错误。

| 命令 | 作用 |
| --- | --- |
| `vela` | 进入交互式 REPL |
| `vela FILE.vela` | 运行文件 |
| `vela lex FILE.vela` | 打印 token 流 |
| `vela check [FILE...] [--json]` | 只编译不执行，输出诊断 |
| `vela test [PATH...] [-k SUBSTR] [--list] [--json]` | 跑 `*_test.vela` 中的 `test_*` 函数 |
| `vela init [IMPORT-PATH]` | 新建 `vela.json` 和入口目录；省略路径时从 git remote 推断 |
| `vela add PATH[@CONSTRAINT] [--path DIR]` | 添加依赖，随后自动求解、更新 `vela.lock` 并安装 |
| `vela native add FILE... [--include DIR] [--define NAME[=V]] [--link LIB]` | 把 C 源文件和编译项写入 `vela.json` 的 `native` 并立即安装编译 |
| `vela remove PATH` | 删除依赖（不自动重装） |
| `vela install` | 安装 `vela.lock` 中的依赖；没有锁文件时先求解；并编译根项目 native |
| `vela update` | 重新求解依赖，更新锁文件并安装 |
| `vela list` | 打印锁文件中的包与版本 |
| `vela tree` | 打印依赖树 |
| `vela vendor` | 安装并将 `vela_modules/` 标记为 vendored |
| `vela verify` | 按锁文件检查已安装依赖是否一致 |
| `vela why IMPORT-PATH` | 解释某包被哪些约束、经由哪条链引入 |
| `vela outdated [--json]` | 列出锁中 git 包可用的更新版本，只报告 |
| `vela doctor [--json] [--strict]` | 检查平台、git、C 编译器、目录、锁文件等 |
| `vela cache list\|prune\|verify [...]` | 查看、清理、校验 git/native/编译缓存 |
| `vela env` | 打印当前项目的名称、版本、入口、根目录、依赖、锁定包 |
| `vela env --show` / `-w KEY=VALUE` / `-u KEY` | 查看或修改环境设置 |
| `vela doc [PATH...] [--no-open] [--json]` | 启动本地 HTML 文档服务；`--no-open` 不打开浏览器；`--json` 输出符号索引 |
| `vela bench [PATH...] [-k SUBSTR] [--reps N] [--warmup N] [--json]` | 跑 `bench_*` 基准函数 |
| `vela fmt [PATH...] [--check] [--json] [--config FILE]` | 格式化源码；选项也可写在 `.vela-format.json` |
| `vela --version` | 打印版本 |

通用选项：`--explain` 可出现在任意位置，向 stderr 输出调度统计；`--no-cache` 绕过
编译缓存用于 A/B 对比。

## 常用工作流

```sh
vela init example.com/me/app
cd app
vela add github.com/mrxie1109/vela-ndarray@^0.2.0
vela env
vela install
vela check src/app.vela
vela test --list
vela src/app.vela
```

本地开发依赖库时，用路径依赖调试：

```sh
vela add example.com/me/lib --path ../lib
vela install
```

改完 `../lib/c/*.c` 或 `../lib/vela.json` 后重新 `vela install`；根项目与路径包
的 native 源都会重新编译。
