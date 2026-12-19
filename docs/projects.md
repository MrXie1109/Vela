# Vela Projects and CLI

This guide covers `vela.json`, project commands, and projects with native C code.
The Chinese guide is [projects.zh.md](projects.zh.md).

## Project layout

```text
mydemo/
  vela.json          required manifest
  vela.lock          generated lock file
  src/mydemo.vela    entry source (path set by `entry`)
  c/demo.c           optional native C sources
  vela_modules/      installed dependencies (generated)
```

`vela.json` lives at the project root (Vela walks upward from the current
directory). Commands such as `install`, `add`, `update`, `verify`, `list`,
`tree`, and `why` require a manifest.

## `vela.json` fields

Unknown top-level fields are errors.

| Field | Type | Required | Meaning |
| --- | --- | --- | --- |
| `name` | string | yes | Import path, e.g. `github.com/owner/repo`; an installed package's manifest must match its dependency name |
| `version` | string | yes | `MAJOR.MINOR.PATCH`, optionally with a prerelease suffix |
| `entry` | string | yes | Entry source path relative to the project root |
| `description` | string | no | One-line description shown by package commands |
| `dependencies` | object | no | Map from import path to a source object |
| `native` | object | no | Extra native compiler inputs and optional release assets; C sources are auto-discovered |

### dependencies

Each dependency must use exactly one of `tag`, `rev`, or `path`:

```json
{
  "dependencies": {
    "github.com/acme/json": { "tag": "^1.2.0" },
    "github.com/acme/util": { "rev": "9b3f0c2d4e5f..." },
    "../local": { "path": "../local" }
  }
}
```

Constraints: `1.2.0` or `^1.2.0` (>=1.2.0, <2.0.0), `~1.2.0` (>=1.2.0, <1.3.0),
`>=`, `>`, `<=`, `<`, `=`, `*`; space-separated terms are conjunctive.
Resolution keeps at most one version per import path and picks the highest version
that satisfies every constraint; it reports a conflict when no common version exists.

### native

C files are discovered automatically: every `.c` file under the project root is
compiled (skipping `.git`, `build`, `vela_modules`, `.vela-env`, `dist`,
`third_party`, `node_modules`, `.venv`). Dropping `c/demo.c` into the project
needs no `vela.json` edit. The `native` section adds compiler options, explicit
sources or release assets; explicit `sources` are merged with discovered files.

```json
{
  "native": {
    "sources": ["c/demo.c"],
    "include": ["c"],
    "defines": ["DEMO_FAST=1"],
    "links": ["m"]
  }
}
```

| Field | Type | Meaning |
| --- | --- | --- |
| `sources` | string[] | Extra explicit C sources (auto-discovered `.c` files are already included) |
| `include` | string[] | Extra `-I` directories relative to the project root |
| `defines` | string[] | Extra `-D` definitions |
| `links` | string[] | System library names; each becomes `-l<name>` |
| `release.assets` | object | Optional prebuilt artifacts keyed by platform, each `{ "url", "sha256"? }` |

Platform keys: `windows-x64`, `linux-x64`, `linux-arm64`, `darwin-arm64`, `darwin-x64`.
The package manager generates the compiler command from these structured fields;
arbitrary command-line flags are not accepted.

## Projects with FFI

```vela
# src/mydemo.vela
export add

add(a: Int, b: Int) -> Int =
  extern "pkg:native" "vela_add"
```

```c
/* c/demo.c */
#include "vela.h"

VELA_DEFINE_API();

VELA_FN(vela_add) {
  int64_t a, b;
  if (!vela_int_fits(ARG(0), &a) || !vela_int_fits(ARG(1), &b)) {
    vela_set_error("vela_add: arguments must fit in int64");
    return NULL;
  }
  return vela_mk_int(a + b);
}
```

Run directly in the project root (every CLI command builds native code when the
project has C sources):

```sh
vela src/main.vela
```

The automatic build compiles the root project's native sources, copies the
current `include/vela.h` into each native source directory (so IDEs resolve
`#include "vela.h"` with no setup), writes `.vela-pkg.json`, and makes
`extern "pkg:native"` work directly in the root project. Root/path sources are
rebuilt incrementally when C files or `vela.h` change.

Mark blocking native calls with `slow`:

```vela
fetch(url: Str) -> Ok(Str) | Err(Str) =
  extern "pkg:native" "vela_fetch" slow
```

See [ffi.md](ffi.md) for the C ABI.

## CLI

Exit codes: `0` success, `1` project/runtime error, `2` usage error.

| Command | Purpose |
| --- | --- |
| `vela` | Start the REPL |
| `vela FILE.vela` | Run a file |
| `vela lex FILE.vela` | Dump tokens |
| `vela check [FILE...] [--json]` | Compile without running |
| `vela test [PATH...] [-k SUBSTR] [--list] [--json]` | Run `test_*` functions in `*_test.vela` |
| `vela init [IMPORT-PATH]` | Create `vela.json` and the entry directory |
| `vela add PATH[@CONSTRAINT] [--path DIR]` | Add a dependency, solve, update lock, install |
| `vela native add FILE... [--include DIR] [--define NAME[=V]] [--link LIB]` | Add native C sources/options to `vela.json` and install |
| `vela remove PATH` | Remove a dependency |
| `vela install` | Install what `vela.lock` pins (or solve if absent) and build root native code |
| `vela update` | Re-solve dependencies, rewrite the lock and install |
| `vela list` | Print locked packages |
| `vela tree` | Print the dependency tree |
| `vela vendor` | Install and mark `vela_modules/` as vendored |
| `vela verify` | Verify installed packages against the lock |
| `vela why IMPORT-PATH` | Explain constraints and the dependency chain |
| `vela outdated [--json]` | Report newer git tags for locked packages |
| `vela doctor [--json] [--strict]` | Check platform, git, C compiler, directories and lock |
| `vela cache list\|prune\|verify [...]` | Inspect, prune or verify caches |
| `vela env` | Print project name, version, entry, root, dependencies and locked packages |
| `vela env --show` / `-w KEY=VALUE` / `-u KEY` | Show/change environment settings |
| `vela doc [PATH...] [--no-open] [--json]` | Serve local HTML docs; `--json` prints the symbol index |
| `vela bench [PATH...] [-k SUBSTR] [--reps N] [--warmup N] [--json]` | Run `bench_*` functions |
| `vela fmt [PATH...] [--check] [--json] [--config FILE]` | Format source; config in `.vela-format.json` |
| `vela --version` | Print version |

Global options: `--explain` (any position; scheduling stats on stderr) and
`--no-cache` (bypass the compile cache).

## Typical workflow

```sh
vela init example.com/me/app
cd app
vela add github.com/mrxie1109/vela-ndarray@^0.2.0
vela env
vela install
vela check src/app.vela
vela test --list
vela src/app.vela
```

Local library development:

```sh
vela add example.com/me/lib --path ../lib
vela install
```
