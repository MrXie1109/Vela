## list

```console
vela> import std.list
vela> print(Str(list.map([1, 2, 3], fn(x) = x * 2)))
[2, 4, 6]
```

### filter(xs: List('T), f: ('T) -> Bool) -> List('T)
Keeps the elements where `f` is true.

```console
vela> import std.list
vela> print(Str(list.filter([1, 2, 3, 4], fn(x) = x % 2 == 0)))
[2, 4]
```

### fold(xs: List('T), init: 'U, f: ('U, 'T) -> 'U) -> 'U
Accumulates left to right. `f` takes the accumulator first.

```console
vela> import std.list
vela> print(Str(list.fold([1, 2, 3], 0, fn(a, x) = a + x)))
6
```

### reverse(xs: List('T)) -> List('T)
Reverses the order.

```console
vela> import std.list
vela> print(Str(list.reverse([1, 2, 3])))
[3, 2, 1]
```

### take(xs: List('T), n: Int) -> List('T)
The first `n` elements. `n <= 0` gives an empty list.

```console
vela> import std.list
vela> print(Str(list.take([1, 2, 3], 2)))
[1, 2]
```

### drop(xs: List('T), n: Int) -> List('T)
Drops the first `n` elements.

```console
vela> import std.list
vela> print(Str(list.drop([1, 2, 3], 1)))
[2, 3]
```

### take_while(xs: List('T), f: ('T) -> Bool) -> List('T)
Takes elements from the front while `f` is true.

```console
vela> import std.list
vela> print(Str(list.take_while([1, 2, 3, 1], fn(x) = x < 3)))
[1, 2]
```

### drop_while(xs: List('T), f: ('T) -> Bool) -> List('T)
Drops the front elements where `f` is true.

```console
vela> import std.list
vela> print(Str(list.drop_while([1, 2, 3, 1], fn(x) = x < 3)))
[3, 1]
```

### concat(xss: List(List('T))) -> List('T)
Flattens one level.

```console
vela> import std.list
vela> print(Str(list.concat([[1], [2, 3]])))
[1, 2, 3]
```

### flatten(xss: List(List('T))) -> List('T)
Same as `concat`.

```console
vela> import std.list
vela> print(Str(list.flatten([[1], [2]])))
[1, 2]
```

### flat_map(xs: List('T), f: ('T) -> List('U)) -> List('U)
Maps, then flattens one level.

```console
vela> import std.list
vela> print(Str(list.flat_map([1, 2], fn(x) = [x, x])))
[1, 1, 2, 2]
```

### any(xs: List('T), f: ('T) -> Bool) -> Bool
True when at least one element satisfies `f`. An empty list gives `false`.

```console
vela> import std.list
vela> print(Str(list.any([1, 2], fn(x) = x > 1)))
true
```

### all(xs: List('T), f: ('T) -> Bool) -> Bool
True when every element satisfies `f`. An empty list gives `true`.

```console
vela> import std.list
vela> print(Str(list.all([1, 2], fn(x) = x > 0)))
true
```

### find(xs: List('T), f: ('T) -> Bool, d: 'T) -> 'T
The first element that satisfies `f`, or `d`.

```console
vela> import std.list
vela> print(Str(list.find([1, 2, 3], fn(x) = x > 1, 0)))
2
```

### contains(xs: List('T), x: 'T) -> Bool
Whether the element is present. Structural equality.

```console
vela> import std.list
vela> print(Str(list.contains([1, 2], 2)))
true
```

### index_of(xs: List('T), x: 'T) -> Int
Index of the first occurrence, or `-1`.

```console
vela> import std.list
vela> print(Str(list.index_of(["a", "b"], "b")))
1
```

### position(xs: List('T), f: ('T) -> Bool) -> Int
Index of the first element that satisfies `f`, or `-1`.

```console
vela> import std.list
vela> print(Str(list.position([1, 2, 3], fn(x) = x > 1)))
1
```

### zip(a: List('T), b: List('U)) -> List(('T, 'U))
Pairs elements. The length is the shorter one.

```console
vela> import std.list
vela> print(Str(list.zip([1, 2], [10, 20])))
[(1, 10), (2, 20)]
```

### enumerate(xs: List('T)) -> List((Int, 'T))
Pairs each element with its index.

```console
vela> import std.list
vela> print(Str(list.enumerate(["a", "b"])))
[(0, "a"), (1, "b")]
```

### chunks(xs: List('T), n: Int) -> List(List('T))
Splits into pieces of `n`; the last piece may be shorter.

```console
vela> import std.list
vela> print(Str(list.chunks([1, 2, 3, 4, 5], 2)))
[[1, 2], [3, 4], [5]]
```

### windows(xs: List('T), n: Int) -> List(List('T))
Sliding windows of length `n`.

```console
vela> import std.list
vela> print(Str(list.windows([1, 2, 3], 2)))
[[1, 2], [2, 3]]
```

### partition(xs: List('T), f: ('T) -> Bool) -> (List('T), List('T))
Splits into (matching, not matching).

