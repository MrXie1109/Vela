# Native C Extensions (FFI)

Vela FFI is part of a normal Vela project; no separate external-library project is
needed. See [projects.md](projects.md) for the project layout, all `vela.json`
fields and the CLI. This page covers the C side.

## Minimal in-project flow

```text
mydemo/
  vela.json
  src/mydemo.vela
  c/demo.c
```

`vela.json`:

```json
{
  "name": "github.com/you/mydemo",
  "version": "0.1.0",
  "entry": "src/mydemo.vela",
  "native": {
    "sources": ["c/demo.c"],
    "include": ["c"],
    "defines": ["DEMO_FAST=1"],
    "links": ["m"]
  }
}
```

`c/demo.c`:

```c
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

`src/mydemo.vela`:

```vela
export add

add(a: Int, b: Int) -> Int =
  extern "pkg:native" "vela_add"
```

Run directly from the project root (any CLI command builds native code when the
project has C sources):

```sh
vela src/main.vela
```

The automatic build compiles the project's `.c` files (no `vela.json` entry is
required; `native` only adds extra options) and copies the current `vela.h` into each
C source directory (for example `c/vela.h`), so both the IDE and compiler resolve
`#include "vela.h"`. Root and `path` C sources are rebuilt incrementally and
`.vela-pkg.json` is generated for `extern "pkg:native"`.

You can register C files without editing JSON by hand:

```sh
vela native add c/demo.c --include c --define DEMO_FAST=1 --link m
```

The command updates `native` in `vela.json` and installs/compiles immediately.

## C ABI

Only read [include/vela.h](../include/vela.h): the opening comment has a complete
example and the API is on lines 99–252.

- Library entry: `VELA_DEFINE_API();` once.
- Exported function: `VELA_FN(symbol) { ... }`, expanding to
  `vela_value* symbol(const vela_value** argv, size_t argc)`.
- Arguments: `ARG(i)` or `vela_arg(argv, argc, i)`.
- Failure: `vela_set_error("..."); return NULL;`.

### Reading values

| Vela type | C API |
|---|---|
| `Int` | `vela_int_fits(v, &out)`; for big integers `vela_int_digits(v)` (free with `vela_str_free`) |
| `Float` | `vela_float(v)` |
| `Bool` | `vela_bool(v)` |
| `Str` | `vela_str(v)`, `vela_str_len(v)` |
| `List`/`Tuple` | `vela_len(v)`, `vela_at(v, i)` |
| `Record` | `vela_field(v, "name")`, `vela_field_at(v, i, &name)` |
| `Map` | `vela_map_get(v, key)`, `vela_map_entry(v, i, &key)` |
| Type checks | `vela_tag_of(v)` against `VELA_TAG_*` |

### Creating values

`vela_mk_int`, `vela_mk_int_digits`, `vela_mk_float`, `vela_mk_bool`,
`vela_mk_str`, `vela_mk_str_n`, `vela_mk_str_own`, `vela_mk_nil`,
`vela_mk_list`, `vela_mk_tuple`, `vela_mk_record`, `vela_mk_adt`, `vela_ok`,
`vela_err`.

## Ownership and errors

- **Arguments are borrowed** for the call duration: never store or free them.
- **Return values belong to Vela**: create them with `vela_mk_*`; returning a
  borrowed value requires `vela_copy`.
- Return `NULL` after `vela_set_error("...")` on failure.
- `Int` has arbitrary precision; do not assume it fits a machine word.
- Hand a malloc-allocated C string to Vela with `vela_mk_str_own(s, len)`.
- Call `vela_flush_all()` before terminating the process.

## Blocking and long loops

Mark blocking calls (sleep, network, large files) with `slow` at the end of the
Vela declaration so the scheduler moves them to a worker thread:

```vela
fetch(url: Str) -> Ok(Str) | Err(Str) =
  extern "pkg:native" "vela_fetch" slow
```

Long CPU-bound C loops should poll `vela_should_yield()` and call `vela_yield()`
when due; the C stack itself cannot be suspended mid-call. Do not mark calls that
mutate external state and must stay ordered (file/output writes) as `slow`.

## Paths

- `extern "pkg:native" "symbol"`: the root project's or installed package's own
  native artifact.
- `extern "vela:libname"`: a library beside the Vela executable, with platform
  extension added automatically.
- `extern "path/to/lib"`: loaded relative to the process working directory.

After a third-party package is installed with `vela add ...` and `vela install`,
its `pkg:native` resolves to the artifact built at install time.
