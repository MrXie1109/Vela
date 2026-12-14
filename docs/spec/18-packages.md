# 18 Packages

There is no central registry. A package is a git repository, and the repository
path is the package's identity. Versions live in the repository itself, not in an
index somebody else maintains.

---

## 18.1 Terms

| Term | Meaning |
| --- | --- |
| **import path** | `host/owner/repo`, e.g. `github.com/acme/json`. Doubles as the package identifier |
| **repository** | A git repository whose root holds `vela.json` |
| **package** | The Vela sources in that repository, plus the native artifacts built from it |
| **lock file** | `vela.lock`, pins the exact commit of every resolved package |
| **environment** | The user-level directories and settings under `~/.vela` |

---

## 18.2 Repository equals package

18.2.1 One repository **MUST** contain exactly one package.

18.2.2 The repository root **MUST** contain `vela.json`. A repository without it is
not a package and **MUST** be rejected at install time.

18.2.3 A package consists of `.vela` sources and, optionally, C sources. **Compiled
binaries MUST NOT be committed to the repository** — no `.so`, `.dll`, `.dylib`,
`.o`, or `.a`. A repository containing them is rejected.

18.2.4 The import path **MUST** be the repository path without scheme or `.git`
suffix: `github.com/acme/json`.

---

## 18.3 `vela.json`

Fixed name, fixed location, JSON object, UTF-8, no comments (JSON has none).

```json
{
  "name": "github.com/acme/json",
  "version": "0.3.1",
  "entry": "src/json.vela",
  "description": "JSON parse and render",
  "dependencies": {
    "github.com/acme/util": { "tag": "^1.2.0" }
  },
  "native": {
    "sources": ["c/fast.c"],
    "include": ["c"],
    "defines": ["VELA_JSON_FAST=1"],
    "links": ["m"]
  }
}
```

| Field | Type | Required | Meaning |
| --- | --- | --- | --- |
| `name` | string | yes | Import path. **MUST** equal the repository path character for character |
| `version` | string | yes | Semantic version, §4 |
| `entry` | string | yes | File loaded by `import "<name>"`. Relative to the repository root |
| `description` | string | no | One line, shown by `vela list` |
| `dependencies` | object | no | §5 |
| `native` | object | no | §6 |

18.3.1 Unknown top-level fields are an error. Typos must not be silently ignored.

18.3.2 `name` is verified strictly: a fork that keeps the old name is rejected
rather than silently accepted under a different identity. Publishing a fork
requires editing the field, which is the intended friction.

18.3.3 `entry` **MUST** resolve inside the repository. Escaping the package root is
an error.

---

## 18.4 Versions

18.4.1 `version` in `vela.json` is the **only** authority on a package's version.

18.4.2 Tag names carry no meaning. A tag matching `v*` is treated as an *index
entry* — a commit worth reading — and nothing more. Tags that do not match `v*`
are ignored entirely.

18.4.3 The candidate set for a package is: every `v*` tag, plus the default branch
head. For each candidate the implementation reads `vela.json` at that commit and
takes `version` from it.

18.4.4 A `version` **MUST** match `MAJOR.MINOR.PATCH`, optionally followed by a
pre-release suffix (`-rc1`). Pre-release versions are excluded from constraint
solving unless a dependency names them exactly.

18.4.5 A tag whose name disagrees with `vela.json` at that commit is **not** an
error. The JSON wins; the tag was never more than a pointer.

18.4.6 Two candidates declaring the same `version` is an error: the repository is
ambiguous and **MUST** be reported, not resolved by picking one.

---

## 18.5 Dependencies

18.5.1 Form:

```json
"dependencies": {
  "github.com/acme/util":  { "tag": "^1.2.0" },
  "github.com/acme/mathx": { "rev": "9b3f0c2d4e5f..." },
  "../local":              { "path": "../local" }
}
```

Exactly one of `tag`, `rev`, `path` per dependency.

18.5.2 **Transitive dependencies participate.** The `dependencies` object of every
resolved package is collected and solved together with the root project's. A
package's own dependencies are what it declares; there is no separate
"dev-dependencies".

18.5.3 Constraint syntax (`tag`):

