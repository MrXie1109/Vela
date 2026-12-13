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

18.8.1 `vela env` 打印生效的设置；`vela env -w KEY=VALUE` 写入；`vela env -u KEY`
删除。设置持久化在 `~/.vela/env.json`。

18.8.2 第一次需要它们的命令会创建：

```
~/.vela/
  env.json
  mirror.json
  cache/git/<host>/<owner>/<repo>/<commit>/
  build/<host>/<owner>/<repo>/<commit>/<platform>/libvela_<name>.{so,dll,dylib}
  bin/
```

18.8.3 可识别的键：

| 键 | 默认值 | 含义 |
| --- | --- | --- |
| `VELA_HOME` | `~/.vela` | 以下所有目录的根 |
| `VELA_CACHE` | `$VELA_HOME/cache` | 已拉取的 git 树 |
| `VELA_BUILD` | `$VELA_HOME/build` | 编译出的本地产物 |
| `VELA_MODULES` | `<项目>/vela_modules` | 已安装的包（相对项目） |
| `VELA_CC` | `cc` / `gcc` | C 编译器 |
| `VELA_OFFLINE` | `0` | 为 `1` 时不尝试任何网络访问 |
| `VELA_MIRROR` | 未设置 | 首选 git 镜像端点，见 §9 |

18.8.4 `VELA_MODULES` 的写入按项目，其余按用户。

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
vela --version                       打印版本
```

18.11.1 `--explain` 与 `--no-cache` 仍可从任意位置出现。

18.11.2 首个匹配子命令名的参数即子命令；同名的文件要显式写路径
（`vela ./init.vela`）。

18.11.3 用法错误走 stderr，退出码 `2`。运行期失败（网络、求解冲突、校验）走常规
诊断路径，退出码 `1`。成功 `0`。

18.11.4 包管理子命令不向脚本转发参数。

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
