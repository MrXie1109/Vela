## fs

<!-- 由 tools/gen_stdlib_docs.py 从 lib/std/fs.vela 的形式化注释自动生成，请勿手改。 -->

## 函数

### read_file(path: Str) -> Ok(Str) | Err(Str)

读取整个文件并按文本返回。

**参数**

- `path` `Str`：要读取的文件路径，相对路径以进程工作目录为基准。

**返回值**

`Ok(Str) | Err(Str)`：成功为文件全部字节组成的 Str，打开或读取失败为 Err(Str)。

### write_file(path: Str, s: Str) -> Ok(Nil) | Err(Str)

将文本覆盖写入文件，文件不存在时创建。

**参数**

- `path` `Str`：目标文件路径。
- `s` `Str`：要写入的文本。

**返回值**

`Ok(Nil) | Err(Str)`：成功为 Ok(Nil)，打开、写入或关闭失败为 Err(Str)。

### remove_file(path: Str) -> Ok(Nil) | Err(Str)

删除指定文件。

**参数**

- `path` `Str`：要删除的路径。

**返回值**

`Ok(Nil) | Err(Str)`：成功为 Ok(Nil)，路径为空或删除失败为 Err(Str)。

### exists(path: Str) -> Bool

判断路径是否存在且可被 stat 查询。

**参数**

- `path` `Str`：要查询的路径；空串直接视为不存在。

**返回值**

`Bool`：存在时为 true，否则为 false（包括空串）。

### list_dir(path: Str) -> Ok(List(Str)) | Err(Str)

列出目录的直接子项名，不含 `.` 与 `..`，按名称字典序排序。

**参数**

- `path` `Str`：要列出的目录路径。

**返回值**

`Ok(List(Str)) | Err(Str)`：成功为子项名列表（仅名称，不含父路径），路径为空、不是目录或打开失败为 Err(Str)；内存不足触发运行时错误。

### append_file(path: Str, s: Str) -> Ok(Nil) | Err(Str)

将文本追加到文件末尾，文件不存在时创建。

**参数**

- `path` `Str`：目标文件路径。
- `s` `Str`：要追加的文本。

**返回值**

`Ok(Nil) | Err(Str)`：成功为 Ok(Nil)，打开、写入或关闭失败为 Err(Str)。

### read_bytes(path: Str) -> Ok(Bytes) | Err(Str)

读取整个文件并按原始字节返回。

**参数**

- `path` `Str`：要读取的文件路径。

**返回值**

`Ok(Bytes) | Err(Str)`：成功为文件全部字节，打开或读取失败为 Err(Str)。

### write_bytes(path: Str, b: Bytes) -> Ok(Nil) | Err(Str)

将字节串覆盖写入文件，文件不存在时创建。

**参数**

- `path` `Str`：目标文件路径。
- `b` `Bytes`：要写入的原始字节。

**返回值**

`Ok(Nil) | Err(Str)`：成功为 Ok(Nil)，参数类型错误或文件操作失败为 Err(Str)。

### append_bytes(path: Str, b: Bytes) -> Ok(Nil) | Err(Str)

将字节串追加到文件末尾，文件不存在时创建。

**参数**

- `path` `Str`：目标文件路径。
- `b` `Bytes`：要追加的原始字节。

**返回值**

`Ok(Nil) | Err(Str)`：成功为 Ok(Nil)，参数类型错误或文件操作失败为 Err(Str)。

### read_lines(path: Str) -> Ok(List(Str)) | Err(Str)

按 LF 分行读取文本，并移除每行中的 CR。

**参数**

- `path` `Str`：要读取的文件路径。

**返回值**

`Ok(List(Str)) | Err(Str)`：成功为各行文本组成的列表（不含行结束符，末尾换行不产生额外空行），文件操作失败为 Err(Str)。

### write_lines(path: Str, xs: List(Str)) -> Ok(Nil) | Err(Str)

覆盖写入文本行，每项后追加一个 LF。

**参数**

- `path` `Str`：目标文件路径，不存在时创建。
- `xs` `List(Str)`：要依次写出的行。

**返回值**

`Ok(Nil) | Err(Str)`：成功为 Ok(Nil)，打开、写入或关闭失败为 Err(Str)。

### mkdir(path: Str) -> Ok(Nil) | Err(Str)

创建单个目录，要求父目录已存在。

**参数**

- `path` `Str`：要创建的目录路径。

**返回值**

`Ok(Nil) | Err(Str)`：本次创建成功为 Ok(Nil)；目录已存在、父目录缺失或其他失败为 Err(Str)。

