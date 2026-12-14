## encoding

Hex, base64 and UTF-8 encoding/decoding. Encoders cannot fail and return their
result directly; decoders return `Ok(...) | Err(Str)` and report the offset of
invalid input.

```vela
import std.encoding

print(encoding.hex_encode(b"hi"))        # 6869
print(encoding.base64_encode(b"hi"))     # aGk=
print(Str(encoding.utf8_encode("中文"))) # b"\xe4\xb8\xad\xe6\x96\x87"
```

### hex_encode(b: Bytes) -> Str
Lowercase hexadecimal text (two digits per byte).

### hex_decode(s: Str) -> Result(Bytes)
Decodes hexadecimal text; an odd length or a non-hex digit gives `Err` naming
the offset.

### base64_encode(b: Bytes) -> Str
Standard base64 with `=` padding.

### base64_decode(s: Str) -> Result(Bytes)
Decodes base64; invalid characters or invalid padding give `Err` naming the
offset.

### utf8_encode(s: Str) -> Bytes
UTF-8 bytes of a string (cannot fail).

### utf8_decode(b: Bytes) -> Result(Str)
Strict UTF-8 decoding; invalid byte sequences give `Err` naming the offset.

```vela
import std.encoding

raw = encoding.hex_decode("6869")
match raw
  Ok(b) => print(Str(encoding.utf8_decode(b)))
  Err(e) => print(e)
```
