## test

Test assertions for use with `vela test`. Test files are `*_test.vela` under the project's `tests/` directory; every zero-argument top-level function whose name starts with `test_` is a case. `vela test` calls them in definition order, and a failed assertion only fails that one case.

[//]: # (stdlib/test/01.vela)
```console
vela> import std.test
vela> test.eq(1 + 1, 2)
vela> test.eq("a" + "b", "ab", "字符串拼接")
```

A failure message carries the expected value, the actual value and the optional prefix:

```text
test.eq(1 + 1, 3, "算术")    # RuntimeError: 算术: expected 3, got 2
```

### eq(actual: Any, expected: Any, msg: Str = "") -> Nil
Passes when `actual == expected`, otherwise the assertion fails. `Str` values are quoted in the message, so `"a"` and `a` stay distinguishable.

### neq(actual: Any, expected: Any, msg: Str = "") -> Nil
Passes when `actual != expected`, otherwise the assertion fails.

### approx(actual: Any, expected: Any, eps: Float, msg: Str = "") -> Nil
Passes when `|actual - expected| <= eps`. Use it for floats instead of `eq`.

[//]: # (stdlib/test/02.vela)
```console
vela> import std.test
vela> test.approx(0.1 + 0.2, 0.3, 0.00001)
vela> test.neq(1, 2)
vela> test.is_true(1 < 2)
vela> test.is_false(1 > 2)
```

### is_true(cond: Bool, msg: Str = "") -> Nil
Passes when `cond` is true, otherwise the assertion fails.

### is_false(cond: Bool, msg: Str = "") -> Nil
Passes when `cond` is false, otherwise the assertion fails.

### fail(msg: Str) -> Nil
Fails the current case with `msg`.

---

[Back to standard library](README.md)
