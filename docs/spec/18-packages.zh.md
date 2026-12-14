# 18 包管理

没有中心化注册表。一个包就是一个 git 仓库，仓库路径就是包的标识。版本信息
放在仓库自己身上，不放在别人维护的索引里。

---

## 18.1 术语

| 术语 | 含义 |
| --- | --- |
| **导入路径** | `host/owner/repo`，如 `github.com/acme/json`。同时是包的标识 |
| **仓库** | 根目录含 `vela.json` 的 git 仓库 |
| **包** | 仓库里的 Vela 源码，以及由它编出的本地产物 |
| **锁文件** | `vela.lock`，钉死每个已解析包的确切提交 |
| **环境** | `~/.vela` 下的用户级目录与设置 |

---

## 18.2 仓库即包

18.2.1 一个仓库**必须**恰好含一个包。

18.2.2 仓库根**必须**有 `vela.json`。没有它就不是包，安装时**必须**拒绝。

18.2.3 包由 `.vela` 源码构成，可选含 C 源码。**编译产物不许提交进仓库** ——
`.so`、`.dll`、`.dylib`、`.o`、`.a` 一律不许。含这些文件的仓库拒绝安装。

18.2.4 导入路径**必须**是去掉协议与 `.git` 后缀的仓库路径：`github.com/acme/json`。

---

## 18.3 `vela.json`

固定文件名、固定位置、JSON 对象、UTF-8、无注释（JSON 没有注释）。

```json
{
  "name": "github.com/acme/json",
  "version": "0.3.1",
  "entry": "src/json.vela",
  "description": "JSON parse and render",
  "dependencies": {
    "github.com/acme/util": { "tag": "^1.2.0" }
  },
  "native": {
    "sources": ["c/fast.c"],
    "include": ["c"],
    "defines": ["VELA_JSON_FAST=1"],
    "links": ["m"]
  }
}
```

| 字段 | 类型 | 必填 | 含义 |
| --- | --- | --- | --- |
| `name` | string | 是 | 导入路径。**必须**与仓库路径逐字符相等 |
| `version` | string | 是 | 语义化版本，见 §4 |
| `entry` | string | 是 | `import "<name>"` 加载的文件，相对仓库根 |
| `description` | string | 否 | 一行说明，`vela list` 会显示 |
| `dependencies` | object | 否 | 见 §5 |
| `native` | object | 否 | 见 §6 |

18.3.1 未知的顶层字段是错误。拼错的字段名不许被静默忽略。

18.3.2 `name` 严格校验：fork 之后仍沿用旧名字的仓库被拒绝，而不是默认接受它作为
另一个身份。发布 fork 必须改这个字段，这份摩擦是有意的。

18.3.3 `entry` **必须**解析到仓库内部。逃出包根是错误。

---

## 18.4 版本

18.4.1 `vela.json` 里的 `version` 是包版本的**唯一**权威。

18.4.2 tag 名字不带语义。匹配 `v*` 的 tag 仅被当作**索引**——一个值得读的提交，
仅此而已。不匹配 `v*` 的 tag 完全忽略。

18.4.3 一个包的候选集合是：所有 `v*` tag，加上默认分支 HEAD。对每个候选，实现
读取该提交处的 `vela.json`，从中取 `version`。

18.4.4 `version` **必须**形如 `MAJOR.MINOR.PATCH`，可带预发布后缀（`-rc1`）。
预发布版本不参与约束求解，除非某个依赖精确点名它。

18.4.5 tag 名与该提交处的 `vela.json` 不一致**不算**错误。JSON 胜出；tag 从来就
只是一个指针。

18.4.6 两个候选声明同一个 `version` 是错误：仓库自相矛盾，**必须**报出来，不许
挑一个了事。

---

## 18.5 依赖

18.5.1 形式：

```json
"dependencies": {
  "github.com/acme/util":  { "tag": "^1.2.0" },
  "github.com/acme/mathx": { "rev": "9b3f0c2d4e5f..." },
  "../local":              { "path": "../local" }
}
```

每个依赖在 `tag`、`rev`、`path` 中恰好写一个。

18.5.2 **传递依赖参与求解。** 每个被解析包的 `dependencies` 与根项目的依赖一起
收集、一起求解。包的依赖就是它声明的那些，没有独立的 dev-dependencies。

18.5.3 约束语法（`tag`）：

