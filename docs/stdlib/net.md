## net

<!-- 由 tools/gen_stdlib_docs.py 从 lib/std/net.vela 的形式化注释自动生成，请勿手改。 -->

## 函数

### get(url: Str) -> Ok(Str) | Err(Str)

发送 HTTP GET 请求并返回响应体文本。

**参数**

- `url` `Str`：请求的 URL。

**返回值**

`Ok(Str) | Err(Str)`：最终响应为 2xx 时返回响应体；空 URL、网络或超时失败、非 2xx 状态（`status N`）为 Err(Str)。

### post(url: Str, body: Str) -> Ok(Str) | Err(Str)

发送 HTTP POST 请求并返回响应体文本。

**参数**

- `url` `Str`：请求的 URL。
- `body` `Str`：作为请求正文发送的文本。

**返回值**

`Ok(Str) | Err(Str)`：最终响应为 2xx 时返回响应体；空 URL、网络或超时失败、非 2xx 状态（`status N`）为 Err(Str)。

### head(url: Str) -> Ok(Str) | Err(Str)

发送 HTTP HEAD 请求并返回原始响应头文本。

**参数**

- `url` `Str`：请求的 URL。

**返回值**

`Ok(Str) | Err(Str)`：最终响应为 2xx 时返回包含状态行与头字段的原始文本（不是 Map）；空 URL、网络或超时失败、非 2xx 状态（`status N`）为 Err(Str)。

### request(method: Str, url: Str, headers: Map(Str, Str), body: Str) -> Ok(Any) | Err(Str)

发送自定义方法的 HTTP 请求并返回状态码与响应体；method 为 `GET` 时会因设置正文选项而实际按 POST 发出。

**参数**

- `method` `Str`：HTTP 方法名，如 `POST`、`PUT`、`DELETE`；`GET` 会被底层按 POST 发送，需普通 GET 时使用 get。
- `url` `Str`：请求的 URL。
- `headers` `Map(Str, Str)`：附加请求头，逐项格式化为 `K: V`。
- `body` `Str`：请求正文文本；空串也可作为正文传入。

**返回值**

`Ok(Any) | Err(Str)`：最终响应为 2xx 时返回 `{status: Int, body: Str}` record；空 URL、网络或超时失败、非 2xx 状态（`status N`）为 Err(Str)。

### download(url: Str, to: Str) -> Ok(Nil) | Err(Str)

通过 HTTP GET 下载响应体并写入目标文件。

**参数**

- `url` `Str`：要下载的 URL。
- `to` `Str`：目标文件路径；仅在响应为 2xx 后以覆盖方式打开或创建。

**返回值**

`Ok(Nil) | Err(Str)`：写入完成或响应体为空且文件成功打开时为 Ok(Nil)；空 URL、空路径、网络或超时失败、非 2xx 状态（`status N`）、打开或写入失败为 Err(Str)。

### url_encode(s: Str) -> Str

按 RFC 3986 对文本做 UTF-8 百分号编码。

**参数**

- `s` `Str`：要编码的文本。

**返回值**

`Str`：仅保留 ASCII 字母、数字与 `-`、`.`、`_`、`~`，其余字符的每个 UTF-8 字节编为大写 `%XX`（空格为 `%20`）。

### url_decode(s: Str) -> Str

解码百分号转义并按 UTF-8 还原文本。

**参数**

- `s` `Str`：要解码的文本；`+` 按普通字符保留，不当作空格。

**返回值**

`Str`：`%XX` 还原为字节后的 UTF-8 文本；非法或截断的 `%` 转义保留字面量，非法 UTF-8 序列用 U+FFFD 替换。

### query_parse(s: Str) -> Map(Str, Str)

解析查询串为键值映射。

**参数**

- `s` `Str`：查询串，可带开头 `?`；按 `&` 分段并跳过空段。

**返回值**

`Map(Str, Str)`：键和值均经 URL 解码；无 `=` 的段值为空串，重复键取后出现者的值。

### query_build(m: Map(Str, Str)) -> Str

把键值映射编码为查询串，不添加开头 `?`。

**参数**

- `m` `Map(Str, Str)`：要编码的键值对。

**返回值**

`Str`：各项编码为 `key=value` 并以 `&` 连接；空映射为空串。
