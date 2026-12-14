## serialize

把值编码成 `Bytes` / 从 `Bytes` 解码回来。格式小端、自描述（见
`src/ext/serialize.c` 顶部注释）。

允许的值：`Nil`、`Bool`、`Int`、`Float`、`Str`、`Bytes`、`List`、`Tuple`、
`Record`、`Map`。其余（`Fn` / `Builtin` / `Type` / `Adt` / `Range` / 未就绪值）
在编码时是运行时诊断。`encode` 返回 `Bytes`；`decode` 返回 `Ok(v) | Err(msg)`。

```vela
import std.serialize

raw = serialize.encode(( name: "vela", n: 2 ))
match serialize.decode(raw)
  Ok(v) => print(Str(v.n))        # 2
  Err(e) => print(e)
```

### encode(v: Any) -> Bytes
把允许的值编码成字节。

### decode(b: Bytes) -> Result(Any)
解码 `encode` 产出的字节；损坏或截断的输入给 `Err`。
