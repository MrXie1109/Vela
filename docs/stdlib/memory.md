## memory

Mutable state for Vela: cells on the host heap. A pointer is just an `Int`
(host address); a cell holds `Bytes`, is allocated with `alloc` and must be
released with `free` — there is no GC. `read` / `write` use relaxed atomics;
the `a`-prefixed calls (`aread` / `awrite` / `aexchange`) use sequentially
consistent atomics, so cells can coordinate between threads.

```vela
import std.memory

p = memory.alloc(b"hi")
memory.awrite(p, b"ok")
v = memory.read(p)
memory.free(p)
print(Str(v))                 # b"ok"
```

### alloc(b: Bytes) -> Int
Allocates a cell initialized to `b` and returns its pointer (`Int`). Release it
with `free`.

### free(p: Int) -> Nil
Frees a cell previously returned by `alloc`. Do not free the same pointer twice.

### read(p: Int) -> Bytes
Reads the cell's bytes with relaxed ordering.

### write(p: Int, b: Bytes) -> Nil
Replaces the cell's bytes with relaxed ordering.

### aread(p: Int) -> Bytes
Reads the cell with sequentially consistent ordering.

### awrite(p: Int, b: Bytes) -> Nil
Replaces the cell's bytes with sequentially consistent ordering.

### aexchange(p: Int, b: Bytes) -> Bytes
Atomically stores `b` in the cell and returns the previous bytes (sequentially
consistent).
