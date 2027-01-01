# Changelog

## 0.6.0 — 2027-01-02

### Runtime / Scheduling

- `time.sleep_ms(n)` is now non-blocking: it returns a pending value
  immediately and runs the sleep on a detached timer future tracked by the IO
  completion counter. Use `*time.sleep_ms(n)` to wait. The builtin is marked
  `Fast` instead of `Slow`; `syncwall` and process/REPL shutdown wait for
  outstanding timers via `io_wait_all`.
- Pending values nested inside containers are forced when formatted/displayed
  (`repr`, `print_val`), so user-visible output never exposes `<pending>`.
- Discarded `for`/`while` loops compile to effect-only variants: map-form `for`
  sets `ForDesc.effect` and avoids reserving/populating a result List (including
  parallel shards); discarded `while` no longer keeps the last body value.
  `ForDesc` layout is serialized in cache format 8.

### Compiler / Dead Code Elimination

- Constant dead-branch elimination for `if`, clause-free `while false`, and
  constant left-hand sides of `&&` / `||`.
- Unreachable code after unconditional `break`/`continue` transfers is no
  longer emitted (including `if` branches that both transfer and `match` arms
  that all transfer), in both normal and inline loop blocks.
- Purity is tracked by taint coloring:
  - `BuiltinEntry` has an explicit `pure` flag;
  - FFI `extern` is always non-pure;
  - imports are treated conservatively as unknown until resolved to pure
    builtin paths;
  - crash-capable operations (arithmetic/comparison other than `==`/`!=`,
    indexing, field access, `match`, `Update`), contracts, `assert`/`panic`,
    loops (`while`, `for` with potentially unbounded `__iter__`), explicit `*`
    joins, and recursive cycles are tainted and never removed;
  - tainted local bindings propagate taint to local names.
- Unused pure expressions, pure local bindings, `-> Nil` pure tail expressions,
  and unreferenced pure top-level functions/value initializers are omitted.
  Exports, `main`, methods (`this`), special methods, `iter`, `test_*`, and all
  tainted roots are preserved. REPL compilation skips top-level pruning.

### CI

- Vendored libcurl builds skip man-page/documentation generation.
- CI caches `third_party/curl-8.11.1/build/lib/libcurl.a` on Linux, macOS, and
  Windows keyed by OS/arch and curl build inputs.
- Windows CI reuses the runner's preinstalled MSYS2 installation instead of
  downloading a fresh base every run.

### Tests / Docs

- Updated `spec/16-stdlib` and `std/time` docs for non-blocking sleep.
- Added syncwall/timer regressions for nested pending display, `*` waits, and
  parallel tuple literal timing.

## 0.5.1 — 2027-01-01

### Language

- Function type forms `Fn`, `Fn(...)`, `Fn -> ...` and `Fn(...) -> ...`
  are now single first-class Type value expressions. `type(Fn(Str, Int) -> Str)`
  evaluates to `Type`, and `Fn(Int) -> Str == type(f)` holds for a matching
  function value. Function values still display as `fn(...) -> ...`; their
  types and type values use `Fn(...) -> ...`.
- Whole-module standard imports `import std.time` now bind only the module
  name `time`; exports stay out of the current scope and are reached as
  `time.now_ns()`. Named imports `import std.time (now_ns)` still bind the
  listed bare names. Path flat imports are unchanged.
- Undefined names are now reported as `NameError` instead of `TypeError`;
  `TypeError` is reserved for type mismatches. `export of undefined name`
  follows `NameError`. The diagnostics spec now defines five classes.

### REPL

- Fixed REPL deadlock when evaluating long AsyncBind loops (for example
  `timer(fn() = (for i in 1..1000000, ...))`) by starting the navis scheduler
  and wait hook in `bc_eval_chunk`, then draining with `navis_wait_all()`.
- Whole-import exports no longer appear in bare-word completion or syntax
  highlighting; `time.` completes and highlights module members, while bare
  `now_ns` is neither suggested nor highlighted.
- Completion follows chained record paths, does not force pending futures,
  and hides internal bindings such as `__builtins` (also hidden from `:env`).