| Form | Meaning |
| --- | --- |
| `"1.2.0"` | `^1.2.0` — at least 1.2.0, below 2.0.0 |
| `"^1.2.0"` | at least 1.2.0, below 2.0.0 |
| `"~1.2.0"` | at least 1.2.0, below 1.3.0 |
| `">=1.2.0"`, `">1.2.0"`, `"<2.0.0"`, `"<=2.0.0"` | as written |
| `"=1.2.0"` | exactly 1.2.0 |
| `"*"` | any version |
| `">=1.2.0 <2.0.0"` | space-separated terms are conjunctive |

18.5.4 `rev` pins a commit and bypasses solving for that package. `path` is a local
directory, used as is, never fetched, and recorded in the lock without a commit.

18.5.5 Solving is **minimal version selection**: for each package, choose the lowest
version satisfying every constraint, then freeze it. There is no backtracking and
no optimisation objective — the result is a function of the lock file and the
declarations, not of solve order.

18.5.6 A conflict is reported with the full chain: which package required what, all
the way back to the root. "no version satisfies" alone is not an acceptable
diagnostic.

18.5.7 Flat resolution: one version per import path for the whole build. Multiple
versions of the same package are not representable. The language registers ADT
constructors globally (`70_dup_ctor`), so two versions of one package would
collide on names rather than stay isolated.

---

## 18.6 Native code

18.6.1 The repository holds C sources and the declaration, never the binary (§2.3).

18.6.2 Two ways to obtain the binary, tried in order:

a) **release** — download a prebuilt artifact published with the repository;
b) **sources** — compile locally.

Both may be declared; a failed release download falls back to compiling.

```json
"native": {
  "release": {
    "assets": {
      "windows-x64": { "url": "https://github.com/acme/json/releases/download/v0.3.1/json-windows-x64.dll" },
      "linux-x64":   { "url": "https://github.com/acme/json/releases/download/v0.3.1/libjson-linux-x64.so" }
    }
  },
  "sources": ["c/fast.c"],
  "include": ["c"],
  "defines": ["VELA_JSON_FAST=1"],
  "links": ["m"]
}
```

18.6.3 Platform keys are `<os>-<arch>`: `windows-x64`, `linux-x64`, `linux-arm64`,
`darwin-arm64`, `darwin-x64`.

18.6.4 `release` entries carry an optional `sha256`. When present it **MUST** match
the download or the artifact is discarded. When absent the download is accepted —
`rev` pinning already makes the URL immutable.

18.6.5 The compile command is generated by Vela from the structured fields. A
`native` block **MUST NOT** carry a raw command line or arbitrary compiler flags;
`install` never executes text supplied by a package.

18.6.6 Artifacts are stored in the user cache, keyed by
`(import path, commit, platform, hash of include/vela.h)`. A changed ABI header
invalidates every cached artifact.

18.6.7 A package with `native` and neither a usable `release` entry nor a working C
compiler fails installation with a message naming what is missing. Pure-Vela
packages are unaffected.

---

## 18.7 Module resolution inside a package

18.7.1 `import "<host>/<path>"` resolves to `vela_modules/<host>/<path>/<entry>`.

18.7.2 `import "./x"` and `import "../x"` resolve relative to the importing file and
**MUST NOT** escape the package root. Escaping is a diagnostic, not a warning.

18.7.3 Native artifacts are referenced with a new prefix:

```vela
fast(x: Int) -> Int = extern "pkg:native" "vela_fast"
```

`pkg:<lib>` resolves to the cached artifact of the **current** package. The
existing `vela:` prefix keeps its meaning (next to the executable); the two do
not overlap.

---

## 18.8 Environment

18.8.1 `vela env [DIR]` creates a **virtual environment**. The default directory
is `.vela-env/` at the project root (the current directory when there is no
project). The directory carries a `vela-env.json` marker file, plus `activate.sh` /
`activate.bat` / `activate.ps1` that set `VELA_HOME` to it (remembering the
previous value) and `deactivate.sh` / `deactivate.bat` / `deactivate.ps1` that
restore it.

18.8.2 Inside a directory that lies under an environment, the environment is
used automatically: `VELA_HOME` resolves to the environment directory, so its
`env.json`, `cache/` and `build/` live there. The environment holds only cache,
build artifacts and settings; `vela install` still installs packages into the
project's `vela_modules/` (18.12). Deleting the environment directory removes
all of its state and leaves the project untouched.

