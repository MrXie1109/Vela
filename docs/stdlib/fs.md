## fs

```console
vela> import std.fs
vela> print(Str(fs.exists("no-such-file.txt")))
false
```

### read_file(path: Str) -> Ok(Str) | Err(Str)
Whole file as text. Paths are relative to the **process working directory**, not
to the script's location. Failure is `Err`, not an exception:

```console
vela> import std.fs
vela> fs.read_file("no-such-file.txt")
= Err("open failed: no-such-file.txt")
```

### write_file(path: Str, s: Str) -> Ok(Nil) | Err(Str)
Replaces the file (creates it if missing).

### exists(path: Str) -> Bool
Whether the path exists. Unlike the two above this cannot fail, so it returns a
plain `Bool`.

### list_dir(path: Str) -> Ok(List(Str)) | Err(Str)
Lists one level without `.` and `..`, sorted by name.

    fs.list_dir("src")              # Ok(["g.txt", "sub"])

### walk(path: Str) -> Ok(List(Str)) | Err(Str)
Lists every file below the directory, as relative paths.

    fs.walk("src")                  # Ok(["g.txt", "sub/f.txt"])

### mkdir(path: Str) -> Ok(Nil) | Err(Str)
Creates a directory; the parent must exist.

    fs.mkdir("out")                 # Ok(Nil)

### mkdir_all(path: Str) -> Ok(Nil) | Err(Str)
Creates a directory and any missing parents.

    fs.mkdir_all("a/b/c")           # Ok(Nil)

### remove_dir(path: Str) -> Ok(Nil) | Err(Str)
Removes an empty directory.

    fs.remove_dir("out")            # Ok(Nil)

### remove_dir_all(path: Str) -> Ok(Nil) | Err(Str)
Removes a directory and its contents.

    fs.remove_dir_all("out")        # Ok(Nil)

### copy(src: Str, dst: Str) -> Ok(Nil) | Err(Str)
Copies a file.

    fs.copy("a.txt", "b.txt")       # Ok(Nil)

### rename(src: Str, dst: Str) -> Ok(Nil) | Err(Str)
Renames or moves.

    fs.rename("b.txt", "c.txt")     # Ok(Nil)

### metadata(path: Str) -> Ok(Record) | Err(Str)
Returns the record `{ size, is_file, is_dir, mtime_ms }`.

    fs.metadata("a.txt")            # Ok((size: 9, is_file: true, is_dir: false, …))

### canonicalize(path: Str) -> Ok(Str) | Err(Str)
Resolves to an absolute path without `.`, `..` or symbolic links.

    fs.canonicalize(".")            # Ok("C:/work/project")

### cwd() -> Str
Current working directory.

    fs.cwd()                        # "C:/work/project"

### temp_dir() -> Str
System temporary directory.

    fs.temp_dir()                   # "C:/temp/"

### mkdtemp(prefix: Str) -> Ok(Str) | Err(Str)
Creates a unique temporary directory and returns its path.

    fs.mkdtemp("vela")              # Ok("C:/temp/vela1234-0")

### glob(pattern: Str) -> Ok(List(Str)) | Err(Str)
Finds paths matching a wildcard pattern. `*` matches any run of characters
within one segment, `?` one character, `[...]` a character class, and `**` (as
a whole segment) zero or more directories. Both `/` and `\` are accepted in the
pattern; results use `/`, are normalized, and are ordered depth-first with each
directory sorted by name. Files and directories below the static prefix are
returned (the prefix itself is not). A pattern without wildcards is an
existence check: `Ok([normalized])` when it exists, otherwise `Ok([])`; a
missing static prefix also gives `Ok([])`.

    fs.glob("src/**/*.vela")        # Ok(["src/a.vela", "src/std/iter.vela", …])
    fs.glob("docs/*.md")            # Ok(["docs/ffi.md", "docs/language.md", …])

---
