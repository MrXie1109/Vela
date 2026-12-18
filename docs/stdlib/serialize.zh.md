## serialize

<!-- 由 tools/gen_stdlib_docs.py 从 lib/std/serialize.vela 的形式化注释自动生成，请勿手改。 -->

## 函数

### encode(v: Any) -> Bytes

将受支持的 Vela 值编码为小端、自描述的二进制字节。

**参数**

- `v` `Any`：要编码的值；支持 Nil、Bool、Int、Float、Str、Bytes、List、Tuple、Record、Map。

**返回值**

`Bytes`：编码后的字节序列；遇到不支持的类型或内存不足时触发运行时诊断。

### decode(b: Bytes) -> Ok(Any) | Err(Str)

将 encode 格式的 Bytes 解码为一个值。

**参数**

- `b` `Bytes`：要解码的完整二进制数据，仅含一个编码值。

**返回值**

`Ok(Any) | Err(Str)`：合法且无剩余字节时为 Ok(解码出的值)；输入损坏、截断、嵌套过深、含未知标签或尾随字节时为 Err。
