## iter

Lazy iterators. An iterator wraps a state machine (`IterKind`) and only advances
one element per step, so transforms never materialize intermediate lists.
`Iterator` is a named record with methods; methods return `(receiver, new
iterator)` — the receiver is not mutated and the expression value is the new
iterator, so `it.map(f).filter(g).take(5)` chains. `Iterator` defines
`__iter__` / `__next__`, so `for x in it` works and `take` stops infinite
sequences.

Every operation is also a module function (`iter.map(it, f)`, ...) that accepts
either an `Iterator` or a plain `List`. Terminals consume the iterator; an
exhausted step is `Err("iter: exhausted")`.

```vela
import std.iter

evens = iter.range(0, 100).filter(fn(x) = x % 2 == 0)
print(Str(evens.take(4).collect()))       # [0, 2, 4, 6]
print(Str(iter.from_list([1, 2, 3]).map(fn(x) = x * 2).collect())) # [2, 4, 6]
```

### Constructors

#### empty() -> Iterator
Empty iterator; collecting gives `[]`.

#### from_list(xs: List('T)) -> Iterator
Yields the list elements in order.

#### range(start: Int, stop: Int, step_size: Int = 1) -> Iterator
Half-open interval `[start, stop)` with the given step. A negative step counts
down; `step_size == 0` ends immediately.

#### once(x: 'T) -> Iterator
Yields `x` exactly once.

#### repeat(x: 'T) -> Iterator
Yields `x` forever; pair it with `take` / `any` / `find`.

#### cycle(xs) -> Iterator
Repeats a `List` or any iterator forever. An empty source ends immediately.

### Transform methods (`it.map(f)` or `iter.map(it, f)`)

#### map(it, f: Fn('T) -> 'U)
Applies `f` to each element lazily.

#### filter(it, f: Fn('T) -> Bool)
Keeps elements for which `f` is true, pulling from upstream only when needed.

#### take(it, n: Int)
At most `n` elements; `n <= 0` ends immediately.

#### take_while(it, f: Fn('T) -> Bool)
Yields elements while `f` holds, then stops.

#### skip(it, n: Int)
Drops the first `n` elements.

#### zip(a, b)
Pairs elements from `a` and `b` into tuples, stopping at the shorter side. Each
side may be an `Iterator` or a `List`.

#### enumerate(it)
Pairs each element with its zero-based index: `(0, x0), (1, x1), ...`.

#### chain(a, b)
Yields all of `a`, then all of `b`.

### Terminal methods (`it.collect()` or `iter.collect(it)`)

#### fold(it, init: 'U, f: Fn('U, 'T) -> 'U) -> 'U
Left fold; `f` takes `(accumulator, element)`. Empty iterator returns `init`.

#### collect(it) -> List('T)
Drains the iterator into a list. Do not call it on an infinite iterator.

#### count(it) -> Int
Number of elements. Do not call it on an infinite iterator.

#### any(it, f: Fn('T) -> Bool) -> Bool
Whether some element satisfies `f`; stops at the first match. Empty gives `false`.

#### all(it, f: Fn('T) -> Bool) -> Bool
Whether every element satisfies `f`; stops at the first failure. Empty gives `true`.

#### find(it, f: Fn('T) -> Bool) -> Result('T)
First element satisfying `f` as `Ok(v)`, otherwise `Err("iter: not found")`.
Stops as soon as it matches.

#### last(it) -> Result('T)
Last element as `Ok(v)`; an empty iterator gives `Err("iter: empty")`.

```vela
import std.iter
import std.core

print(Str(iter.range(1, 6).fold(0, fn(acc, x) = acc + x)))  # 15
print(Str(iter.from_list([1, 2, 3, 4]).find(fn(x) = x > 2))) # Ok(3)
print(Str(iter.from_list([1, 2, 3]).count()))                # 3

# Infinite sequence: repeat(0) + enumerate gives the naturals.
nats = iter.repeat(0).enumerate().map(fn(p) = p[0])
print(Str(nats.take(5).collect()))                           # [0, 1, 2, 3, 4]
```
