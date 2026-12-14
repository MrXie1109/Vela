## string

```console
vela> import std.string
vela> print(Str(string.split("a,b", ",")))
Ok(["a", "b"])
```

### split_lines(s: Str) -> List(Str)
Splits on newlines and drops the trailing empty line.

```console
vela> import std.string
vela> print(Str(string.split_lines("a\nb\n")))
["a", "b"]
```

### split_whitespace(s: Str) -> List(Str)
Splits on any run of whitespace.

```console
vela> import std.string
vela> print(Str(string.split_whitespace(" a  b ")))
["a", "b"]
```

### split_at(s: Str, i: Int) -> (Str, Str)
Cuts into two halves at index `i`.

```console
vela> import std.string
vela> print(Str(string.split_at("abcd", 2)))
("ab", "cd")
```

### join(xs: List('T), sep: Str) -> Str
Joins the elements with `sep`; each element goes through `Str`.

```console
vela> import std.string
vela> print(Str(string.join(["a", "b"], "-")))
a-b
```

### trim(s: Str) -> Str
Removes whitespace from both ends.

```console
vela> import std.string
vela> print(Str(string.trim("  hi  ")))
hi
```

### trim_start(s: Str) -> Str
Removes leading whitespace.

```console
vela> import std.string
vela> print(Str(string.trim_start("  hi  ")))
hi  
```

### trim_end(s: Str) -> Str
Removes trailing whitespace.

```console
vela> import std.string
vela> print(Str(string.trim_end("  hi  ")))
  hi
```

### upper(s: Str) -> Str
Uppercase (ASCII).

```console
vela> import std.string
vela> print(Str(string.upper("aBc")))
ABC
```

### lower(s: Str) -> Str
Lowercase (ASCII).

```console
vela> import std.string
vela> print(Str(string.lower("AbC")))
abc
```

### capitalize(s: Str) -> Str
First character uppercase, the rest lowercase.

```console
vela> import std.string
vela> print(Str(string.capitalize("hello")))
Hello
```

### char_at(s: Str, i: Int) -> Ok(Str) | Err(Str)
The code point at index `i`. Out of range is an error.

```console
vela> import std.string
vela> print(Str(string.char_at("abc", 1)))
Ok("b")
```

### substring(s: Str, start: Int, stop: Int) -> Str
Half-open range `[start, stop)` in code points.

```console
vela> import std.string
vela> print(Str(string.substring("abcdef", 1, 3)))
bc
```

### chars(s: Str) -> List(Str)
List of single-character strings.

```console
vela> import std.string
vela> print(Str(string.chars("ab")))
["a", "b"]
```

### bytes(s: Str) -> Int
Number of UTF-8 bytes.

```console
vela> import std.string
vela> print(Str(string.bytes("中文")))
6
```

### repeat(s: Str, n: Int) -> Str
Repeats `n` times.

```console
vela> import std.string
vela> print(Str(string.repeat("ab", 2)))
abab
```

### reverse(s: Str) -> Str
Reverses by code point.

```console
vela> import std.string
vela> print(Str(string.reverse("abc")))
cba
```

### replace(s: Str, pat: Str, to: Str) -> Str
Replaces every occurrence.

```console
vela> import std.string
vela> print(Str(string.replace("aXa", "X", "-")))
a-a
```

### starts_with(s: Str, p: Str) -> Bool
Whether the string starts with `p`.

```console
vela> import std.string
vela> print(Str(string.starts_with("abc", "ab")))
true
```

### ends_with(s: Str, p: Str) -> Bool
Whether the string ends with `p`.

```console
vela> import std.string
vela> print(Str(string.ends_with("abc", "bc")))
true
```

### contains(s: Str, p: Str) -> Bool
Whether the substring occurs.

```console
vela> import std.string
vela> print(Str(string.contains("abc", "b")))
true
```

### index_of(s: Str, p: Str) -> Int
Index of the first occurrence, or `-1`.

```console
vela> import std.string
vela> print(Str(string.index_of("abc", "b")))
1
```

### last_index_of(s: Str, p: Str) -> Int
Index of the last occurrence, or `-1`.

```console
vela> import std.string
vela> print(Str(string.last_index_of("abab", "ab")))
2
```

### count(s: Str, p: Str) -> Int
Number of non-overlapping occurrences.

```console
vela> import std.string
vela> print(Str(string.count("aaa", "aa")))
1
```

### strip_prefix(s: Str, p: Str) -> Str
Drops the prefix; nothing to drop leaves the string unchanged.

```console
vela> import std.string
vela> print(Str(string.strip_prefix("abcd", "ab")))
cd
```

### strip_suffix(s: Str, p: Str) -> Str
Drops the suffix.

```console
vela> import std.string
vela> print(Str(string.strip_suffix("abcd", "cd")))
ab
```

### is_empty(s: Str) -> Bool
Whether the string is empty.

```console
vela> import std.string
vela> print(Str(string.is_empty("")))
true
```

### is_digit(c: Str) -> Bool
Whether the character is a decimal digit.

```console
vela> import std.string
vela> print(Str(string.is_digit("7")))
true
```

### is_alpha(c: Str) -> Bool
Whether the character is an ASCII letter.

```console
vela> import std.string
vela> print(Str(string.is_alpha("a")))
true
```

### is_alnum(c: Str) -> Bool
Letter or digit.

```console
vela> import std.string
vela> print(Str(string.is_alnum("7")))
true
```

### is_space(c: Str) -> Bool
Whitespace character.

```console
vela> import std.string
vela> print(Str(string.is_space(" ")))
true
```

### pad_start(s: Str, n: Int, c: Str) -> Ok(Str) | Err(Str)
Pads on the left up to length `n`.

```console
vela> import std.string
vela> print(Str(string.pad_start("7", 3, "0")))
Ok("007")
```

### pad_end(s: Str, n: Int, c: Str) -> Ok(Str) | Err(Str)
Pads on the right up to length `n`.

```console
vela> import std.string
vela> print(Str(string.pad_end("7", 3, "0")))
Ok("700")
```

### truncate(s: Str, n: Int) -> Str
Cuts to `n` code points.

```console
vela> import std.string
vela> print(Str(string.truncate("abcdef", 3)))
abc
```

### parse_int(s: Str) -> Ok(Int) | Err(Str)
Parses a decimal integer. A leading `-` is allowed.

```console
vela> import std.string
vela> print(Str(string.parse_int("42")))
Ok(42)
```

### parse_float(s: Str) -> Ok(Float) | Err(Str)
Parses a float.

```console
vela> import std.string
vela> print(Str(string.parse_float("1.5")))
Ok(1.5)
```

### parse_bool(s: Str) -> Ok(Bool) | Err(Str)
Accepts `"true"` and `"false"`.

```console
vela> import std.string
vela> print(Str(string.parse_bool("true")))
Ok(true)
```

### to_snake(s: Str) -> Str
Camel case to snake case.

```console
vela> import std.string
vela> print(Str(string.to_snake("fooBar")))
foo_bar
```

### to_camel(s: Str) -> Str
Snake case to camel case.

```console
vela> import std.string
vela> print(Str(string.to_camel("foo_bar")))
fooBar
```

### to_kebab(s: Str) -> Str
Camel case to kebab case.

```console
vela> import std.string
vela> print(Str(string.to_kebab("fooBar")))
foo-bar
```

---
