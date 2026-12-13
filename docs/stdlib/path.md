## path

```console
vela> import std.path
vela> print(Str(path.join("a", "b.txt")))
a/b.txt
```

### basename(p: Str) -> Str
The last segment.

```console
vela> import std.path
vela> print(Str(path.basename("a/b.txt")))
b.txt
```

### dirname(p: Str) -> Str
Everything but the last segment.

```console
vela> import std.path
vela> print(Str(path.dirname("a/b.txt")))
a
```

### extension(p: Str) -> Str
The extension with its dot, or an empty string.

```console
vela> import std.path
vela> print(Str(path.extension("a/b.txt")))
.txt
```

### stem(p: Str) -> Str
The file name without the extension.

```console
vela> import std.path
vela> print(Str(path.stem("a/b.txt")))
b
```

### is_abs(p: Str) -> Bool
Whether the path is absolute.

```console
vela> import std.path
vela> print(Str(path.is_abs("/x")))
true
```

### normalize(p: Str) -> Str
Collapses `.`, `..` and repeated separators.

```console
vela> import std.path
vela> print(Str(path.normalize("a/./b/../c")))
a/c
```

### split_parts(p: Str) -> List(Str)
Splits into segments on the separator.

```console
vela> import std.path
vela> print(Str(path.split_parts("a/b/c")))
["a", "b", "c"]
```

### parent(p: Str) -> Str
Same as `dirname`.

```console
vela> import std.path
vela> print(Str(path.parent("a/b.txt")))
a
```

### set_extension(p: Str, ext: Str) -> Str
Replaces the extension.

```console
vela> import std.path
vela> print(Str(path.set_extension("a.txt", ".md")))
a.md
```

---