- Highlighter fixes: contextual keywords only colour as keywords in context;
  string/comment colons no longer trigger function-signature state; `=>` is
  not mistaken for `=`; member names after `.` are resolved against the
  receiver record instead of falling back to unrelated outer bindings;
  record literal/type field names no longer colour as outer variables; type
  colour changed from dark blue ANSI 34 to bright blue ANSI 94.
- Non-interactive REPL echo uses the highlighter when colour is enabled
  (`VELA_FORCE_COLOR=1`), so piped transcripts can be inspected with `cat -A`.
- Duplicate diagnostics for positionless errors (for example failed imports)
  are fixed: `diag_from_message` no longer lets callers print a second copy.

### Tests / Docs

- Goal suite, doctests, language manuals, module/type/diagnostics specs and
  REPL checks updated; added first-class Fn type value assertions.

## 0.5.0 — 2026-01-01

### Language

- Lowercase `nil` is now the literal. `Nil` is the type name / type value, so
  `type(nil) == Nil` and `type(Nil) == Type`; `Nil()` still produces the zero
  value `nil`.
- New keyword `syncwall`: an expression evaluating to `nil` that acts as a
  global barrier. All previously launched navis, effects and submitted IO must
  complete before code after it continues; waiting threads help drain queued
  work to avoid single-thread deadlock.
- `break` and `continue` are now typed as `Nil` expressions (control-flow
  transfer semantics unchanged); static "control flow, not a value" rejection
  is removed.

### Docs

- Spec, language manuals, grammar summary, diagnostics examples and doctests
  updated for `nil`/`Nil`, `syncwall`, `yield`, and `break`/`continue`.

## 0.4.0 — 2026-12-24

### Language

- Propagating pipe `?>` is a bind: `a ?> f(b)` unwraps `Ok(x)` from `a` and calls
  `f(x, b)`, short-circuits `Err(e)` without calling `f`, and passes ordinary
  values through. A chain such as `foo(42) ?> bar ?> xyz("hi")` yields a
  `Result` (conceptually `xyz(bar(foo(42)?)?, "hi")` when every step returns
  `Result`). One trailing `?` applies to the whole chain:
  `foo(42) ?> bar ?> xyz("hi")?` is equivalent to
  `(foo(42) ?> bar ?> xyz("hi"))?`. After a plain `|>`, `?` is the ordinary
  postfix try: `x |> f(a)?` is `(x |> f(a))?`, and `x |> f? |> g` is
  `g(f(x)?)`. However, `x |> f |> g?` applies `?` only to the final step: an
  `Err` from `f(x)` is passed as an ordinary argument to `g` (checker
  `TypeError` or runtime `RuntimeError`), so chained error propagation uses
  `?>`.
- `?` now propagates from the real function even when it appears inside a
  multi-argument call, argument subexpression or block: it no longer returns
  from a synthetic argument frame and feeds the `Err` to the next call.
- Function contracts: `requires` preconditions and an optional `ensures`
  postcondition at the start of an indented function body. The postcondition
  uses the fixed implicit return-value name `retval` (no user lambda
  parameter); `requires !math.is_nan(n)` / `ensures retval >= 0` are the
  supported forms. A violation terminates with `ContractError`, a call stack,
  and a diagnostic pointing at the failing clause.
- Type-test narrowing: `if type(x) == T then ... else ...` (also `!=` and the
  reversed comparison) narrows a union inside each branch, so
  `bar(n: Int | List) -> Int = if type(n) == Int then n else length(n)`
  type-checks. `&&`, `||` and `!` combine narrowing; the `if` condition may
  compare with a type name or its string.
- Contextual keywords: the syntax reserved-word set is reduced to 12 words. `then`,
  `else`, `in`, `with`, `as`, `from`, `requires`, `ensures`, `extern`, `import`
  and `export` are now recognized by context and can be used as ordinary
  identifiers elsewhere (including variables, parameters and fields).
