## iter

惰性迭代器。迭代器包一个状态机（`IterKind`），每次只前进一步，变换不会物化
中间列表。`Iterator` 是带方法的具名 record；方法返回 `(接收者, 新迭代器)`——
接收者不被改动，表达式值是新迭代器，所以 `it.map(f).filter(g).take(5)` 可以
一路链下去。`Iterator` 定义了 `__iter__` / `__next__`，所以 `for x in it` 直接
可用，`take` 作用在无限序列上也会停下。

每个操作也有模块函数（`iter.map(it, f)` 等），第一参接受 `Iterator` 或普通
`List`。终结器会消费迭代器；走完一步统一是 `Err("iter: exhausted")`。

```vela
import std.iter

evens = iter.range(0, 100).filter(fn(x) = x % 2 == 0)
print(Str(evens.take(4).collect()))       # [0, 2, 4, 6]
print(Str(iter.from_list([1, 2, 3]).map(fn(x) = x * 2).collect())) # [2, 4, 6]
```

### 构造器

#### empty() -> Iterator
空迭代器，收集得到 `[]`。

#### from_list(xs: List('T)) -> Iterator
按顺序产出列表元素。

#### range(start: Int, stop: Int, step_size: Int = 1) -> Iterator
半开区间 `[start, stop)`，步长可负；`step_size == 0` 时立即结束。

#### once(x: 'T) -> Iterator
只产出一次 `x`。

#### repeat(x: 'T) -> Iterator
无限重复 `x`；和 `take` / `any` / `find` 搭配使用。

#### cycle(xs) -> Iterator
把 `List` 或任意迭代器无限循环；空序列立即结束。

### 变换方法（`it.map(f)` 或 `iter.map(it, f)`）

#### map(it, f: Fn('T) -> 'U)
惰性地对每个元素应用 `f`。

#### filter(it, f: Fn('T) -> Bool)
保留 `f` 为真的元素，需要时才向上游拉取。

#### take(it, n: Int)
最多取 `n` 个；`n <= 0` 立即结束。

#### take_while(it, f: Fn('T) -> Bool)
只要 `f` 成立就产出，遇到不成立即停。

#### skip(it, n: Int)
丢掉前 `n` 个元素。

#### zip(a, b)
把 `a` 与 `b` 的元素配成元组，长度取较短的一边；两边都可以是 `Iterator` 或 `List`。

#### enumerate(it)
给每个元素带上从 0 开始的下标：`(0, x0), (1, x1), ...`。

#### chain(a, b)
先产出 `a` 的全部元素，再接 `b`。

### 终结方法（`it.collect()` 或 `iter.collect(it)`）

#### fold(it, init: 'U, f: Fn('U, 'T) -> 'U) -> 'U
从左到右折叠；`f` 的参数顺序是 `(累积值, 元素)`。空迭代器返回 `init`。

#### collect(it) -> List('T)
把迭代器抽干成列表。无限迭代器上别调。

#### count(it) -> Int
元素个数。无限迭代器上别调。

#### any(it, f: Fn('T) -> Bool) -> Bool
是否存在满足 `f` 的元素；找到即停。空迭代器给 `false`。

#### all(it, f: Fn('T) -> Bool) -> Bool
是否所有元素都满足 `f`；遇到不满足即停。空迭代器给 `true`。

#### find(it, f: Fn('T) -> Bool) -> Result('T)
第一个满足 `f` 的元素，给 `Ok(v)`；没有给 `Err("iter: not found")`。找到即停。

#### last(it) -> Result('T)
最后一个元素 `Ok(v)`；空迭代器给 `Err("iter: empty")`。

```vela
import std.iter
import std.core

print(Str(iter.range(1, 6).fold(0, fn(acc, x) = acc + x)))  # 15
print(Str(iter.from_list([1, 2, 3, 4]).find(fn(x) = x > 2))) # Ok(3)
print(Str(iter.from_list([1, 2, 3]).count()))                # 3

# 无限序列：repeat(0) + enumerate 得到自然数。
nats = iter.repeat(0).enumerate().map(fn(p) = p[0])
print(Str(nats.take(5).collect()))                           # [0, 1, 2, 3, 4]
```
