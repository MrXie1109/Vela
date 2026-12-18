## os

<!-- 由 tools/gen_stdlib_docs.py 从 lib/std/os.vela 的形式化注释自动生成，请勿手改。 -->

## 函数

### args() -> List(Str)

返回运行时保存的脚本参数快照。

**返回值**

`List(Str)`：传给脚本的参数列表，不含程序名与脚本名。

### env(name: Str) -> Ok(Str) | Err(Str)

读取当前进程的环境变量。

**参数**

- `name` `Str`：环境变量名，不能为空串。

**返回值**

`Ok(Str) | Err(Str)`：变量存在时为 Ok(值)，空名称或未设置时为 Err(Str)。

### set_env(name: Str, value: Str) -> Ok(Nil) | Err(Str)

设置当前进程的环境变量，已有同名变量会被覆盖。

**参数**

- `name` `Str`：环境变量名，不能为空串。
- `value` `Str`：要设置的值；Windows 下空串会删除该变量，POSIX 下保留为空串值。

**返回值**

`Ok(Nil) | Err(Str)`：设置成功为 Ok(Nil)，名称为空或系统调用失败为 Err(Str)。

### platform() -> Str

获取当前操作系统平台标识。

**返回值**

`Str`：编译目标为 Windows 时是 `windows`，macOS 时是 `macos`，其他平台是 `linux`。

### hostname() -> Ok(Str) | Err(Str)

获取本机主机名。

**返回值**

`Ok(Str) | Err(Str)`：成功为 Ok(主机名)，系统调用失败为 Err(Str)。

### pid() -> Int

获取当前进程标识符。

**返回值**

`Int`：当前进程的操作系统 PID。

### cwd() -> Str

获取当前进程的工作目录。

**返回值**

`Str`：成功为当前工作目录且分隔符统一为 `/`（获取失败时底层返回 Err(Str)，与声明类型不符）。

### chdir(path: Str) -> Ok(Nil) | Err(Str)

切换当前进程的工作目录。

**参数**

- `path` `Str`：新的工作目录路径，不能为空串。

**返回值**

`Ok(Nil) | Err(Str)`：切换成功为 Ok(Nil)，路径为空或切换失败为 Err(Str)。

### system(cmd: Str) -> Ok(Int) | Err(Str)

刷新已有输出后经系统 shell 同步执行命令并返回退出码。

**参数**

- `cmd` `Str`：要执行的命令行，不能为空；Windows 经 `cmd /c`，其他平台经 C `system`。

**返回值**

`Ok(Int) | Err(Str)`：命令执行后为 Ok(退出码)（POSIX 信号终止为 128 加信号号）；空命令、内存不足或启动失败为 Err(Str)。

## 值

### exit

立即终止当前进程的函数值，退出前会排空有界输出队列并刷新标准流。
