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

---
