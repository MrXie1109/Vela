## process

<!-- 由 tools/gen_stdlib_docs.py 从 lib/std/process.vela 的形式化注释自动生成，请勿手改。 -->

## 类型

### ProcessResult

外部命令的执行结果。

## 函数

### run(argv: List(Str), cwd: Str = ..., env: Map(Str, Str) = ..., timeout_ms: Int = ...) -> Result(ProcessResult)

直接执行 argv 指定程序并捕获退出码、标准输出与标准错误。

**参数**

- `argv` `List(Str)`：非空的参数数组，首项为可执行文件，不经过 shell。
- `cwd` `Str`：子进程工作目录；空串（默认）继承当前目录。
- `env` `Map(Str, Str)`：覆盖或追加到继承环境的变量，默认空映射。
- `timeout_ms` `Int`：超时毫秒数；不大于 0（默认）表示不限时。

**返回值**

`Result(ProcessResult)`：命令结束时为 Ok(ProcessResult)；参数无效、创建进程或管道失败、超时为 Err(Str)；POSIX 下子进程 exec/chdir 失败仍为 Ok 且 status 为 127。

### run_argv(argv: List(Str), cwd: Str = ..., env: Map(Str, Str) = ..., timeout_ms: Int = ...) -> Result(ProcessResult)

直接执行 argv 指定程序，是 run 的同义入口。

**参数**

- `argv` `List(Str)`：非空的参数数组，首项为可执行文件，不经过 shell。
- `cwd` `Str`：子进程工作目录；空串（默认）继承当前目录。
- `env` `Map(Str, Str)`：覆盖或追加到继承环境的变量，默认空映射。
- `timeout_ms` `Int`：超时毫秒数；不大于 0（默认）表示不限时。

**返回值**

`Result(ProcessResult)`：命令结束时为 Ok(ProcessResult)；参数无效、创建进程或管道失败、超时为 Err(Str)；POSIX 下子进程 exec/chdir 失败仍为 Ok 且 status 为 127。

### shell(command: Str, cwd: Str = ..., env: Map(Str, Str) = ..., timeout_ms: Int = ...) -> Result(ProcessResult)

经系统 shell 执行一行命令并捕获退出码与两路输出。

**参数**

- `command` `Str`：交给 shell 执行的命令行；Windows 经 `cmd /C`，其他平台经 `/bin/sh -c`。
- `cwd` `Str`：子进程工作目录；空串（默认）继承当前目录。
- `env` `Map(Str, Str)`：覆盖或追加到继承环境的变量，默认空映射。
- `timeout_ms` `Int`：超时毫秒数；不大于 0（默认）表示不限时。

**返回值**

`Result(ProcessResult)`：命令结束时为 Ok(ProcessResult)；参数无效、创建进程或管道失败、超时为 Err(Str)；POSIX 下子进程 exec/chdir 失败仍为 Ok 且 status 为 127。

### run_raw(argv: List(Str), cwd: Str, env: Map(Str, Str), timeout_ms: Int) -> Result(Any)

直接调用底层进程接口并返回未包装的执行结果。

**参数**

- `argv` `List(Str)`：非空的参数数组，首项为可执行文件，不经过 shell。
- `cwd` `Str`：子进程工作目录；空串表示继承当前目录。
- `env` `Map(Str, Str)`：覆盖或追加到继承环境上的变量。
- `timeout_ms` `Int`：超时毫秒数；不大于 0 表示不限时，超时会终止直接子进程。

**返回值**

`Result(Any)`：Ok 为含 status、stdout、stderr 字段的原始 record；参数无效、创建进程或管道失败、超时为 Err(Str)；POSIX 下 fork 后 exec/chdir 失败仍为 Ok 且 status 为 127。

### success(this: ProcessResult) -> (ProcessResult, Bool)

判断进程结果是否成功。

**参数**

- `this` `ProcessResult`：要判断的执行结果。

**返回值**

`(ProcessResult, Bool)`：原结果，以及 status == 0 的判断值。

### check(this: ProcessResult) -> (ProcessResult, Result(ProcessResult))

把退出码为零的进程结果包装为 Ok，否则包装为带退出码消息的 Err。

**参数**

- `this` `ProcessResult`：要检查的执行结果。

**返回值**

`(ProcessResult, Result(ProcessResult))`：原结果，以及成功时的 Ok(this) 或失败时的 Err(Str)；失败消息为 `process failed with exit code N`。

### is_success(r: ProcessResult) -> Bool

以模块函数形式判断进程是否以退出码 0 结束。

**参数**

- `r` `ProcessResult`：要判断的执行结果。

**返回值**

`Bool`：status == 0 时为 true，否则为 false。

### require_ok(r: ProcessResult) -> Result(ProcessResult)

要求进程成功结束，以 Result 形式返回原结果或失败消息。

**参数**

- `r` `ProcessResult`：要检查的执行结果。

**返回值**

`Result(ProcessResult)`：status == 0 时为 Ok(r)，否则为 Err(Str)（消息含非零退出码）。
