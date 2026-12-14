## url

URL 拆解、重建与查询串助手。纯 Vela 实现，不碰宿主。

拆出来的形状是具名 record `Url = (scheme, host, port, path, query, fragment)`：

- `scheme` / `host` 统一小写；IPv6 host 去掉方括号存储，重建时补回。
- `port == 0` 表示没有写端口；显式端口必须在 `1..65535`。
- `path` 保留原样，不做点段归一化。
- `query` / `fragment` 存不含前导 `?` / `#` 的原串，不做百分号解码。

解析约定：`scheme://authority/path?query#fragment` 是完整形式；`//host/path`
是协议相对引用；缺 scheme 时首段像主机（含点、`localhost`、`[IPv6]`、
`host:port`）就按 authority 解析，否则按相对路径解析；`scheme:opaque`（如
`mailto:`）解析为 scheme 加 path、host 为空。空输入、空白/控制字符、userinfo
（`@`）、空主机、非法端口、坏的 IPv6 括号都给 `Err`。`build(u)` 幂等：重建结果
再解析得到同一组字段。

`Url` 的变更方法是返回 `(新 Url, 返回值)` 的方法；对变量接收者的成员调用会
重绑变量（`u.with_query("a=1")`），在表达式位置取第二项。也可以直接调模块
函数 `url.with_query(u, "a=1")` 拿整个二元组。

```vela
import std.url

match url.parse("https://Example.COM:8443/a/b?x=1#frag")
  Ok(u) =>
    print(u.host)                  # example.com
    print(Str(u.port))             # 8443
    u.with_query("k=v")
    print(u.to_str())              # https://example.com:8443/a/b?k=v#frag
  Err(e) => print(e)
```

### Url
record 字段：`scheme: Str`、`host: Str`、`port: Int`、`path: Str`、
`query: Str`、`fragment: Str`。

### parse(raw: Str) -> Result(Url)
把 URL 字符串解析成 `Url`；接受的写法见上面的约定。

### build(u: Url) -> Str
从 `Url` record 重建 URL 字符串。

### query_param(u: Url, key: Str) -> Result(Str)
取原查询串里第一个同名参数的值（不做百分号解码）；查询为空或没有这个键给
`Err`。只写键没有值给 `""`。

### query_pairs(u: Url) -> List((Str, Str))
按顺序返回原查询串里全部 `(key, value)`；空查询给 `[]`。

### Url 方法

#### u.to_str() -> (Url, Str)
重建出的字符串，等同 `url.build(u)`。

#### u.with_query(q: Str) -> (Url, Nil)
返回 `query` 替换为 `q` 的副本（传不含 `?` 的原串）。

#### u.with_fragment(f: Str) -> (Url, Nil)
返回 `fragment` 替换为 `f` 的副本（不含 `#`）。

#### u.with_path(p: Str) -> (Url, Nil)
返回 `path` 替换为 `p` 的副本。

#### u.with_port(port: Int) -> (Url, Nil)
返回 `port` 替换为 `port` 的副本。

#### u.with_scheme(scheme: Str) -> (Url, Nil)
返回 `scheme` 替换后的小写副本。

#### u.with_host(host: Str) -> (Url, Nil)
返回 `host` 替换后的小写副本。

#### u.query_get(key: Str) -> (Url, Result(Str))
`query_param` 的方法形式。

```vela
import std.url

match url.parse("http://[::1]:8080/x?a=1&b=2")
  Ok(u) =>
    print(u.host)                          # ::1
    print(Str(url.query_pairs(u)))         # [("a", "1"), ("b", "2")]
    print(url.build(u))                    # http://[::1]:8080/x?a=1&b=2
    print(Str(url.query_param(u, "a")))    # Ok("1")
  Err(e) => print(e)
```
