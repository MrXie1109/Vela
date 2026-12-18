## math

<!-- 由 tools/gen_stdlib_docs.py 从 lib/std/math.vela 的形式化注释自动生成，请勿手改。 -->

## 函数

### pi() -> Float

圆周率 π 的 Float 近似值。

**返回值**

`Float`：3.141592653589793

### e() -> Float

自然常数 e 的 Float 近似值。

**返回值**

`Float`：2.718281828459045

### abs(x: 'T) -> 'T

取数值的绝对值。

**类型参数**

- `'T`：Int 或 Float（支持与 0 比较及减法）

**参数**

- `x` `'T`：输入数值

**返回值**

`'T`：x < 0 时为 0 - x，否则为 x

### min(a: 'T, b: 'T) -> 'T

返回两个值中较小的一个，相等时返回 b。

**类型参数**

- `'T`：Int 或 Float（支持 < 比较）

**参数**

- `a` `'T`：第一个值
- `b` `'T`：第二个值

**返回值**

`'T`：a < b 时为 a，否则为 b

### max(a: 'T, b: 'T) -> 'T

返回两个值中较大的一个，相等时返回 b。

**类型参数**

- `'T`：Int 或 Float（支持 > 比较）

**参数**

- `a` `'T`：第一个值
- `b` `'T`：第二个值

**返回值**

`'T`：a > b 时为 a，否则为 b

### clamp(x: 'T, lo: 'T, hi: 'T) -> 'T

把数值夹到 [lo, hi] 区间内。

**类型参数**

- `'T`：Int 或 Float（支持 < 和 > 比较）

**参数**

- `x` `'T`：待夹取的值
- `lo` `'T`：下界
- `hi` `'T`：上界

**返回值**

`'T`：x < lo 时为 lo，x > hi 时为 hi，否则为 x

### sign(x: 'T) -> Int

判断数值的符号。

**类型参数**

- `'T`：Int 或 Float（支持与 0 比较）

**参数**

- `x` `'T`：输入数值

**返回值**

`Int`：负数 -1，正数 1，其余（零或 NaN）为 0

### floor

#### floor(x: Float) -> Float

向下取整为 Float。

**参数**

- `x` `Float`：输入实数

**返回值**

`Float`：不大于 x 的最大整数值（仍为 Float）

#### floor(x: Int) -> Int

整数的向下取整，原样返回。

**参数**

- `x` `Int`：输入整数

**返回值**

`Int`：x 本身

### ceil

#### ceil(x: Float) -> Float

向上取整为 Float。

**参数**

- `x` `Float`：输入实数

**返回值**

`Float`：不小于 x 的最小整数值（仍为 Float）

#### ceil(x: Int) -> Int

整数的向上取整，原样返回。

**参数**

- `x` `Int`：输入整数

**返回值**

`Int`：x 本身

### round

#### round(x: Float) -> Float

四舍五入为 Float，恰好 .5 时向远离零的方向取整。

**参数**

- `x` `Float`：输入实数

**返回值**

`Float`：最接近 x 的整数值（仍为 Float），如 round(0.5)=1.0、round(-0.5)=-1.0

#### round(x: Int) -> Int

整数的四舍五入，原样返回。

**参数**

- `x` `Int`：输入整数

**返回值**

`Int`：x 本身

### trunc

#### trunc(x: Float) -> Float

向零取整为 Float。

**参数**

- `x` `Float`：输入实数

**返回值**

`Float`：去掉小数部分后的整数值（仍为 Float）

#### trunc(x: Int) -> Int

整数的向零取整，原样返回。

**参数**

- `x` `Int`：输入整数

**返回值**

`Int`：x 本身

### sqrt(x: Float) -> Float

计算非负实数的平方根。

**参数**

- `x` `Float`：输入实数

**返回值**

`Float`：x 的平方根；x < 0 时为 NaN，x == 0 时为 0.0

### cbrt(x: Float) -> Float

计算实数的立方根（委托 C 库 cbrt）。

**参数**

- `x` `Float`：输入实数，可为负

**返回值**

`Float`：x 的立方根，保留负号与负零

### pow

#### pow(a: Int, b: Int) -> Int

计算整数的整数次幂（快速幂，精确计算）。

**参数**

- `a` `Int`：底数
- `b` `Int`：指数

**返回值**

`Int`：a^b；b < 0 时为 0，b == 0 时为 1（含 0^0）

#### pow(a: Float, b: Float) -> Float

计算浮点幂。

**参数**

- `a` `Float`：底数
- `b` `Float`：指数

**返回值**

`Float`：a^b；b == 0.0 时恒为 1.0，否则 a == 0.0 时恒为 0.0；负底数只在 b 为整数值时有实数值（偶数为正、奇数为负），否则为 NaN

### isqrt(n: Int) -> Result(Int)

计算整数的向下取整平方根。

**参数**

- `n` `Int`：非负整数

**返回值**

`Result(Int)`：Ok(满足 k*k <= n 的最大整数 k)；n < 0 时为 Err("isqrt: negative input")

### exp(y: Float) -> Float

