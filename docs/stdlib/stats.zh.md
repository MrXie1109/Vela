## stats

<!-- 由 tools/gen_stdlib_docs.py 从 lib/std/stats.vela 的形式化注释自动生成，请勿手改。 -->

## 类型

### Dataset

描述统计数据集：包装一列浮点样本。

### Summary

一组样本的汇总统计结果。

## 函数

### dataset(xs: List(Float)) -> Dataset

构造数据集对象，供链式调用 Dataset 方法。

**参数**

- `xs` `List(Float)`：样本列表

**返回值**

`Dataset`：包装 xs 的 Dataset record

### summary

#### summary(xs: List(Float)) -> Result(Summary)

生成样本的汇总统计（个数、总和、均值、最小值、最大值）。

**参数**

- `xs` `List(Float)`：样本列表

**返回值**

`Result(Summary)`：Ok(汇总 record)；空列表为 Err("stats.summary: empty list")

#### summary(this: Dataset) -> (Dataset, Result(Summary))

返回数据集与汇总统计（空数据集为 Err）。

**参数**

- `this` `Dataset`：数据集（原样返回）

**返回值**

`(Dataset, Result(Summary))`：(this, Ok(汇总 record)) 或 (this, Err(消息))

### sum

#### sum(xs: List(Float)) -> Float

计算样本总和。

**参数**

- `xs` `List(Float)`：样本列表

**返回值**

`Float`：所有样本之和；空列表为 0.0

#### sum(this: Dataset) -> (Dataset, Float)

返回数据集与样本总和（空数据集为 0.0）。

**参数**

- `this` `Dataset`：数据集（原样返回）

**返回值**

`(Dataset, Float)`：(this, 所有样本之和)

### min

#### min(xs: List(Float)) -> Result(Float)

查找样本最小值。

**参数**

- `xs` `List(Float)`：样本列表

**返回值**

`Result(Float)`：Ok(最小值)；空列表为 Err("stats.min: empty list")

#### min(this: Dataset) -> (Dataset, Result(Float))

返回数据集与样本最小值（空数据集为 Err）。

**参数**

- `this` `Dataset`：数据集（原样返回）

**返回值**

`(Dataset, Result(Float))`：(this, Ok(最小值)) 或 (this, Err(消息))

### max

#### max(xs: List(Float)) -> Result(Float)

查找样本最大值。

**参数**

- `xs` `List(Float)`：样本列表

**返回值**

`Result(Float)`：Ok(最大值)；空列表为 Err("stats.max: empty list")

#### max(this: Dataset) -> (Dataset, Result(Float))

返回数据集与样本最大值（空数据集为 Err）。

**参数**

- `this` `Dataset`：数据集（原样返回）

**返回值**

`(Dataset, Result(Float))`：(this, Ok(最大值)) 或 (this, Err(消息))

### range

#### range(xs: List(Float)) -> Result(Float)

计算极差（最大值减最小值）。

**参数**

- `xs` `List(Float)`：样本列表

**返回值**

`Result(Float)`：Ok(max - min)；空列表为 Err("stats.range: empty list")

#### range(this: Dataset) -> (Dataset, Result(Float))

返回数据集与极差（最大值减最小值；空数据集为 Err）。

**参数**

- `this` `Dataset`：数据集（原样返回）

**返回值**

`(Dataset, Result(Float))`：(this, Ok(极差)) 或 (this, Err(消息))

### mean

#### mean(xs: List(Float)) -> Result(Float)

计算算术平均值。

**参数**

- `xs` `List(Float)`：样本列表

**返回值**

`Result(Float)`：Ok(总和 / 个数)；空列表为 Err("stats.mean: empty list")

#### mean(this: Dataset) -> (Dataset, Result(Float))

返回数据集与算术平均值（空数据集为 Err）。

**参数**

- `this` `Dataset`：数据集（原样返回）

**返回值**

`(Dataset, Result(Float))`：(this, Ok(均值)) 或 (this, Err(消息))

### median

