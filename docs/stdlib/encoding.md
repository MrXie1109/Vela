## encoding

<!-- 由 tools/gen_stdlib_docs.py 从 lib/std/encoding.vela 的形式化注释自动生成，请勿手改。 -->

## 函数

### hex_encode(b: Bytes) -> Str

将字节序列编码为小写十六进制字符串。

**参数**

- `b` `Bytes`：要编码的字节。

**返回值**

`Str`：每个字节对应两个小写十六进制字符，无分隔符，长度为字节数的两倍。

### hex_decode(s: Str) -> Ok(Bytes) | Err(Str)

将十六进制字符串解码为字节序列。

**参数**

- `s` `Str`：十六进制文本，数字字符可大写或小写，长度须为偶数。

**返回值**

`Ok(Bytes) | Err(Str)`：合法时为 Ok(每两个字符解码出的一个字节)；长度为奇数或含非十六进制字符时为 Err。

### base64_encode(b: Bytes) -> Str

将字节序列编码为标准 Base64 字符串。

**参数**

- `b` `Bytes`：要编码的字节。

**返回值**

`Str`：使用 A-Z、a-z、0-9、+、/ 字母表并在末尾补 "=" 的标准 Base64 文本，无换行。

### base64_decode(s: Str) -> Ok(Bytes) | Err(Str)

将标准 Base64 文本解码为字节序列。

**参数**

- `s` `Str`：要解码的文本，须使用标准 Base64 字母表且长度为 4 的倍数。

**返回值**

`Ok(Bytes) | Err(Str)`：合法时为 Ok(解码出的字节)；长度不是 4 的倍数、含字母表外字符，"=" 出现在非末尾四字符组或该组前两位时为 Err。

### utf8_encode(s: Str) -> Bytes

将字符串的 UTF-8 字节表示复制为 Bytes。

**参数**

- `s` `Str`：输入字符串。

**返回值**

`Bytes`：与 s 的底层 UTF-8 字节完全相同的字节序列。

### utf8_decode(b: Bytes) -> Ok(Str) | Err(Str)

严格校验 UTF-8 字节并解码为字符串。

**参数**

- `b` `Bytes`：待解码的 UTF-8 字节序列。

**返回值**

`Ok(Str) | Err(Str)`：合法时为 Ok(对应字符串)；字节被截断、续字节错误、过长编码、代理区码点或超过 U+10FFFF 时为 Err。