```console
vela> import std.list
vela> print(Str(list.partition([1, 2, 3], fn(x) = x % 2 == 0)))
([2], [1, 3])
```

### dedup(xs: List('T)) -> List('T)
Removes adjacent duplicates.

```console
vela> import std.list
vela> print(Str(list.dedup([1, 1, 2, 2, 1])))
[1, 2, 1]
```

### unique(xs: List('T)) -> List('T)
Removes all duplicates, keeping the first occurrence.

```console
vela> import std.list
vela> print(Str(list.unique([1, 2, 1, 3])))
[1, 2, 3]
```

### intersperse(xs: List('T), sep: 'T) -> List('T)
Puts `sep` between the elements.

```console
vela> import std.list
vela> print(Str(list.intersperse([1, 2, 3], 0)))
[1, 0, 2, 0, 3]
```

### scan(xs: List('T), init: 'U, f: ('U, 'T) -> 'U) -> List('U)
Every step of the accumulation, including the initial value.

```console
vela> import std.list
vela> print(Str(list.scan([1, 2, 3], 0, fn(a, x) = a + x)))
[0, 1, 3, 6]
```

### repeat(x: 'T, n: Int) -> List('T)
`n` copies of `x`.

```console
vela> import std.list
vela> print(Str(list.repeat("x", 3)))
["x", "x", "x"]
```

### slice(xs: List('T), start: Int, stop: Int) -> List('T)
Half-open range `[start, stop)`. Out-of-range bounds are clipped.

```console
vela> import std.list
vela> print(Str(list.slice([1, 2, 3, 4], 1, 3)))
[2, 3]
```

### insert(xs: List('T), i: Int, x: 'T) -> List('T)
Inserts `x` at index `i`.

```console
vela> import std.list
vela> print(Str(list.insert([1, 3], 1, 2)))
[1, 2, 3]
```

### remove_at(xs: List('T), i: Int) -> List('T)
Removes the element at index `i`.

```console
vela> import std.list
vela> print(Str(list.remove_at([1, 2, 3], 1)))
[1, 3]
```

### swap(xs: List('T), i: Int, j: Int) -> List('T)
Swaps two positions.

```console
vela> import std.list
vela> print(Str(list.swap([1, 2, 3], 0, 2)))
[3, 2, 1]
```

### first(xs: List('T), d: 'T) -> 'T
The first element, or `d` on an empty list.

```console
vela> import std.list
vela> print(Str(list.first([1, 2], 0)))
1
```

### last(xs: List('T), d: 'T) -> 'T
The last element, or `d` on an empty list.

```console
vela> import std.list
vela> print(Str(list.last([1, 2], 0)))
2
```

### init(xs: List('T)) -> List('T)
Drops the last element.

```console
vela> import std.list
vela> print(Str(list.init([1, 2, 3])))
[1, 2]
```

### tail(xs: List('T)) -> List('T)
Drops the first element.

```console
vela> import std.list
vela> print(Str(list.tail([1, 2, 3])))
[2, 3]
```

### nth(xs: List('T), i: Int, d: 'T) -> 'T
Element at index `i`, or `d` when out of range.

```console
vela> import std.list
vela> print(Str(list.nth([1, 2], 5, 0)))
0
```

### sum(xs: List(Int)) -> Int
Sum. An empty list gives 0.

```console
vela> import std.list
vela> print(Str(list.sum([1, 2, 3])))
6
```

### product(xs: List(Int)) -> Int
Product. An empty list gives 1.

```console
vela> import std.list
vela> print(Str(list.product([2, 3, 4])))
24
```

### min_by(xs: List('T), f: ('T) -> Int) -> 'T
The element with the smallest `f`. An empty list is an error.

```console
vela> import std.list
vela> print(Str(list.min_by([3, 1, 2], fn(x) = x)))
1
```

### max_by(xs: List('T), f: ('T) -> Int) -> 'T
The element with the largest `f`. An empty list is an error.

```console
vela> import std.list
vela> print(Str(list.max_by([3, 1, 2], fn(x) = x)))
3
```

### frequencies(xs: List('T)) -> Map('T, Int)
How often each value occurs.

```console
vela> import std.list
vela> print(Str(list.frequencies(["a", "b", "a"])))
{"a": 2, "b": 1}
```

### starts_with(xs: List('T), p: List('T)) -> Bool
Whether `xs` starts with `p`.

```console
vela> import std.list
vela> print(Str(list.starts_with([1, 2, 3], [1, 2])))
true
```

### ends_with(xs: List('T), p: List('T)) -> Bool
Whether `xs` ends with `p`.

```console
vela> import std.list
vela> print(Str(list.ends_with([1, 2, 3], [3])))
true
```

### sort(xs: List('T)) -> List('T)
Natural order. All numbers or all `Str`.

```console
vela> import std.list
vela> print(Str(list.sort([3, 1, 2])))
[1, 2, 3]
```

### sort_by(xs: List('T), f: ('T) -> Int) -> List('T)
Sorts by the key `f`; stable.

```console
vela> import std.list
vela> print(Str(list.sort_by([3, 1], fn(x) = 0 - x)))
[3, 1]
```

---
