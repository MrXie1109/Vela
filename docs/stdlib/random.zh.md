## random

```vela
import std.random
```

线程局部发生器。没有种子、没有状态要管；每次调用取下一个值。

英文版：[random.md](random.md)

### int(lo: Int, hi: Int) -> Int
`[lo, hi)` 内的整数。`lo == hi` 时返回 `lo`。

    random.int(1, 7)                # 1 到 6

### float() -> Float
`[0.0, 1.0)` 内的浮点。

    random.float()

### bool() -> Bool
真或假。

    random.bool()

### choice(xs: List('T)) -> 'T
随机取一个。空表报错。

    random.choice([1, 2, 3])

### shuffle(xs: List('T)) -> List('T)
打乱后的副本；入参不动。

    random.shuffle([1, 2, 3])

---
