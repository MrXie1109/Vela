### get(m: Map('K, 'V), k: 'K, d: 'V) -> 'V
取出 `k` 对应的值，没有就给 `d`。

```console
vela> import std.map
vela> print(Str(map.get({"a": 1}, "a", 0)))
1
```

### get_or(m: Map('K, 'V), k: 'K, d: 'V) -> 'V
同 `get`。

### set(m: Map('K, 'V), k: 'K, v: 'V) -> Map('K, 'V)
设一个键。返回新 Map。

```console
vela> import std.map
vela> print(Str(map.set({}, "a", 1)))
{"a": 1}
```

### has(m: Map('K, 'V), k: 'K) -> Bool
有这个键吗。

```console
vela> import std.map
vela> print(Str(map.has({}, "a")))
false
```

### remove(m: Map('K, 'V), k: 'K) -> Map('K, 'V)
删一个键。

```console
vela> import std.map
vela> print(Str(map.remove({"a": 1}, "a")))
{}
```

### keys(m: Map('K, 'V)) -> List('K)
所有键，哈希顺序。

```console
vela> import std.map
vela> print(Str(map.keys({"a": 1})))
["a"]
```

### values(m: Map('K, 'V)) -> List('V)
所有值，哈希顺序。

```console
vela> import std.map
vela> print(Str(map.values({"a": 1})))
[1]
```

### len(m: Map('K, 'V)) -> Int
键的数量。

```console
vela> import std.map
vela> print(Str(map.len({})))
0
```

### is_empty(m: Map('K, 'V)) -> Bool
是不是没有键。

```console
vela> import std.map
vela> print(Str(map.is_empty({})))
true
```

### merge(a: Map('K, 'V), b: Map('K, 'V)) -> Map('K, 'V)
合并，`b` 的键覆盖 `a` 的。

```console
vela> import std.map
vela> print(Str(map.merge({"a": 1}, {"a": 2})))
{"a": 2}
```

### filter(m: Map('K, 'V), f: ('K, 'V) -> Bool) -> Map('K, 'V)
保留满足的键值对。

```console
vela> import std.map
vela> print(Str(map.filter({"a": 1, "b": 2}, fn(k, v) = v > 1)))
{"b": 2}
```

### map_values(m: Map('K, 'V), f: ('V) -> 'U) -> Map('K, 'U)
变换所有值。

```console
vela> import std.map
vela> print(Str(map.map_values({"a": 1}, fn(v) = v * 2)))
{"a": 2}
```

### map_keys(m: Map('K, 'V), f: ('K) -> 'L) -> Map('L, 'V)
变换所有键。新键撞上时后者胜。

```console
vela> import std.map
vela> print(Str(map.map_keys({"a": 1}, fn(k) = k + "!")))
{"a!": 1}
```

### invert(m: Map('K, 'V)) -> Map('V, 'K)
键值互换。值重复时后者胜。

```console
vela> import std.map
vela> print(Str(map.invert({"a": 1})))
{1: "a"}
```

### from_entries(es: List(('K, 'V))) -> Map('K, 'V)
从键值对列表构造。键重复时后者胜。

```console
vela> import std.map
vela> print(Str(map.from_entries([("a", 1)])))
{"a": 1}
```

### update(m: Map('K, 'V), k: 'K, f: ('V) -> 'V) -> Map('K, 'V)
改一个键的值。键不存在时报错。

```console
vela> import std.map
vela> print(Str(map.update({"a": 1}, "a", fn(v) = v + 1)))
{"a": 2}
```

### each(m: Map('K, 'V), f: ('K, 'V) -> Nil) -> Nil
对每个键值对执行 `f`。

```console
vela> import std.map
vela> print(Str(map.each({"a": 1}, fn(k, v) = print(k))))
a
Nil
```

---
