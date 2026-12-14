## serialize

Encode values to `Bytes` and decode them back. The format is little-endian and
self-describing (see the comment at the top of `src/ext/serialize.c`).

Allowed values: `Nil`, `Bool`, `Int`, `Float`, `Str`, `Bytes`, `List`, `Tuple`,
`Record`, `Map`. Everything else (`Fn`, `Builtin`, `Type`, `Adt`, `Range`, or
not-yet-ready values) is a runtime diagnostic at encode time. `encode` returns
`Bytes`; `decode` returns `Ok(v) | Err(msg)`.

```vela
import std.serialize

raw = serialize.encode(( name: "vela", n: 2 ))
match serialize.decode(raw)
  Ok(v) => print(Str(v.n))        # 2
  Err(e) => print(e)
```

### encode(v: Any) -> Bytes
Encodes an allowed value into bytes.

### decode(b: Bytes) -> Result(Any)
Decodes bytes produced by `encode`; malformed or truncated input gives `Err`.
