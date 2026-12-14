## core

`std.core` 是标准库的核心集合模块：`Result` 类型及其组合子、`List` 函数、`Map`
函数唯一的家。它是一个模块，不是聚合——`std.core`、`std.core`、`std.core`
这三个旧模块路径已经移除。

```vela
import std.core
```

一切都走 `core.` 前缀：`core.is_ok(...)`、`core.map(...)`、`core.get(...)`。
`Result` 类型与构造器 `Ok` / `Err` 直接导出，所以
`import std.core (Result, Ok, Err)` 可用。

集合永远是第一个参数：`core.map(xs, f)`、`core.has(m, k)`。

### 重载

有几个名字不止一种形态，按第一个实参的类型重载：

| 调用 | 解析到 |
|---|---|
| `core.map(r, f)`，`r: Result` | `Result` 的 map |
| `core.map(xs, f)`，`xs: List` | `List` 的 map |
| `core.flatten(r)`，`r: Result` | `Result` 的 flatten |
| `core.flatten(xss)`，`xss: List` | `List` 的 flatten |
| `core.filter(xs, f)`，`xs: List` | `List` 的 filter |
| `core.filter(m, f)`，`m: Map` | `Map` 的 filter |

没有 `core.list.*`、`core.map.*`、`core.result.*` 这样的命名空间。Map 专属的
函数（`core.get`、`core.set`、`core.keys`、`core.merge` 等）就是普通的
`core.` 函数。

```console
vela> import std.core
vela> print(Str(core.map(Ok(2), fn(x) = x * 10)))
Ok(20)
vela> print(Str(core.map([1, 2], fn(x) = x * 10)))
[10, 20]
vela> print(Str(core.flatten(Ok(Ok(1)))))
Ok(1)
vela> print(Str(core.flatten([[1], [2]])))
[1, 2]
vela> print(Str(core.filter([1, 2, 3], fn(x) = x > 1)))
[2, 3]
vela> print(Str(core.filter({"a": 1, "b": 2}, fn(k, v) = v > 1)))
{"b": 2}
```

## Result

全语言唯一的 `Result(T) = Ok(T) | Err(Str)` 定义。其他标准库模块从
`std.core` 导入 `Result`，不再各自声明，所以所有 `Ok` / `Err` 都能直接喂给
这里的组合子。`Err` 里永远是 `Str`；组合子只做变换，不替调用方决定怎么处理
错误。只有 `unwrap` / `unwrap_err` 在错误一侧会触发运行时诊断（panic）。

```vela
import std.core

half(x: Int) -> Result(Int) =
  if x % 2 == 0 then Ok(x / 2) else Err("odd")

r = core.and_then(core.map(Ok(8), fn(x) = x + 2), half)
print(Str(r))                      # Ok(5)
```

### Result, Ok, Err
类型与两个构造器。

### is_ok(r: Result('T)) -> Bool
`Ok` 给 `true`，`Err` 给 `false`。不取值。

### is_err(r: Result('T)) -> Bool
`Err` 给 `true`，`Ok` 给 `false`。

### unwrap(r: Result('T)) -> 'T
取出 `Ok` 的值；`Err` 时把错误消息当诊断抛出（panic）。

### unwrap_err(r: Result('T)) -> Str
取出 `Err` 的消息；在 `Ok` 上调用是调用方逻辑错误，触发 panic。

### unwrap_or(r: Result('T), default: 'T) -> 'T
`Ok` 取原值，`Err` 给 `default`。

### unwrap_or_else(r: Result('T), f: Fn(Str) -> 'T) -> 'T
`Ok` 取原值，`Err` 时用错误消息算 `f(message)`。`f` 只在 `Err` 时调用。

### map(r: Result('T), f: Fn('T) -> 'U) -> Result('U)
变换 `Ok` 里的值；`Err` 原样穿过。

### map_err(r: Result('T), f: Fn(Str) -> Str) -> Result('T)
变换 `Err` 里的消息；`Ok` 原样穿过。