18.8.3 Resolution order: the `VELA_HOME` environment variable, then the nearest
environment found walking up from the current directory (a directory containing
`vela-env.json`, or a `.vela-env/` child that contains it), then `~/.vela`.

18.8.4 Recognised keys:

| Key | Default | Meaning |
| --- | --- | --- |
| `VELA_HOME` | active environment, else `~/.vela` | root of everything below |
| `VELA_CACHE` | `$VELA_HOME/cache` | fetched git trees |
| `VELA_BUILD` | `$VELA_HOME/build` | compiled native artifacts |
| `VELA_MODULES` | `<project>/vela_modules` | installed packages (relative to the project) |
| `VELA_CC` | `cc` / `gcc` | C compiler |
| `VELA_OFFLINE` | `0` | when `1`, no network access is attempted |
| `VELA_MIRROR` | unset | preferred git mirror endpoint, §9 |

18.8.5 `vela env --show` prints the effective settings. `vela env -w KEY=VALUE`
writes and `vela env -u KEY` removes a setting: in the active environment's
`env.json` when one is active, otherwise in `~/.vela/env.json`.

18.8.6 Environments are independent: no cache, build artifact or setting is
shared between two environments or with `~/.vela`.

---

## 18.9 Sources and mirrors

18.9.1 Import paths map to clone URLs by scheme addition only:

```
github.com/acme/json  ->  https://github.com/acme/json.git
gitlab.com/x/y        ->  https://gitlab.com/x/y.git
```

No host is privileged. A path already ending in `.git` is used unchanged.

18.9.2 A mirror endpoint rewrites the host prefix, not the path:

```
vela env -w VELA_MIRROR=https://mirror.example.com/git
github.com/acme/json  ->  https://mirror.example.com/git/github.com/acme/json.git
```

18.9.3 When `VELA_MIRROR` is unset, Vela may probe a built-in candidate list once
per day, keep the lowest-latency endpoint in `~/.vela/mirror.json`, and use it for
subsequent fetches. Probing **MUST NOT** change package identity: `name`
verification always compares against the canonical path, never the mirror path.

18.9.4 Mirrors serve fetches only. Metadata, resolution and the lock file are
computed from the package's own content.

---

## 18.10 Lock file

`vela.lock`, next to `vela.json`, committed to version control.

```json
{
  "version": 1,
  "packages": [
    {
      "name": "github.com/acme/util",
      "version": "1.2.4",
      "source": "git+https://github.com/acme/util.git",
      "commit": "9b3f0c2d4e5f6071...",
      "deps": []
    }
  ]
}
```

18.10.1 `commit` is a full 40-character hash. Git verifies object integrity, so no
separate checksum is stored.

18.10.2 `vela install` with a lock file installs exactly what it pins and **MUST NOT**
re-solve.

18.10.3 A lock file that disagrees with `vela.json` (a dependency added or removed by
hand) is an error naming the difference, not a silent re-solve. `vela update`
performs the re-solve.

18.10.4 Package order in the array is stable and sorted by `name`, so the file diffs
cleanly.

---

## 18.11 Command line

Subcommands are bare words, peer to the existing `lex` / `repl` / `help`.

```
vela                                 interactive session
vela <file.vela>                     run a file
vela lex <file.vela>                 dump the token stream
vela check [FILE...] [--json]        compile without running; report diagnostics
vela test [PATH...] [-k SUBSTR] [--list] [--json]
                                     run tests (test_* functions in *_test.vela)
vela env [-w KEY=VALUE | -u KEY]     show or change the environment
vela init [name]                     write vela.json for a new package
vela add <import-path>[@constraint]  add a dependency, solve, fetch
vela remove <import-path>            drop a dependency
vela install                         install exactly what vela.lock pins
vela update [import-path...]         re-solve and rewrite the lock
vela list                            resolved packages and versions
vela tree                            dependency tree
vela vendor                          copy dependencies into vela_modules/
vela verify                          check the package against this document
vela why <import-path>               explain which constraints pulled a package in
vela outdated [--json]               list git packages newer than the vela.lock pins
vela doctor [--json] [--strict]      check the toolchain, directories and vela.lock
vela cache list|prune|verify [...]   inspect, prune or verify the caches
vela doc [PATH...] [--json]          export signatures and comments (text or --json symbol index)
vela bench [PATH...] [-k SUBSTR] [--reps N] [--warmup N] [--json]
                                     time bench_* functions in *_bench.vela
vela fmt [PATH...] [--check] [--json]
                                     whitespace-hygiene formatting (--check: report only)
vela --version                       print version
```

