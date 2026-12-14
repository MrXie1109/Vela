## string

```console
vela> import std.string
vela> print(Str(string.split("a,b", ",")))
Ok(["a", "b"])
```

### split_lines(s: Str) -> List(Str)
按换行切，去掉末尾空行。

```console
vela> import std.string
vela> print(Str(string.split_lines("a\nb\n")))
["a", "b"]
```

### split_whitespace(s: Str) -> List(Str)
按任意空白切，忽略连续空白。

```console
vela> import std.string
vela> print(Str(string.split_whitespace(" a  b ")))
["a", "b"]
```

### split_at(s: Str, i: Int) -> (Str, Str)
在下标 `i` 处切成两半。

```console
vela> import std.string
vela> print(Str(string.split_at("abcd", 2)))
("ab", "cd")
```

### join(xs: List('T), sep: Str) -> Str
用 `sep` 连起来；每个元素先过一遍 `Str`。

```console
vela> import std.string
vela> print(Str(string.join(["a", "b"], "-")))
a-b
```

### trim(s: Str) -> Str
去掉两端空白。

```console
vela> import std.string
vela> print(Str(string.trim("  hi  ")))
hi
```

### trim_start(s: Str) -> Str
去掉开头空白。

```console
vela> import std.string
vela> print(Str(string.trim_start("  hi  ")))
hi  
```

### trim_end(s: Str) -> Str
去掉末尾空白。

```console
vela> import std.string
vela> print(Str(string.trim_end("  hi  ")))
  hi
```

### upper(s: Str) -> Str
转大写（ASCII）。

```console
vela> import std.string
vela> print(Str(string.upper("aBc")))
ABC
```

### lower(s: Str) -> Str
转小写（ASCII）。

```console
vela> import std.string
vela> print(Str(string.lower("AbC")))
abc
```

### capitalize(s: Str) -> Str
首字符大写，其余小写。

```console
vela> import std.string
vela> print(Str(string.capitalize("hello")))
Hello
```

### char_at(s: Str, i: Int) -> Ok(Str) | Err(Str)
下标 `i` 处的码点。越界报错。

```console
vela> import std.string
vela> print(Str(string.char_at("abc", 1)))
Ok("b")
```

### substring(s: Str, start: Int, stop: Int) -> Str
半开区间 `[start, stop)`，按码点。

```console
vela> import std.string
vela> print(Str(string.substring("abcdef", 1, 3)))
bc
```

### chars(s: Str) -> List(Str)
拆成单字符列表。

```console
vela> import std.string
vela> print(Str(string.chars("ab")))
["a", "b"]
```

### bytes(s: Str) -> Int
UTF-8 字节数。

```console
vela> import std.string
vela> print(Str(string.bytes("中文")))
6
```

### repeat(s: Str, n: Int) -> Str
重复 `n` 次。

```console
vela> import std.string
vela> print(Str(string.repeat("ab", 2)))
abab
```

### reverse(s: Str) -> Str
按码点倒序。

```console
vela> import std.string
vela> print(Str(string.reverse("abc")))
cba
```

### replace(s: Str, pat: Str, to: Str) -> Str
替换全部。

```console
vela> import std.string
vela> print(Str(string.replace("aXa", "X", "-")))
a-a
```

### starts_with(s: Str, p: Str) -> Bool
是否以 `p` 开头。

```console
vela> import std.string
vela> print(Str(string.starts_with("abc", "ab")))
true
```

### ends_with(s: Str, p: Str) -> Bool
是否以 `p` 结尾。

```console
vela> import std.string
vela> print(Str(string.ends_with("abc", "bc")))
true
```

### contains(s: Str, p: Str) -> Bool
包含子串吗。

```console
vela> import std.string
vela> print(Str(string.contains("abc", "b")))
true
```

### index_of(s: Str, p: Str) -> Int
第一次出现的下标，没有给 `-1`。

```console
vela> import std.string
vela> print(Str(string.index_of("abc", "b")))
1
```

### last_index_of(s: Str, p: Str) -> Int
最后一次出现的下标，没有给 `-1`。

```console
vela> import std.string
vela> print(Str(string.last_index_of("abab", "ab")))
2
```

### count(s: Str, p: Str) -> Int
出现几次（不重叠）。

```console
vela> import std.string
vela> print(Str(string.count("aaa", "aa")))
1
```

### strip_prefix(s: Str, p: Str) -> Str
去掉前缀，没有就去掉空。

```console
vela> import std.string
vela> print(Str(string.strip_prefix("abcd", "ab")))
cd
```

### strip_suffix(s: Str, p: Str) -> Str
去掉后缀。

```console
vela> import std.string
vela> print(Str(string.strip_suffix("abcd", "cd")))
ab
```

### is_empty(s: Str) -> Bool
是不是空串。

```console
vela> import std.string
vela> print(Str(string.is_empty("")))
true
```

### is_digit(c: Str) -> Bool
是不是十进制数字字符。

```console
vela> import std.string
vela> print(Str(string.is_digit("7")))
true
```

### is_alpha(c: Str) -> Bool
是不是 ASCII 字母。

```console
vela> import std.string
vela> print(Str(string.is_alpha("a")))
true
```

### is_alnum(c: Str) -> Bool
字母或数字。

```console
vela> import std.string
vela> print(Str(string.is_alnum("7")))
true
```

### is_space(c: Str) -> Bool
空白字符。

```console
vela> import std.string
vela> print(Str(string.is_space(" ")))
true
```

### pad_start(s: Str, n: Int, c: Str) -> Ok(Str) | Err(Str)
左边补到长度 `n`。

```console
vela> import std.string
vela> print(Str(string.pad_start("7", 3, "0")))
Ok("007")
```

### pad_end(s: Str, n: Int, c: Str) -> Ok(Str) | Err(Str)
右边补到长度 `n`。

```console
vela> import std.string
vela> print(Str(string.pad_end("7", 3, "0")))
Ok("700")
```

### truncate(s: Str, n: Int) -> Str
截到 `n` 个码点。

```console
vela> import std.string
vela> print(Str(string.truncate("abcdef", 3)))
abc
```

### parse_int(s: Str) -> Ok(Int) | Err(Str)
解析十进制整数。允许前导 `-`。

```console
vela> import std.string
vela> print(Str(string.parse_int("42")))
Ok(42)
```

### parse_float(s: Str) -> Ok(Float) | Err(Str)
解析浮点。

```console
vela> import std.string
vela> print(Str(string.parse_float("1.5")))
Ok(1.5)
```

### parse_bool(s: Str) -> Ok(Bool) | Err(Str)
接受 `"true"` 和 `"false"`。

```console
vela> import std.string
vela> print(Str(string.parse_bool("true")))
Ok(true)
```

### to_snake(s: Str) -> Str
驼峰转蛇形。

```console
vela> import std.string
vela> print(Str(string.to_snake("fooBar")))
foo_bar
```

### to_camel(s: Str) -> Str
蛇形转驼峰。

```console
vela> import std.string
vela> print(Str(string.to_camel("foo_bar")))
fooBar
```

### to_kebab(s: Str) -> Str
驼峰转短横线。

```console
vela> import std.string
vela> print(Str(string.to_kebab("fooBar")))
foo-bar
```

---
