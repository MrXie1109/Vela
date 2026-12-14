## process

执行外部命令并捕获退出状态、标准输出和标准错误。C 侧（`src/ext/process.c`）
把 `argv` 直接交给 Windows 的 `CreateProcessW` 或 POSIX 的 `fork`/`execvp`，
用管道捕获 stdout/stderr；`run` 不经过 shell。输出按 UTF-8 字节原样交回（不转换
本地代码页）；Windows 上 `cmd` 的换行通常是 CRLF，需要时自行 trim。

退出状态是进程退出码（POSIX 被信号杀死时给 `128 + 信号号`）。`cwd == ""` 继承
当前目录；`env` 的键值覆盖/追加在继承的环境上；`timeout_ms <= 0` 表示不限时，
超时会杀掉子进程并返回 `Err("timeout after N ms")`。

```vela
import std.process
import std.os

argv =
  if os.platform() == "windows" then ["cmd", "/C", "echo hi"]
  else ["echo", "hi"]

match process.run(argv, timeout_ms = 5000)
  Ok(r) =>
    print(Str(r.status))          # 0
    print(r.stdout)               # hi（带换行）
  Err(e) => print(e)
```

### ProcessResult
record `( status: Int, stdout: Str, stderr: Str )`。

### run(argv: List(Str), cwd: Str = "", env: Map(Str, Str) = {}, timeout_ms: Int = 0) -> Result(ProcessResult)
直接执行 `argv`（不经过 shell）并捕获输出。

### run_argv(argv: List(Str), cwd: Str = "", env: Map(Str, Str) = {}, timeout_ms: Int = 0) -> Result(ProcessResult)
`run` 的别名。

### shell(command: Str, cwd: Str = "", env: Map(Str, Str) = {}, timeout_ms: Int = 0) -> Result(ProcessResult)
经系统 shell 执行一行命令（Windows 走 `cmd /C`，其他平台走 `/bin/sh -c`）。

### run_raw(argv: List(Str), cwd: Str, env: Map(Str, Str), timeout_ms: Int) -> Result(Any)
底层入口，返回包装成 `ProcessResult` 之前的原始 `(status, stdout, stderr)` 元组。

### ProcessResult 方法

#### r.success() -> (ProcessResult, Bool)
`status == 0` 时为真。

#### r.check() -> (ProcessResult, Result(ProcessResult))
`status == 0` 给 `Ok(r)`，否则给 `Err("process failed with exit code N")`。

### 模块函数

#### is_success(r: ProcessResult) -> Bool
命令是否成功（`status == 0`）。

#### require_ok(r: ProcessResult) -> Result(ProcessResult)
成功给 `Ok(r)`，否则给带退出码消息的 `Err`。

```vela
import std.process

match process.shell("echo hi")
  Ok(r) =>
    if process.is_success(r) then print(r.stdout)
  Err(e) => print(e)
```
