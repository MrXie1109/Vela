## crypto

摘要、HMAC、恒定时间比较与安全随机。实现在 `src/ext/crypto.c`（自包含的
SHA-512 / SHA-256 / HMAC-SHA256，不依赖外部密码库）；`random_bytes` 走宿主的
安全随机源（Windows 用 `BCryptGenRandom`，其他平台读 `/dev/urandom`）。

约定：

- `sha512` / `hmac_sha256` 返回小写十六进制 `Str`，都收 `Str` 或 `Bytes`，按字节
  算，不看码点。
- `constant_time_eq` 对 `Str` 或 `Bytes` 做恒定时间比较；长度不同直接 `false`。
- `random_bytes(n)` 返回 `Result(Bytes)`；`n` 非法、内存不足、随机源失败都是 `Err`。

```vela
import std.crypto

digest = crypto.sha512("abc")
print(Str(length(digest)))                    # 128 个十六进制字符
print(Str(crypto.constant_time_eq(b"abc", b"abc")))  # true
print(crypto.hmac_sha256("key", "message"))
```

### sha512(s: Str) -> Str
SHA-512 摘要，小写十六进制（128 个字符）。另有重载 `sha512(b: Bytes) -> Str`。

### hmac_sha256(key: Str, msg: Str) -> Str
HMAC-SHA256（RFC 2104），小写十六进制（64 个字符）。超过块长度的 key 会先哈希。
另有 `Bytes` 版本：`hmac_sha256(key: Bytes, msg: Bytes) -> Str`。

### constant_time_eq(a: Str, b: Str) -> Bool
面向密钥的恒定时间比较；内容相等给 `true`。另有重载
`constant_time_eq(a: Bytes, b: Bytes) -> Bool`。

### random_bytes(n: Int) -> Result(Bytes)
`n` 个密码学安全随机字节。`n < 0`（或分配 / 随机源失败）给 `Err`；`n == 0`
给 `Ok(b"")`。

```vela
import std.crypto

match crypto.random_bytes(16)
  Ok(b) => print(Str(length(b)))              # 16
  Err(e) => print(e)
```