18.11.1 `--explain` and `--no-cache` keep working from any position.

18.11.2 The first argument matching a subcommand name is the subcommand; a file with
a colliding name is named explicitly (`vela ./init.vela`).

18.11.3 Usage errors exit `2` on stderr. Runtime failures (network, solve conflict,
validation) exit `1` through the normal diagnostic path. Success exits `0`.

18.11.4 Package subcommands do not forward arguments to a script.

18.11.5 `vela check [FILE...] [--json]` performs lexing, parsing, type checking and
compilation only: it does not execute the program, does not run `main`, and does not
read or write the compile cache. Each file argument may be a file or a directory
(directories are searched recursively for `*.vela`). With no files it checks the
`entry` of the current package's `vela.json`; outside any package that is a usage
error. Named files go through the type checker; modules in the import closure get
the loader's own treatment — lex, parse and compile (the runtime loader type-checks
only the entry file). Unresolvable imports, imports escaping the package root
(18.7.2) and circular imports are diagnostics. Exit `1` when there are diagnostics;
otherwise print one line `ok: <files> file(s), <N> module(s) checked` (`<N>` includes
the entry). With `--json` stdout carries exactly one JSON object:

```json
{
  "ok": false,
  "files": 1,
  "modules": 1,
  "diagnostics": [
    {
      "file": "src/main.vela",
      "line": 4,
      "col": null,
      "severity": "error",
      "kind": "type",
      "message": "call to add: argument 1 expects Int, got Str"
    }
  ]
}
```

`kind` is one of `syntax` / `type` / `load` (module missing, escaping, circular) /
`io` (unreadable file). `severity` is currently always `error`. `col` is reserved:
diagnostics carry only a line for now, so it is always `null`. In `--json` mode
diagnostics are not written to stderr. `files` counts the named files (after
directory expansion); `modules` counts every file checked, import closure included.

18.11.6 `vela test [PATH...] [-k SUBSTR] [--list] [--json]`: test files are files
whose names end in `_test.vela`. With no paths they are searched recursively in
`tests/` under the project root (the current directory when no `vela.json` is
found); without a `tests/` directory the top level of the root is scanned for
`*_test.vela`. An explicit file is tested whatever its name; an explicit directory
is searched recursively for `*_test.vela`.

- A test file is loaded as a module: imports run, top-level definitions are bound in
  source order, and **`main` is not run**. Every zero-argument top-level function
  whose name starts with `test_` is a case, executed in definition order. Other
  definitions are not cases; top-level bare expressions (fixtures) run as in a
  normal run.
- A failing case (failed `assert`, `panic`, runtime error) is recorded as that case
  failing and later cases still run. A `test_*` function with parameters is reported
  as a failure and not called.
- A suite that fails to load (syntax, type or import error) counts as one failed
  case named `<load>`; other suites continue.
- `-k SUBSTR` runs only cases whose name or suite path contains the substring.

Exit codes: `0` when everything passes; `1` on any failure, when no test file is
found, or when no case ran; `2` for usage errors. Human output goes to stdout
(`ok` / `FAIL`, name, time, ending with `<N> test(s): <P> passed, <F> failed`);
failure diagnostics go to stderr in the same format as running a file. With
`--json` stdout carries exactly one JSON object:

```json
{
  "ok": false,
  "passed": 1,
  "failed": 1,
  "tests": [
    {"suite": "tests/add_test.vela", "name": "test_add", "ok": true, "ms": 0.2},
    {"suite": "tests/add_test.vela", "name": "test_bad", "ok": false, "ms": 0.3,
     "error": {"file": "tests/add_test.vela", "line": 9, "col": null,
               "kind": "runtime", "message": "expected 3, got 2"}}
  ]
}
```