| 写法 | 含义 |
| --- | --- |
| `"1.2.0"` | `^1.2.0` —— 至少 1.2.0，低于 2.0.0 |
| `"^1.2.0"` | 至少 1.2.0，低于 2.0.0 |
| `"~1.2.0"` | 至少 1.2.0，低于 1.3.0 |
| `">=1.2.0"`、`">1.2.0"`、`"<2.0.0"`、`"<=2.0.0"` | 按字面 |
| `"=1.2.0"` | 恰好 1.2.0 |
| `"*"` | 任意版本 |
| `">=1.2.0 <2.0.0"` | 空格分隔为合取 |

18.5.4 `rev` 钉死提交，该包不参与版本求解。`path` 是本地目录，直接用、不拉取，
锁文件里不记 commit。

18.5.5 求解用**最小版本选择**：每个包取满足全部约束的最低版本，然后冻结。没有
回溯，没有优化目标——结果是锁文件与声明的函数，与求解顺序无关。

18.5.6 冲突**必须**带完整链条报出：谁要求了什么，一路回到根。「没有版本满足」
单独一句话不算合格诊断。

18.5.7 扁平解析：整个构建里一个导入路径只有一个版本。同一个包的多版本无法表达。
语言的 ADT 构造器是全局注册的（`70_dup_ctor`），两个版本会撞名而不是隔离。

---

## 18.6 本地代码

18.6.1 仓库放 C 源码和声明，绝不放二进制（§2.3）。

18.6.2 取得产物有两条路，按序尝试：

a) **release** —— 下载随仓库发布的预编译产物；
b) **sources** —— 本机编译。

两者可以同时声明；release 下载失败时回落到编译。

```json
"native": {
  "release": {
    "assets": {
      "windows-x64": { "url": "https://github.com/acme/json/releases/download/v0.3.1/json-windows-x64.dll" },
      "linux-x64":   { "url": "https://github.com/acme/json/releases/download/v0.3.1/libjson-linux-x64.so" }
    }
  },
  "sources": ["c/fast.c"],
  "include": ["c"],
  "defines": ["VELA_JSON_FAST=1"],
  "links": ["m"]
}
```

18.6.3 平台键为 `<os>-<arch>`：`windows-x64`、`linux-x64`、`linux-arm64`、
`darwin-arm64`、`darwin-x64`。

18.6.4 `release` 条目可带 `sha256`。带了就**必须**与下载内容一致，否则丢弃该
产物。没带也接受——`rev` 钉死之后 URL 已经不可变。

18.6.5 编译命令由 Vela 从结构化字段生成。`native` 段**不许**携带原始命令行或
任意编译参数；`install` 绝不执行包提供的文本。

18.6.6 产物存在用户缓存里，键为
`(导入路径, 提交, 平台, include/vela.h 的 hash)`。ABI 头文件一变，全部缓存
产物作废。

18.6.7 声明了 `native` 但没有可用的 `release` 条目、也没有可用的 C 编译器时，
安装失败并说明缺什么。纯 Vela 包不受影响。

---

## 18.7 包内的模块解析

18.7.1 `import "<host>/<path>"` 解析到 `vela_modules/<host>/<path>/<entry>`。

18.7.2 `import "./x"`、`import "../x"` 相对导入它的文件解析，**不许**逃出包根。
逃出是错误，不是警告。

18.7.3 本地产物用新前缀引用：

```vela
fast(x: Int) -> Int = extern "pkg:native" "vela_fast"
```

`pkg:<lib>` 解析到**当前**包的缓存产物。现有 `vela:` 前缀含义不变（可执行文件
同级目录），两者不重叠。

---

## 18.8 环境

18.8.1 `vela env [DIR]` 创建一个**虚拟环境**。默认目录是项目根的 `.vela-env/`
（不在项目里时是当前目录）。目录里的 `vela-env.json` 是标记文件；另有 `activate.sh` / `activate.bat` /
`activate.ps1` 三个激活脚本（把 `VELA_HOME` 指到这个目录，并记下原值）和
`deactivate.sh` / `deactivate.bat` / `deactivate.ps1` 三个退出脚本（还原）。

18.8.2 在环境目录之下运行 `vela` 时自动使用该环境：`VELA_HOME` 解析到环境目录，
它的 `env.json`、`cache/`、`build/` 都放在那里。环境只装缓存、编译产物和设置；
`vela install` 仍然把包装进项目的 `vela_modules/`（18.12）。删掉环境目录就清掉了
它的全部状态，项目本身不受影响。

