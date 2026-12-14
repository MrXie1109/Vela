## memory

Vela 的可变状态：宿主堆上的单元。指针就是一个 `Int`（宿主内存地址）；单元里
放的是 `Bytes`，用 `alloc` 分配、必须用 `free` 释放（没有 GC）。`read` / `write`
用松弛原子；带 `a` 的调用（`aread` / `awrite` / `aexchange`）用顺序一致原子，
可在线程间协调。

```vela
import std.memory

p = memory.alloc(b"hi")
memory.awrite(p, b"ok")
v = memory.read(p)
memory.free(p)
print(Str(v))                 # b"ok"
```

### alloc(b: Bytes) -> Int
分配一个初始内容为 `b` 的单元，返回指针（`Int`）。用完调 `free`。

### free(p: Int) -> Nil
释放由 `alloc` 返回的单元。同一个指针不要释放两次。

### read(p: Int) -> Bytes
用松弛序读取单元里的字节。

### write(p: Int, b: Bytes) -> Nil
用松弛序替换单元里的字节。

### aread(p: Int) -> Bytes
用顺序一致序读取单元。

### awrite(p: Int, b: Bytes) -> Nil
用顺序一致序替换单元里的字节。

### aexchange(p: Int, b: Bytes) -> Bytes
原子地把 `b` 存进单元，并返回之前的字节（顺序一致）。
