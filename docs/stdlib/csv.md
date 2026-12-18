## csv

<!-- 由 tools/gen_stdlib_docs.py 从 lib/std/csv.vela 的形式化注释自动生成，请勿手改。 -->

## 函数

### parse(s: Str) -> Ok(Any) | Err(Str)

用逗号作分隔符解析 CSV 文本，等价于 parse_with(s, ",")。

**参数**

- `s` `Str`：待解析的 CSV 文本

**返回值**

`Ok(Any) | Err(Str)`：成功为 Ok(行列表，每行为字段列表)，空串为 Ok([])；语法错误为 Err(带字节偏移的消息)

### stringify(rows: List(List(Str))) -> Str

把二维字符串表序列化为 CSV 文本，每行以 "\n" 结尾（最后一行也如此）。

**参数**

- `rows` `List(List(Str))`：行列表，每行为字段列表

**返回值**

`Str`：CSV 文本；字段含逗号、双引号、回车或换行时用双引号包裹，内部双引号写成两个；空行列表为 ""

### parse_with(s: Str, delim: Str) -> Ok(Any) | Err(Str)

用指定分隔符把 CSV 文本解析为二维字符串表（支持引号字段、"" 转义和字段内换行）。

**参数**

- `s` `Str`：待解析的 CSV 文本；空串解析为零行，行尾可为 CRLF、LF 或 CR，末尾换行不额外产生空行
- `delim` `Str`：分隔符，必须恰好是单个字符

**返回值**

`Ok(Any) | Err(Str)`：成功为 Ok(行列表，每行为字段列表)；分隔符长度不为 1、引号未闭合、闭合引号后有多余字符等为 Err(带字节偏移的消息)