18.8.3 解析顺序：`VELA_HOME` 环境变量，然后是从当前目录往上找到的最近的环境
（含 `vela-env.json` 的目录，或含它的 `.vela-env/` 子目录），最后是 `~/.vela`。

18.8.4 可识别的键：

| 键 | 默认值 | 含义 |
| --- | --- | --- |
| `VELA_HOME` | 当前环境，否则 `~/.vela` | 以下所有目录的根 |
| `VELA_CACHE` | `$VELA_HOME/cache` | 已拉取的 git 树 |
| `VELA_BUILD` | `$VELA_HOME/build` | 编译出的本地产物 |
| `VELA_MODULES` | `<项目>/vela_modules` | 已安装的包（相对项目） |
| `VELA_CC` | `cc` / `gcc` | C 编译器 |
| `VELA_OFFLINE` | `0` | 为 `1` 时不尝试任何网络访问 |
| `VELA_MIRROR` | 未设置 | 首选 git 镜像端点，见 §9 |

18.8.5 `vela env --show` 打印生效的设置。`vela env -w KEY=VALUE` 写入、
`vela env -u KEY` 删除一个设置：在环境里就写那个环境的 `env.json`，否则写
`~/.vela/env.json`。

18.8.6 环境之间互相独立：两个环境之间、环境与 `~/.vela` 之间不共享缓存、编译
产物或设置。

---

## 18.9 来源与镜像

18.9.1 导入路径只通过补协议映射为克隆地址：

```
github.com/acme/json  ->  https://github.com/acme/json.git
gitlab.com/x/y        ->  https://gitlab.com/x/y.git
```

没有哪个主机享有特权。已以 `.git` 结尾的路径原样使用。

18.9.2 镜像端点只改写主机前缀，不改路径：

```
vela env -w VELA_MIRROR=https://mirror.example.com/git
github.com/acme/json  ->  https://mirror.example.com/git/github.com/acme/json.git
```

18.9.3 `VELA_MIRROR` 未设置时，Vela 可以每天探测一次内置候选列表，把延迟最低的
端点写进 `~/.vela/mirror.json`，后续拉取用它。探测**不许**改变包的标识：
`name` 校验永远对照规范路径，不对照镜像路径。

18.9.4 镜像只服务拉取。元数据、求解与锁文件都由包自身的内容算出。

---

## 18.10 锁文件

`vela.lock`，与 `vela.json` 同级，进版本库。

```json
{
  "version": 1,
  "packages": [
    {
      "name": "github.com/acme/util",
      "version": "1.2.4",
      "source": "git+https://github.com/acme/util.git",
      "commit": "9b3f0c2d4e5f6071...",
      "deps": []
    }
  ]
}
```

18.10.1 `commit` 是完整 40 位 hash。git 自身校验对象完整性，不再另存校验和。

18.10.2 有锁文件时 `vela install` 严格按它装，**不许**重新求解。

18.10.3 锁文件与 `vela.json` 不一致（手工加了或删了依赖）是错误，要报出差异，
而不是静默重解。重新求解由 `vela update` 执行。

18.10.4 数组里的包按 `name` 排序且顺序稳定，文件 diff 才干净。

---

## 18.11 命令行

子命令是裸词，与现有 `lex` / `repl` / `help` 同级。

```
vela                                 交互式会话
vela <file.vela>                     跑一个文件
vela lex <file.vela>                 打印 token 流
vela check [FILE...] [--json]        只编译不执行，报告诊断
vela test [PATH...] [-k SUBSTR] [--list] [--json]
                                     跑测试（*_test.vela 里的 test_* 函数）
vela env [-w KEY=VALUE | -u KEY]     查看或修改环境
vela init [name]                     为新包写 vela.json
vela add <import-path>[@constraint]  加依赖、求解、拉取
vela remove <import-path>            移除依赖
vela install                         严格按 vela.lock 装
vela update [import-path...]         重新求解并重写锁
vela list                            已解析的包与版本
vela tree                            依赖树
vela vendor                          把依赖复制进 vela_modules/
vela verify                          按本文档检查包
vela why <import-path>                解释某个包被哪些约束、经由哪条链拉进来
vela outdated [--json]                列出远端比 vela.lock 更新的 git 包
vela doctor [--json] [--strict]       检查工具链、目录与 vela.lock
vela cache list|prune|verify [...]    查看、清理或校验缓存
vela doc [PATH...] [--json]           从源码导出签名与注释（文本或 --json 符号索引）
vela bench [PATH...] [-k SUBSTR] [--reps N] [--warmup N] [--json]
                                     给 *_bench.vela 里的 bench_* 函数计时
vela fmt [PATH...] [--check] [--json]
                                     空白卫生型格式化（--check 只报告）
vela --version                       打印版本
```

