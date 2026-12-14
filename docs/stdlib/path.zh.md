## path

```console
vela> import std.path
vela> print(Str(path.join("a", "b.txt")))
a/b.txt
```

### basename(p: Str) -> Str
最后一段。

```console
vela> import std.path
vela> print(Str(path.basename("a/b.txt")))
b.txt
```

### dirname(p: Str) -> Str
去掉最后一段。

```console
vela> import std.path
vela> print(Str(path.dirname("a/b.txt")))
a
```

### extension(p: Str) -> Str
扩展名，带点。没有给空串。

```console
vela> import std.path
vela> print(Str(path.extension("a/b.txt")))
.txt
```

### stem(p: Str) -> Str
文件名去掉扩展名。

```console
vela> import std.path
vela> print(Str(path.stem("a/b.txt")))
b
```

### is_abs(p: Str) -> Bool
是不是绝对路径。

```console
vela> import std.path
vela> print(Str(path.is_abs("/x")))
true
```

### normalize(p: Str) -> Str
化简 `.` / `..` / 重复分隔符。

```console
vela> import std.path
vela> print(Str(path.normalize("a/./b/../c")))
a/c
```

### split_parts(p: Str) -> List(Str)
按分隔符拆成段。

```console
vela> import std.path
vela> print(Str(path.split_parts("a/b/c")))
["a", "b", "c"]
```

### parent(p: Str) -> Str
同 `dirname`。

```console
vela> import std.path
vela> print(Str(path.parent("a/b.txt")))
a
```

### set_extension(p: Str, ext: Str) -> Str
换扩展名。

```console
vela> import std.path
vela> print(Str(path.set_extension("a.txt", ".md")))
a.md
```

### relative(base: Str, target: Str) -> Str
从 `base` 走到 `target` 的相对路径。两边先 normalize，再逐段吃掉公共前缀，
`base` 剩下的段换成 `..`，接上 `target` 剩下的段；完全重合给 `"."`。给不出
相对路径的两种情况直接返回 `normalize(target)`：根不同（绝对对相对，或盘符 /
UNC 根不一样），或任一方 normalize 之后还留着开头的 `..`。

    path.relative("a/b/c", "a/b/d/e.txt")   # "../d/e.txt"
    path.relative("a/b", "a/b")             # "."

### match_glob(path: Str, pattern: Str) -> Bool
整条路径的通配符匹配，纯字面判定，不碰文件系统，也不解析 `.`/`..`。分隔符
两侧都统一成 `/`，根必须一致。按段比较，所以 `*`、`?`、`[...]` 不跨 `/`：
`*` 零个或多个字符，`?` 恰好一个字符，`[abc]` / `[a-z]` / `[!0-9]`（或
`[^0-9]`）是字符集合（可取反）。`**` 单独成段时匹配零个或多个整段；段内连续
的 `*` 当普通 `*`。`*` 也能匹配以点开头的名字，没闭合的 `[` 按普通字符处理。

    path.match_glob("a/b.txt", "a/*.txt")   # true
    path.match_glob("a/b/c.txt", "a/**/*.txt") # true
    path.match_glob("a/b/c.txt", "a/*.txt") # false

---
