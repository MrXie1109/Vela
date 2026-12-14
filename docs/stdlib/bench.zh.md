## bench

在普通程序里给一段代码计时。`vela bench` 跑的基准文件（`*_bench.vela`）不用这个模块——命令自己按 `--warmup` / `--reps` 计时 `bench_*` 零参函数；这个模块给“跑程序时顺手量一下”用。

### measure(f: Fn() -> Any, reps: Int = 30, warmup: Int = 3) -> Ok((Int, Int, Int)) | Err(Str)
先不计时空跑 `warmup` 次（让缓存热起来），再计 `reps` 次，返回 `(最小值, 中位数, 最大值)`，单位纳秒。每轮的耗时包含调用 `f` 的一次函数调用开销；被测的活太小就把循环写进 `f` 里再除以次数。`reps < 1` 是 `Err`，`warmup < 0` 按 0 算。计时用 `std.time.now_ns`。返回值的 `(lo, med, hi)` 满足 `lo <= med <= hi`：

[//]: # (stdlib/bench/01.vela)
```console
vela> import std.bench
vela> match bench.measure(fn() = 1 + 1, 5, 1)
  ...   Ok((lo, med, hi)) => print(Str(lo <= med && med <= hi))
  ...   Err(m) => print(m)
true
```

`reps < 1` 是 `Err`，不会去跑 `f`：

[//]: # (stdlib/bench/02.vela)
```console
vela> import std.bench
vela> match bench.measure(fn() = 1, reps = 0)
  ...   Ok(_) => print("unexpected")
  ...   Err(m) => print(m)
bench.measure: reps must be >= 1
```

---

[返回标准库](README.zh.md)