18.11.1 `--explain` 与 `--no-cache` 仍可从任意位置出现。

18.11.2 首个匹配子命令名的参数即子命令；同名的文件要显式写路径
（`vela ./init.vela`）。

18.11.3 用法错误走 stderr，退出码 `2`。运行期失败（网络、求解冲突、校验）走常规
诊断路径，退出码 `1`。成功 `0`。

18.11.4 包管理子命令不向脚本转发参数。

18.11.5 `vela check [FILE...] [--json]` 只做词法、语法、类型检查与编译：不执行程序、
不跑 `main`、不读写编译缓存。文件参数可以是文件或目录（目录递归收集其中的
`*.vela`）；不给文件时检查当前包 `vela.json` 的 `entry`，不在任何包内是用法错误。
被点名的文件过类型检查；导入闭包里的模块按加载器的实际检查程度走词法、语法与编译
（运行时加载器本来就只对主文件跑类型检查）。导入找不到、越出包根（18.7.2）、循环
导入都是诊断。有诊断退出 `1`，通过时标准输出一行
`ok: <文件数> file(s), <N> module(s) checked`（`<N>` 含主文件）。`--json` 时标准
输出只有一份 JSON 对象：

```json
{
  "ok": false,
  "files": 1,
  "modules": 1,
  "diagnostics": [
    {
      "file": "src/main.vela",
      "line": 4,
      "col": null,
      "severity": "error",
      "kind": "type",
      "message": "call to add: argument 1 expects Int, got Str"
    }
  ]
}
```

`kind` 取 `syntax` / `type` / `load`（模块找不到、越界、循环）/ `io`（读不了文件）。
`severity` 目前恒为 `error`。`col` 是保留字段：诊断目前只带行号，恒为 `null`。
`--json` 时诊断不写标准错误。`files` 是点名检查的文件数（目录展开后），`modules`
是连同导入闭包在内实际检查的文件数。

18.11.6 `vela test [PATH...] [-k SUBSTR] [--list] [--json]`：测试文件是名字以
`_test.vela` 结尾的文件。不给路径时在项目根（找不到 `vela.json` 时以当前目录为根）
的 `tests/` 下递归找；没有 `tests/` 就看根目录下一层的 `*_test.vela`。显式给文件
就测该文件（名字不限）；显式给目录就递归找目录里的 `*_test.vela`。

- 文件当模块加载：导入照跑、顶层定义按书写顺序绑定、**不跑 `main`**；顶层定义里
  名字以 `test_` 开头的**零参函数**是用例，按定义顺序执行。`test_*` 之外的定义不
  当用例，顶层裸表达式（fixture 的副作用）和正式运行一样会执行。
- 一条用例失败（`assert` 失败、`panic`、运行时错误）记成这条失败，后面的用例继续
  跑。带形参的 `test_*` 不算通过（报成失败，不调用）。
- 套件在加载阶段失败（语法、类型、导入错误）记成一条名为 `<load>` 的失败，其余
  套件继续。
- `-k SUBSTR` 只跑名字或套件路径含有该子串的用例。

退出码：全部通过 `0`；有失败、找不到测试文件、一条用例也没跑 `1`；用法错误 `2`。
人读输出在标准输出（`ok` / `FAIL` + 名字 + 耗时，结尾
`<N> test(s): <P> passed, <F> failed`），失败诊断在标准错误，格式和运行一个文件
时相同。`--json` 时标准输出只有一份 JSON 对象：

```json
{
  "ok": false,
  "passed": 1,
  "failed": 1,
  "tests": [
    {"suite": "tests/add_test.vela", "name": "test_add", "ok": true, "ms": 0.2},
    {"suite": "tests/add_test.vela", "name": "test_bad", "ok": false, "ms": 0.3,
     "error": {"file": "tests/add_test.vela", "line": 9, "col": null,
               "kind": "runtime", "message": "expected 3, got 2"}}
  ]
}
```

