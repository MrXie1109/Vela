## set

内置 `Set` 之上的模块函数。Vela 的方法只能定义在具名 record 上，内置 Set 加
不了成员方法，所以这里全是模块级函数。集合不可变：`add` / `remove` / `union` /
`map` / `filter` 都返回新 Set，原值不动。

内置 `Set` 的约定：

- `{1, 2, 3}` 是集合字面量（自动去重、无序、和 `Map` 共用持久 HAMT）；
  `{/}` 是空集字面量（打印为 `{/}`），`Set()` 仍可作为类型的零值，`{}` 仍是空 `Map`。
- `type(s) == Set`；类型标注写成 `Set(Int)`。
- 支持 `length(s)`、`for x in s`、结构相等（`{1,2} == {2,1}`），也能当 `Map` 的键。
- 底层原语在 `__builtins.set.{has,add,remove,from_list}`。

```vela
import std.set

s = {1, 2, 2, 3}
print(Str(length(s)))                  # 3
print(Str(type(s) == Set))             # true
print(Str({/} == set.empty()))         # true
print(Str(set.union(s, {3, 4})))       # 集合内容 {1, 2, 3, 4}（哈希顺序）
```

### empty() -> Set
空集合，等于 `{/}`（也等于 `Set()`）。注意 `{}` 是空 `Map`。

### singleton(x: 'T) -> Set('T)
单元素集合。

### from_list(xs: List('T)) -> Set('T)
列表转集合，自动去重。

### to_list(s: Set('T)) -> List('T)
元素转列表，顺序是哈希顺序（不承诺与插入顺序一致）。

### contains(s: Set('T), x: 'T) -> Bool
成员判断，按结构相等。

### has(s: Set('T), x: 'T) -> Bool
`contains` 的别名，与内置原语同名。

### add(s: Set('T), x: 'T) -> Set('T)
返回加入 `x` 后的新集合；已存在时内容不变。

### remove(s: Set('T), x: 'T) -> Set('T)
返回删掉 `x` 后的新集合；不存在时内容不变。

### union(a: Set('T), b: Set('T)) -> Set('T)
并集（O(n + m)）。

### intersect(a: Set('T), b: Set('T)) -> Set('T)
交集；遍历较小的一边，在另一边做哈希查找。

### difference(a: Set('T), b: Set('T)) -> Set('T)
差集：在 `a` 里但不在 `b` 里的元素（O(|a|)）。

### is_subset(a: Set('T), b: Set('T)) -> Bool
`a` 的每个元素是否都在 `b` 里；空集是任意集合的子集。

### len(s: Set('T)) -> Int
元素个数（等同 `length(s)`）。

### is_empty(s: Set('T)) -> Bool
是否为空集。

### map(s: Set('T), f: Fn('T) -> 'U) -> Set('U)
映射后重新成集，结果去重。

### filter(s: Set('T), f: Fn('T) -> Bool) -> Set('T)
保留 `f` 为真的元素，仍是集合。

### fold(s: Set('T), init: 'U, f: Fn('U, 'T) -> 'U) -> 'U
按哈希顺序折叠；`f` 的参数顺序是 `(累积值, 元素)`。

```vela
import std.set

a = {1, 2, 3}
b = {3, 4}
print(Str(set.intersect(a, b) == {3}))          # true
print(Str(set.difference(a, b) == {1, 2}))      # true
print(Str(set.is_subset({1, 2}, a)))            # true
print(Str(set.fold(a, 0, fn(acc, x) = acc + x))) # 6
```
