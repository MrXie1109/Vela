## core

`std.core` is the core collection module of the standard library: the single
home of the `Result` type and its combinators, the `List` functions and the
`Map` functions. It is one module, not an aggregate — `std.core`, `std.core` and
`std.core` no longer exist.

```vela
import std.core
```

Everything is reached through the `core.` prefix: `core.is_ok(...)`,
`core.map(...)`, `core.get(...)`. The `Result` type and its constructors `Ok` /
`Err` are exported directly, so `import std.core (Result, Ok, Err)` works.

The collection is the first argument: `core.map(xs, f)`, `core.has(m, k)`.

### Overloads

Some names exist in more than one flavour and are overloaded on the type of
the first argument:

| Call | Resolves to |
|---|---|
| `core.map(r, f)` with `r: Result` | `Result` map |
| `core.map(xs, f)` with `xs: List` | `List` map |
| `core.flatten(r)` with `r: Result` | `Result` flatten |
| `core.flatten(xss)` with `xss: List` | `List` flatten |
| `core.filter(xs, f)` with `xs: List` | `List` filter |
| `core.filter(m, f)` with `m: Map` | `Map` filter |

There are no `core.list.*`, `core.map.*` or `core.result.*` namespaces. Where a
Map function has its own name (`core.get`, `core.set`, `core.keys`,
`core.merge`, …) it stays a plain `core.` function.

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

The single definition of `Result(T) = Ok(T) | Err(Str)` for the whole standard
library. Other modules import `Result` from `std.core` instead of declaring
their own, so every `Ok` / `Err` value can be fed straight into these
combinators. `Err` always carries a `Str`; combinators transform values and
never decide how an error should be handled. Only `unwrap` / `unwrap_err`
panic on the wrong side.

```vela
import std.core

half(x: Int) -> Result(Int) =
  if x % 2 == 0 then Ok(x / 2) else Err("odd")

r = core.and_then(core.map(Ok(8), fn(x) = x + 2), half)
print(Str(r))                      # Ok(5)
```

### Result, Ok, Err
The type and its two constructors.

### is_ok(r: Result('T)) -> Bool
`true` for `Ok`, `false` for `Err`. Does not extract the value.

### is_err(r: Result('T)) -> Bool
`true` for `Err`, `false` for `Ok`.

### unwrap(r: Result('T)) -> 'T
Returns the `Ok` value; panics with the error message on `Err`.

### unwrap_err(r: Result('T)) -> Str
Returns the `Err` message; panics when called on `Ok` (a caller logic error).

### unwrap_or(r: Result('T), default: 'T) -> 'T
The `Ok` value, or `default` on `Err`.

### unwrap_or_else(r: Result('T), f: Fn(Str) -> 'T) -> 'T
The `Ok` value, or `f(message)` on `Err`. `f` is only called on `Err`.

### map(r: Result('T), f: Fn('T) -> 'U) -> Result('U)
Transforms the `Ok` value; `Err` passes through unchanged.

### map_err(r: Result('T), f: Fn(Str) -> Str) -> Result('T)
Transforms the `Err` message; `Ok` passes through unchanged.

### and_then(r: Result('T), f: Fn('T) -> Result('U)) -> Result('U)
Chains a fallible step: `Ok(v)` becomes `f(v)`, `Err` passes through.

### or_else(r: Result('T), f: Fn(Str) -> Result('T)) -> Result('T)
Recovers from failure: `Err(e)` becomes `f(e)`, `Ok` passes through.

### flatten(r: Result(Result('T))) -> Result('T)
Flattens one level of nesting.

### collect(rs: List(Result('T))) -> Result(List('T))
Collects a list of results: `Ok(List)` when all succeed, otherwise the first
`Err` (short-circuits at that point). An empty list gives `Ok([])`.

```vela
import std.core

print(Str(core.collect([Ok(1), Ok(2)])))          # Ok([1, 2])
print(Str(core.collect([Ok(1), Err("no"), Ok(3)]))) # Err("no")
print(Str(core.map_err(Err("bad"), fn(e) = "x: " + e))) # Err("x: bad")
```

## List