### mkdir_all(path: Str) -> Ok(Nil) | Err(Str)

逐级创建目录及缺失的父目录，目录已存在视为成功。

**参数**

- `path` `Str`：要确保存在的目录路径，可含 `/` 或 `\\` 分隔符。

**返回值**

`Ok(Nil) | Err(Str)`：成功为 Ok(Nil)，路径为空、过长或创建失败为 Err(Str)。

### remove_dir(path: Str) -> Ok(Nil) | Err(Str)

删除空目录。

**参数**

- `path` `Str`：要删除的空目录路径。

**返回值**

`Ok(Nil) | Err(Str)`：删除成功为 Ok(Nil)，非空、不存在或其他失败为 Err(Str)。

### remove_dir_all(path: Str) -> Ok(Nil) | Err(Str)

递归删除目录及其全部内容。

**参数**

- `path` `Str`：要删除的目录树路径。

**返回值**

`Ok(Nil) | Err(Str)`：删除完成或路径本就不存在为 Ok(Nil)；指向普通文件时也会删除它，删除出错为 Err(Str)。

### copy(src: Str, dst: Str) -> Ok(Nil) | Err(Str)

逐块复制文件内容，目标不存在时创建、已存在时覆盖。

**参数**

- `src` `Str`：源文件路径。
- `dst` `Str`：目标文件路径。

**返回值**

`Ok(Nil) | Err(Str)`：复制成功为 Ok(Nil)，读写或关闭失败为 Err(Str)。

### rename(src: Str, dst: Str) -> Ok(Nil) | Err(Str)

重命名或移动文件系统路径。

**参数**

- `src` `Str`：原路径。
- `dst` `Str`：新路径。

**返回值**

`Ok(Nil) | Err(Str)`：重命名成功为 Ok(Nil)，失败为 Err(Str)。

### walk(path: Str) -> Ok(List(Str)) | Err(Str)

递归列出目录下的所有文件，结果相对于传入目录并用 `/` 连接。

**参数**

- `path` `Str`：要遍历的目录路径。

**返回值**

`Ok(List(Str)) | Err(Str)`：成功为按每层名称字典序、深度优先收集的文件相对路径（不含目录项）；路径为空或不是目录为 Err(Str)，无法读取的子目录会被当作空目录跳过。

### metadata(path: Str) -> Ok(Any) | Err(Str)

读取路径的元数据 record，跟随符号链接。

**参数**

- `path` `Str`：要查询的路径。

**返回值**

`Ok(Any) | Err(Str)`：成功为 `{size, is_file, is_dir, mtime_ms}` record（mtime_ms 为秒级修改时间的毫秒表示）；路径为空或 stat 失败为 Err(Str)。

### canonicalize(path: Str) -> Ok(Str) | Err(Str)

将存在的路径按词法规范化为绝对形式的文本。

**参数**

- `path` `Str`：必须存在的路径；相对路径先接上当前工作目录。

**返回值**

`Ok(Str) | Err(Str)`：成功为消去 `.`、`..` 与重复分隔符并用 `/` 分隔的文本，不解析符号链接（POSIX 下绝对路径会丢失前导 `/`）；路径不存在或过长等为 Err(Str)。

### cwd() -> Str

获取当前进程的工作目录。

**返回值**

`Str`：当前工作目录，分隔符统一为 `/`；获取失败时为空串。

### temp_dir() -> Str

获取系统临时目录路径。

**返回值**

`Str`：系统临时目录；Windows 下去掉末尾分隔符并转为 `/`，其他平台返回非空的 TMPDIR 或 `/tmp`。

### mkdtemp(prefix: Str) -> Ok(Str) | Err(Str)

在系统临时目录下创建带指定前缀的唯一子目录。

**参数**

- `prefix` `Str`：目录名前缀；空串按 `vela` 处理。

**返回值**

`Ok(Str) | Err(Str)`：成功为新目录路径（分隔符为 `/`），创建失败为 Err(Str)。

### glob(pattern: Str) -> Result(List(Str))

按通配模式在文件系统中查找路径，文件和目录均可匹配。

**参数**

- `pattern` `Str`：通配模式；先规范化，`*`、`?`、`[...]` 在段内匹配，独占一段的 `**` 匹配零个或多个整段。

**返回值**

`Result(List(Str))`：Ok 为按每层名称字典序、目录原地深度优先展开的规范化匹配路径（无匹配或静态前缀不存在时为 Ok([])）；Err 为遍历失败、递归超过 64 段或访问超过 200000 项。
