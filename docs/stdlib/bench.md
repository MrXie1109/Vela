## bench

Time a piece of code from an ordinary program. `vela bench` benchmark files (`*_bench.vela`) do not use this module — the command times `bench_*` zero-argument functions itself using `--warmup` / `--reps`; this module is for measuring something while a program runs.

### measure(f: Fn() -> Any, reps: Int = 30, warmup: Int = 3) -> Ok((Int, Int, Int)) | Err(Str)
Runs `f` `warmup` times unmeasured (to warm up), then `reps` times measured, and returns `(min, median, max)` in nanoseconds. Each sample includes one function call of overhead; if the work is tiny, loop inside `f` and divide. `reps < 1` is an `Err`; `warmup < 0` counts as 0. Timing uses `std.time.now_ns`. The returned `(lo, med, hi)` satisfies `lo <= med <= hi`:

[//]: # (stdlib/bench/01.vela)
```console
vela> import std.bench
vela> match bench.measure(fn() = 1 + 1, 5, 1)
  ...   Ok((lo, med, hi)) => print(Str(lo <= med && med <= hi))
  ...   Err(m) => print(m)
true
```

`reps < 1` is an `Err` and `f` is not run:

[//]: # (stdlib/bench/02.vela)
```console
vela> import std.bench
vela> match bench.measure(fn() = 1, reps = 0)
  ...   Ok(_) => print("unexpected")
  ...   Err(m) => print(m)
bench.measure: reps must be >= 1
```

---

[Back to standard library](README.md)
