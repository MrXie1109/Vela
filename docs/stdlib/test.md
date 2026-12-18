## test

<!-- 由 tools/gen_stdlib_docs.py 从 lib/std/test.vela 的形式化注释自动生成，请勿手改。 -->

## 函数

### eq(actual: Any, expected: Any, msg: Str = ...) -> Nil

断言两个值用 `==` 比较相等。

**参数**

- `actual` `Any`：实际值。
- `expected` `Any`：期望值。
- `msg` `Str`：失败消息的可选前缀，默认为空串。

**返回值**

`Nil`：相等时无副作用；不等时触发断言失败，消息含期望值、实际值及非空前缀。

### neq(actual: Any, expected: Any, msg: Str = ...) -> Nil

断言两个值用 `!=` 比较不相等。

**参数**

- `actual` `Any`：实际值。
- `expected` `Any`：不应与之相等的值。
- `msg` `Str`：失败消息的可选前缀，默认为空串。

**返回值**

`Nil`：不相等时无副作用；相等时触发断言失败，消息含期望之外的值及非空前缀。

### approx(actual: Any, expected: Any, eps: Float, msg: Str = ...) -> Nil

断言数值近似相等，允许误差为 eps。

**参数**

- `actual` `Any`：实际数值（整数或浮点）。
- `expected` `Any`：期望数值（整数或浮点）。
- `eps` `Float`：允许的最大绝对误差。
- `msg` `Str`：失败消息的可选前缀，默认为空串。

**返回值**

`Nil`：当 `|actual - expected| <= eps` 时通过，否则触发断言失败并报告期望值、误差与实际值。

### is_true(cond: Bool, msg: Str = ...) -> Nil

断言条件为真。

**参数**

- `cond` `Bool`：待检查的条件。
- `msg` `Str`：失败消息的可选前缀，默认为空串。

**返回值**

`Nil`：cond 为 true 时通过，否则触发断言失败并报告 `expected true, got false`。

### is_false(cond: Bool, msg: Str = ...) -> Nil

断言条件为假。

**参数**

- `cond` `Bool`：待检查的条件。
- `msg` `Str`：失败消息的可选前缀，默认为空串。

**返回值**

`Nil`：cond 为 false 时通过，否则触发断言失败并报告 `expected false, got true`。

### fail(msg: Str) -> Nil

直接让当前测试断言失败。

**参数**

- `msg` `Str`：失败消息正文。

**返回值**

`Nil`：正常不返回；调用 assert(false, msg) 触发失败。