`error` 只在失败时出现，形状和 18.11.5 的 `diagnostics` 元素相同。`--json` 执行
用例期间，测试体写到标准输出的内容改道到标准错误，标准输出只留下 JSON。
`--list` 只列出找到的用例（`<文件>: <名字>`），不执行；`<文件>` 在当前目录之下时
写相对路径。`std.test`（`lib/std/test.vela`）提供断言助手 `eq` / `neq` /
`approx` / `is_true` / `is_false` / `fail`，失败一律走 `assert`。

18.11.7 `vela check` 与 `vela test` 不向脚本转发参数；`--explain`、`--no-cache` 仍
在任意位置被摘掉（对 `check` 没有作用）。

18.11.8 `vela why <import-path>` 重新求解一遍（走 install 同一套缓存与 `VELA_OFFLINE`），
打印选中版本与来源，再列出每条约束及其提出者（根清单写作 `<root>`；path 依赖记
目录、rev 依赖记提交号），最后给出一条从 `<root>` 出发、沿已求解的 `deps` 的最短
链，形状：

```
example.com/lib/y 1.0.0  (git+https://example.com/lib/y.git)
  ^1.0.0  (required by <root>)
  ^1.0.0  (required by example.com/lib/mid)
  chain: <root> -> example.com/lib/mid -> example.com/lib/y
```

包不在依赖图里退出 `1`（诊断带 `try vela list`），不在包内按运行期失败退出 `1`，
参数不对退出 `2`。不写锁、不动 `vela_modules/`。

18.11.9 `vela outdated [--json]` 对 `vela.lock` 里的每个 git 包问远端 tags（按各
tag 提交里的 `vela.json` 版本号，和求解时同一套），列出所有比锁里版本更新的最新
版本；path 依赖不参与。人读每行 `<name> <current> -> <latest>  (<source>)`，全部
最新时输出 `all up to date (<N> git package(s) checked)`；`--json` 输出
`{"checked": N, "outdated": [{"name", "current", "latest", "source"}]}`。只报告，
不重写锁：约束内的升级走 `vela update`，跨约束的升级要先把 `vela.json` 里的约束
改宽。退出码：成功 `0`（有没有可升级都是 0）、网络/git 失败 `1`、参数不对 `2`。

18.11.10 `vela doctor [--json] [--strict]` 检查：平台、`git` 在不在 PATH、C 编译器
（`VELA_CC`，默认 `cc`）能不能跑、`VELA_HOME` / `VELA_CACHE` / `VELA_BUILD` 能不能
建出来并写入；在包里时再报包名与版本、`vela.lock` 与 `vela.json` 的依赖名单是否
一致（不在包里就写一行说明）。每项一个状态：`ok` / `warn` / `fail`；`fail` 只留给
"基本功能坏了"（目录不可写、清单读不了），缺 git、缺 C 编译器、没有锁或锁过期是
`warn`。人读每项一行 `<ok|warn|FAIL> <name>: <detail>`，结尾
`<ok> ok, <warn> warn, <fail> fail`；`--json` 输出
`{"ok": bool, "checks": [{"name", "status", "detail"}]}`。有 `fail` 退出 `1`；
`--strict` 时有 `warn` 也退出 `1`。doctor 会创建标准目录（`VELA_HOME` 等），
不写项目文件。

18.11.11 `vela cache list|prune|verify [options]` 管理三类缓存：

| 类别 | 位置 | 内容 |
| --- | --- | --- |
| git 包缓存 | `<VELA_CACHE>/git` 下以 `.git` 结尾的目录（`host/owner/repo.git` 嵌套或 `local-xxxxxxxx.git` 平铺） | 远端仓库的本地镜像 |
| native 构建产物 | `<VELA_BUILD>/pkg` | 安装时编译/下载的产物，可重建 |
| 编译缓存 | 可执行文件旁边的 `cache/*.vbc` | 主文件与导入模块的字节码缓存 |

- `vela cache list [--json]`：三类各自的条目数（git 是仓库数，native 是顶层条目数，
  编译缓存是 `.vbc` 文件数）与字节数。`--json`：
  `{"git_cache": {"path","packages","bytes"}, "native_build": {"path","entries","bytes"},
  "compile_cache": {"path","entries","bytes"}}`。
