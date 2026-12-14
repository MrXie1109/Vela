## process

Run external commands and capture their exit status, stdout and stderr. The C
side (`src/ext/process.c`) hands `argv` directly to `CreateProcessW` on Windows
or `fork`/`execvp` on POSIX and captures stdout/stderr through pipes; `run`
does not go through a shell. Output is returned as raw UTF-8 bytes (not
transcoded to the local code page); on Windows `cmd` newlines are usually CRLF,
so trim if needed.

Exit status: the process exit code (POSIX signal death becomes
`128 + signal`). `cwd == ""` inherits the current directory; `env` entries
override/append to the inherited environment; `timeout_ms <= 0` means no limit,
and exceeding the budget kills the child and returns `Err("timeout after N ms")`.

```vela
import std.process
import std.os

argv =
  if os.platform() == "windows" then ["cmd", "/C", "echo hi"]
  else ["echo", "hi"]

match process.run(argv, timeout_ms = 5000)
  Ok(r) =>
    print(Str(r.status))          # 0
    print(r.stdout)               # hi (plus newline)
  Err(e) => print(e)
```

### ProcessResult
Record `( status: Int, stdout: Str, stderr: Str )`.

### run(argv: List(Str), cwd: Str = "", env: Map(Str, Str) = {}, timeout_ms: Int = 0) -> Result(ProcessResult)
Runs `argv` directly without a shell and captures its output.

### run_argv(argv: List(Str), cwd: Str = "", env: Map(Str, Str) = {}, timeout_ms: Int = 0) -> Result(ProcessResult)
Alias for `run`.

### shell(command: Str, cwd: Str = "", env: Map(Str, Str) = {}, timeout_ms: Int = 0) -> Result(ProcessResult)
Runs one command line through the system shell (`cmd /C` on Windows,
`/bin/sh -c` elsewhere).

### run_raw(argv: List(Str), cwd: Str, env: Map(Str, Str), timeout_ms: Int) -> Result(Any)
Low-level entry returning the raw `(status, stdout, stderr)` tuple before it is
wrapped in `ProcessResult`.

### ProcessResult methods

#### r.success() -> (ProcessResult, Bool)
Whether `status == 0`.

#### r.check() -> (ProcessResult, Result(ProcessResult))
`Ok(r)` when `status == 0`, otherwise `Err("process failed with exit code N")`.

### Module functions

#### is_success(r: ProcessResult) -> Bool
Whether the command succeeded (`status == 0`).

#### require_ok(r: ProcessResult) -> Result(ProcessResult)
`Ok(r)` on success, otherwise `Err` with the exit code message.

```vela
import std.process

match process.shell("echo hi")
  Ok(r) =>
    if process.is_success(r) then print(r.stdout)
  Err(e) => print(e)
```
