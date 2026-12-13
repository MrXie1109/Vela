## io

```vela
import std.io
```

Standard streams. Reads block until input arrives.

Chinese version: [io.zh.md](io.zh.md)

### read_line() -> Ok(Str) | Err(Str)
Reads one line without the ending. At EOF it gives `Err("eof")`.

    io.read_line()

### prompt(msg: Str) -> Ok(Str) | Err(Str)
Writes the prompt, then reads one line.

    io.prompt("name? ")

### read_all() -> Ok(Str) | Err(Str)
Reads up to EOF.

    io.read_all()

### write(s: Str) -> Nil
Writes to standard output without a newline.

    io.write("x")

### write_err(s: Str) -> Nil
Writes to standard error.

    io.write_err("oops")

### flush() -> Nil
Flushes the buffer.

    io.flush()

---
