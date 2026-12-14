## crypto

Digests, HMAC, constant-time comparison and secure random bytes. The
implementation lives in `src/ext/crypto.c` (self-contained SHA-512 / SHA-256 /
HMAC-SHA256, no external crypto library); `random_bytes` uses the host secure
source (`BCryptGenRandom` on Windows, `/dev/urandom` elsewhere).

Conventions:

- `sha512` and `hmac_sha256` return lowercase hex `Str`; both accept `Str` or
  `Bytes` and hash the bytes, not code points.
- `constant_time_eq` compares `Str` or `Bytes` in constant time; different
  lengths give `false` immediately.
- `random_bytes(n)` returns `Result(Bytes)`; invalid `n`, allocation failure or
  a failing random source give `Err`.

```vela
import std.crypto

digest = crypto.sha512("abc")
print(Str(length(digest)))                    # 128 hex digits
print(Str(crypto.constant_time_eq(b"abc", b"abc")))  # true
print(crypto.hmac_sha256("key", "message"))
```

### sha512(s: Str) -> Str
SHA-512 digest as lowercase hex (128 characters). Also overloaded as
`sha512(b: Bytes) -> Str`.

### hmac_sha256(key: Str, msg: Str) -> Str
HMAC-SHA256 (RFC 2104) as lowercase hex (64 characters). Keys longer than the
block size are hashed first. Also overloaded for `Bytes` key and message:
`hmac_sha256(key: Bytes, msg: Bytes) -> Str`.

### constant_time_eq(a: Str, b: Str) -> Bool
Constant-time equality for secrets; equal content gives `true`. Also overloaded
as `constant_time_eq(a: Bytes, b: Bytes) -> Bool`.

### random_bytes(n: Int) -> Result(Bytes)
`n` cryptographically secure random bytes. `n < 0` (or an allocation / source
failure) gives `Err`; `n == 0` gives `Ok(b"")`.

```vela
import std.crypto

match crypto.random_bytes(16)
  Ok(b) => print(Str(length(b)))              # 16
  Err(e) => print(e)
```
