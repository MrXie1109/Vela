## test

测试断言，配合 `vela test` 使用。测试文件是 `*_test.vela`，放在项目根的 `tests/` 下；顶层定义里名字以 `test_` 开头的零参函数就是用例，`vela test` 按定义顺序逐个调用，断言失败只会让这一条用例失败。

[//]: # (stdlib/test/01.vela)
```console
vela> import std.test
vela> test.eq(1 + 1, 2)
vela> test.eq("a" + "b", "ab", "字符串拼接")
```

失败的消息带期望值、实际值和可选的前缀：

```text
test.eq(1 + 1, 3, "算术")    # RuntimeError: 算术: expected 3, got 2
```

### eq(actual: Any, expected: Any, msg: Str = "") -> Nil
`actual == expected` 成立则通过，否则断言失败。`Str` 值在消息里带引号，`"a"` 和 `a` 分得清。

### neq(actual: Any, expected: Any, msg: Str = "") -> Nil
`actual != expected` 成立则通过，否则断言失败。

### approx(actual: Any, expected: Any, eps: Float, msg: Str = "") -> Nil
`|actual - expected| <= eps` 则通过。浮点比较用它，别用 `eq`。

[//]: # (stdlib/test/02.vela)
```console
vela> import std.test
vela> test.approx(0.1 + 0.2, 0.3, 0.00001)
vela> test.neq(1, 2)
vela> test.is_true(1 < 2)
vela> test.is_false(1 > 2)
```

### is_true(cond: Bool, msg: Str = "") -> Nil
`cond` 为真则通过，否则断言失败。

### is_false(cond: Bool, msg: Str = "") -> Nil
`cond` 为假则通过，否则断言失败。

### fail(msg: Str) -> Nil
直接让当前用例失败，消息是 `msg`。

---

[返回标准库](README.zh.md)