计算 e 的 y 次幂（先按 ln2 缩放，再用 20 项泰勒级数）。

**参数**

- `y` `Float`：指数

**返回值**

`Float`：e^y 的 Float 近似值

### log(x: Float) -> Float

计算自然对数，定义域外的边界补齐 IEEE 特殊值。

**参数**

- `x` `Float`：输入实数

**返回值**

`Float`：x > 0 时为 ln x；x == 0 时为 -Inf；x < 0 时为 NaN

### log2(x: Float) -> Float

计算以 2 为底的对数。

**参数**

- `x` `Float`：输入实数

**返回值**

`Float`：log2(x)；边界行为同 log（0 为 -Inf，负数为 NaN）

### log10(x: Float) -> Float

计算以 10 为底的对数。

**参数**

- `x` `Float`：输入实数

**返回值**

`Float`：log10(x)；边界行为同 log（0 为 -Inf，负数为 NaN）

### sin(x: Float) -> Float

计算弧度角的正弦值（委托 C 库 sin）。

**参数**

- `x` `Float`：以弧度表示的角

**返回值**

`Float`：sin(x)

### cos(x: Float) -> Float

计算弧度角的余弦值（委托 C 库 cos）。

**参数**

- `x` `Float`：以弧度表示的角

**返回值**

`Float`：cos(x)

### tan(x: Float) -> Float

计算弧度角的正切值（委托 C 库 tan）。

**参数**

- `x` `Float`：以弧度表示的角

**返回值**

`Float`：tan(x)

### asin(x: Float) -> Float

计算反正弦值，返回弧度（委托 C 库 asin）。

**参数**

- `x` `Float`：正弦值，定义域 [-1, 1]

**返回值**

`Float`：弧度角 asin(x)；x 超出 [-1, 1] 时为 NaN

### acos(x: Float) -> Float

计算反余弦值，返回弧度（委托 C 库 acos）。

**参数**

- `x` `Float`：余弦值，定义域 [-1, 1]

**返回值**

`Float`：弧度角 acos(x)，落在 [0, π]；x 超出 [-1, 1] 时为 NaN

### atan(x: Float) -> Float

计算反正切值，返回弧度（委托 C 库 atan）。

**参数**

- `x` `Float`：正切值

**返回值**

`Float`：弧度角 atan(x)，落在 (-π/2, π/2)

### atan2(y: Float, x: Float) -> Float

按点 (x, y) 所在象限计算四象限反正切，返回弧度（委托 C 库 atan2）。

**参数**

- `y` `Float`：纵坐标
- `x` `Float`：横坐标

**返回值**

`Float`：弧度角 atan2(y, x)，落在 (-π, π]

### hypot(a: Float, b: Float) -> Float

计算直角三角形的斜边长度 sqrt(a² + b²)（委托 C 库 hypot，避免中间溢出）。

**参数**

- `a` `Float`：一条直角边
- `b` `Float`：另一条直角边

**返回值**

`Float`：sqrt(a² + b²)

### gcd(a: Int, b: Int) -> Int

计算两个整数的最大公约数。

**参数**

- `a` `Int`：第一个整数，可为负
- `b` `Int`：第二个整数，可为负

**返回值**

`Int`：非负最大公约数；gcd(0, 0) 为 0

### lcm(a: Int, b: Int) -> Int

计算两个整数的最小公倍数。

**参数**

- `a` `Int`：第一个整数，可为负
- `b` `Int`：第二个整数，可为负

**返回值**

`Int`：非负最小公倍数；任一参数为 0 时为 0

### factorial(n: Int) -> Result(Int)

计算非负整数的阶乘。

**参数**

- `n` `Int`：非负整数

**返回值**

`Result(Int)`：Ok(n!)（0! 为 1，溢出自动转大整数）；n < 0 时为 Err("factorial: negative input")

### is_nan(x: Float) -> Bool

判断浮点数是否为 NaN。

**参数**

- `x` `Float`：输入浮点数

**返回值**

`Bool`：x 为 NaN 时为 true，否则为 false

### is_inf(x: Float) -> Bool

判断浮点数是否为无穷大。

**参数**

- `x` `Float`：输入浮点数

**返回值**

`Bool`：x 为 +Inf 或 -Inf 时为 true；NaN 和有限值均为 false

### lerp(a: 'T, b: 'T, t: 'T) -> 'T

按比例 t 在 a 与 b 之间线性插值。

**类型参数**

- `'T`：支持加法、减法和乘法的数值类型（Int 或 Float）

**参数**

- `a` `'T`：t = 0 时的端点值
- `b` `'T`：t = 1 时的端点值
- `t` `'T`：插值比例，不限于 [0, 1]

**返回值**

`'T`：a + (b - a) * t

### deg_to_rad(d: Float) -> Float

把角度从度换算为弧度。

**参数**

- `d` `Float`：以度为单位的角

**返回值**

`Float`：对应的弧度值（d * 0.017453292519943295）

### rad_to_deg(r: Float) -> Float

把角度从弧度换算为度。

**参数**

- `r` `Float`：以弧度表示的角

**返回值**

`Float`：对应的度数值（r * 57.29577951308232）
