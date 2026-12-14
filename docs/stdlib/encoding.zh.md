## encoding

hex、base64 与 UTF-8 编解码。编码器不会失败，直接返回结果；解码器返回
`Ok(...) | Err(Str)`，出错时消息带非法输入的偏移量。

```vela
import std.encoding

print(encoding.hex_encode(b"hi"))        # 6869
print(encoding.base64_encode(b"hi"))     # aGk=
print(Str(encoding.utf8_encode("中文"))) # b"\xe4\xb8\xad\xe6\x96\x87"
```

### hex_encode(b: Bytes) -> Str
小写十六进制文本（每字节两位）。

### hex_decode(s: Str) -> Result(Bytes)
解码十六进制文本；长度是奇数或出现非十六进制字符时给 `Err`，消息带偏移量。

### base64_encode(b: Bytes) -> Str
标准 base64，带 `=` 补齐。

### base64_decode(s: Str) -> Result(Bytes)
解码 base64；非法字符或非法补齐给 `Err`，消息带偏移量。

### utf8_encode(s: Str) -> Bytes
字符串的 UTF-8 字节（不会失败）。

### utf8_decode(b: Bytes) -> Result(Str)
严格 UTF-8 解码；非法字节序列给 `Err`，消息带偏移量。

```vela
import std.encoding

raw = encoding.hex_decode("6869")
match raw
  Ok(b) => print(Str(encoding.utf8_decode(b)))
  Err(e) => print(e)
```
