## url

<!-- 由 tools/gen_stdlib_docs.py 从 lib/std/url.vela 的形式化注释自动生成，请勿手改。 -->

## 类型

### Url

保存拆解后的 URL 各组成部分。

## 函数

### parse(raw: Str) -> Result(Url)

将 URL 文本拆解为 Url，不归一化路径或解码查询与片段。

**参数**

- `raw` `Str`：要解析的完整 URL、协议相对引用或相对引用。

**返回值**

`Result(Url)`：语法可接受时为 Ok(Url)，scheme 和 host 转小写；空输入、空白或控制字符、userinfo、空主机、非法端口或非法 IPv6 括号等返回 Err。

### build(u: Url) -> Str

根据 Url 的字段重建 URL 文本。

**参数**

- `u` `Url`：要重建的 URL 记录。

**返回值**

`Str`：scheme 非空时加 "scheme:"；host 非空时加 "//host"（host 含冒号时加方括号）及正值端口；再接原始 path 和非空 query、fragment（分别加 "?"、"#"）。

### query_param(u: Url, key: Str) -> Result(Str)

在原始查询串中按参数名查找第一个值。

**参数**

- `u` `Url`：提供 query 字段的 URL。
- `key` `Str`：要精确匹配的原始参数名，不解码。

**返回值**

`Result(Str)`：找到时为 Ok(首个匹配项的原始值)；查询为空或无匹配键时为 Err，值不做百分号解码。

### query_pairs(u: Url) -> List((Str, Str))

将原始查询串拆为有序的参数名和值二元组。

**参数**

- `u` `Url`：提供 query 字段的 URL。

**返回值**

`List((Str, Str))`：query 为空时为空列表；否则按 "&" 分隔，每段在首个 "=" 处拆成 (键, 值)，无 "=" 则值为空串；不做百分号解码，保留顺序和重复项。

### to_str(this: Url) -> (Url, Str)

返回原 Url 及其重建后的 URL 文本。

**参数**

- `this` `Url`：接收者，保持不变。

**返回值**

`(Url, Str)`：第一项为原 Url，第二项为 build(this)。

### with_query(this: Url, q: Str) -> (Url, Nil)

返回替换 query 字段后的新 Url。

**参数**

- `this` `Url`：接收者，保持不变。
- `q` `Str`：新的原始查询串，不加前导 "?"，不校验或解码。

**返回值**

`(Url, Nil)`：第一项为更新 query 的新 Url，第二项为 Nil。

### with_fragment(this: Url, f: Str) -> (Url, Nil)

返回替换 fragment 字段后的新 Url。

**参数**

- `this` `Url`：接收者，保持不变。
- `f` `Str`：新的原始片段，不加前导 "#"，不校验或解码。

**返回值**

`(Url, Nil)`：第一项为更新 fragment 的新 Url，第二项为 Nil。

### with_path(this: Url, p: Str) -> (Url, Nil)

返回替换 path 字段后的新 Url。

**参数**

- `this` `Url`：接收者，保持不变。
- `p` `Str`：新的原始路径，不校验、归一化或编码。

**返回值**

`(Url, Nil)`：第一项为更新 path 的新 Url，第二项为 Nil。

### with_port(this: Url, port: Int) -> (Url, Nil)

返回替换 port 字段后的新 Url。

**参数**

- `this` `Url`：接收者，保持不变。
- `port` `Int`：要写入的端口值；不校验 1..65535，仅正值会在 build 中输出。

**返回值**

`(Url, Nil)`：第一项为更新 port 的新 Url，第二项为 Nil。

### with_scheme(this: Url, scheme: Str) -> (Url, Nil)

返回将 scheme 按 ASCII 转小写后替换的新 Url。

**参数**

- `this` `Url`：接收者，保持不变。
- `scheme` `Str`：新的协议名文本，不校验字符合法性。

**返回值**

`(Url, Nil)`：第一项为更新 scheme 的新 Url，第二项为 Nil。

### with_host(this: Url, host: Str) -> (Url, Nil)

返回将 host 按 ASCII 转小写后替换的新 Url。

**参数**

- `this` `Url`：接收者，保持不变。
- `host` `Str`：新的主机文本，不校验、解括号或编码。

**返回值**

`(Url, Nil)`：第一项为更新 host 的新 Url，第二项为 Nil。

### query_get(this: Url, key: Str) -> (Url, Result(Str))

查询当前 Url 的原始查询串并返回原对象。

**参数**

- `this` `Url`：接收者，保持不变。
- `key` `Str`：要精确匹配的原始参数名，不解码。

**返回值**

`(Url, Result(Str))`：第一项为原 Url，第二项与 query_param(this, key) 相同。