`error` is present only on failure and has the shape of a `diagnostics` element from
18.11.5. In `--json` mode anything a test body writes to stdout is redirected to
stderr while cases run, so stdout holds only the JSON. `--list` prints the cases
found (`<file>: <name>`) without running them; `<file>` is relative when it lies
under the current directory. `std.test` (`lib/std/test.vela`) provides the assertion
helpers `eq` / `neq` / `approx` / `is_true` / `is_false` / `fail`; every failure goes
through `assert`.

18.11.7 `vela check` and `vela test` do not forward arguments to a script;
`--explain` and `--no-cache` are still stripped from any position (they have no
effect on `check`).

18.11.8 `vela why <import-path>` re-solves the project (with the same cache and
`VELA_OFFLINE` handling as `vela install`), prints the selected version and source,
lists every constraint with who declared it (the root manifest is shown as `<root>`;
path dependencies record the directory and rev dependencies the commit), and finally
prints one shortest chain from `<root>` along the solved `deps`:

```
example.com/lib/y 1.0.0  (git+https://example.com/lib/y.git)
  ^1.0.0  (required by <root>)
  ^1.0.0  (required by example.com/lib/mid)
  chain: <root> -> example.com/lib/mid -> example.com/lib/y
```

A package outside the dependency graph exits `1` (the diagnostic mentions
`try vela list`); running outside a package is a runtime failure (`1`); wrong
arguments exit `2`. It writes neither the lock file nor `vela_modules/`.

18.11.9 `vela outdated [--json]` asks the remote tags for every git package in
`vela.lock` (versions come from `vela.json` at each tag, as during resolution) and
lists the newest version when it is newer than the locked one; path dependencies are
skipped. Human output is one line `<name> <current> -> <latest>  (<source>)`, or
`all up to date (<N> git package(s) checked)` when nothing is newer. `--json` prints
`{"checked": N, "outdated": [{"name", "current", "latest", "source"}]}`. It only
reports: in-constraint upgrades are `vela update`, widening a constraint is an edit
to `vela.json`. Exit `0` on success (with or without outdated packages), `1` on
network/git failure, `2` for usage errors.

18.11.10 `vela doctor [--json] [--strict]` checks: the platform, whether `git` is in
PATH, whether the C compiler (`VELA_CC`, default `cc`) runs, and whether
`VELA_HOME` / `VELA_CACHE` / `VELA_BUILD` can be created and written to. Inside a
package it also reports the package name and version and whether the dependency
names in `vela.lock` and `vela.json` agree (outside a package it says so). Each item
has a status `ok` / `warn` / `fail`; `fail` is reserved for basic breakage (an
unwritable directory, an unreadable manifest), while a missing git, a missing C
compiler, a missing or stale lock file are `warn`. Human output is one line
`<ok|warn|FAIL> <name>: <detail>` and a final `<ok> ok, <warn> warn, <fail> fail`.
`--json` prints `{"ok": bool, "checks": [{"name", "status", "detail"}]}`. Any `fail`
exits `1`; `--strict` makes `warn` exit `1` too. doctor creates the standard
directories (`VELA_HOME` and friends) and never writes project files.

18.11.11 `vela cache list|prune|verify [options]` manages three caches:

| Kind | Location | Contents |
| --- | --- | --- |
| git package cache | directories ending in `.git` under `<VELA_CACHE>/git` (`host/owner/repo.git` nested, or flat `local-xxxxxxxx.git`) | local mirrors of remote repositories |
| native build artifacts | `<VELA_BUILD>/pkg` | artifacts compiled/downloaded at install time; rebuildable |
| compile cache | `cache/*.vbc` next to the executable | bytecode cache for the entry file and imported modules |

- `vela cache list [--json]`: item count (git: repositories; native: top-level
  entries; compile cache: `.vbc` files) and byte size for each. `--json`:
  `{"git_cache": {"path","packages","bytes"}, "native_build": {"path","entries","bytes"},
  "compile_cache": {"path","entries","bytes"}}`.
