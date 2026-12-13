## random

```vela
import std.random
```

A thread-local generator. There is no seed and no state to manage; every call
draws the next value.

Chinese version: [random.zh.md](random.zh.md)

### int(lo: Int, hi: Int) -> Int
An integer in `[lo, hi)`. `lo == hi` returns `lo`.

    random.int(1, 7)                # 1 to 6

### float() -> Float
A float in `[0.0, 1.0)`.

    random.float()

### bool() -> Bool
True or false.

    random.bool()

### choice(xs: List('T)) -> 'T
One element at random. An empty list is an error.

    random.choice([1, 2, 3])

### shuffle(xs: List('T)) -> List('T)
Shuffled copy; the argument is not changed.

    random.shuffle([1, 2, 3])

---
