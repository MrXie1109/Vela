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

### relative(base: Str, target: Str) -> Str
Relative path from `base` to `target`. Both sides are normalized first, the
common prefix is removed, the remaining `base` segments become `..`, and the
remaining `target` segments are appended; identical paths give `"."`. When no
relative path can be formed — different roots (absolute vs relative, different
drive/UNC roots) or either side still has a leading `..` after normalization —
it returns `normalize(target)`.

    path.relative("a/b/c", "a/b/d/e.txt")   # "../d/e.txt"
    path.relative("a/b", "a/b")             # "."

### match_glob(path: Str, pattern: Str) -> Bool
Whole-path wildcard match, purely lexical (no file system, no `.`/`..`
resolution). Separators are normalized to `/` on both sides and the roots must
match. Segments are compared one by one, so `*`, `?` and `[...]` never cross
`/`: `*` is zero or more characters, `?` exactly one, `[abc]` / `[a-z]` /
`[!0-9]` (or `[^0-9]`) a character class with negation. `**` as a whole segment
matches zero or more full segments; consecutive `*` inside a segment behave
like `*`. `*` also matches a leading dot, and an unclosed `[` is a literal.

    path.match_glob("a/b.txt", "a/*.txt")   # true
    path.match_glob("a/b/c.txt", "a/**/*.txt") # true
    path.match_glob("a/b/c.txt", "a/*.txt") # false

---