- `vela cache prune [--dry-run] [--git] [--json]`：删掉（1）源文件已经不存在的编译
  缓存条目（路径按**当前目录**解析 —— 相对路径条目以编译时的 cwd 为准）和损坏条目，
  （2）全部 native 构建产物；`--git` 时才删 git 包缓存（删了下次 install 要重新
  fetch）。删不掉的条目（被占用等）不计数。`--dry-run` 只报告。`--json`：
  `{"dry_run", "pruned", "freed_bytes", "items": [{"kind","path","bytes"}]}`，其中
  `kind` 是 `compile` / `native` / `git`。
- `vela cache verify [--repair] [--json]`：编译缓存条目要过魔数、长度与 CRC 校验并
  能读出源文件路径；git 包缓存目录要有 `HEAD` 与 `objects`；native 产物文件要可读。
  有坏条目退出 `1`；`--repair` 删掉坏条目，全删干净时退出 `0`。`--json`：
  `{"ok", "checked", "repaired", "broken": [{"path","why"}]}`。

子命令缺省或未知、选项不认识，退出 `2`。这些命令都不修改 `vela.json`、`vela.lock`
或源码。

18.11.12 `vela doc [PATH...] [--json]` 从源码导出公开接口：只 lex + parse，不执行、
不加载导入。不给路径时以当前包根为范围（不在包里就是当前目录）；目录递归收集
`*.vela`，跳过 `vela_modules`、`.vela-env`、`build`、`.git`、`node_modules`。
每个模块的导出按 `export` 声明的顺序列出：

- `kind`：`fn`（函数定义）、`value`（非函数顶层定义）、`type`（类型定义）、
  `unknown`（`export` 了但文件里找不到定义）。
- 函数另有 `line`（定义所在行）、`params`（每项 `{"name","type","default"}`；
  `type` 是源码标注原样，没有标注是空串；`default` 表示该形参有默认值）、
  `vararg`（`*args` 的名字，没有是空串）、`kwarg`（`...kwargs` 的名字）、
  `returns`（返回类型标注，没有是空串）、`summary`（定义正上方紧邻的连续 `#`
  注释：去掉注释符和一个空格，多行用 `\n` 连接；与定义之间隔了空行就没有摘要）。

`--json` 在标准输出给一份对象：

```json
{
  "modules": [
    {"file": "src/main.vela", "module": "main",
     "exports": [
       {"name": "add", "kind": "fn", "line": 2,
        "params": [{"name": "a", "type": "Int", "default": false},
                   {"name": "b", "type": "Int", "default": true}],
        "vararg": "", "kwarg": "", "returns": "Int", "summary": "加上 b。"}
     ]}
  ],
  "errors": []
}
```

`module` 是文件名去掉扩展名；`file` 在标准输出里相对当前目录显示（不在其下时
原样）。语法读不了/打不开的文件进 `errors`（`{"file","kind","message"}`，`kind`
是 `syntax` 或 `io`），其余文件照常导出；有 `errors` 退出 `1`，全部成功退出
`0`，路径不存在或用法错误退出 `1` / `2`。不带 `--json` 时每个导出一行签名
（`name(a: T, b: T = ..., *args, ...kw) -> R`）加摘要首行，诊断走标准错误。

18.11.13 `vela bench [PATH...] [-k SUBSTR] [--reps N] [--warmup N] [--json]` 给基准
计时。约定与 `vela test` (18.11.6) 同构：基准文件是名字以 `_bench.vela` 结尾的文件；
不给路径时在项目根（包外为当前目录）的 `bench/` 下递归找，没有 `bench/` 就看根目录
下一层的 `*_bench.vela`；显式给文件就测该文件（名字不限），显式给目录就递归找目录
里的 `*_bench.vela`。文件当模块加载：导入照跑、顶层定义按书写顺序绑定、不跑 `main`；
顶层定义里名字以 `bench_` 开头的**零参函数**是基准，按定义顺序执行。

- 每个基准先不计时空跑 `--warmup` 次（默认 `3`），再计 `--reps` 次（默认 `30`）；
  两个选项都要求正整数，否则用法错误。一次迭代是通过字节码调用入口调用一次这个
  函数 —— 读数包含一次调用的固定开销，用单调时钟（`steady_clock`）计时，单位纳秒。
- 报告最小值 / 中位数 / 最大值。只有报告，没有阈值与基线对比（要对比就把 `--json`
  输出存起来自行比较）。
- 一条基准失败（`panic`、运行时错误）记成失败，后面的继续；`bench_*` 带形参算失败、
  不调用；套件加载失败记成一条名为 `<load>` 的失败。`-k SUBSTR` 只跑名字或套件路径
  含该子串的基准。

