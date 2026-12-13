## os

```console
vela> import std.os
vela> print(Str(os.args()))
[]
```

### env(name: Str) -> Ok(Str) | Err(Str)
读环境变量。

    os.env("PATH")                                  # Ok("C:\\Windows;C:\\Program Files;…")

### set_env(name: Str, value: Str) -> Ok(Nil) | Err(Str)
写环境变量。

    os.set_env("X", "1")                            # Ok(Nil)

### exit(code: Int) -> Nil
立刻退出。

    os.exit(1)

### platform() -> Str
`"windows"` / `"linux"` / `"macos"`。

    os.platform()                                   # "windows"

### hostname() -> Ok(Str) | Err(Str)
机器名。

    os.hostname()                                   # Ok("build-01")

### pid() -> Int
当前进程 id。

    os.pid()

### cwd() -> Str
当前工作目录。

    os.cwd()                                        # "C:\\work"

### chdir(path: Str) -> Ok(Nil) | Err(Str)
换工作目录。

    os.chdir("..")                                  # Ok(Nil)

---
