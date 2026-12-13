## net

```vela
import std.net
```

HTTP requests over plain `http://` and `https://`, plus URL encoding. A
non-2xx response gives `Err`.

Chinese version: [net.zh.md](net.zh.md)

### get(url: Str) -> Ok(Str) | Err(Str)
GET, returns the response body.

    net.get("http://example.com")

### post(url: Str, body: Str) -> Ok(Str) | Err(Str)
POST with `Content-Type: text/plain`.

    net.post("http://x/y", "data")

### head(url: Str) -> Ok(Map(Str, Str)) | Err(Str)
HEAD, returns the response headers.

    net.head("http://example.com")

### request(method: Str, url: Str, headers: Map(Str, Str), body: Str) -> Ok(Str) | Err(Str)
Generic request. `headers` maps `Str` to `Str`.

    net.request("PUT", "http://x", {"X-A": "1"}, "d")

### download(url: Str, path: Str) -> Ok(Int) | Err(Str)
Downloads to a file and returns the number of bytes.

    net.download("http://x/a", "a.bin")

### url_encode(s: Str) -> Str
Percent-encodes.

    net.url_encode("a b")                           # "a%20b"

### url_decode(s: Str) -> Str
Percent-decodes.

    net.url_decode("a%20b")                         # "a b"

### query_parse(s: Str) -> Map(Str, Str)
Parses a query string.

    net.query_parse("a=1&b=2")                      # {"a": "1", "b": "2"}

### query_build(m: Map(Str, Str)) -> Str
Builds a query string.

    net.query_build({"a": "1"})                     # "a=1"

---
