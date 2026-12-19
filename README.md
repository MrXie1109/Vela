# Vela

[![CI](https://github.com/MrXie1109/Vela/actions/workflows/ci.yml/badge.svg)](https://github.com/MrXie1109/Vela/actions/workflows/ci.yml)

Vela is a functional language whose entire concurrency model is one rule:

> **`=` forks. `*` joins.**

Every binding starts its right-hand side and the program moves on. `*` is the
only place where a program waits. No threads, no locks, no `async`, no `await`.

> **AI note.** Parts of this repository were written with **DeepSeek V4.1 Flash**
> running in DeepSeek Harness; the rest was written by humans.

## Fork and join

```vela
import std.time

slow(n: Int) -> Int =
  time.sleep_ms(100)
  n

main() =
  a = slow(1)             # starts here, does not block
  b = slow(2)             # runs beside the first one
  print(Str(*a + *b))     # the only wait
```

Two 100 ms calls, one 100 ms wall clock.

Two bindings that no `*` relates have no order between them: they may run one
after the other or at the same time. Because values are immutable, a `for`
reassembles in the original order and `print` flushes in submission order, the
program's output does not depend on how the work was scheduled.

`*` marks a wait, not a data conversion: `r = *fs.read_file(p)` still gives you
`Ok(Str)` or `Err(Str)` — unpack it with `match` or `?`.

## The language around it

| | |
| --- | --- |
| Style | indentation-based expressions; no semicolons, no `return` |
| Values | `Int` (arbitrary precision beyond machine word), `Float`, `Str`, `Bool`, `Nil`, `List`, `Tuple`, `Record`, `Map`, `Range`, `ADT`, `Fn` |
| Types | optional annotations; type parameters inferred from arguments; types are first-class |
| Match | patterns, literals, constructors, guards; exhaustiveness is not checked (runtime fallback) |
| Errors | `Ok` / `Err` values, `?` for early return |
| Modules | `std.*`, relative files, and packages imported by `host/owner/repo` path |
| Packages | `vela.json`, `vela.lock`, git/path dependencies, semver ranges, native C compiled on install |
| FFI | `extern "path" [symbol] [slow]` with one C ABI in `include/vela.h` |
| Tools | bytecode VM, REPL, compile cache, `--explain` scheduler statistics, `vela check` (compile-only, `--json` diagnostics), `vela test` with `std.test`, `vela why` / `vela outdated` / `vela doctor` / `vela cache` / `vela doc --json` / `vela bench` / `vela fmt` |

## Build

```sh
make -j8                                # C++20 compiler + make
build/vela.exe program.vela             # run a file
build/vela.exe program.vela --explain   # scheduling stats on stderr
build/vela.exe                          # no argument: REPL
```

The HTTP client behind `net.*` is a vendored static libcurl 8.11.1; the build
does not download anything.

## Test

```sh
tools/verify_clean.sh
```

Exports `HEAD` to a temporary directory, builds from zero, then runs the
acceptance cases, the compile-cache comparison, the REPL checks, the package
checks, the FFI example, every documentation example and the spec-message
audit. Exit code 0 is the only pass; running green in a dirty tree does not
count.

## Docs

- [docs/projects.md](docs/projects.md) — `vela.json` fields, project layout and CLI
- [docs/style-guide.md](docs/style-guide.md) / [中文](docs/style-guide.zh.md) — code style and `vela fmt`
- [docs/language.md](docs/language.md) — the tutorial
- [docs/spec/](docs/spec/README.md) — the clause-numbered specification
- [docs/stdlib/](docs/stdlib/README.md) — standard library reference
- [docs/ffi.md](docs/ffi.md) — in-project C extensions and the FFI C ABI
- [CHANGELOG.md](CHANGELOG.md) — release notes

Every `console` block in the docs is a real REPL transcript generated from
`doctest/`, so examples cannot drift away from the binary.

## Repository

```
src/frontend/   lexer, parser, AST, type checker
src/backend/    bytecode compiler, VM, scheduler
src/runtime/    values, environments, builtins, I/O engine, pattern matching
src/infra/      paths, hashing, diagnostics, module loading
src/tooling/    CLI, REPL, package commands
src/pkg/        package manager: JSON, manifest, lock, resolve, git, native, env
src/ext/        C half of the standard library, built as libvela
lib/std/        standard library written in Vela
examples/       small FFI and sample code
doctest/        sources of the documentation examples
goal/           acceptance cases with expected output
bench/          microbenchmarks
tools/          check scripts and the clean-checkout verifier
```

## License

Apache License 2.0 — [LICENSE](LICENSE).
