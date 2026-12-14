## stats

描述统计。纯 Vela 实现；输入是 `List(Int)` 或 `List(Float)`（`Int` 是 `Float`
的子类型，一份签名都能收），结果统一是 `Float`。

两种入口并存：

- 模块函数：`stats.mean([1, 2, 3])`、`stats.percentile(xs, 90)`。
- `Dataset` record：`ds = stats.dataset(xs); ds.mean(); ds.percentile(90)`。
  方法返回 `(接收者, 返回值)`，对变量接收者调用会重绑。

口径：

- 空列表：`mean` / `median` / `mode` / `modes` / `variance` / `stddev` /
  `percentile` / `min` / `max` / `range` / `summary` 都给 `Err`；`sum` 给 `0.0`。
- `variance` / `stddev` 是**总体**口径（除以 `n`，不是 `n - 1`）。
- `median` 在偶数个时取中间两个的算术平均。
- `mode` 并列时取最小的值；`modes` 返回全部并列众数（升序）。
- `percentile` 用线性插值（R-7 / numpy 默认）：`rank = p / 100 * (n - 1)`，
  在相邻样本间按小数部分插值；`p` 必须在 `[0, 100]`，否则 `Err`。
- `NaN` / `Inf` 不做特殊清洗，按 IEEE 运算自然传播。

```vela
import std.stats

xs = [2, 4, 4, 4, 5, 5, 7, 9]
print(Str(stats.mean(xs)))        # Ok(5.0)
print(Str(stats.median(xs)))      # Ok(4.5)
print(Str(stats.stddev(xs)))      # Ok(2.0)
```

### dataset(xs: List(Float)) -> Dataset
把列表包成 `Dataset` record `( xs: List(Float) )`。

### summary(xs: List(Float)) -> Result(Summary)
返回 `Ok((count, sum, mean, min, max))`；空列表给 `Err`。

### sum(xs: List(Float)) -> Float
总和；空列表给 `0.0`。

### min(xs: List(Float)) -> Result(Float)
最小值；空列表给 `Err`。

### max(xs: List(Float)) -> Result(Float)
最大值；空列表给 `Err`。

### range(xs: List(Float)) -> Result(Float)
`max - min`；空列表给 `Err`。

### mean(xs: List(Float)) -> Result(Float)
算术平均；空列表给 `Err`。

### median(xs: List(Float)) -> Result(Float)
中位数（偶数个取中间两个的平均）；空列表给 `Err`。

### mode(xs: List(Float)) -> Result(Float)
众数；并列时取最小的值；空列表给 `Err`。

### modes(xs: List(Float)) -> Result(List(Float))
全部众数，升序；空列表给 `Err`。

### variance(xs: List(Float)) -> Result(Float)
总体方差（除以 `n`）；空列表给 `Err`。

### stddev(xs: List(Float)) -> Result(Float)
总体标准差（`sqrt(variance)`）；空列表给 `Err`。

### percentile(xs: List(Float), p: Float) -> Result(Float)
`p` 必须在 `[0, 100]` 内的线性插值分位数；越界、`NaN` 或空列表给 `Err`。

### Dataset 方法
`Dataset` 把同样的运算做成方法：`sum()` -> `Float`；`min()` `max()`
`range()` `mean()` `median()` `mode()` `modes()` `variance()` `stddev()`
`summary()` 返回 `Result(...)`；`percentile(p)` 返回 `Result(Float)`。
接收者不被改动。

### Summary
record 字段：`count: Int`、`sum: Float`、`mean: Float`、`min: Float`、
`max: Float`。

```vela
import std.stats
import std.core

ds = stats.dataset([1, 2, 3, 4])
print(Str(ds.percentile(50)))     # Ok(2.5)
print(Str(ds.variance()))         # Ok(1.25)
sm = core.unwrap(stats.summary([1, 2, 3, 4]))
print(Str(sm.mean))               # 2.5
```
