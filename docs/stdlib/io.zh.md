## io

```vela
import std.io
```

标准流。读会阻塞到有输入为止。

英文版：[io.md](io.md)

### read_line() -> Ok(Str) | Err(Str)
读一行，去掉行尾。EOF 给 `Err("eof")`。

    io.read_line()

### prompt(msg: Str) -> Ok(Str) | Err(Str)
打印提示符再读一行。

    io.prompt("name? ")

### read_all() -> Ok(Str) | Err(Str)
读到 EOF。

    io.read_all()

### write(s: Str) -> Nil
写到标准输出，不换行。

    io.write("x")

### write_err(s: Str) -> Nil
写到标准错误。

    io.write_err("oops")

### flush() -> Nil
把缓冲刷出去。

    io.flush()

---