- `vela cache prune [--dry-run] [--git] [--json]`: removes (1) compile-cache entries
  whose source file no longer exists (paths are resolved against the **current
  directory** — relative-path entries refer to the cwd at compile time) and corrupt
  entries, and (2) all native build artifacts. The git package cache is touched only
  with `--git` (removing it forces a fetch on the next install). Entries that cannot
  be removed (in use, permissions) are not counted. `--dry-run` only reports.
  `--json`: `{"dry_run", "pruned", "freed_bytes", "items": [{"kind","path","bytes"}]}`
  with `kind` in `compile` / `native` / `git`.
- `vela cache verify [--repair] [--json]`: compile entries must pass the magic,
  length and CRC checks and expose their source path; git repository directories must
  contain `HEAD` and `objects`; native artifact files must be readable. Any broken
  entry exits `1`; `--repair` removes broken entries and exits `0` once all are gone.
  `--json`: `{"ok", "checked", "repaired", "broken": [{"path","why"}]}`.

A missing or unknown subcommand or option exits `2`. None of these commands modify
`vela.json`, `vela.lock` or source files.

18.11.12 `vela doc [PATH...] [--json]` exports the public interface from source: lex
and parse only — nothing is executed and imports are not loaded. With no paths the
scope is the current package root (or the current directory outside a package);
directories are searched recursively for `*.vela`, skipping `vela_modules`,
`.vela-env`, `build`, `.git` and `node_modules`. Each module's exports are listed in
the order of the `export` declarations:

- `kind`: `fn` (function definition), `value` (non-function top-level definition),
  `type` (type definition), `unknown` (exported but no definition found).
- Functions also carry `line` (the definition line), `params` (each
  `{"name","type","default"}`; `type` is the annotation text as written, empty when
  absent; `default` marks parameters with a default value), `vararg` (the `*args`
  name, empty when absent), `kwarg` (the `...kwargs` name), `returns` (the return
  annotation, empty when absent) and `summary` (the contiguous `#` comment block
  directly above the definition: comment marker and one space stripped, multiple
  lines joined with `\n`; a blank line in between means no summary).

`--json` prints one object on stdout:

```json
{
  "modules": [
    {"file": "src/main.vela", "module": "main",
     "exports": [
       {"name": "add", "kind": "fn", "line": 2,
        "params": [{"name": "a", "type": "Int", "default": false},
                   {"name": "b", "type": "Int", "default": true}],
        "vararg": "", "kwarg": "", "returns": "Int", "summary": "加上 b。"}
     ]}
  ],
  "errors": []
}
```

`module` is the file stem; `file` is shown relative to the current directory when it
lies underneath it (otherwise as given). Files that fail to parse or open go into
`errors` (`{"file","kind","message"}`, `kind` is `syntax` or `io`) while the rest
are still exported; any `errors` exit `1`, all success exits `0`, a missing path or
usage error exits `1` / `2`. Without `--json` each export prints one signature line
(`name(a: T, b: T = ..., *args, ...kw) -> R`) plus the first summary line, and
diagnostics go to stderr.

18.11.13 `vela bench [PATH...] [-k SUBSTR] [--reps N] [--warmup N] [--json]` times
benchmarks. The conventions mirror `vela test` (18.11.6): benchmark files are files
whose names end in `_bench.vela`; with no paths they are searched recursively under
`bench/` at the project root (the current directory outside a package); without a
`bench/` directory the top level of the root is scanned for `*_bench.vela`; an
explicit file is timed whatever its name, an explicit directory is searched
recursively for `*_bench.vela`. A file is loaded as a module (imports run, top-level
definitions are bound in source order, `main` is not run) and its zero-argument
top-level functions whose names start with `bench_` are the benchmarks, run in
definition order.

- Each benchmark runs `--warmup` times unmeasured (default `3`), then `--reps` times
  measured (default `30`); both options require positive integers (usage error
  otherwise). One iteration calls the function once through the bytecode call entry
  — the reading includes that fixed call overhead — timed with a monotonic clock
  (`steady_clock`), in nanoseconds.
- Reports min / median / max. Reporting only: no thresholds, no baseline comparison
  (save the `--json` output and compare externally if you want a gate).
- A failing benchmark (panic, runtime error) is recorded as failed and later ones
  continue; a `bench_*` with parameters is a failure and is not called; a suite that
  fails to load counts as one failed case named `<load>`. `-k SUBSTR` runs only
  benchmarks whose name or suite path contains the substring.

