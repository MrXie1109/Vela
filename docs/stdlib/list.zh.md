## list

```console
vela> import std.list
vela> print(Str(list.map([1, 2, 3], fn(x) = x * 2)))
[2, 4, 6]
```

### filter(xs: List('T), f: ('T) -> Bool) -> List('T)
保留 `f` 为真的元素。

```console
vela> import std.list
vela> print(Str(list.filter([1, 2, 3, 4], fn(x) = x % 2 == 0)))
[2, 4]
```

### fold(xs: List('T), init: 'U, f: ('U, 'T) -> 'U) -> 'U
从左到右累积。`f` 第一个参数是累积值。

```console
vela> import std.list
vela> print(Str(list.fold([1, 2, 3], 0, fn(a, x) = a + x)))
6
```

### reverse(xs: List('T)) -> List('T)
倒序。

```console
vela> import std.list
vela> print(Str(list.reverse([1, 2, 3])))
[3, 2, 1]
```

### take(xs: List('T), n: Int) -> List('T)
前 `n` 个。`n <= 0` 给空表。

```console
vela> import std.list
vela> print(Str(list.take([1, 2, 3], 2)))
[1, 2]
```

### drop(xs: List('T), n: Int) -> List('T)
丢掉前 `n` 个。

```console
vela> import std.list
vela> print(Str(list.drop([1, 2, 3], 1)))
[2, 3]
```

### take_while(xs: List('T), f: ('T) -> Bool) -> List('T)
从头开始取，直到 `f` 为假。

```console
vela> import std.list
vela> print(Str(list.take_while([1, 2, 3, 1], fn(x) = x < 3)))
[1, 2]
```

### drop_while(xs: List('T), f: ('T) -> Bool) -> List('T)
丢掉开头满足 `f` 的部分。

```console
vela> import std.list
vela> print(Str(list.drop_while([1, 2, 3, 1], fn(x) = x < 3)))
[3, 1]
```

### concat(xss: List(List('T))) -> List('T)
展平一层。

```console
vela> import std.list
vela> print(Str(list.concat([[1], [2, 3]])))
[1, 2, 3]
```

### flatten(xss: List(List('T))) -> List('T)
同 `concat`。

```console
vela> import std.list
vela> print(Str(list.flatten([[1], [2]])))
[1, 2]
```

### flat_map(xs: List('T), f: ('T) -> List('U)) -> List('U)
映射后展平一层。

```console
vela> import std.list
vela> print(Str(list.flat_map([1, 2], fn(x) = [x, x])))
[1, 1, 2, 2]
```

### any(xs: List('T), f: ('T) -> Bool) -> Bool
有一个满足就真。空表给 `false`。

```console
vela> import std.list
vela> print(Str(list.any([1, 2], fn(x) = x > 1)))
true
```

### all(xs: List('T), f: ('T) -> Bool) -> Bool
全都满足才真。空表给 `true`。

```console
vela> import std.list
vela> print(Str(list.all([1, 2], fn(x) = x > 0)))
true
```

### find(xs: List('T), f: ('T) -> Bool, d: 'T) -> 'T
第一个满足的，没有就给 `d`。

```console
vela> import std.list
vela> print(Str(list.find([1, 2, 3], fn(x) = x > 1, 0)))
2
```

### contains(xs: List('T), x: 'T) -> Bool
有没有这个元素。结构相等。

```console
vela> import std.list
vela> print(Str(list.contains([1, 2], 2)))
true
```

### index_of(xs: List('T), x: 'T) -> Int
第一次出现的下标，没有给 `-1`。

```console
vela> import std.list
vela> print(Str(list.index_of(["a", "b"], "b")))
1
```

### position(xs: List('T), f: ('T) -> Bool) -> Int
第一个满足 `f` 的下标，没有给 `-1`。

```console
vela> import std.list
vela> print(Str(list.position([1, 2, 3], fn(x) = x > 1)))
1
```

### zip(a: List('T), b: List('U)) -> List(('T, 'U))
配对，长度取最短。

```console
vela> import std.list
vela> print(Str(list.zip([1, 2], [10, 20])))
[(1, 10), (2, 20)]
```

### enumerate(xs: List('T)) -> List((Int, 'T))
每个元素带上下标。

```console
vela> import std.list
vela> print(Str(list.enumerate(["a", "b"])))
[(0, "a"), (1, "b")]
```

### chunks(xs: List('T), n: Int) -> List(List('T))
每 `n` 个切一片，最后一片可能不足。

```console
vela> import std.list
vela> print(Str(list.chunks([1, 2, 3, 4, 5], 2)))
[[1, 2], [3, 4], [5]]
```

### windows(xs: List('T), n: Int) -> List(List('T))
长度 `n` 的滑动窗口。

```console
vela> import std.list
vela> print(Str(list.windows([1, 2, 3], 2)))
[[1, 2], [2, 3]]
```

### partition(xs: List('T), f: ('T) -> Bool) -> (List('T), List('T))
分成（满足的，不满足的）。

