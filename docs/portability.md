# Portability

> 中文版：[portability.zh.md](portability.zh.md)

Windows is the primary development platform. Linux and macOS are expected to
build; neither has been verified.

## Platform dependencies by part

| Part | Windows | Linux | macOS |
|---|---|---|---|
| Filesystem | `std::filesystem` | same | same |
| Threads | `std::thread` | same | same |
| Terminal (raw, size) | `SetConsoleMode` | `termios` + `ioctl` | `termios` + `ioctl` |
| Path separators | per-platform branch | same | same |
| Colored output | per-platform branch | same | same |
| Cache file mtime | `_stat64` | `stat` | `stat` |
| **HTTP** | libcurl (Schannel) | libcurl (OpenSSL) | libcurl (SecureTransport) |
| **Scheduler blocking wake** | `WaitOnAddress` | `futex` | `__ulock_wait` |
| Timer resolution | `timeBeginPeriod(1)` | default is enough | default is enough |
| Main-thread stack | `-Wl,--stack,67108864` | default is enough | default is enough |

Terminal size on Windows comes from `GetConsoleScreenBufferInfo`, raw mode from
`SetConsoleMode`; on the other two, `termios` plus `ioctl` do both. The HTTP row
is always the same vendored libcurl linked statically (next section); only the
TLS backend differs.

## Two parts that need more than a table

### HTTP: one vendored libcurl, a TLS backend per platform

All three platforms go through the same libcurl, vendored at
`third_party/curl-8.11.1` and linked statically. No system libcurl is looked up
at run time.

- `sh third_party/build_curl.sh` produces
  `third_party/curl-8.11.1/build/lib/libcurl.a`. A clean checkout does not
  contain that file, so the Makefile builds it first and links it ahead of the
  system libraries.
- The TLS backend is a curl build-time choice: Schannel on Windows (nothing to
  install), OpenSSL on Linux (`libssl-dev`), SecureTransport on macOS (built in).
- The standard-library network functions are implemented by `src/ext/net.c`
  (compiled into `libvela`, which includes the curl headers directly).
  `src/runtime/net_curl.cpp` and `src/runtime/net.cpp` are older same-layer
  implementations not used by the current `std.net` call path.
- Failure is a value, not a crash: `net.*` returns `Ok(...) | Err(Str)`, and an
  unreachable host or a TLS error comes back as `Err` with libcurl's message.

Why not hand-written sockets: HTTPS needs TLS, and TLS is another project's
worth of code. Shipping `http://` only would leave `net.get("https://...")`
unusable, which is the same as not shipping it.

Why vendor instead of loading a system library at run time: the three platforms
disagree on soname, include path and TLS backend, so `pkg-config` or `dlopen`
guessing is less predictable than compiling one known copy. The price is 30MB in
the repo.

libcurl's license is [MIT/X derivative](https://curl.se/docs/copyright.html):
commercial use, modification and closed source are all allowed as long as the
copyright notice stays. Not one line was changed here; it is only linked.

### Scheduler: three blocking primitives for three platforms

`navis_wait` / `nauta_main_loop` have to "sleep until there is work". Each
platform has its own primitive:

| Platform | Primitive | Waitable width |
|---|---|---|
| Windows | `WaitOnAddress` / `WakeByAddressSingle` | any atomic size |
| Linux | `SYS_futex` + `FUTEX_WAIT_PRIVATE` | **32 bits only** |
| macOS | `__ulock_wait` / `__ulock_wake` | **32 bits only** |

Because the last two only wait on 32 bits while the queue head is a 64-bit
pointer, there is a companion `g_q_epoch` (`unsigned`, +1 on every push).
Windows could wait on `g_q_head` directly, but all three platforms wait on the
epoch so there is one code path.

**If a fourth platform shows up**: add an `#elif` to `wait_on` in
`src/backend/bc_vm.cpp`, or fall through to the final `#else` (bounded sleep: it
runs, but parallel throughput drops noticeably).

## Not verified

**This repository has only ever been built and tested on Windows.** The table
above is read from the `#ifdef` branches in the source, not produced by a build.

Real portability needs three things:

1. **One Linux build** — `make -j8` should go through; every platform-specific
   piece has a branch.
2. **One macOS build** — same.
3. **One `tools/verify_clean.sh` run per platform** — especially the parallel
   cases. `goal/groups/parallel.vela` asserts wall-clock bounds such as "`64 x
   50ms` must overlap and finish below 1600ms", and those thresholds were set
   from Windows timings.

Item 3 is the most likely to fail: a different blocking primitive can shift
those thresholds even when nothing is wrong.

## Known degradation

When a platform has no matching blocking primitive (the `#else` branch),
`wait_on` degrades to `sleep_for`: it runs, but every slice sleeps, so parallel
throughput drops clearly. That is a performance problem, not a correctness one.
