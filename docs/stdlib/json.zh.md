## json

<!-- 由 tools/gen_stdlib_docs.py 从 lib/std/json.vela 的形式化注释自动生成，请勿手改。 -->

## 函数

### parse(s: Str) -> Ok(Any) | Err(Str)

解析 JSON 文本为对应的 Vela 值。

**参数**

- `s` `Str`：待解析的 JSON 文本（按 UTF-8 字节串透传）

**返回值**

`Ok(Any) | Err(Str)`：成功为 Ok(值)：对象转 Map、数组转 List、整数转 Int、带小数或指数转 Float、null 转 Nil；失败为 Err(带字节偏移的错误消息)

### stringify(v: Any) -> Str

把 Vela 值序列化为紧凑 JSON 文本。

**参数**

- `v` `Any`：要序列化的值，支持 Nil、Bool、Int、Float、Str、List、Tuple、Map 和 Record

**返回值**

`Str`：无多余空白的 JSON 文本，对象键按键名排序，非 ASCII 字符原样输出；遇到 NaN/Inf、非 Str 键、不支持的类型或嵌套过深时 panic

### pretty(v: Any, indent: Int) -> Str

把 Vela 值序列化为带缩进的多行 JSON 文本。

**参数**

- `v` `Any`：要格式化的值，可序列化类型同 stringify
- `indent` `Int`：每层缩进的空格数；<= 0 时退回紧凑输出

**返回值**

`Str`：多行 JSON 文本，非空容器每个元素一行、空容器写作 [] 或 {}，对象键按键名排序；panic 条件同 stringify

### is_valid(s: Str) -> Bool

判断一段文本是否为合法 JSON。

**参数**

- `s` `Str`：待检查的文本

**返回值**

`Bool`：parse 能成功解析时为 true，否则为 false

### get_path(v: Any, path: Str, d: Any) -> Any

按点分路径从嵌套的 Map、List 或 Tuple 中取值。

**参数**

- `v` `Any`：查找的根值
- `path` `Str`：以 '.' 分隔的路径段；Map 按字符串键取，List/Tuple 按十进制非负下标取；空路径返回 v 本身
- `d` `Any`：任一段取不到时返回的默认值

**返回值**

`Any`：找到的值；键不存在、下标越界、段不是数字或中途遇到非容器时返回 d

### merge(a: Any, b: Any) -> Any

深合并两个值：两边同为 Map 时递归合并，否则由 b 覆盖。

**参数**

- `a` `Any`：左值，不被修改
- `b` `Any`：右值，同名键的值以 b 为准

**返回值**

`Any`：合并后的新 Map；两边不都是 Map 时直接返回 b，嵌套时只有两边都是 Map 的键才递归合并
