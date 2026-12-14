## url

URL parsing, rebuilding and query helpers. Pure Vela, no host calls.

The parsed shape is the named record `Url = (scheme, host, port, path, query,
fragment)`:

- `scheme` and `host` are lowercased; an IPv6 host is stored without brackets
  and re-bracketed when rebuilding.
- `port == 0` means no port was written; explicit ports must be in `1..65535`.
- `path` is kept as written (no dot-segment normalization).
- `query` and `fragment` are the raw text without the leading `?` / `#` and are
  not percent-decoded.

Parsing rules: `scheme://authority/path?query#fragment` is the full form;
`//host/path` is protocol-relative; a missing scheme whose first segment looks
like a host (contains a dot, `localhost`, `[IPv6]`, `host:port`) is parsed as
authority, otherwise as a relative path; `scheme:opaque` (like `mailto:`) gives
a scheme and path with an empty host. Empty input, whitespace/control
characters, userinfo (`@`), an empty host, a bad port or bad IPv6 brackets give
`Err`. `build(u)` is idempotent: parsing a built URL yields the same fields.

`Url` mutators are methods returning `(new Url, value)`; a member call on a
variable receiver rebinds it (`u.with_query("a=1")`), while in expression
position the value is the second item. The same functions can be called
directly as `url.with_query(u, "a=1")` to get the whole pair.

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
Record with fields `scheme: Str`, `host: Str`, `port: Int`, `path: Str`,
`query: Str`, `fragment: Str`.

### parse(raw: Str) -> Result(Url)
Parses a URL string into a `Url`; see the rules above for what is accepted.

### build(u: Url) -> Str
Rebuilds a URL string from a `Url` record.

### query_param(u: Url, key: Str) -> Result(Str)
First value for `key` in the raw query string (not percent-decoded); `Err` when
the query is empty or the key is missing. A bare key gives `""`.

### query_pairs(u: Url) -> List((Str, Str))
All `(key, value)` pairs from the raw query string in order; an empty query
gives `[]`.

### Url methods

#### u.to_str() -> (Url, Str)
Rebuilt string, same as `url.build(u)`.

#### u.with_query(q: Str) -> (Url, Nil)
Returns a copy with `query` replaced by `q` (pass the raw text without `?`).

#### u.with_fragment(f: Str) -> (Url, Nil)
Returns a copy with `fragment` replaced by `f` (without `#`).

#### u.with_path(p: Str) -> (Url, Nil)
Returns a copy with `path` replaced by `p`.

#### u.with_port(port: Int) -> (Url, Nil)
Returns a copy with `port` replaced by `port`.

#### u.with_scheme(scheme: Str) -> (Url, Nil)
Returns a copy with `scheme` replaced, lowercased.

#### u.with_host(host: Str) -> (Url, Nil)
Returns a copy with `host` replaced, lowercased.

#### u.query_get(key: Str) -> (Url, Result(Str))
Method form of `query_param`.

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
