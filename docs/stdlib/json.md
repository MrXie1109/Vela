## json

```console
vela> import std.json
vela> print(Str(json.parse("[1, 2]")))
Ok([1, 2])
```

### stringify(v: Any) -> Str
Compact output without spaces. Non-ASCII characters stay as they are.

```console
vela> import std.json
vela> print(Str(json.stringify([1, 2])))
[1,2]
```

### pretty(v: Any, indent: Int) -> Str
Output with one line per element.

```console
vela> import std.json
vela> print(json.pretty({"a": 1}, 2))
{
  "a": 1
}
```

### is_valid(s: Str) -> Bool
Whether the text is valid JSON.

```console
vela> import std.json
vela> print(Str(json.is_valid("{")))
false
```

### get_path(v: Any, path: Str, d: Any) -> Any
Reads a dot-separated path; a numeric segment indexes into a list. A missing
path gives `d`.

```console
vela> import std.json
vela> print(Str(json.get_path({"a": [{"b": 7}]}, "a.0.b", Nil)))
7
```

### merge(a: Any, b: Any) -> Any
Deep-merges two objects; keys of `b` override keys of `a`. Anything that is not
an object yields `b`.

```console
vela> import std.json
vela> print(Str(json.merge({"a": 1}, {"b": 2})))
{"a": 1, "b": 2}
```

---