All List functions take the list as the first argument and return a new list (or
a value); none mutate their input. The Map flavours that share a name are
overloaded — see [Overloads](#overloads).

### map(xs: List('T), f: Fn('T) -> 'U) -> List('U)
Applies `f` to every element, keeping the order.

```console
vela> import std.core
vela> print(Str(core.map([1, 2, 3], fn(x) = x * 2)))
[2, 4, 6]
```

### filter(xs: List('T), f: Fn('T) -> Bool) -> List('T)
Keeps the elements where `f` is true.

```console
vela> import std.core
vela> print(Str(core.filter([1, 2, 3, 4], fn(x) = x % 2 == 0)))
[2, 4]
```

### fold(xs: List('T), init: 'U, f: Fn('U, 'T) -> 'U) -> 'U
Accumulates left to right. `f` takes the accumulator first.

```console
vela> import std.core
vela> print(Str(core.fold([1, 2, 3], 0, fn(a, x) = a + x)))
6
```

### reverse(xs: List('T)) -> List('T)
Reverses the order.

```console
vela> import std.core
vela> print(Str(core.reverse([1, 2, 3])))
[3, 2, 1]
```

### take(xs: List('T), n: Int) -> List('T)
The first `n` elements. `n <= 0` gives an empty list.

```console
vela> import std.core
vela> print(Str(core.take([1, 2, 3], 2)))
[1, 2]
```

### drop(xs: List('T), n: Int) -> List('T)
Drops the first `n` elements.

```console
vela> import std.core
vela> print(Str(core.drop([1, 2, 3], 1)))
[2, 3]
```

### take_while(xs: List('T), f: Fn('T) -> Bool) -> List('T)
Takes elements from the front while `f` is true.

```console
vela> import std.core
vela> print(Str(core.take_while([1, 2, 3, 1], fn(x) = x < 3)))
[1, 2]
```

### drop_while(xs: List('T), f: Fn('T) -> Bool) -> List('T)
Drops the front elements where `f` is true.

```console
vela> import std.core
vela> print(Str(core.drop_while([1, 2, 3, 1], fn(x) = x < 3)))
[3, 1]
```

### concat(xss: List(List('T))) -> List('T)
Flattens one level.

```console
vela> import std.core
vela> print(Str(core.concat([[1], [2, 3]])))
[1, 2, 3]
```

### flatten(xss: List(List('T))) -> List('T)
Same as `concat`.

```console
vela> import std.core
vela> print(Str(core.flatten([[1], [2]])))
[1, 2]
```

### flat_map(xs: List('T), f: Fn('T) -> List('U)) -> List('U)
Maps, then flattens one level.

```console
vela> import std.core
vela> print(Str(core.flat_map([1, 2], fn(x) = [x, x])))
[1, 1, 2, 2]
```

### any(xs: List('T), f: Fn('T) -> Bool) -> Bool
True when at least one element satisfies `f`. An empty list gives `false`.

```console
vela> import std.core
vela> print(Str(core.any([1, 2], fn(x) = x > 1)))
true
```

### all(xs: List('T), f: Fn('T) -> Bool) -> Bool
True when every element satisfies `f`. An empty list gives `true`.

```console
vela> import std.core
vela> print(Str(core.all([1, 2], fn(x) = x > 0)))
true
```

### find(xs: List('T), f: Fn('T) -> Bool) -> Int
Index of the first element that satisfies `f`, or `-1`. To get the element
itself, index the list with that result.

```console
vela> import std.core
vela> print(Str(core.find([1, 2, 3], fn(x) = x > 1)))
1
```

### contains(xs: List('T), x: 'T) -> Bool
Whether the element is present. Structural equality.

```console
vela> import std.core
vela> print(Str(core.contains([1, 2], 2)))
true
```

### index_of(xs: List('T), x: 'T) -> Int
Index of the first occurrence, or `-1`.

```console
vela> import std.core
vela> print(Str(core.index_of(["a", "b"], "b")))
1
```

### position(xs: List('T), f: Fn('T) -> Bool) -> Int
Index of the first element that satisfies `f`, or `-1`.

```console
vela> import std.core
vela> print(Str(core.position([1, 2, 3], fn(x) = x > 1)))
1
```

### zip(a: List('T), b: List('U)) -> List(('T, 'U))
Pairs elements. The length is the shorter one.

```console
vela> import std.core
vela> print(Str(core.zip([1, 2], [10, 20])))
[(1, 10), (2, 20)]
```

### enumerate(xs: List('T)) -> List((Int, 'T))
Pairs each element with its index.

```console
vela> import std.core
vela> print(Str(core.enumerate(["a", "b"])))
[(0, "a"), (1, "b")]
```

### chunks(xs: List('T), n: Int) -> Result(List(List('T)))
Splits into pieces of `n`; the last piece may be shorter.

```console
vela> import std.core
vela> print(Str(core.chunks([1, 2, 3, 4, 5], 2)))
Ok([[1, 2], [3, 4], [5]])
```

### windows(xs: List('T), n: Int) -> Result(List(List('T)))
Sliding windows of length `n`.

```console
vela> import std.core
vela> print(Str(core.windows([1, 2, 3], 2)))
Ok([[1, 2], [2, 3]])
```

### partition(xs: List('T), f: Fn('T) -> Bool) -> (List('T), List('T))
Splits into (matching, not matching).

```console
vela> import std.core
vela> print(Str(core.partition([1, 2, 3], fn(x) = x % 2 == 0)))
([2], [1, 3])
```

### dedup(xs: List('T)) -> List('T)
Removes adjacent duplicates.

```console
vela> import std.core
vela> print(Str(core.dedup([1, 1, 2, 2, 1])))
[1, 2, 1]
```

### unique(xs: List('T)) -> List('T)
Removes all duplicates, keeping the first occurrence.

```console
vela> import std.core
vela> print(Str(core.unique([1, 2, 1, 3])))
[1, 2, 3]
```

### intersperse(xs: List('T), sep: 'T) -> List('T)
Puts `sep` between the elements.

```console
vela> import std.core
vela> print(Str(core.intersperse([1, 2, 3], 0)))
[1, 0, 2, 0, 3]
```

### scan(xs: List('T), init: 'U, f: Fn('U, 'T) -> 'U) -> List('U)
Every step of the accumulation, including the initial value.

```console
vela> import std.core
vela> print(Str(core.scan([1, 2, 3], 0, fn(a, x) = a + x)))
[0, 1, 3, 6]
```

### repeat(x: 'T, n: Int) -> List('T)
`n` copies of `x`.

```console
vela> import std.core
vela> print(Str(core.repeat("x", 3)))
["x", "x", "x"]
```

### slice(xs: List('T), start: Int, stop: Int) -> List('T)
Half-open range `[start, stop)`. Out-of-range bounds are clipped.

```console
vela> import std.core
vela> print(Str(core.slice([1, 2, 3, 4], 1, 3)))
[2, 3]
```

### insert(xs: List('T), i: Int, x: 'T) -> List('T)
Inserts `x` at index `i`.

```console
vela> import std.core
vela> print(Str(core.insert([1, 3], 1, 2)))
[1, 2, 3]
```

### remove_at(xs: List('T), i: Int) -> List('T)
Removes the element at index `i`.

```console
vela> import std.core
vela> print(Str(core.remove_at([1, 2, 3], 1)))
[1, 3]
```

### swap(xs: List('T), i: Int, j: Int) -> List('T)
Swaps two positions.

```console
vela> import std.core
vela> print(Str(core.swap([1, 2, 3], 0, 2)))
[3, 2, 1]
```

### first(xs: List('T), d: 'T) -> 'T
The first element, or `d` on an empty list.

```console
vela> import std.core
vela> print(Str(core.first([1, 2], 0)))
1
```

### last(xs: List('T), d: 'T) -> 'T
The last element, or `d` on an empty list.

```console
vela> import std.core
vela> print(Str(core.last([1, 2], 0)))
2
```

### init(xs: List('T)) -> List('T)
Drops the last element.

```console
vela> import std.core
vela> print(Str(core.init([1, 2, 3])))
[1, 2]
```

### tail(xs: List('T)) -> List('T)
Drops the first element.

```console
vela> import std.core
vela> print(Str(core.tail([1, 2, 3])))
[2, 3]
```

### nth(xs: List('T), i: Int, d: 'T) -> 'T
Element at index `i`, or `d` when out of range.

```console
vela> import std.core
vela> print(Str(core.nth([1, 2], 5, 0)))
0
```

### sum(xs: List(Int)) -> Int
Sum. An empty list gives 0.

```console
vela> import std.core
vela> print(Str(core.sum([1, 2, 3])))
6
```

### product(xs: List(Int)) -> Int
Product. An empty list gives 1.

```console
vela> import std.core
vela> print(Str(core.product([2, 3, 4])))
24
```

### min_by(xs: List('T), f: Fn('T) -> Int) -> Result('T)
The element with the smallest `f`. An empty list is an error.

```console
vela> import std.core
vela> print(Str(core.min_by([3, 1, 2], fn(x) = x)))
Ok(1)
```

### max_by(xs: List('T), f: Fn('T) -> Int) -> Result('T)
The element with the largest `f`. An empty list is an error.

```console
vela> import std.core
vela> print(Str(core.max_by([3, 1, 2], fn(x) = x)))
Ok(3)
```

### frequencies(xs: List('T)) -> Map('T, Int)
How often each value occurs.

```console
vela> import std.core
vela> print(Str(core.frequencies(["a", "b", "a"])))
{"a": 2, "b": 1}
```

### starts_with(xs: List('T), p: List('T)) -> Bool
Whether `xs` starts with `p`.

```console
vela> import std.core
vela> print(Str(core.starts_with([1, 2, 3], [1, 2])))
true
```

### ends_with(xs: List('T), p: List('T)) -> Bool
Whether `xs` ends with `p`.

```console
vela> import std.core
vela> print(Str(core.ends_with([1, 2, 3], [3])))
true
```

### sort(xs: List('T)) -> List('T)
Natural order. All numbers or all `Str`.

```console
vela> import std.core
vela> print(Str(core.sort([3, 1, 2])))
[1, 2, 3]
```

### sort_by(xs: List('T), f: Fn('T) -> Int) -> List('T)
Sorts by the key `f`; stable.

```console
vela> import std.core
vela> print(Str(core.sort_by([3, 1], fn(x) = 0 - x)))
[3, 1]
```

## Map

A `Map` is a persistent hash trie: `core.set` returns a new map, `m` is
unchanged. The usual spellings are `m[k]` and `m[k] = v` (a rebinding).

### get(m: Map('K, 'V), k: 'K, d: 'V) -> 'V
The value stored under `k`, or `d` when the key is absent. The usual spelling is `m[k]` (missing key is a runtime diagnostic); with a default use `if core.has(m, k) then m[k] else d`.

```console
vela> import std.core
vela> print(Str(core.get({"a": 1}, "a", 0)))
1
```

### get_or(m: Map('K, 'V), k: 'K, d: 'V) -> 'V
The same as `get`.

### set(m: Map('K, 'V), k: 'K, v: 'V) -> Map('K, 'V)
Sets one key. Returns a new map. The usual spelling is `m[k] = v` (a rebinding; no mutable state).

```console
vela> import std.core
vela> print(Str(core.set({}, "a", 1)))
{"a": 1}
```

### has(m: Map('K, 'V), k: 'K) -> Bool
Whether the key exists.

```console
vela> import std.core
vela> print(Str(core.has({}, "a")))
false
```

### remove(m: Map('K, 'V), k: 'K) -> Map('K, 'V)
Drops one key.

```console
vela> import std.core
vela> print(Str(core.remove({"a": 1}, "a")))
{}
```

### keys(m: Map('K, 'V)) -> List('K)
All keys, in hash order.

```console
vela> import std.core
vela> print(Str(core.keys({"a": 1})))
["a"]
```

### values(m: Map('K, 'V)) -> List('V)
All values, in hash order.

```console
vela> import std.core
vela> print(Str(core.values({"a": 1})))
[1]
```

### len(m: Map('K, 'V)) -> Int
Number of keys.

```console
vela> import std.core
vela> print(Str(core.len({})))
0
```

### is_empty(m: Map('K, 'V)) -> Bool
Whether the map has no keys.

```console
vela> import std.core
vela> print(Str(core.is_empty({})))
true
```

### merge(a: Map('K, 'V), b: Map('K, 'V)) -> Map('K, 'V)
Merges; keys of `b` override keys of `a`.

```console
vela> import std.core
vela> print(Str(core.merge({"a": 1}, {"a": 2})))
{"a": 2}
```

### filter(m: Map('K, 'V), f: Fn('K, 'V) -> Bool) -> Map('K, 'V)
Keeps the pairs where `f` is true.

```console
vela> import std.core
vela> print(Str(core.filter({"a": 1, "b": 2}, fn(k, v) = v > 1)))
{"b": 2}
```

### map_values(m: Map('K, 'V), f: Fn('V) -> 'U) -> Map('K, 'U)
Transforms every value.

```console
vela> import std.core
vela> print(Str(core.map_values({"a": 1}, fn(v) = v * 2)))
{"a": 2}
```

### map_keys(m: Map('K, 'V), f: Fn('K) -> 'L) -> Map('L, 'V)
Transforms every key. Colliding keys keep the later one.

```console
vela> import std.core
vela> print(Str(core.map_keys({"a": 1}, fn(k) = k + "!")))
{"a!": 1}
```

### invert(m: Map('K, 'V)) -> Map('V, 'K)
Swaps keys and values. On duplicate values the later one wins.

```console
vela> import std.core
vela> print(Str(core.invert({"a": 1})))
{1: "a"}
```

### from_entries(es: List(('K, 'V))) -> Map('K, 'V)
Builds a map from a list of pairs. A repeated key keeps the later value.

```console
vela> import std.core
vela> print(Str(core.from_entries([("a", 1)])))
{"a": 1}
```

### update(m: Map('K, 'V), k: 'K, f: Fn('V) -> 'V) -> Result(Map('K, 'V))
Rewrites one value. A missing key is an error.

```console
vela> import std.core
vela> print(Str(core.update({"a": 1}, "a", fn(v) = v + 1)))
Ok({"a": 2})
```

### each(m: Map('K, 'V), f: Fn('K, 'V) -> Nil) -> Nil
Calls `f` for every pair.

```console
vela> import std.core
vela> print(Str(core.each({"a": 1}, fn(k, v) = print(k))))
a
Nil
```
