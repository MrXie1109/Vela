## io

<!-- 由 tools/gen_stdlib_docs.py 从 lib/std/io.vela 的形式化注释自动生成，请勿手改。 -->

## 函数

### read_line() -> Ok(Str) | Err(Str)

从标准输入读取一行，去掉行尾换行并剔除回车符。

**返回值**

`Ok(Str) | Err(Str)`：读到至少一个已保存的字符或换行时为 Ok(该行文本，不含 "\n" 和 "\r")；未读到内容即到 EOF 时为 Err("eof")。

### read_all() -> Ok(Str) | Err(Str)

从标准输入读取直到 EOF 的全部剩余内容。

**返回值**

`Ok(Str) | Err(Str)`：读到非空内容时为 Ok(原样文本，含原有换行)；空输入或未读即到 EOF 时为 Err("eof")；读错误时为 Err("read failed")。

### prompt(msg: Str) -> Ok(Str) | Err(Str)

先输出提示文本，再从标准输入读取一行。

**参数**

- `msg` `Str`：提示文本，经 print 输出并换行。

**返回值**

`Ok(Str) | Err(Str)`：与随后 read_line 的结果相同：Ok(读到的行) 或 EOF 时的 Err("eof")。

### write(s: Str) -> Nil

将字符串原样写入标准输出 stdout。

**参数**

- `s` `Str`：要写出的文本。

**返回值**

`Nil`：不追加换行，也不显式刷新缓冲；写出失败触发运行时诊断。

### write_err(s: Str) -> Nil

将字符串原样写入标准错误流 stderr。

**参数**

- `s` `Str`：要写出的文本。

**返回值**

`Nil`：不追加换行，也不显式调用 fflush；写出失败触发运行时诊断。

### flush() -> Nil

刷新标准输出和标准错误流的缓冲。

**返回值**

`Nil`：调用 fflush(stdout) 与 fflush(stderr) 后返回 Nil。
