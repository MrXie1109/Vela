### get(m: Map('K, 'V), k: 'K, d: 'V) -> 'V
The value stored under `k`, or `d` when the key is absent.

```console
vela> import std.map
vela> print(Str(map.get({"a": 1}, "a", 0)))
1
```

### get_or(m: Map('K, 'V), k: 'K, d: 'V) -> 'V
The same as `get`.

### set(m: Map('K, 'V), k: 'K, v: 'V) -> Map('K, 'V)
Sets one key. Returns a new map.

```console
vela> import std.map
vela> print(Str(map.set({}, "a", 1)))
{"a": 1}
```

### has(m: Map('K, 'V), k: 'K) -> Bool
Whether the key exists.

```console
vela> import std.map
vela> print(Str(map.has({}, "a")))
false
```

### remove(m: Map('K, 'V), k: 'K) -> Map('K, 'V)
Drops one key.

```console
vela> import std.map
vela> print(Str(map.remove({"a": 1}, "a")))
{}
```

### keys(m: Map('K, 'V)) -> List('K)
All keys, in hash order.

```console
vela> import std.map
vela> print(Str(map.keys({"a": 1})))
["a"]
```

### values(m: Map('K, 'V)) -> List('V)
All values, in hash order.

```console
vela> import std.map
vela> print(Str(map.values({"a": 1})))
[1]
```

### len(m: Map('K, 'V)) -> Int
Number of keys.

```console
vela> import std.map
vela> print(Str(map.len({})))
0
```

### is_empty(m: Map('K, 'V)) -> Bool
Whether the map has no keys.

```console
vela> import std.map
vela> print(Str(map.is_empty({})))
true
```

### merge(a: Map('K, 'V), b: Map('K, 'V)) -> Map('K, 'V)
Merges; keys of `b` override keys of `a`.

```console
vela> import std.map
vela> print(Str(map.merge({"a": 1}, {"a": 2})))
{"a": 2}
```

### filter(m: Map('K, 'V), f: ('K, 'V) -> Bool) -> Map('K, 'V)
Keeps the pairs where `f` is true.

```console
vela> import std.map
vela> print(Str(map.filter({"a": 1, "b": 2}, fn(k, v) = v > 1)))
{"b": 2}
```

### map_values(m: Map('K, 'V), f: ('V) -> 'U) -> Map('K, 'U)
Transforms every value.

```console
vela> import std.map
vela> print(Str(map.map_values({"a": 1}, fn(v) = v * 2)))
{"a": 2}
```

### map_keys(m: Map('K, 'V), f: ('K) -> 'L) -> Map('L, 'V)
Transforms every key. Colliding keys keep the later one.

```console
vela> import std.map
vela> print(Str(map.map_keys({"a": 1}, fn(k) = k + "!")))
{"a!": 1}
```

### invert(m: Map('K, 'V)) -> Map('V, 'K)
Swaps keys and values. On duplicate values the later one wins.

```console
vela> import std.map
vela> print(Str(map.invert({"a": 1})))
{1: "a"}
```

### from_entries(es: List(('K, 'V))) -> Map('K, 'V)
Builds a map from a list of pairs. A repeated key keeps the later value.

```console
vela> import std.map
vela> print(Str(map.from_entries([("a", 1)])))
{"a": 1}
```

### update(m: Map('K, 'V), k: 'K, f: ('V) -> 'V) -> Map('K, 'V)
Rewrites one value. A missing key is an error.

```console
vela> import std.map
vela> print(Str(map.update({"a": 1}, "a", fn(v) = v + 1)))
{"a": 2}
```

### each(m: Map('K, 'V), f: ('K, 'V) -> Nil) -> Nil
Calls `f` for every pair.

```console
vela> import std.map
vela> print(Str(map.each({"a": 1}, fn(k, v) = print(k))))
a
Nil
```

---
