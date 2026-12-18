## bench

<!-- 由 tools/gen_stdlib_docs.py 从 lib/std/bench.vela 的形式化注释自动生成，请勿手改。 -->

## 函数

### measure(f: Fn() -> Any, reps: Int = ..., warmup: Int = ...) -> Result((Int, Int, Int))

预热后多次运行零参函数并统计单次调用耗时。

**参数**

- `f` `Fn() -> Any`：每次被测的零参函数，返回值被忽略。
- `reps` `Int`：计时样本数，默认 30；小于 1 时为错误。
- `warmup` `Int`：不计时的预热调用次数，默认 3；小于等于 0 时不预热。

**返回值**

`Result((Int, Int, Int))`：样本使用 time.now_ns 计时，返回 Ok((最小值, 索引 reps / 2 的样本, 最大值))，单位纳秒；偶数个样本时中位项取偏大者，reps < 1 时返回 Err。
