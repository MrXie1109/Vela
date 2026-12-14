## fs

```console
vela> import std.fs
vela> print(Str(fs.exists("no-such-file.txt")))
false
```

### read_file(path: Str) -> Ok(Str) | Err(Str)
整个文件当文本读。路径相对**进程工作目录**，不是脚本所在目录。失败给 `Err`，
不是异常：

```console
vela> import std.fs
vela> fs.read_file("no-such-file.txt")
= Err("open failed: no-such-file.txt")
```

### write_file(path: Str, s: Str) -> Ok(Nil) | Err(Str)
覆盖写（文件不存在就创建）。

### exists(path: Str) -> Bool
路径存不存在。和上面两个不同，它不会失败，所以直接给 `Bool`。

### list_dir(path: Str) -> Ok(List(Str)) | Err(Str)
列一层，不含 `.` / `..`，按名字典序。

    fs.list_dir("src")              # Ok(["g.txt", "sub"])

### walk(path: Str) -> Ok(List(Str)) | Err(Str)
递归列所有文件，返回相对路径。

    fs.walk("src")                  # Ok(["g.txt", "sub/f.txt"])

### mkdir(path: Str) -> Ok(Nil) | Err(Str)
建目录，父目录必须存在。

    fs.mkdir("out")                 # Ok(Nil)

### mkdir_all(path: Str) -> Ok(Nil) | Err(Str)
建目录，父目录自动建。

    fs.mkdir_all("a/b/c")           # Ok(Nil)

### remove_dir(path: Str) -> Ok(Nil) | Err(Str)
删空目录。

    fs.remove_dir("out")            # Ok(Nil)

### remove_dir_all(path: Str) -> Ok(Nil) | Err(Str)
删目录及内容。

    fs.remove_dir_all("out")        # Ok(Nil)

### copy(src: Str, dst: Str) -> Ok(Nil) | Err(Str)
复制文件。

    fs.copy("a.txt", "b.txt")       # Ok(Nil)

### rename(src: Str, dst: Str) -> Ok(Nil) | Err(Str)
改名或移动。

    fs.rename("b.txt", "c.txt")     # Ok(Nil)

### metadata(path: Str) -> Ok(Record) | Err(Str)
返回 record `{ size, is_file, is_dir, mtime_ms }`。

    fs.metadata("a.txt")            # Ok((size: 9, is_file: true, is_dir: false, …))

### canonicalize(path: Str) -> Ok(Str) | Err(Str)
解析成绝对路径，去掉 `.` / `..` / 符号链接。

    fs.canonicalize(".")            # Ok("C:/work/project")

### cwd() -> Str
当前工作目录。

    fs.cwd()                        # "C:/work/project"

### temp_dir() -> Str
系统临时目录。

    fs.temp_dir()                   # "C:/temp/"

### mkdtemp(prefix: Str) -> Ok(Str) | Err(Str)
建一个唯一临时目录，返回路径。

    fs.mkdtemp("vela")              # Ok("C:/temp/vela1234-0")

### glob(pattern: Str) -> Ok(List(Str)) | Err(Str)
按通配符模式查找路径。`*` 匹配一段内任意多个字符，`?` 匹配一个字符，
`[...]` 匹配字符集合，`**`（独占一段时）匹配零个或多个目录。模式里 `/` 和
`\` 都认；返回值统一用 `/` 分隔、normalize 过，顺序是每层按名字典序、目录
原地深度优先展开。只返回静态前缀下面的项（文件和目录都算，前缀本身不进结果）。
没有通配符的模式就是存在性检查：存在给 `Ok([normalize 后的模式])`，否则
`Ok([])`；静态前缀不存在也给 `Ok([])`。

    fs.glob("src/**/*.vela")        # Ok(["src/a.vela", "src/std/iter.vela", …])
    fs.glob("docs/*.md")            # Ok(["docs/ffi.md", "docs/language.md", …])

---
