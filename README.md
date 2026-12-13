# Vela

> 中文版：[README.zh.md](README.zh.md)

A functional language where **order is a value you write down, not a thing you
hope for**. Immutable values, indentation-based expressions, no threads, no
locks, no `async`.

## The whole idea, in five lines

```console
vela> a = slow()          # fork: start it, keep going
vela> b = slow()          # no ordering between these two
vela> *print(Str(a + b))  # join: the only line that waits
```

Two bindings with no `*` relation may run in any order, or at once. `*` is the
only construct that says "wait here". That is the entire concurrency model —
there is no scheduler API to learn because there is no scheduler API.

It also means parallelism cannot change your output. `for` reassembles in
original order, `print` emits in submission order, branches share nothing
mutable. Same bytes on one core and on thirty-two.

## A program

```vela
qsort(xs) =
  n = length(xs)
  if n <= 1 then xs
  else
    p = xs[0]
    l = for x in xs if x < p => x
    r = for x in xs if x > p => x
    append(append(qsort(l), [p]), qsort(r))

main() =
  xs = for i in [1..200000] => (i * 2654435761) % 1000003
  print(Str(length(qsort(xs))))
```

Nothing here mentions parallelism. It uses every core, and:
`build/vela.exe qsort.vela --explain` shows how the work was split.

## What the language has

| | |
|---|---|
| Values | `Int` `Float` `Str` `Bool` `Nil` `List` `Tuple` `Record` `Map` `Range` `Adt` `Fn` `Builtin` |
| Types | optional annotations, checked when present; `` 'T `` inferred from arguments; types are first-class, and the return position accepts a type expression |
| `Map` | persistent hash trie — `get` and `set` are both O(log32 n) |
| Ranges | `1..10` lazy, `[1..10]` a list |
| Strings | `"hello, ${name}"` |
| Errors | values, not exceptions; `?` returns early, `match` takes them apart |
| Integers | fixed width until they overflow, then arbitrary precision |

The full surface is one page: [docs/language.md](docs/language.md).

## Build and run

```sh
make -j8                       # needs g++ (C++17) and make
build/vela.exe program.vela
build/vela.exe program.vela --explain   # scheduling stats on stderr
vela                            # no, there is no `vela` on your PATH yet:
                                # run build/vela.exe with no arguments for the REPL
```

HTTP is provided by a vendored, statically linked libcurl 8.11.1. Nothing else is
fetched at build time. [docs/portability.md](docs/portability.md) says what is
verified per platform (short answer: Windows; the other two should build).

## Repository

```
src/frontend/   lexer, parser, AST, type checker
src/backend/    bytecode compiler and VM — the scheduler is here
src/runtime/    values, environments, builtins, IO engine, pattern matching
src/infra/      paths, hashing, diagnostics
src/tooling/    CLI, REPL, terminal
lib/std/        standard library, written in Vela (16 modules, 238 exports)
doctest/        the source behind every example in the docs
goal/           acceptance cases with expected output
bench/          microbenchmarks
```

18k lines of C++, 2.9k lines of Vela standard library.

## Docs

- [docs/language.md](docs/language.md) — tutorial, 15 sections
- [docs/spec/](docs/spec/README.md) — the definition, ISO-style clauses
- [docs/stdlib/](docs/stdlib/README.md) — every function
- [docs/ffi.md](docs/ffi.md) — writing an external function in C
- [docs/portability.md](docs/portability.md) — platform gaps

Every `console` block in the docs is a real REPL session. The code behind it lives
in `doctest/`, and `tools/doctest.py` regenerates the transcript — so an example
cannot drift from what the binary actually does.

## Tests

```sh
tools/verify_clean.sh
```

Exports `HEAD` to a scratch directory, builds from zero, then runs the file cases,
the bytecode-cache diff, the REPL cases and every documentation example. Exit 0
is the only passing grade; a green run in a dirty working tree does not count.

## How this was built

Written by **DeepSeek V4.1 Flash 1017** running in
[**DeepSeek Harness**](https://github.com/deepseek-ai): the model wrote the
compiler, runtime, standard library and the documentation you are reading; the
harness supplied the agent loop, tools and checkpoints.

## License

Apache License 2.0 — [LICENSE](LICENSE).
