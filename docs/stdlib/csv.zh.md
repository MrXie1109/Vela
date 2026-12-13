## csv

```console
vela> import std.csv
vela> print(Str(csv.parse("a,b\n1,2")))
Ok([["a", "b"], ["1", "2"]])
```

### stringify(rows: List(List(Str))) -> Str
输出，必要时加引号。

```console
vela> import std.csv
vela> print(Str(csv.stringify([["a", "b"]])))
a,b
```

### parse_with(s: Str, delim: Str) -> Ok(List(List(Str))) | Err(Str)
同 `parse`，换一个分隔符。

```console
vela> import std.csv
vela> print(Str(csv.parse_with("a;b", ";")))
Ok([["a", "b"]])
```

---
