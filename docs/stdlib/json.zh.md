## json

```console
vela> import std.json
vela> print(Str(json.parse("[1, 2]")))
Ok([1, 2])
```

### stringify(v: Any) -> Str
紧凑输出，无空格。非 ASCII 原样输出。

```console
vela> import std.json
vela> print(Str(json.stringify([1, 2])))
[1,2]
```

### pretty(v: Any, indent: Int) -> Str
带缩进输出，一个元素一行。

```console
vela> import std.json
vela> print(json.pretty({"a": 1}, 2))
{
  "a": 1
}
```

### is_valid(s: Str) -> Bool
是不是合法 JSON。

```console
vela> import std.json
vela> print(Str(json.is_valid("{")))
false
```

### get_path(v: Any, path: Str, d: Any) -> Any
点分路径取值，数字段表示下标。找不到给 `d`。

```console
vela> import std.json
vela> print(Str(json.get_path({"a": [{"b": 7}]}, "a.0.b", Nil)))
7
```

### merge(a: Any, b: Any) -> Any
深合并两个对象，`b` 的键覆盖 `a` 的。非对象直接取 `b`。

```console
vela> import std.json
vela> print(Str(json.merge({"a": 1}, {"b": 2})))
{"a": 1, "b": 2}
```

---