Exit codes: `0` when everything ran; `1` on a load failure, a failed benchmark, no
benchmark file found, or nothing ran; `2` for usage errors. Human output goes to
stdout:

```
bench/sum_bench.vela
  bench bench_sum: min 391000 ns  median 393000 ns  max 408000 ns  (5 reps)
2 benchmark(s): 2 ok, 0 failed
```

Failure diagnostics go to stderr (same format as running a file). With `--json`
stdout carries exactly one JSON object:

```json
{
  "ok": true,
  "reps": 5,
  "warmup": 2,
  "passed": 2,
  "failed": 0,
  "benches": [
    {"suite": "bench/sum_bench.vela", "name": "bench_sum", "ok": true,
     "reps": 5, "min_ns": 391000, "median_ns": 393000, "max_ns": 408000}
  ]
}
```

A failed entry has `ok: false`, no timing fields, and an `error` (the shape of a
`diagnostics` element from 18.11.5). While `--json` runs, anything a benchmark
writes to stdout is redirected to stderr.

18.11.14 `vela fmt [PATH...] [--check] [--json]` is a **whitespace-hygiene**
formatter (v1, conservative rules, whitespace only):

1. Trailing whitespace (spaces / tabs) is removed from every line. Line endings
   follow the file: if the first line ending is CRLF the output is CRLF, otherwise
   LF — no cross-platform conversion.
2. Indentation (leading whitespace) is preserved byte for byte, spaces or tabs.
3. Within a line, runs of spaces/tabs outside strings and comments collapse to one
   space; the whitespace immediately before a `#` comment is preserved (inline
   comment alignment stays). String literals (`"..."`, `b"..."`) keep their content
   (escapes included); the comment text after `#` is copied verbatim.
4. Lines containing an f-string skip rule 3 (the rest still applies): `{}`
   interpolation may nest quotes, which the line scanner does not second-guess, so
   the whole line's intra-line whitespace is kept.
5. Runs of blank lines collapse to one; blank lines at the start and end of the file
   are removed.
6. A non-empty file ends with exactly one line ending; an empty or
   whitespace-only file becomes empty.

No token is added or removed: no spaces are inserted around operators or commas, no
line is split or joined, imports/exports are not reordered, comment text is
untouched apart from trailing whitespace. The token sequence (kind and text) is
therefore identical before and after. The rules are idempotent: formatting an
already formatted file changes nothing.

With no paths the scope is the current package root (the current directory outside a
package), recursively for `*.vela`, skipping `vela_modules`, `.vela-env`, `build`,
`.git` and `node_modules`; an explicit file is the only file processed, an explicit
directory is searched recursively for `*.vela`. By default files are rewritten in
place: each changed file prints `formatted <path>` and the run ends with
`<N> file(s) checked, <M> reformatted`. `--check` writes nothing: files that would
change print `would reformat <path>`, the run exits `1` if any would change and `0`
otherwise (printing `ok: <N> file(s) already formatted`). `--json` changes only the
output shape (not whether files are written):

```json
{"files": 3, "changed": 1, "changed_files": ["src/main.vela"]}
```

Exit codes: `0` on success (`--check`: nothing needs changing); `1` on a read/write
failure or when `--check` finds files to change; `2` for a missing path or usage
error. The formatter does not type-check and does not promise the formatted code
passes checking (that is `vela check`'s job).

---

## 18.12 Install layout

```
<project>/
  vela.json
  vela.lock
  vela_modules/
    github.com/acme/json/
    github.com/acme/util/
```

18.12.1 Flat, one directory per import path, one version per import path.

18.12.2 `vela_modules/` is generated and should be ignored by version control;
`vela vendor` exists for the cases where it must be committed anyway.

---

## 18.13 Known limits

| Limit | Consequence | Why accepted |
| --- | --- | --- |
| Repository deleted or made private | New machines cannot install; existing caches still work | Inherent to having no registry |
| Private repositories | Rely on the user's own git credentials | No self-built auth system |
| Renamed repository | `name` no longer matches, install refused | That is the case worth catching |
| No monorepo sub-packages | One repository, one package | Single manifest at the root keeps the rule simple |
| JSON has no comments | Field semantics live in this document | Consistent with having no toolchain |
