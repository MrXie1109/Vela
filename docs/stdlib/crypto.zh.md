## crypto

<!-- 由 tools/gen_stdlib_docs.py 从 lib/std/crypto.vela 的形式化注释自动生成，请勿手改。 -->

## 函数

### sha512

#### sha512(s: Str) -> Str

计算字符串字节的 SHA-512 摘要。

**参数**

- `s` `Str`：输入字符串，按 UTF-8 字节计算

**返回值**

`Str`：128 个小写十六进制字符组成的摘要

#### sha512(b: Bytes) -> Str

计算字节串的 SHA-512 摘要。

**参数**

- `b` `Bytes`：输入字节串

**返回值**

`Str`：128 个小写十六进制字符组成的摘要

### hmac_sha256

#### hmac_sha256(key: Str, msg: Str) -> Str

计算字符串的 HMAC-SHA256（RFC 2104）。

**参数**

- `key` `Str`：密钥，按字节使用
- `msg` `Str`：消息，按字节使用

**返回值**

`Str`：64 个小写十六进制字符组成的认证码

#### hmac_sha256(key: Bytes, msg: Bytes) -> Str

计算字节串的 HMAC-SHA256（RFC 2104）。

**参数**

- `key` `Bytes`：密钥字节串
- `msg` `Bytes`：消息字节串

**返回值**

`Str`：64 个小写十六进制字符组成的认证码

### constant_time_eq

#### constant_time_eq(a: Str, b: Str) -> Bool

以恒定时间比较两个字符串的字节内容是否相等。

**参数**

- `a` `Str`：第一个字符串
- `b` `Str`：第二个字符串

**返回值**

`Bool`：内容相等为 true；长度不同直接为 false，长度相同时比较耗时不随首个差异位置变化

#### constant_time_eq(a: Bytes, b: Bytes) -> Bool

以恒定时间比较两个字节串是否相等。

**参数**

- `a` `Bytes`：第一个字节串
- `b` `Bytes`：第二个字节串

**返回值**

`Bool`：内容相等为 true；长度不同直接为 false，长度相同时比较耗时不随首个差异位置变化

### random_bytes(n: Int) -> Result(Bytes)

从操作系统安全随机源生成指定长度的随机字节。

**参数**

- `n` `Int`：字节数，须为 0 到 67108864（64 MiB）之间的整数

**返回值**

`Result(Bytes)`：成功为 Ok(n 个随机字节，n == 0 时为空串)；n 为负、超过 64 MiB 上限、内存不足或随机源失败时为 Err
