## regex

```console
vela> import std.regex
vela> print(Str(regex.is_match("a+b", "xaab")))
Ok(true)
```

### find(pattern: Str, s: Str) -> Ok(Str) | Err(Str)
The text of the first match, or an empty string.

```console
vela> import std.regex
vela> print(Str(regex.find("a+b", "xaab")))
Ok("aab")
```

### find_all(pattern: Str, s: Str) -> Ok(List(Str)) | Err(Str)
Every non-overlapping match.

```console
vela> import std.regex
vela> print(Str(regex.find_all("\\d+", "a1b22")))
Ok(["1", "22"])
```

### captures(pattern: Str, s: Str) -> Ok(List(Str)) | Err(Str)
The groups of the first match. Index 0 is the whole match.

```console
vela> import std.regex
vela> print(Str(regex.captures("(\\d+)-(\\d+)", "1-2")))
Ok(["1-2", "1", "2"])
```

### capture_all(pattern: Str, s: Str) -> Ok(List(List(Str))) | Err(Str)
The groups of every match.

```console
vela> import std.regex
vela> print(Str(regex.capture_all("(\\d)", "12")))
Ok([["1", "1"], ["2", "2"]])
```

### replace(pattern: Str, s: Str, to: Str) -> Ok(Str) | Err(Str)
Replaces the first match. `$1` to `$9` in `to` refer to groups.

```console
vela> import std.regex
vela> print(Str(regex.replace("\\d+", "a1b22", "#")))
Ok("a#b22")
```

### replace_all(pattern: Str, s: Str, to: Str) -> Ok(Str) | Err(Str)
Replaces every match.

```console
vela> import std.regex
vela> print(Str(regex.replace_all("\\d+", "a1b22", "#")))
Ok("a##")
```

### split(pattern: Str, s: Str) -> Ok(List(Str)) | Err(Str)
Splits on matches.

```console
vela> import std.regex
vela> print(Str(regex.split("\\s+", "a  b")))
Ok(["a", "b"])
```

---
