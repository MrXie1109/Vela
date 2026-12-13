## net

```vela
import std.net
```

走 `http://` 与 `https://` 的 HTTP 请求，另有 URL 编码。非 2xx 响应给 `Err`。

英文版：[net.md](net.md)

### get(url: Str) -> Ok(Str) | Err(Str)
GET，返回响应体。

    net.get("http://example.com")

### post(url: Str, body: Str) -> Ok(Str) | Err(Str)
POST，`Content-Type: text/plain`。

    net.post("http://x/y", "data")

### head(url: Str) -> Ok(Map(Str, Str)) | Err(Str)
HEAD，返回响应头。

    net.head("http://example.com")

### request(method: Str, url: Str, headers: Map(Str, Str), body: Str) -> Ok(Str) | Err(Str)
通用请求。`headers` 是 `Str` 到 `Str`。

    net.request("PUT", "http://x", {"X-A": "1"}, "d")

### download(url: Str, path: Str) -> Ok(Int) | Err(Str)
下载到文件，返回字节数。

    net.download("http://x/a", "a.bin")

### url_encode(s: Str) -> Str
百分号编码。

    net.url_encode("a b")                           # "a%20b"

### url_decode(s: Str) -> Str
百分号解码。

    net.url_decode("a%20b")                         # "a b"

### query_parse(s: Str) -> Map(Str, Str)
解析 query string。

    net.query_parse("a=1&b=2")                      # {"a": "1", "b": "2"}

### query_build(m: Map(Str, Str)) -> Str
构造 query string。

    net.query_build({"a": "1"})                     # "a=1"

---