#### median(xs: List(Float)) -> Result(Float)

计算中位数：排序后奇数个取正中间，偶数个取中间两数的算术平均。

**参数**

- `xs` `List(Float)`：样本列表

**返回值**

`Result(Float)`：Ok(中位数)；空列表为 Err("stats.median: empty list")

#### median(this: Dataset) -> (Dataset, Result(Float))

返回数据集与中位数（空数据集为 Err）。

**参数**

- `this` `Dataset`：数据集（原样返回）

**返回值**

`(Dataset, Result(Float))`：(this, Ok(中位数)) 或 (this, Err(消息))

### mode

#### mode(xs: List(Float)) -> Result(Float)

查找众数（出现次数最多的值），并列时取最小值。

**参数**

- `xs` `List(Float)`：样本列表

**返回值**

`Result(Float)`：Ok(众数)；空列表为 Err("stats.mode: empty list")

#### mode(this: Dataset) -> (Dataset, Result(Float))

返回数据集与众数（并列取最小值；空数据集为 Err）。

**参数**

- `this` `Dataset`：数据集（原样返回）

**返回值**

`(Dataset, Result(Float))`：(this, Ok(众数)) 或 (this, Err(消息))

### modes

#### modes(xs: List(Float)) -> Result(List(Float))

查找全部众数（出现次数最多的所有值），按升序排列。

**参数**

- `xs` `List(Float)`：样本列表

**返回值**

`Result(List(Float))`：Ok(升序的并列众数列表)；空列表为 Err("stats.mode: empty list")

#### modes(this: Dataset) -> (Dataset, Result(List(Float)))

返回数据集与全部众数（升序；空数据集为 Err）。

**参数**

- `this` `Dataset`：数据集（原样返回）

**返回值**

`(Dataset, Result(List(Float)))`：(this, Ok(升序众数列表)) 或 (this, Err(消息))

### variance

#### variance(xs: List(Float)) -> Result(Float)

计算总体方差（除以 n）。

**参数**

- `xs` `List(Float)`：样本列表

**返回值**

`Result(Float)`：Ok(各样本与均值之差的平方的平均值)；空列表为 Err("stats.variance: empty list")

#### variance(this: Dataset) -> (Dataset, Result(Float))

返回数据集与总体方差（空数据集为 Err）。

**参数**

- `this` `Dataset`：数据集（原样返回）

**返回值**

`(Dataset, Result(Float))`：(this, Ok(总体方差)) 或 (this, Err(消息))

### stddev

#### stddev(xs: List(Float)) -> Result(Float)

计算总体标准差（总体方差的平方根）。

**参数**

- `xs` `List(Float)`：样本列表

**返回值**

`Result(Float)`：Ok(sqrt(总体方差))；空列表为 Err("stats.variance: empty list")

#### stddev(this: Dataset) -> (Dataset, Result(Float))

返回数据集与总体标准差（空数据集为 Err）。

**参数**

- `this` `Dataset`：数据集（原样返回）

**返回值**

`(Dataset, Result(Float))`：(this, Ok(总体标准差)) 或 (this, Err(消息))

### percentile

#### percentile(xs: List(Float), p: Float) -> Result(Float)

计算百分位数（R-7 线性插值，同 numpy 默认）。

**参数**

- `xs` `List(Float)`：样本列表
- `p` `Float`：百分位，须在 [0, 100] 内且不为 NaN

**返回值**

`Result(Float)`：Ok(排序后按 rank = p/100*(n-1) 线性插值的结果)；空列表或 p 越界、为 NaN 时为 Err

#### percentile(this: Dataset, p: Float) -> (Dataset, Result(Float))

返回数据集与百分位数（R-7 线性插值；空数据集或 p 越界、为 NaN 时为 Err）。

**参数**

- `this` `Dataset`：数据集（原样返回）
- `p` `Float`：百分位，须在 [0, 100] 内且不为 NaN

**返回值**

`(Dataset, Result(Float))`：(this, Ok(百分位数)) 或 (this, Err(消息))
