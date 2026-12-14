## stats

Descriptive statistics. Pure Vela; the input is `List(Int)` or `List(Float)`
(`Int` is a subtype of `Float`, so one signature accepts both) and results are
`Float`.

Two entry points exist:

- Module functions: `stats.mean([1, 2, 3])`, `stats.percentile(xs, 90)`.
- A `Dataset` record: `ds = stats.dataset(xs); ds.mean(); ds.percentile(90)`.
  Methods return `(receiver, value)` and rebind a variable receiver.

Definitions:

- Empty list: `mean` / `median` / `mode` / `modes` / `variance` / `stddev` /
  `percentile` / `min` / `max` / `range` / `summary` give `Err`; `sum` gives
  `0.0`.
- `variance` / `stddev` are **population** statistics (divide by `n`, not
  `n - 1`).
- `median` of an even-length list averages the two middle values.
- `mode` breaks ties toward the smallest value; `modes` returns all tied modes
  in ascending order.
- `percentile` uses linear interpolation (R-7, numpy default):
  `rank = p / 100 * (n - 1)`, interpolating between neighbours. `p` must be in
  `[0, 100]`, otherwise `Err`.
- `NaN` / `Inf` are not sanitized and propagate by IEEE arithmetic.

```vela
import std.stats

xs = [2, 4, 4, 4, 5, 5, 7, 9]
print(Str(stats.mean(xs)))        # Ok(5.0)
print(Str(stats.median(xs)))      # Ok(4.5)
print(Str(stats.stddev(xs)))      # Ok(2.0)
```

### dataset(xs: List(Float)) -> Dataset
Wraps a list in a `Dataset` record `( xs: List(Float) )`.

### summary(xs: List(Float)) -> Result(Summary)
Returns `Ok((count, sum, mean, min, max))`; empty gives `Err`.

### sum(xs: List(Float)) -> Float
Total; the empty list gives `0.0`.

### min(xs: List(Float)) -> Result(Float)
Smallest element; empty gives `Err`.

### max(xs: List(Float)) -> Result(Float)
Largest element; empty gives `Err`.

### range(xs: List(Float)) -> Result(Float)
`max - min`; empty gives `Err`.

### mean(xs: List(Float)) -> Result(Float)
Arithmetic mean; empty gives `Err`.

### median(xs: List(Float)) -> Result(Float)
Middle value (average of the middle two when even); empty gives `Err`.

### mode(xs: List(Float)) -> Result(Float)
Most frequent value; ties pick the smallest; empty gives `Err`.

### modes(xs: List(Float)) -> Result(List(Float))
All most frequent values in ascending order; empty gives `Err`.

### variance(xs: List(Float)) -> Result(Float)
Population variance (divide by `n`); empty gives `Err`.

### stddev(xs: List(Float)) -> Result(Float)
Population standard deviation (`sqrt(variance)`); empty gives `Err`.

### percentile(xs: List(Float), p: Float) -> Result(Float)
Linear-interpolated percentile for `p` in `[0, 100]`; out-of-range, `NaN` or
empty input gives `Err`.

### Dataset methods
`Dataset` has the same operations as methods: `sum()` -> `Float`;
`min()` `max()` `range()` `mean()` `median()` `mode()` `modes()` `variance()`
`stddev()` `summary()` return `Result(...)`; `percentile(p)` returns
`Result(Float)`. The receiver is not mutated.

### Summary
Record with fields `count: Int`, `sum: Float`, `mean: Float`, `min: Float`,
`max: Float`.

```vela
import std.stats
import std.core

ds = stats.dataset([1, 2, 3, 4])
print(Str(ds.percentile(50)))     # Ok(2.5)
print(Str(ds.variance()))         # Ok(1.25)
sm = core.unwrap(stats.summary([1, 2, 3, 4]))
print(Str(sm.mean))               # 2.5
```
