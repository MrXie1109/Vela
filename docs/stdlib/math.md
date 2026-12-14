## math

```console
vela> import std.math
vela> print(Str(math.pi()))
3.141592653589793
```

### e() -> Float
Euler's number.

```console
vela> import std.math
vela> print(Str(math.e()))
2.718281828459045
```

### abs(x: 'T) -> 'T
Absolute value of an `Int` or a `Float`.

```console
vela> import std.math
vela> print(Str(math.abs(-3)))
3
```

### min(a: 'T, b: 'T) -> 'T
The smaller value.

```console
vela> import std.math
vela> print(Str(math.min(1, 2)))
1
```

### max(a: 'T, b: 'T) -> 'T
The larger value.

```console
vela> import std.math
vela> print(Str(math.max(1, 2)))
2
```

### clamp(x: 'T, lo: 'T, hi: 'T) -> 'T
Limits `x` to `[lo, hi]`.

```console
vela> import std.math
vela> print(Str(math.clamp(5, 0, 3)))
3
```

### sign(x: 'T) -> Int
`-1`, `0` or `1`.

```console
vela> import std.math
vela> print(Str(math.sign(-7)))
-1
```

### floor(x: Float) -> Float
Rounds down. The `Int` form `floor(x: Int) -> Int` returns the argument as is.

```console
vela> import std.math
vela> print(Str(math.floor(3.7)))
3.0
```

### ceil(x: Float) -> Float
Rounds up. The `Int` form `ceil(x: Int) -> Int` returns the argument as is.

```console
vela> import std.math
vela> print(Str(math.ceil(3.2)))
4.0
```

### round(x: Float) -> Float
Rounds to the nearest. The `Int` form `round(x: Int) -> Int` returns the
argument as is.

```console
vela> import std.math
vela> print(Str(math.round(3.5)))
4.0
```

### trunc(x: Float) -> Float
Truncates toward zero. The `Int` form `trunc(x: Int) -> Int` returns the
argument as is.

```console
vela> import std.math
vela> print(Str(math.trunc(-3.7)))
-3.0
```

### sqrt(x: Float) -> Float
Square root.

```console
vela> import std.math
vela> print(Str(math.sqrt(2.0)))
1.414213562373095
```

### cbrt(x: Float) -> Float
Cube root.

```console
vela> import std.math
vela> print(Str(math.cbrt(27.0)))
3.0
```

### pow(a: Float, b: Float) -> Float
`a` to the power `b`. The `Int` form `pow(a: Int, b: Int) -> Int` stays integral.

```console
vela> import std.math
vela> print(Str(math.pow(3.0, 2.0)))
9.0
vela> print(Str(math.pow(2, 10)))
1024
```

### isqrt(n: Int) -> Ok(Int) | Err(Str)
Integer square root, rounded down.

```console
vela> import std.math
vela> print(Str(math.isqrt(10)))
Ok(3)
```

### exp(x: Float) -> Float
`e` to the power `x`.

```console
vela> import std.math
vela> print(Str(math.exp(1.0)))
2.7182818284590446
```

### log(x: Float) -> Float
Natural logarithm.

```console
vela> import std.math
vela> print(Str(math.log(2.718281828459045)))
1.0
```

### log2(x: Float) -> Float
Base 2 logarithm.

```console
vela> import std.math
vela> print(Str(math.log2(8.0)))
3.0
```

### log10(x: Float) -> Float
Base 10 logarithm.

```console
vela> import std.math
vela> print(Str(math.log10(100.0)))
1.9999999999999996
```

### sin(x: Float) -> Float
Sine, in radians.

```console
vela> import std.math
vela> print(Str(math.sin(0.0)))
0.0
```

### cos(x: Float) -> Float
Cosine.

```console
vela> import std.math
vela> print(Str(math.cos(0.0)))
1.0
```

### tan(x: Float) -> Float
Tangent.

```console
vela> import std.math
vela> print(Str(math.tan(0.0)))
0.0
```

### asin(x: Float) -> Float
Arcsine.

```console
vela> import std.math
vela> print(Str(math.asin(0.0)))
0.0
```

### acos(x: Float) -> Float
Arccosine.

```console
vela> import std.math
vela> print(Str(math.acos(1.0)))
0.0
```

### atan(x: Float) -> Float
Arctangent.

```console
vela> import std.math
vela> print(Str(math.atan(1.0)))
0.7853981633974483
```

### atan2(y: Float, x: Float) -> Float
Two-argument arctangent that uses the quadrant.

```console
vela> import std.math
vela> print(Str(math.atan2(1.0, 1.0)))
0.7853981633974483
```

### hypot(a: Float, b: Float) -> Float
Hypotenuse length; avoids overflow on large inputs.

```console
vela> import std.math
vela> print(Str(math.hypot(3.0, 4.0)))
5.0
```

### gcd(a: Int, b: Int) -> Int
Greatest common divisor.

```console
vela> import std.math
vela> print(Str(math.gcd(12, 18)))
6
```

### lcm(a: Int, b: Int) -> Int
Least common multiple.

```console
vela> import std.math
vela> print(Str(math.lcm(4, 6)))
12
```

### factorial(n: Int) -> Ok(Int) | Err(Str)
Factorial. Big values widen to the big-integer form.

```console
vela> import std.math
vela> print(Str(math.factorial(5)))
Ok(120)
```

### is_nan(x: Float) -> Bool
Whether the value is NaN.

```console
vela> import std.math
vela> print(Str(math.is_nan(0.0 / 0.0)))
true
```

### is_inf(x: Float) -> Bool
Whether the value is infinite.

```console
vela> import std.math
vela> print(Str(math.is_inf(1.0 / 0.0)))
true
```

### lerp(a: 'T, b: 'T, t: 'T) -> 'T
Linear interpolation; `t` runs from 0 to 1.

```console
vela> import std.math
vela> print(Str(math.lerp(0.0, 10.0, 0.5)))
5.0
```

### deg_to_rad(d: Float) -> Float
Degrees to radians.

```console
vela> import std.math
vela> print(Str(math.deg_to_rad(180.0)))
3.141592653589793
```

### rad_to_deg(r: Float) -> Float
Radians to degrees.

```console
vela> import std.math
vela> print(Str(math.rad_to_deg(3.141592653589793)))
180.0
```

---
