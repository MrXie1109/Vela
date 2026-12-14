## set

Module functions over the built-in `Set` type. Vela cannot attach methods to
built-in types, so every function here is module-level. Sets are immutable:
`add` / `remove` / `union` / `map` / `filter` return new sets and leave the
original untouched.

Built-in `Set` facts:

- `{1, 2, 3}` is a set literal (deduplicated, unordered, persistent HAMT shared
  with `Map`); `{/}` is the empty set literal (printed as `{/}`), `Set()` is
  still available as the type's zero value while `{}` remains an empty `Map`.
- `type(s) == Set`; annotations are written `Set(Int)`.
- `length(s)`, `for x in s`, structural equality (`{1,2} == {2,1}`) and use as a
  `Map` key all work.
- Primitives live under `__builtins.set.{has,add,remove,from_list}`.

```vela
import std.set

s = {1, 2, 2, 3}
print(Str(length(s)))                  # 3
print(Str(type(s) == Set))             # true
print(Str({/} == set.empty()))         # true
print(Str(set.union(s, {3, 4})))       # set contents {1, 2, 3, 4} (hash order)
```

### empty() -> Set
The empty set, equal to `{/}` (and to `Set()`). Note that `{}` is an empty
`Map`.

### singleton(x: 'T) -> Set('T)
A one-element set.

### from_list(xs: List('T)) -> Set('T)
Builds a set from a list, removing duplicates.

### to_list(s: Set('T)) -> List('T)
Elements as a list, in hash order (not insertion order).

### contains(s: Set('T), x: 'T) -> Bool
Membership by structural equality.

### has(s: Set('T), x: 'T) -> Bool
Alias for `contains`, matching the built-in name.

### add(s: Set('T), x: 'T) -> Set('T)
Returns a new set with `x` added; unchanged contents when already present.

### remove(s: Set('T), x: 'T) -> Set('T)
Returns a new set without `x`; unchanged contents when absent.

### union(a: Set('T), b: Set('T)) -> Set('T)
Set union (O(n + m)).

### intersect(a: Set('T), b: Set('T)) -> Set('T)
Set intersection; iterates the smaller side and probes the other.

### difference(a: Set('T), b: Set('T)) -> Set('T)
Elements in `a` that are not in `b` (O(|a|)).

### is_subset(a: Set('T), b: Set('T)) -> Bool
Whether every element of `a` is in `b`; the empty set is a subset of any set.

### len(s: Set('T)) -> Int
Number of elements (same as `length(s)`).

### is_empty(s: Set('T)) -> Bool
Whether the set has no elements.

### map(s: Set('T), f: Fn('T) -> 'U) -> Set('U)
Maps elements and rebuilds a set; duplicates in the image collapse.

### filter(s: Set('T), f: Fn('T) -> Bool) -> Set('T)
Keeps elements for which `f` is true, still as a set.

### fold(s: Set('T), init: 'U, f: Fn('U, 'T) -> 'U) -> 'U
Folds in hash order; `f` takes `(accumulator, element)`.

```vela
import std.set

a = {1, 2, 3}
b = {3, 4}
print(Str(set.intersect(a, b) == {3}))          # true
print(Str(set.difference(a, b) == {1, 2}))      # true
print(Str(set.is_subset({1, 2}, a)))            # true
print(Str(set.fold(a, 0, fn(acc, x) = acc + x))) # 6
```
