# The Vela Language Specification

This directory holds Vela's **normative** documentation. Each file is one
chapter; clauses are numbered `chapter.section.clause`, so a reference such as
"see 5.2.3" locates it exactly.

Every chapter comes in two files: `X.md` is the English main version and
`X.zh.md` is the Chinese translation. Both carry the same clause numbers and the
same information; when the two disagree, the English file is authoritative.

## Conventions

- MUST and MUST NOT are **requirements**: an implementation that does not meet
  them does not conform to this specification.
- SHOULD and SHOULD NOT are **recommendations**: deviations are allowed but need
  a reason.
- MAY is **permission**: it creates no requirement.
- Code marked as an example is not part of the specification; it is there to
  help. Every example has actually been run.
- The lexical and syntactic chapters use EBNF with the notation of chapter 4.

## Contents

| Ch | Topic | English | Chinese |
|---|---|---|---|
| 0 | foreword, design stance | [en](00-foreword.md) | [zh](00-foreword.zh.md) |
| 1 | what this specification covers | [en](01-scope.md) | [zh](01-scope.zh.md) |
| 2 | references | [en](02-normative-references.md) | [zh](02-normative-references.zh.md) |
| 3 | terms and definitions | [en](03-terms.md) | [zh](03-terms.zh.md) |
| 4 | notation | [en](04-notation.md) | [zh](04-notation.zh.md) |
| 5 | lexical structure | [en](05-lexical.md) | [zh](05-lexical.zh.md) |
| 6 | syntax | [en](06-syntax.md) | [zh](06-syntax.zh.md) |
| 7 | type system | [en](07-types.md) | [zh](07-types.zh.md) |
| 8 | expression semantics | [en](08-expressions.md) | [zh](08-expressions.zh.md) |
| 9 | declarations and bindings | [en](09-bindings.md) | [zh](09-bindings.zh.md) |
| 10 | pattern matching | [en](10-patterns.md) | [zh](10-patterns.zh.md) |
| 11 | module system | [en](11-modules.md) | [zh](11-modules.zh.md) |
| 12 | evaluation model | [en](12-evaluation.md) | [zh](12-evaluation.zh.md) |
| 13 | concurrency and parallelism | [en](13-concurrency.md) | [zh](13-concurrency.zh.md) |
| 14 | I/O model | [en](14-io.md) | [zh](14-io.zh.md) |
| 15 | diagnostics | [en](15-diagnostics.md) | [zh](15-diagnostics.zh.md) |
| 16 | standard library | [en](16-stdlib.md) | [zh](16-stdlib.zh.md) |
| 17 | grammar summary | [en](17-grammar-summary.md) | [zh](17-grammar-summary.zh.md) |
| 18 | packages | [en](18-packages.md) | [zh](18-packages.zh.md) |

The per-module standard library reference is in
[../stdlib/README.md](../stdlib/README.md).

## Version and status

Known differences from the implementation are tracked by the audit reports in
`docs/proposals/audit-*.md`; the console examples in this specification are run
against `build/vela.exe`.

Recent changes worth knowing about (for returning readers):

- **Joining** moved from `x <- e` to the prefix `*` (`x = *e`), and `*` **no
  longer unwraps** `Ok`/`Err` — unwrapping is `match`'s job (9.3).
- **Static cost analysis** has been removed entirely. Five milliseconds is an
  upper bound on "how long one body may hold a thread", not a parallelism
  criterion; compute and blocking work take two different parallel paths
  (12.5.2).
- The **tree-walking engine** is gone; bytecode is the only engine, and the REPL
  uses it too.
- **`if`** without `else` is equivalent to `else nil` (6.8.5).
- **Union types** such as `Int | Str` really take part in checking (7.9).
- **Diagnostics** are Python tracebacks now: a
  `Traceback (most recent call last):` header, one
  `File "x", line N, in fn` line plus the source line per frame, and
  `RuntimeError: msg` last. Static errors have no header — just the position,
  the source line and `TypeError: msg` / `NameError: msg`. The old `error[kind]:` prefix is gone
  (15.2).
- **`Map`** is a persistent hash trie; `core.set` copies one path, and iteration
  order is the trie's order, not insertion order (16.5.6).

## Documentation for users

The specification is written for implementers. To learn the language, start with
[../language.md](../language.md) (Chinese: [../language.zh.md](../language.zh.md)).

Notes on performance measurement, line endings and semantic traps are in