退出码：全部跑完 `0`；有套件加载失败、失败的基准、找不到基准文件、一条基准也没跑
`1`；用法错误 `2`。人读输出在标准输出：

```
bench/sum_bench.vela
  bench bench_sum: min 391000 ns  median 393000 ns  max 408000 ns  (5 reps)
2 benchmark(s): 2 ok, 0 failed
```

失败诊断在标准错误（格式同运行一个文件）。`--json` 时标准输出只有一份 JSON：

```json
{
  "ok": true,
  "reps": 5,
  "warmup": 2,
  "passed": 2,
  "failed": 0,
  "benches": [
    {"suite": "bench/sum_bench.vela", "name": "bench_sum", "ok": true,
     "reps": 5, "min_ns": 391000, "median_ns": 393000, "max_ns": 408000}
  ]
}
```

失败的条目 `ok` 为 `false`，没有计时字段，带 `error`（形状同 18.11.5 的
`diagnostics` 元素）。`--json` 执行期间基准函数自己写到标准输出的内容改道到标准
错误。

18.11.14 `vela fmt [PATH...] [--check] [--json]` 是**空白卫生型**格式化器（v1，保守
规则，只动空白）：

1. 去掉每行的行尾空白（空格 / 制表符）。换行风格跟随文件原有：第一处换行是 CRLF
   就输出 CRLF，否则 LF —— 不跨平台转换。
2. 缩进（行首空白）原样保留，几个空格或制表符都不动。
3. 行内、字符串与注释之外的连续空白（空格 / 制表符）压成一个空格；紧挨 `#` 注释
   之前的那段空白原样保留（行内注释的列对齐不动）。字符串（`"..."`、`b"..."`）
   内容原样（含转义）；`#` 之后的注释原文照抄。
4. 含 f-string 的行不做第 3 条（其余照做）：插值的 `{}` 里可以再嵌引号，逐行扫描
   器不猜这种嵌套，整行行内空白原样保留。
5. 连续空行压成一行；文件开头与结尾的空行去掉。
6. 非空文件以且仅以一个换行结尾；空文件或只有空白的文件归一成空文件。

不增删任何 token：不在运算符/逗号两侧加空格，不拆行或并行，不重排 import/export，
不碰注释文字（行尾空白除外）。因此格式化前后程序的词法单元序列（种类与文本）相同。
规则是幂等的：格式化过的文件再跑一遍不产生变化。

没有路径时默认范围是当前包根（包外为当前目录）递归 `*.vela`，跳过 `vela_modules`、
`.vela-env`、`build`、`.git`、`node_modules`；显式给文件就只处理该文件，显式给目录
就递归处理目录里的 `*.vela`。默认就地改写，每个改了的文件打 `formatted <path>`，
结尾 `<N> file(s) checked, <M> reformatted`。`--check` 不写文件，需要改的打
`would reformat <path>`；有文件需要改退出 `1`，全部已符合退出 `0` 并打
`ok: <N> file(s) already formatted`。`--json` 只改变输出形态（不改变写不写文件）：

```json
{"files": 3, "changed": 1, "changed_files": ["src/main.vela"]}
```

退出码：成功 `0`（`--check` 时表示没有文件需要改）；读/写失败或 `--check` 有文件
需要改 `1`；路径不存在、用法错误 `2`。格式化不做语义检查，也不保证格式化后的代码
能通过类型检查（那是 `vela check` 的事）。

---

## 18.12 安装布局

```
<project>/
  vela.json
  vela.lock
  vela_modules/
    github.com/acme/json/
    github.com/acme/util/
```

18.12.1 扁平，一个导入路径一个目录，一个导入路径一个版本。

18.12.2 `vela_modules/` 是生成物，应当被版本控制忽略；确实需要提交时用
`vela vendor`。

---

## 18.13 已知边界

| 边界 | 后果 | 为什么接受 |
| --- | --- | --- |
| 仓库被删除或转为私有 | 新机器装不上；已有缓存仍可用 | 没有注册表的固有代价 |
| 私有仓库 | 依赖用户自己的 git 凭据 | 不自建认证体系 |
| 仓库改名 | `name` 不再匹配，拒绝安装 | 正是值得拦下的情况 |
| 不支持 monorepo 子包 | 一个仓库一个包 | 根目录唯一 manifest，规则简单 |
| JSON 没有注释 | 字段语义只在本文件里 | 与「没有工具链」一致 |
