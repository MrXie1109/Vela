## regex

```console
vela> import std.regex
vela> print(Str(regex.is_match("a+b", "xaab")))
Ok(true)
```

### find(pattern: Str, s: Str) -> Ok(Str) | Err(Str)
第一处匹配的全文，没有给空串。

```console
vela> import std.regex
vela> print(Str(regex.find("a+b", "xaab")))
Ok("aab")
```

### find_all(pattern: Str, s: Str) -> Ok(List(Str)) | Err(Str)
所有不重叠的匹配。

```console
vela> import std.regex
vela> print(Str(regex.find_all("\\d+", "a1b22")))
Ok(["1", "22"])
```

### captures(pattern: Str, s: Str) -> Ok(List(Str)) | Err(Str)
第一处匹配的各分组。下标 0 是全文。

```console
vela> import std.regex
vela> print(Str(regex.captures("(\\d+)-(\\d+)", "1-2")))
Ok(["1-2", "1", "2"])
```

### capture_all(pattern: Str, s: Str) -> Ok(List(List(Str))) | Err(Str)
所有匹配的分组。

```console
vela> import std.regex
vela> print(Str(regex.capture_all("(\\d)", "12")))
Ok([["1", "1"], ["2", "2"]])
```

### replace(pattern: Str, s: Str, to: Str) -> Ok(Str) | Err(Str)
替换第一处。`to` 里 `$1`..`$9` 引用分组。

```console
vela> import std.regex
vela> print(Str(regex.replace("\\d+", "a1b22", "#")))
Ok("a#b22")
```

### replace_all(pattern: Str, s: Str, to: Str) -> Ok(Str) | Err(Str)
替换全部。

```console
vela> import std.regex
vela> print(Str(regex.replace_all("\\d+", "a1b22", "#")))
Ok("a##")
```

### split(pattern: Str, s: Str) -> Ok(List(Str)) | Err(Str)
按匹配切分。

```console
vela> import std.regex
vela> print(Str(regex.split("\\s+", "a  b")))
Ok(["a", "b"])
```

---