### and_then(r: Result('T), f: Fn('T) -> Result('U)) -> Result('U)
接一段可能失败的计算：`Ok(v)` 喂给 `f(v)`，`Err` 原样穿过。

### or_else(r: Result('T), f: Fn(Str) -> Result('T)) -> Result('T)
失败时的补救：`Err(e)` 喂给 `f(e)`，`Ok` 原样穿过。

### flatten(r: Result(Result('T))) -> Result('T)
两层 `Result` 压平一层。

### collect(rs: List(Result('T))) -> Result(List('T))
把一串 `Result` 收成一个装列表的 `Result`：全 `Ok` 得 `Ok(List)`，遇到第一个
`Err` 就停在那个 `Err` 上。空表给 `Ok([])`。

```vela
import std.core

print(Str(core.collect([Ok(1), Ok(2)])))          # Ok([1, 2])
print(Str(core.collect([Ok(1), Err("no"), Ok(3)]))) # Err("no")
print(Str(core.map_err(Err("bad"), fn(e) = "x: " + e))) # Err("x: bad")
```

## List

List 函数都以列表为第一个参数，返回新列表（或一个值），不修改输入。与 Map
同名的函数走重载——见[重载](#重载)。

### map(xs: List('T), f: Fn('T) -> 'U) -> List('U)
对每个元素应用 `f`，顺序不变。

```console
vela> import std.core
vela> print(Str(core.map([1, 2, 3], fn(x) = x * 2)))
[2, 4, 6]
```

### filter(xs: List('T), f: Fn('T) -> Bool) -> List('T)
保留 `f` 为真的元素。

```console
vela> import std.core
vela> print(Str(core.filter([1, 2, 3, 4], fn(x) = x % 2 == 0)))
[2, 4]
```

### fold(xs: List('T), init: 'U, f: Fn('U, 'T) -> 'U) -> 'U
从左到右累积。`f` 第一个参数是累积值。

```console
vela> import std.core
vela> print(Str(core.fold([1, 2, 3], 0, fn(a, x) = a + x)))
6
```

### reverse(xs: List('T)) -> List('T)
倒序。

```console
vela> import std.core
vela> print(Str(core.reverse([1, 2, 3])))
[3, 2, 1]
```

### take(xs: List('T), n: Int) -> List('T)
前 `n` 个。`n <= 0` 给空表。

```console
vela> import std.core
vela> print(Str(core.take([1, 2, 3], 2)))
[1, 2]
```

### drop(xs: List('T), n: Int) -> List('T)
丢掉前 `n` 个。

```console
vela> import std.core
vela> print(Str(core.drop([1, 2, 3], 1)))
[2, 3]
```

### take_while(xs: List('T), f: Fn('T) -> Bool) -> List('T)
从头开始取，直到 `f` 为假。

```console
vela> import std.core
vela> print(Str(core.take_while([1, 2, 3, 1], fn(x) = x < 3)))
[1, 2]
```

### drop_while(xs: List('T), f: Fn('T) -> Bool) -> List('T)
丢掉开头满足 `f` 的部分。

```console
vela> import std.core
vela> print(Str(core.drop_while([1, 2, 3, 1], fn(x) = x < 3)))
[3, 1]
```

### concat(xss: List(List('T))) -> List('T)
展平一层。

```console
vela> import std.core
vela> print(Str(core.concat([[1], [2, 3]])))
[1, 2, 3]
```

### flatten(xss: List(List('T))) -> List('T)
同 `concat`。

```console
vela> import std.core
vela> print(Str(core.flatten([[1], [2]])))
[1, 2]
```

### flat_map(xs: List('T), f: Fn('T) -> List('U)) -> List('U)
映射后展平一层。

```console
vela> import std.core
vela> print(Str(core.flat_map([1, 2], fn(x) = [x, x])))
[1, 1, 2, 2]
```

### any(xs: List('T), f: Fn('T) -> Bool) -> Bool
有一个满足就真。空表给 `false`。

```console
vela> import std.core
vela> print(Str(core.any([1, 2], fn(x) = x > 1)))
true
```

### all(xs: List('T), f: Fn('T) -> Bool) -> Bool
全都满足才真。空表给 `true`。

```console
vela> import std.core
vela> print(Str(core.all([1, 2], fn(x) = x > 0)))
true
```

### find(xs: List('T), f: Fn('T) -> Bool) -> Int
第一个满足 `f` 的下标，找不到给 `-1`；要元素就 `xs[下标]`。

```console
vela> import std.core
vela> print(Str(core.find([1, 2, 3], fn(x) = x > 1)))
1
```

### contains(xs: List('T), x: 'T) -> Bool
有没有这个元素。结构相等。

```console
vela> import std.core
vela> print(Str(core.contains([1, 2], 2)))
true
```

### index_of(xs: List('T), x: 'T) -> Int
第一次出现的下标，没有给 `-1`。

```console
vela> import std.core
vela> print(Str(core.index_of(["a", "b"], "b")))
1
```

### position(xs: List('T), f: Fn('T) -> Bool) -> Int
第一个满足 `f` 的下标，没有给 `-1`。

```console
vela> import std.core
vela> print(Str(core.position([1, 2, 3], fn(x) = x > 1)))
1
```

### zip(a: List('T), b: List('U)) -> List(('T, 'U))
配对，长度取最短。

```console
vela> import std.core
vela> print(Str(core.zip([1, 2], [10, 20])))
[(1, 10), (2, 20)]
```

### enumerate(xs: List('T)) -> List((Int, 'T))
每个元素带上下标。

```console
vela> import std.core
vela> print(Str(core.enumerate(["a", "b"])))
[(0, "a"), (1, "b")]
```

### chunks(xs: List('T), n: Int) -> Result(List(List('T)))
每 `n` 个切一片，最后一片可能不足。

```console
vela> import std.core
vela> print(Str(core.chunks([1, 2, 3, 4, 5], 2)))
Ok([[1, 2], [3, 4], [5]])
```

### windows(xs: List('T), n: Int) -> Result(List(List('T)))
长度 `n` 的滑动窗口。

```console
vela> import std.core
vela> print(Str(core.windows([1, 2, 3], 2)))
Ok([[1, 2], [2, 3]])
```

### partition(xs: List('T), f: Fn('T) -> Bool) -> (List('T), List('T))
分成（满足的，不满足的）。

```console
vela> import std.core
vela> print(Str(core.partition([1, 2, 3], fn(x) = x % 2 == 0)))
([2], [1, 3])
```

### dedup(xs: List('T)) -> List('T)
去掉相邻重复。

```console
vela> import std.core
vela> print(Str(core.dedup([1, 1, 2, 2, 1])))
[1, 2, 1]
```

### unique(xs: List('T)) -> List('T)
去掉所有重复，保留首次出现。

```console
vela> import std.core
vela> print(Str(core.unique([1, 2, 1, 3])))
[1, 2, 3]
```

### intersperse(xs: List('T), sep: 'T) -> List('T)
元素之间插入 `sep`。

```console
vela> import std.core
vela> print(Str(core.intersperse([1, 2, 3], 0)))
[1, 0, 2, 0, 3]
```

### scan(xs: List('T), init: 'U, f: Fn('U, 'T) -> 'U) -> List('U)
累积的每一步，含初值。

```console
vela> import std.core
vela> print(Str(core.scan([1, 2, 3], 0, fn(a, x) = a + x)))
[0, 1, 3, 6]
```

### repeat(x: 'T, n: Int) -> List('T)
重复 `n` 次。

```console
vela> import std.core
vela> print(Str(core.repeat("x", 3)))
["x", "x", "x"]
```

### slice(xs: List('T), start: Int, stop: Int) -> List('T)
半开区间 `[start, stop)`。越界自动裁到边界。

```console
vela> import std.core
vela> print(Str(core.slice([1, 2, 3, 4], 1, 3)))
[2, 3]
```

### insert(xs: List('T), i: Int, x: 'T) -> List('T)
在下标 `i` 处插入 `x`。

```console
vela> import std.core
vela> print(Str(core.insert([1, 3], 1, 2)))
[1, 2, 3]
```

### remove_at(xs: List('T), i: Int) -> List('T)
删掉下标 `i`。

```console
vela> import std.core
vela> print(Str(core.remove_at([1, 2, 3], 1)))
[1, 3]
```

### swap(xs: List('T), i: Int, j: Int) -> List('T)
交换两个位置。

```console
vela> import std.core
vela> print(Str(core.swap([1, 2, 3], 0, 2)))
[3, 2, 1]
```

### first(xs: List('T), d: 'T) -> 'T
第一个，空表给 `d`。

```console
vela> import std.core
vela> print(Str(core.first([1, 2], 0)))
1
```

### last(xs: List('T), d: 'T) -> 'T
最后一个，空表给 `d`。

```console
vela> import std.core
vela> print(Str(core.last([1, 2], 0)))
2
```

### init(xs: List('T)) -> List('T)
去掉最后一个。

```console
vela> import std.core
vela> print(Str(core.init([1, 2, 3])))
[1, 2]
```

### tail(xs: List('T)) -> List('T)
去掉第一个。

```console
vela> import std.core
vela> print(Str(core.tail([1, 2, 3])))
[2, 3]
```

### nth(xs: List('T), i: Int, d: 'T) -> 'T
第 `i` 个，越界给 `d`。

```console
vela> import std.core
vela> print(Str(core.nth([1, 2], 5, 0)))
0
```

### sum(xs: List(Int)) -> Int
求和。空表给 0。

```console
vela> import std.core
vela> print(Str(core.sum([1, 2, 3])))
6
```

### product(xs: List(Int)) -> Int
求积。空表给 1。

```console
vela> import std.core
vela> print(Str(core.product([2, 3, 4])))
24
```

### min_by(xs: List('T), f: Fn('T) -> Int) -> Result('T)
按 `f` 最小的元素。空表报错。

```console
vela> import std.core
vela> print(Str(core.min_by([3, 1, 2], fn(x) = x)))
Ok(1)
```

### max_by(xs: List('T), f: Fn('T) -> Int) -> Result('T)
按 `f` 最大的元素。空表报错。

```console
vela> import std.core
vela> print(Str(core.max_by([3, 1, 2], fn(x) = x)))
Ok(3)
```

### frequencies(xs: List('T)) -> Map('T, Int)
每个值出现几次。

```console
vela> import std.core
vela> print(Str(core.frequencies(["a", "b", "a"])))
{"a": 2, "b": 1}
```

### starts_with(xs: List('T), p: List('T)) -> Bool
是否以 `p` 开头。

```console
vela> import std.core
vela> print(Str(core.starts_with([1, 2, 3], [1, 2])))
true
```

### ends_with(xs: List('T), p: List('T)) -> Bool
是否以 `p` 结尾。

```console
vela> import std.core
vela> print(Str(core.ends_with([1, 2, 3], [3])))
true
```

### sort(xs: List('T)) -> List('T)
自然序。全是数字或全是 `Str`。

```console
vela> import std.core
vela> print(Str(core.sort([3, 1, 2])))
[1, 2, 3]
```

### sort_by(xs: List('T), f: Fn('T) -> Int) -> List('T)
按 `f` 给的键排序，稳定。

```console
vela> import std.core
vela> print(Str(core.sort_by([3, 1], fn(x) = 0 - x)))
[3, 1]
```

## Map

`Map` 是持久化哈希 trie：`core.set` 返回新 map，`m` 不变。常用写法是 `m[k]`
和 `m[k] = v`（重绑定）。

### get(m: Map('K, 'V), k: 'K, d: 'V) -> 'V
取出 `k` 对应的值，没有就给 `d`。常用写法是 `m[k]`（键不存在时是运行时诊断）；需要默认值时用 `if core.has(m, k) then m[k] else d`。

```console
vela> import std.core
vela> print(Str(core.get({"a": 1}, "a", 0)))
1
```

### get_or(m: Map('K, 'V), k: 'K, d: 'V) -> 'V
同 `get`。

### set(m: Map('K, 'V), k: 'K, v: 'V) -> Map('K, 'V)
设一个键。返回新 Map。常用写法是 `m[k] = v`（重绑定，没有可变状态）。

```console
vela> import std.core
vela> print(Str(core.set({}, "a", 1)))
{"a": 1}
```

### has(m: Map('K, 'V), k: 'K) -> Bool
有这个键吗。

```console
vela> import std.core
vela> print(Str(core.has({}, "a")))
false
```

### remove(m: Map('K, 'V), k: 'K) -> Map('K, 'V)
删一个键。

```console
vela> import std.core
vela> print(Str(core.remove({"a": 1}, "a")))
{}
```

### keys(m: Map('K, 'V)) -> List('K)
所有键，哈希顺序。

```console
vela> import std.core
vela> print(Str(core.keys({"a": 1})))
["a"]
```

### values(m: Map('K, 'V)) -> List('V)
所有值，哈希顺序。

```console
vela> import std.core
vela> print(Str(core.values({"a": 1})))
[1]
```

### len(m: Map('K, 'V)) -> Int
键的数量。

```console
vela> import std.core
vela> print(Str(core.len({})))
0
```

### is_empty(m: Map('K, 'V)) -> Bool
是不是没有键。

```console
vela> import std.core
vela> print(Str(core.is_empty({})))
true
```

### merge(a: Map('K, 'V), b: Map('K, 'V)) -> Map('K, 'V)
合并，`b` 的键覆盖 `a` 的。

```console
vela> import std.core
vela> print(Str(core.merge({"a": 1}, {"a": 2})))
{"a": 2}
```

### filter(m: Map('K, 'V), f: Fn('K, 'V) -> Bool) -> Map('K, 'V)
保留满足的键值对。

```console
vela> import std.core
vela> print(Str(core.filter({"a": 1, "b": 2}, fn(k, v) = v > 1)))
{"b": 2}
```

### map_values(m: Map('K, 'V), f: Fn('V) -> 'U) -> Map('K, 'U)
变换所有值。

```console
vela> import std.core
vela> print(Str(core.map_values({"a": 1}, fn(v) = v * 2)))
{"a": 2}
```

### map_keys(m: Map('K, 'V), f: Fn('K) -> 'L) -> Map('L, 'V)
变换所有键。新键撞上时后者胜。

```console
vela> import std.core
vela> print(Str(core.map_keys({"a": 1}, fn(k) = k + "!")))
{"a!": 1}
```

### invert(m: Map('K, 'V)) -> Map('V, 'K)
键值互换。值重复时后者胜。

```console
vela> import std.core
vela> print(Str(core.invert({"a": 1})))
{1: "a"}
```

### from_entries(es: List(('K, 'V))) -> Map('K, 'V)
从键值对列表构造。键重复时后者胜。

```console
vela> import std.core
vela> print(Str(core.from_entries([("a", 1)])))
{"a": 1}
```

### update(m: Map('K, 'V), k: 'K, f: Fn('V) -> 'V) -> Result(Map('K, 'V))
改一个键的值。键不存在时报错。

```console
vela> import std.core
vela> print(Str(core.update({"a": 1}, "a", fn(v) = v + 1)))
Ok({"a": 2})
```

### each(m: Map('K, 'V), f: Fn('K, 'V) -> Nil) -> Nil
对每个键值对执行 `f`。

```console
vela> import std.core
vela> print(Str(core.each({"a": 1}, fn(k, v) = print(k))))
a
Nil
```
