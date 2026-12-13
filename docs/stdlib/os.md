## os

```console
vela> import std.os
vela> print(Str(os.args()))
[]
```

### env(name: Str) -> Ok(Str) | Err(Str)
Reads an environment variable.

    os.env("PATH")                                  # Ok("C:\\Windows;C:\\Program Files;…")

### set_env(name: Str, value: Str) -> Ok(Nil) | Err(Str)
Writes an environment variable.

    os.set_env("X", "1")                            # Ok(Nil)

### exit(code: Int) -> Nil
Exits immediately.

    os.exit(1)

### platform() -> Str
`"windows"`, `"linux"` or `"macos"`.

    os.platform()                                   # "windows"

### hostname() -> Ok(Str) | Err(Str)
Machine name.

    os.hostname()                                   # Ok("build-01")

### pid() -> Int
Current process id.

    os.pid()

### cwd() -> Str
Current working directory.

    os.cwd()                                        # "C:\\work"

### chdir(path: Str) -> Ok(Nil) | Err(Str)
Changes the working directory.

    os.chdir("..")                                  # Ok(Nil)

---