```console
vela> import std.list
vela> print(Str(list.partition([1, 2, 3], fn(x) = x % 2 == 0)))
([2], [1, 3])
```

### dedup(xs: List('T)) -> List('T)
去掉相邻重复。

```console
vela> import std.list
vela> print(Str(list.dedup([1, 1, 2, 2, 1])))
[1, 2, 1]
```

### unique(xs: List('T)) -> List('T)
去掉所有重复，保留首次出现。

```console
vela> import std.list
vela> print(Str(list.unique([1, 2, 1, 3])))
[1, 2, 3]
```

### intersperse(xs: List('T), sep: 'T) -> List('T)
元素之间插入 `sep`。

```console
vela> import std.list
vela> print(Str(list.intersperse([1, 2, 3], 0)))
[1, 0, 2, 0, 3]
```

### scan(xs: List('T), init: 'U, f: ('U, 'T) -> 'U) -> List('U)
累积的每一步，含初值。

```console
vela> import std.list
vela> print(Str(list.scan([1, 2, 3], 0, fn(a, x) = a + x)))
[0, 1, 3, 6]
```

### repeat(x: 'T, n: Int) -> List('T)
重复 `n` 次。

```console
vela> import std.list
vela> print(Str(list.repeat("x", 3)))
["x", "x", "x"]
```

### slice(xs: List('T), start: Int, stop: Int) -> List('T)
半开区间 `[start, stop)`。越界自动裁到边界。

```console
vela> import std.list
vela> print(Str(list.slice([1, 2, 3, 4], 1, 3)))
[2, 3]
```

### insert(xs: List('T), i: Int, x: 'T) -> List('T)
在下标 `i` 处插入 `x`。

```console
vela> import std.list
vela> print(Str(list.insert([1, 3], 1, 2)))
[1, 2, 3]
```

### remove_at(xs: List('T), i: Int) -> List('T)
删掉下标 `i`。

```console
vela> import std.list
vela> print(Str(list.remove_at([1, 2, 3], 1)))
[1, 3]
```

### swap(xs: List('T), i: Int, j: Int) -> List('T)
交换两个位置。

```console
vela> import std.list
vela> print(Str(list.swap([1, 2, 3], 0, 2)))
[3, 2, 1]
```

### first(xs: List('T), d: 'T) -> 'T
第一个，空表给 `d`。

```console
vela> import std.list
vela> print(Str(list.first([1, 2], 0)))
1
```

### last(xs: List('T), d: 'T) -> 'T
最后一个，空表给 `d`。

```console
vela> import std.list
vela> print(Str(list.last([1, 2], 0)))
2
```

### init(xs: List('T)) -> List('T)
去掉最后一个。

```console
vela> import std.list
vela> print(Str(list.init([1, 2, 3])))
[1, 2]
```

### tail(xs: List('T)) -> List('T)
去掉第一个。

```console
vela> import std.list
vela> print(Str(list.tail([1, 2, 3])))
[2, 3]
```

### nth(xs: List('T), i: Int, d: 'T) -> 'T
第 `i` 个，越界给 `d`。

```console
vela> import std.list
vela> print(Str(list.nth([1, 2], 5, 0)))
0
```

### sum(xs: List(Int)) -> Int
求和。空表给 0。

```console
vela> import std.list
vela> print(Str(list.sum([1, 2, 3])))
6
```

### product(xs: List(Int)) -> Int
求积。空表给 1。

```console
vela> import std.list
vela> print(Str(list.product([2, 3, 4])))
24
```

### min_by(xs: List('T), f: ('T) -> Int) -> 'T
按 `f` 最小的元素。空表报错。

```console
vela> import std.list
vela> print(Str(list.min_by([3, 1, 2], fn(x) = x)))
1
```

### max_by(xs: List('T), f: ('T) -> Int) -> 'T
按 `f` 最大的元素。空表报错。

```console
vela> import std.list
vela> print(Str(list.max_by([3, 1, 2], fn(x) = x)))
3
```

### frequencies(xs: List('T)) -> Map('T, Int)
每个值出现几次。

```console
vela> import std.list
vela> print(Str(list.frequencies(["a", "b", "a"])))
{"a": 2, "b": 1}
```

### starts_with(xs: List('T), p: List('T)) -> Bool
是否以 `p` 开头。

```console
vela> import std.list
vela> print(Str(list.starts_with([1, 2, 3], [1, 2])))
true
```

### ends_with(xs: List('T), p: List('T)) -> Bool
是否以 `p` 结尾。

```console
vela> import std.list
vela> print(Str(list.ends_with([1, 2, 3], [3])))
true
```

### sort(xs: List('T)) -> List('T)
自然序。全是数字或全是 `Str`。

```console
vela> import std.list
vela> print(Str(list.sort([3, 1, 2])))
[1, 2, 3]
```

### sort_by(xs: List('T), f: ('T) -> Int) -> List('T)
按 `f` 给的键排序，稳定。

```console
vela> import std.list
vela> print(Str(list.sort_by([3, 1], fn(x) = 0 - x)))
[3, 1]
```

---