- Built-in types are reserved type names and Type values, not builtin
  functions: `Int(x)`, `Float(x)`, `Str(x)` and `Bool(x)` are calls of a Type
  value (zero arguments give the type's zero value, one argument converts).
  `type_of(x)`, `int_of_float(x)` and `float_of_int(x)` are removed; use
  `Str(type(x))`, `Int(x)` and `Float(x)`. `assert` and `panic` now have
  return type `Nil` (instead of `Any`), and built-in type names
  (`Int`/`Float`/`Str`/`Bool`/`Bytes`/`List`/`Tuple`/`Record`/`Range`/`Map`/
  `Set`/`Fn`/`Type`/`Any`) join `Nil` as reserved words.
- Template parameters can be read as Type values in a function body, contract
  or default expression: `describe(n: 'T) = print('T)` prints `Int` for
  `describe(42)` and `Str` for `describe("hi")`. Nested annotations such as
  `List('T)`, `Map('K, 'V)`, records, tuples and `Result('T)` infer from the
  corresponding element/key/value; values that cannot be inferred are `Any`.
- Functions annotated `-> Nil` no longer take the value of their last
  expression. The tail expression is still evaluated for side effects, but its
  value is discarded and the function returns `Nil`, so no extra `Nil` is
  needed at the end. `ensures retval == Nil` sees `Nil`; unannotated functions
  still return their tail value.
- Vela-style comprehensions with a `for` header: `[for x in xs if p(x) => f(x)]`
  yields a `List`, `{for x in xs => f(x)}` a deduplicated `Set`, and
  `{for (k, v) in m => k: f(v)}` a `Map` where later duplicate keys overwrite
  earlier ones. They support the same patterns, guards, zip clauses and custom
  iterators as `for`; accumulator clauses are rejected. List comprehensions
  follow the parallel map form, while set/map comprehensions run serially as
  accumulator forms so deduplication and last-key-wins are deterministic.
- REPL highlighting treats type variables (`'T`) and parameter/return type
  annotations as types, including `Nil` in annotation position, while leaving
  parameter names as ordinary names.

### Documentation

- Reorganized the reserved-word table by category (26 words: 12 syntax words
  plus 14 built-in type names) and added the contextual-keyword table (15
  words, including `then` / `else`, contract
  markers, import/export markers and `retval` / `this` / `slow` / `main`).
  Replaced the stale builtin summary with a table of all 21 host builtins
  (10 global, 11 dotted) with arity, signature, blocking class and side effect;
  built-in type values are documented separately from builtin functions.
  Updated the standard-library globals reference and the editor/completion
  keyword and builtin lists accordingly.

### CI/CD

- GitHub Actions CI builds and tests Vela on Linux and Windows for pushes to
  `master` and pull requests: curl static build, bytecode interpreter build,
  goal acceptance suite, documentation doctests, tooling checks, and release
  archive packaging.
- Pushing a `v*` tag also runs the release job in CI, builds platform archives
  (`linux-x64` tar.gz and `windows-x64` zip, including the interpreter,
  native stdlib library, `lib/`, `include/` and top-level docs), and publishes
  them to a GitHub Release. `tools/package_release.py` creates the same
  archives locally.

## 0.3.0 — 2026-12-18

### Tooling

- `vela fmt` v2 formats per `docs/style-guide.zh.md`: aligned 2-space indentation,
  operator/record spacing, 80-column display-width string splitting, formal doc
  separators, and configuration through `.vela-format.json` (or `--config`).
- `vela doc` now starts a local HTML documentation server on a free port and opens
  the browser by default (`--no-open` suppresses it); pages render formal comments,
  group standard library under `std` and installed packages by manifest name, show
  signature-only entries when no formal docs exist, include search and collapsible
  sidebar groups, and keep `--json`/`--text` for tooling.
- Package resolution now minimizes distinct versions (one version per import path)
  and prefers the highest version satisfying all constraints. `vela add` writes the
  dependency and automatically solves, locks and installs (rolling back on failure).
- `vela env` now prints current project information: name, version, entry,
  description, root, dependencies and locked packages; `--show`, `-w` and `-u`
  remain for environment settings. Existing environment directories are still
  honored by the runtime.
- Git package fetching retries TLS certificate failures with a working OpenSSL
  configuration, and package identity checks treat GitHub names case-insensitively.

### Language

- Free-indentation layout: indentation levels are aligned columns (Tab stops every
  4 columns) instead of tabs strictly equal to block depth; the style guide now
  standardizes 2 spaces, 80 display columns, record literals without inner spaces,
  20-equals formal doc separators, and `+`-folded long ordinary string literals
  with `\xHH` escapes.
- Special methods (dunder methods), Python-style: top-level functions named
  `__add__`, `__sub__`, `__mul__`, `__truediv__`, `__mod__`, `__pow__`,
  `__and__`, `__or__`, `__xor__`, `__lshift__`, `__rshift__` (and reflected
  `__r*__`), comparisons `__eq__`, `__ne__`, `__lt__`, `__le__`, `__gt__`,
  `__ge__`, unary `__neg__`, plus `__len__`, `__str__`/`__repr__`,
  `__getitem__`, `__iter__`, `__next__` and `__call__`. Like every method they
  take `this` as their first parameter and return `(new object/state, value)`;
  the operator/operation uses the second item. They are only invoked for
  user-defined named record / ADT types.
- Lazy iteration: `__iter__(this: T) -> (T, I)` returns an iterator, and
  `__next__(this: I) -> (I, Ok(value) | Err(...))` advances it; `Err` ends the
  loop. `for` pulls only as many elements as it needs (so `break` works with
  infinite iterators); custom iterators stay serial. The old `iter(x)` protocol
  is gone.
- Language additions earlier in this cycle: `Bytes` values with `b"..."`/`\xHH`
  literals, `std.memory` (atomic `Int`-pointer cells with `free`), and
  `std.serialize` (`encode`/`decode`); default parameters, `*args`, `...kwargs`,
  keyword arguments, and a unified `...` spread (a `List` spreads positionally,
  a `Map` spreads as keywords) replacing `**` spreads; `m[k]` / `m[k] = v` Map
  access (rebinding sugar, no mutable state).
- OOP-style methods: top-level functions whose first parameter is named `this`
  and annotated with a named record type declared in the same file become
  methods. A method returns a 2-tuple `(new object, return value)` and can be
  called normally (`foo(p, …)` returns the tuple) or as a member
  (`p.foo(…)` returns the second item, rebinding a variable receiver to the
  first item and discarding it for an expression receiver). Member lookup uses
  a runtime record tag; anonymous records convert to a uniquely matching named
  record type. Named record types are nominal: isomorphic named types are
  distinct. Duplicate method names, field/method name clashes and wrong return
  shapes are diagnostics.

### Language and standard library fixes

- Standard library sources (`lib/std/*.vela`) now carry formal `# ===` doc
  comments (summary, type parameters, parameters, return value), and
  `tools/gen_stdlib_docs.py` generates `docs/stdlib/*.md` and `*.zh.md` from
  them via `vela doc --json`.
- `vela install` now materializes exactly what an existing `vela.lock` pins
  instead of re-resolving dependencies; dependency trees containing committed
  binary artifacts (`.so`, `.dll`, `.dylib`, `.o`, `.a`) are rejected.
- Documentation audit fixes: type parameters in type declarations use `'T`,
  builtin-table and import behavior in the spec match the implementation, and
  language/stdlib docs cover Range materialization, bitwise precedence,
  number/type equality exceptions, variadic/default arguments, Set iteration,
  string interpolation and legacy `${}` behavior.

- Type declarations now spell their type parameters as quoted type variables:
  `type Result('T) = Ok('T) | Err(Str)` and `type Box('T) = ( v: 'T )`.
  Header parameters must be `'T`; unquoted `T` in a parameterised type body is
  rejected too.

- Type variables are no longer collapsed to `Any` on conflicts or repeated
  occurrences: `Fn('T, 'T) -> 'T` rejects `(Int, Str) -> Int`, and generic
  `f(x: 'T, y: 'T)` rejects `f(1, "s")`. Type variables are freshened per call
  and unified consistently across parameters and return types.

- Block variable bindings accept type annotations: `a: Int = 5`. Rebinding an
  annotated variable without a new annotation is checked against its current
  type (`a = "str"` is a type error); `a: Str = "str"` explicitly changes the
  annotation. Unannotated `a = 5` behaves like `a: Any = 5` for rebinding.

- Function type annotations support `Fn`, `Fn -> Int`, `Fn(Int)` and
  `Fn(Int) -> Int`: omitted parameters mean any number of positional and keyword
  arguments of type `Any`, and an omitted return type is `Any`. `Fn()` is
  explicitly zero parameters. Legacy arrow function-type annotations such as
  `(A, B) -> R` / `() -> R` are removed; write `Fn(A, B) -> R` / `Fn() -> R`
  instead. Arity, parameter and return types are checked.

- `a[i] = v` rebinding sugar now works for `List` and `Tuple` as well as `Map`
  (copies/replaces one element; old value unchanged). Implemented via the
  generic `__builtins.index.set` primitive.

- Checker: fixed infinite `subst` recursion (stack overflow) on nested generic
  ADT annotations such as `Box(Box('T))` / `Result(Result('T))`; declared
  ADT/record types no longer accept unrelated container types in overload
  compatibility checks. `vela check lib/std/core.vela` and every `lib/std/*.vela`
  now type-check cleanly.

- Built-in `Set(T)` type: `{1, 2, 3}` set literals (deduplicated, unordered, same
  persistent HAMT as `Map`), `{/}` empty set literal (prints as `{/}`; `Set()`
  remains the type's zero value and `{}` stays an empty `Map`),
  iteration, `length`, structural equality, structural key hashing and `Set` as
  a `Map` key; primitives under `__builtins.set.{has,add,remove,from_list}`.
  `Set` is a built-in type name (`type(s) == Set`, annotations `Set(Int)`).

- Line continuation: a trailing binary operator continues on the next line, and
  a deeper-indented line may start with a binary operator; bare `*` at the start
  of a line remains a join statement.
- Multiple accumulators: `for x in xs, a = 0, b = 0 => (a + 1, b + x)` reads
  each accumulator by name and returns a same-length tuple; the loop value is
  the final tuple.
- Lazy iteration supports several `in` clauses: every source yields one element
  per round (zip), custom iterators mix with List/other sources and stay serial.
- Structural Map key hashing for `Bytes`, `Tuple`, `List`, `Record`, `ADT` and
  `Range` (shift/xor mixing, consistent with `==`); `Str`/`Int`/`Bool` keep
  their previous hashes so existing hash-order output stays stable.
- Operator receiver binding: implicit special-method calls (`p + q`, `-p`,
  `p[i]`) bind the first tuple element back to the receiver variable, exactly
  like `p.foo()`; reflected calls bind the right operand variable.
- `core.find(xs, f)` now returns the index of the first match, or `-1` (use
  `xs[index]` for the element); the old default-value parameter is gone.
- `fs.read_bytes` / `fs.write_bytes` / `fs.append_bytes`, plus `std.encoding`
  (`hex_*`, `base64_*`, strict `utf8_encode` / `utf8_decode`).
- REPL type checking carries record declarations and methods across chunks, so
  a method declared in an earlier chunk is recognized by later chunks.

### Standard library

- **Breaking:** `std.result`, `std.list` and `std.map` are merged directly into
  the single module `std.core` (not an aggregate of namespaces). The old module
  paths are removed: `import std.core` + the `core.` prefix replace them. There
  are no `core.result.*`, `core.list.*` or `core.map.*` namespaces; Map
  functions are plain `core.get` / `core.set` / `core.has` / `core.keys` /
  `core.values` / `core.remove` / `core.merge` / …, List functions are
  `core.map` / `core.filter` / `core.fold` / `core.reverse` / … . Same-named
  functions are overloaded on the type of their first argument: `core.map` and
  `core.flatten` have `Result` and `List` versions, `core.filter` has `List`
  and `Map` versions.
- `std.core` holds the single `Result(T) = Ok(T) | Err(Str)` definition for the
  whole standard library; `Ok` / `Err` are exported directly, every other std
  module imports `Result` from `std.core` instead of redeclaring it. The
  combinators are `is_ok`, `is_err`, `unwrap`, `unwrap_err`, `unwrap_or`,
  `unwrap_or_else`, `map`, `map_err`, `and_then`, `or_else`, `flatten` and
  `collect` (short-circuits on the first `Err`).
- New `std.iter`: lazy iterators with an `Iterator` record (`__iter__` /
  `__next__`, so `for` works and `take` stops infinite sequences), constructors
  `empty` / `from_list` / `range` / `once` / `repeat` / `cycle`, transforms
  `map` / `filter` / `take` / `take_while` / `skip` / `zip` / `enumerate` /
  `chain`, and terminals `fold` / `collect` / `count` / `any` / `all` /
  `find` / `last`. Each operation is available both as an OOP method and as a
  module function accepting a `List` or `Iterator`.
- New `std.set` module functions over the built-in `Set`: `empty` /
  `singleton` / `from_list` / `to_list` / `contains` / `has` / `add` /
  `remove` / `union` / `intersect` / `difference` / `is_subset` / `len` /
  `is_empty` / `map` / `filter` / `fold`. Sets are immutable and structural.
- New `std.url`: `Url` record (`scheme`, `host`, `port`, `path`, `query`,
  `fragment`), `parse` / `build` (idempotent round trip), `query_param` /
  `query_pairs`, and `Url` methods `to_str`, `with_query`, `with_fragment`,
  `with_path`, `with_port`, `with_scheme`, `with_host`, `query_get`.
- New `std.crypto`: `sha512`, `hmac_sha256`, `constant_time_eq` (over `Str` or
  `Bytes`) and `random_bytes` returning `Result(Bytes)`; self-contained C
  implementation in `src/ext/crypto.c` using the host secure random source.
- New `std.stats`: `mean`, `median`, `mode`, `modes`, `variance`, `stddev`
  (population), `percentile` (R-7 linear interpolation), `min`, `max`, `range`,
  `sum`, `summary`, plus `Dataset` / `Summary` records and their methods.
- New `std.cli`: immutable `Parser` (`flag`, `option`, `parse`, `parse_args`,
  `help_text`) and `Parsed` (`get_flag`, `get_option`, `positionals`,
  `wants_help`) records, with module-level entry points `parse_argv`,
  `parse_env`, `format_help`, `parsed_flag`, `parsed_option`.
- New `std.log`: leveled logging (`DEBUG` / `INFO` / `WARN` / `ERROR`) with an
  immutable `Logger` record, stdout/stderr/auto targets, templates, optional
  timestamps and a fixed-clock override; methods plus module-level
  `set_level` / `set_target` / `set_time` / `set_clock` / `set_template` /
  `emit`.
- New `std.process`: `ProcessResult` (`status`, `stdout`, `stderr`), `run` /
  `run_argv` (direct argv, no shell), `shell`, `success` / `check` methods and
  `is_success` / `require_ok`, with `cwd`, `env` and `timeout_ms` support;
  C implementation in `src/ext/process.c`.
- `fs.glob(pattern)` finds paths by wildcard (`*`, `?`, `**`, `[...]`),
  returning `Result(List(Str))` with normalized `/`-separated paths.
- `path.relative(base, target)` computes a relative path (or falls back to the
  normalized target when no relative path exists); `path.match_glob(path,
  pattern)` matches whole paths lexically without touching the file system.
- `fs` and `path` now import `Result` from `std.core` instead of declaring
  their own. Other std modules' `import std.result` / `std.list` / `std.map`
  and `result.` / `list.` / `map.` module prefixes are rewritten to
  `std.core` / `core.`.
- Docs: `docs/stdlib/core.md` / `core.zh.md` is rewritten as the merged
  reference for Result, List and Map (with overload notes); the `list`, `map`
  and `result` pages are removed. `docs/stdlib/` adds pages for `iter`, `set`,
  `url`, `crypto`, `stats`, `cli`, `log`, `process`, `encoding`, `memory` and
  `serialize`; the module tables and counts in the READMEs and language
  reference are refreshed (28 modules, 411 exported names).

### Tooling

- `vela check [FILE...] [--json]` compiles without running: the named files go
  through lex, parse, type check and compilation; the whole import closure is
  walked with the loader's own treatment (parse + compile), and missing,
  escaping or circular imports are reported. `--json` prints one object
  `{ok, files, modules, diagnostics: [{file, line, col, severity, kind,
  message}]}` on stdout (`col` reserved, `null` for now; `kind` is `syntax` /
  `type` / `load` / `io`). Exit 0 clean, 1 diagnostics, 2 usage.
- `vela test [PATH...] [-k SUBSTR] [--list] [--json]` runs tests: files ending
  in `_test.vela` (recursively under `tests/` by default, or whatever paths are
  given) are loaded as modules without running `main`, and their zero-argument
  top-level `test_*` functions run in definition order. A failed case (assert,
  panic, runtime error) is reported and the remaining cases continue; a suite
  that fails to load counts as one failed `<load>` case. `--json` redirects the
  tests' own stdout to stderr and prints only the result object; `-k` filters by
  name/suite substring; `--list` lists cases without running them.
- `std.test` (`lib/std/test.vela`): `eq`, `neq`, `approx`, `is_true`,
  `is_false`, `fail`; failures go through `assert`.
- `vela test` / `vela check` are listed in the `vela --help` usage text.

### Package manager and environment

- `vela why <import-path>` re-solves (same cache and `VELA_OFFLINE` handling as
  `install`) and prints the selected version, every constraint with who declared
  it, and one shortest chain from `<root>` along the solved deps. The resolver
  now carries this provenance on `ResolvedPackage::constraints`.
- `vela outdated [--json]` asks the remote tags of every locked git package and
  lists those with a newer version; report only, lock file untouched.
- `vela doctor [--json] [--strict]` checks platform, git, the C compiler, the
  writable `VELA_HOME`/`VELA_CACHE`/`VELA_BUILD` directories, and (inside a
  package) the package manifest and whether `vela.lock` matches it. `fail` is
  reserved for basic breakage; `--strict` turns `warn` into a non-zero exit.
- `vela cache list|prune|verify [--json]`: inspect the git package cache, native
  build artifacts and the bytecode compile cache; prune dead compile-cache
  entries (source gone or corrupt) and native artifacts (`--git` also drops git
  package caches; `--dry-run` only reports); verify checks compile-record CRC,
  git cache structure and artifact readability (`--repair` removes broken
  entries). `bc_cache_entry_source()` exposes the source path stored in a
  `.vbc` record.
- The four commands are in the `vela --help` usage text and spec 18.11.8–18.11.11.
- `vela doc [PATH...] [--json]` exports each module's public interface from source
  (lex + parse only): exported names in declaration order with `kind`, line,
  parameter names/types/default flags, `*args`/`**kwargs` names, return type and
  the comment block directly above the definition. `--json` is a symbol index for
  editors/doc sites; without it a one-line-per-export text listing is printed.
  Spec 18.11.12.

### Benchmarks and formatting

- `vela bench [PATH...] [-k SUBSTR] [--reps N] [--warmup N] [--json]`: benchmark
  files are `*_bench.vela` under `bench/` (or any explicit path). They are loaded
  as modules without running `main`; zero-argument top-level `bench_*` functions
  run in definition order, each after `--warmup` (default 3) unmeasured calls,
  timed over `--reps` (default 30) calls with `steady_clock`; min / median / max
  nanoseconds are reported. `--json` prints `{ok, reps, warmup, passed, failed,
  benches: [{suite, name, ok, reps, min_ns, median_ns, max_ns, error?}]}` and
  redirects benchmark stdout to stderr. Report only — no thresholds or baselines.
  `bc_load_bench_suite()` shares the suite loader with `bc_load_test_suite()`
  (factored into `load_suite_functions(path, prefix)`). Spec 18.11.13.
- `std.bench` (`lib/std/bench.vela`): `measure(f, reps = 30, warmup = 3)` returns
  `Ok((min_ns, median_ns, max_ns)) | Err(Str)` for timing snippets inside ordinary
  programs (uses `std.time.now_ns`).
- `vela fmt [PATH...] [--check] [--json]`: conservative whitespace-hygiene
  formatter. Removes trailing whitespace, collapses runs of spaces/tabs inside a
  line (outside strings/comments, keeping whitespace before `#` for alignment),
  leaves f-string lines un-collapsed, collapses runs of blank lines and blank
  lines at start/end, ensures one final line ending, preserves indentation and the
  file's line-ending style (CRLF stays CRLF). It adds/removes no tokens: token
  sequences are identical before and after, and the rules are idempotent.
  `--check` reports `would reformat <path>` and exits 1; `--json` prints
  `{files, changed, changed_files}`. Spec 18.11.14.
- The two commands are in the `vela --help` usage text; acceptance scripts
  `tools/check_bench.py` and `tools/check_fmt.py` are wired into
  `tools/verify_clean.sh`.

### Diagnostics

- `diag_clear_stack()` lets tools consume failure messages without printing
  them (used by `vela test --json`).

### Checker

- Fixed a stack overflow in the type checker when a type variable was bound to
  a type containing itself (for example passing `('T) -> List('U)` where
  `('T) -> 'U` was expected, as `std.list.flat_map` does when it is the entry
  file). The binding now becomes `Any`, consistent with the checker's
  "rather miss than misreport" rule. `kCompilerVersion` bumped to 10.

## 0.2.0 — 2026-12-14

### FFI

- `extern "path" [symbol] [slow]` declares an external function backed by a C
  shared library; the call signature is uniform:
  `vela_value* name(const vela_value** argv, size_t argc)`.
- `include/vela.h` exposes the ABI: value accessors, constructors, `vela_set_error`
  / `vela_last_error`, `vela_flush_all`. The function table is injected after
  `dlopen`, so libraries link nothing from the interpreter.
- `slow` moves the call to a worker thread; order-sensitive work stays on the
  calling thread.
- `vela_should_yield()` / `vela_yield()` give C code the same slice primitives as
  the language's `yield`.
- Documentation: `docs/ffi.md`, `docs/ffi.zh.md`.

### Standard library

- Dotted builtins (`math.*`, `hash.*`, `fs.*`, `io.*`, `os.*`, `time.*`,
  `random.*`, `net.*`, …) moved out of the interpreter into an external C
  library, `libvela` (`src/ext/*.c`), bound with `extern "vela:libvela"`.
  `libcurl` for `net.*` is linked statically into the same library.
- Pure data operations (`list.take`, `list.zip`, `string.lower`, …) are written
  in Vela instead of C.
- Global builtins (`print`, `length`, `Str`, `format`, `assert`, `type`, …) stay
  built in.
- `time.format` is now `time.format_ms`, matching the timestamp argument.
- `format` / f-string format specs follow the C++20 grammar.

### Language

- `yield` statement: hands back the unused remainder of the current 5 ms slice.
  It is a statement, not a coroutine primitive — no value in or out, no way to
  wait on it.
- `format` spec alignment, `extern` declarations and `yield` are covered by
  `goal/groups/yield.vela` and the spec clauses 12.5.6.

### Package manager

- `vela.json` manifest, `vela.lock` lock file, `vela_modules/` install tree.
- Import paths (`host/owner/repo`) resolve to packages, independent of the
  working directory.
- Dependencies from git (tags resolved through each commit's `vela.json`, not
  the tag name), `path` (local directories) and exact `rev`; semver constraints
  (`^ ~ >= > <= < = *`, conjunctive terms); minimal version selection with
  transitive dependencies and conflict diagnostics.
- Content-addressed cache under `~/.vela/cache`, offline install from the cache.
- Native packages: no binaries in the repository. Sources are compiled on
  install (`native.sources`) or a release asset is downloaded and verified
  (`native.release`, optional `sha256`); artifacts live in `~/.vela/build`,
  keyed by package, commit, platform and the `vela.h` fingerprint.
- `extern "pkg:name"` resolves to the current package's native artifact.
- Mirror support: `VELA_MIRROR` rewrites only the host prefix; candidate
  probing (`VELA_MIRROR_CANDIDATES`) caches the lowest-latency endpoint for 24h.
- `vela env [DIR]` creates a virtual environment (default `.vela-env/` in the
  project root): settings, cache and build artifacts live inside it and are
  picked up automatically when running `vela` from the project; `vela install`
  still installs packages into the project's `vela_modules/`. `vela env --show`
  prints the effective settings; `-w` / `-u` write to the active environment.
  The environment ships `activate.sh`, `activate.bat`, `activate.ps1` (set
  `VELA_HOME` to the environment) and `deactivate.sh`, `deactivate.bat`,
  `deactivate.ps1` (restore the previous value).
- `vela init`, `vela add`, `vela remove`, `vela install`,
  `vela update`, `vela list`, `vela tree`, `vela vendor`, `vela verify`.
- Specification: `docs/spec/18-packages.md` / `.zh.md`.
- Acceptance: `tools/check_pkg.py`, wired into `tools/verify_clean.sh`.

## 0.1.0

Initial release: bytecode interpreter, immutability, implicit parallelism with
`*` as the only join point, ADTs, records, pattern matching, modules, standard
library, REPL, `--explain`, compile cache.
