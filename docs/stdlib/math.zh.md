## math

```console
vela> import std.math
vela> print(Str(math.pi()))
3.141592653589793
```

### e() -> Float
自然常数。

```console
vela> import std.math
vela> print(Str(math.e()))
2.718281828459045
```

### abs(x: 'T) -> 'T
`Int` 或 `Float` 的绝对值。

```console
vela> import std.math
vela> print(Str(math.abs(-3)))
3
```

### min(a: 'T, b: 'T) -> 'T
较小者。

```console
vela> import std.math
vela> print(Str(math.min(1, 2)))
1
```

### max(a: 'T, b: 'T) -> 'T
较大者。

```console
vela> import std.math
vela> print(Str(math.max(1, 2)))
2
```

### clamp(x: 'T, lo: 'T, hi: 'T) -> 'T
夹到 `[lo, hi]`。

```console
vela> import std.math
vela> print(Str(math.clamp(5, 0, 3)))
3
```

### sign(x: 'T) -> Int
符号：`-1` / `0` / `1`。

```console
vela> import std.math
vela> print(Str(math.sign(-7)))
-1
```

### floor(x: Float) -> Float
向下取整。`Int` 版本 `floor(x: Int) -> Int` 原样返回。

```console
vela> import std.math
vela> print(Str(math.floor(3.7)))
3.0
```

### ceil(x: Float) -> Float
向上取整。`Int` 版本 `ceil(x: Int) -> Int` 原样返回。

```console
vela> import std.math
vela> print(Str(math.ceil(3.2)))
4.0
```

### round(x: Float) -> Float
四舍五入。`Int` 版本 `round(x: Int) -> Int` 原样返回。

```console
vela> import std.math
vela> print(Str(math.round(3.5)))
4.0
```

### trunc(x: Float) -> Float
向零截断。`Int` 版本 `trunc(x: Int) -> Int` 原样返回。

```console
vela> import std.math
vela> print(Str(math.trunc(-3.7)))
-3.0
```

### sqrt(x: Float) -> Float
平方根。

```console
vela> import std.math
vela> print(Str(math.sqrt(2.0)))
1.414213562373095
```

### cbrt(x: Float) -> Float
立方根。

```console
vela> import std.math
vela> print(Str(math.cbrt(27.0)))
3.0
```

### pow(a: Float, b: Float) -> Float
`a` 的 `b` 次方。`Int` 版本 `pow(a: Int, b: Int) -> Int` 走整数乘方。

```console
vela> import std.math
vela> print(Str(math.pow(3.0, 2.0)))
9.0
vela> print(Str(math.pow(2, 10)))
1024
```

### isqrt(n: Int) -> Ok(Int) | Err(Str)
整数平方根，向下取整。

```console
vela> import std.math
vela> print(Str(math.isqrt(10)))
Ok(3)
```

### exp(x: Float) -> Float
`e` 的 `x` 次方。

```console
vela> import std.math
vela> print(Str(math.exp(1.0)))
2.7182818284590446
```

### log(x: Float) -> Float
自然对数。

```console
vela> import std.math
vela> print(Str(math.log(2.718281828459045)))
1.0
```

### log2(x: Float) -> Float
以 2 为底。

```console
vela> import std.math
vela> print(Str(math.log2(8.0)))
3.0
```

### log10(x: Float) -> Float
以 10 为底。

```console
vela> import std.math
vela> print(Str(math.log10(100.0)))
1.9999999999999996
```

### sin(x: Float) -> Float
正弦，弧度。

```console
vela> import std.math
vela> print(Str(math.sin(0.0)))
0.0
```

### cos(x: Float) -> Float
余弦。

```console
vela> import std.math
vela> print(Str(math.cos(0.0)))
1.0
```

### tan(x: Float) -> Float
正切。

```console
vela> import std.math
vela> print(Str(math.tan(0.0)))
0.0
```

### asin(x: Float) -> Float
反正弦。

```console
vela> import std.math
vela> print(Str(math.asin(0.0)))
0.0
```

### acos(x: Float) -> Float
反余弦。

```console
vela> import std.math
vela> print(Str(math.acos(1.0)))
0.0
```

### atan(x: Float) -> Float
反正切。

```console
vela> import std.math
vela> print(Str(math.atan(1.0)))
0.7853981633974483
```

### atan2(y: Float, x: Float) -> Float
两参反正切，用象限。

```console
vela> import std.math
vela> print(Str(math.atan2(1.0, 1.0)))
0.7853981633974483
```

### hypot(a: Float, b: Float) -> Float
直角三角形斜边，大数不溢出。

```console
vela> import std.math
vela> print(Str(math.hypot(3.0, 4.0)))
5.0
```

### gcd(a: Int, b: Int) -> Int
最大公约数。

```console
vela> import std.math
vela> print(Str(math.gcd(12, 18)))
6
```

### lcm(a: Int, b: Int) -> Int
最小公倍数。

```console
vela> import std.math
vela> print(Str(math.lcm(4, 6)))
12
```

### factorial(n: Int) -> Ok(Int) | Err(Str)
阶乘。超过整型范围时转大整数。

```console
vela> import std.math
vela> print(Str(math.factorial(5)))
Ok(120)
```

### is_nan(x: Float) -> Bool
是不是 NaN。

```console
vela> import std.math
vela> print(Str(math.is_nan(0.0 / 0.0)))
true
```

### is_inf(x: Float) -> Bool
是不是无穷。

```console
vela> import std.math
vela> print(Str(math.is_inf(1.0 / 0.0)))
true
```

### lerp(a: 'T, b: 'T, t: 'T) -> 'T
线性插值，`t` 从 0 到 1。

```console
vela> import std.math
vela> print(Str(math.lerp(0.0, 10.0, 0.5)))
5.0
```

### deg_to_rad(d: Float) -> Float
角度转弧度。

```console
vela> import std.math
vela> print(Str(math.deg_to_rad(180.0)))
3.141592653589793
```

### rad_to_deg(r: Float) -> Float
弧度转角度。

```console
vela> import std.math
vela> print(Str(math.rad_to_deg(3.141592653589793)))
180.0
```

---
