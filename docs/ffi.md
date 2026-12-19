# Native C Extensions (FFI) Developer Guide

This is the complete manual for project authors: creating a project, reading
arguments, constructing return values, error handling, blocking calls and IDE
setup. The comments in `vela.h` are an API quick reference; this guide provides
step-by-step instructions and complete examples. See [projects.md](projects.md)
for the manifest and all CLI commands.

## 1. Working example in thirty seconds

`vela init example.com/me/demo` creates:

```text
demo/
  vela.json
  src/demo.vela
  c/vela.h            # generated immediately; IDEs resolve #include "vela.h"
```

Add a C file (no `vela.json` edit is needed):

```c
/* c/fast.c */
#include "vela.h"

VELA_DEFINE_API();

VELA_FN(vela_triple) {
  int64_t x;
  if (argc != 1 || !vela_int_fits(ARG(0), &x)) {
    vela_set_error("vela_triple: expected one Int that fits in int64");
    return NULL;
  }
  return vela_mk_int(x * 3);
}
```

```vela
# src/main.vela
triple(x: Int) -> Int = extern "pkg:native" "vela_triple"

main() = print(Str(triple(14)))
```

Run directly from the project root:

```sh
vela src/main.vela
```

It prints `42`. `vela` automatically discovers and compiles every `.c` file in
the project. No `native` subcommand and no manual compiler invocation are
required. Every project-aware CLI command (`vela check`, `vela fmt`, `vela test`,
`vela bench`, `vela doc`, ...) performs this native preparation first.

## 2. Fixed shape of an external function

Every exported C function has this signature:

```c
vela_value* name(const vela_value** argv, size_t argc);
```

Define it with `VELA_FN(name)`. Define the API table pointer once per library
with `VELA_DEFINE_API();` in one translation unit (normally at the top of the
main `.c` file). `vela_value` is an opaque handle and must not be dereferenced.

- `argv`: argument handles, valid only for the duration of this call.
- `argc`: argument count.
- `ARG(i)`: equivalent to `vela_arg(argv, argc, i)`; returns `NULL` and sets the
  error when out of range.
- Return value: a newly created handle on success; on failure call
  `vela_set_error("...")` and return `NULL`.

The Vela declaration may specify the C symbol name:

```vela
triple(x: Int) -> Int = extern "pkg:native" "vela_triple"
```

## 3. How to read arguments

### 3.1 Check the count and type first

```c
VELA_FN(greet) {
  if (argc != 2) {
    vela_set_error("greet: expected (Str, Int)");
    return NULL;
  }

  const vela_value* name_v = ARG(0);
  const vela_value* count_v = ARG(1);
  int64_t count = 0;
  if (vela_tag_of(name_v) != VELA_TAG_STR || !vela_int_fits(count_v, &count)) {
    vela_set_error("greet: expected (Str, Int)");
    return NULL;
  }

  const char* name = vela_str(name_v);
  size_t name_len = vela_str_len(name_v);
  /* use name[0..name_len) and count here */
  return vela_mk_str_n(name, name_len);
}
```

Do not `free` `name`: it is a borrowed pointer into Vela-owned storage. Strings
may contain embedded `\0`, so pair `vela_str` with `vela_str_len` rather than
`strlen`. Use `vela_mk_str` / `vela_mk_str_n` to build returned strings; use
`vela_mk_str_n` or the Bytes API for binary data.

### 3.2 Reading values by type

| Vela type | Check / read | Notes |
|---|---|---|
| `Nil` | `vela_tag_of(v) == VELA_TAG_NIL` | no payload |
| `Int` | `vela_is_int(v)`; `vela_int_fits(v, &out)`; `vela_int_digits(v)` | `vela_int_fits` accepts only machine-word `Int`; for big integers use `vela_int_digits` and free the new decimal string with `vela_str_free`. Do not call `vela_int(v)` unchecked: big integers set an error and return 0 |
| `Float` | `vela_float(v)` | accepts Float and machine Int; failure sets error and returns 0.0 |
| `Bool` | `vela_bool(v)` | returns 0 or 1; failure sets error |
| `Str` | `vela_str(v)`, `vela_str_len(v)` | borrowed pointer and byte length; never free; do not use `strlen` for binary content |
| `List` / `Tuple` | `vela_tag_of`, `vela_len(v)`, `vela_at(v, i)` | `i` starts at 0; out of range returns `NULL`; elements are borrowed |
| `Set` | `vela_tag_of == VELA_TAG_SET`, `vela_len`, `vela_map_entry` | enumerate with `vela_map_entry`; order unspecified |
| `Record` | `vela_field(v, "field")`, `vela_field_at(v, i, &name)` | missing field or non-record returns `NULL`; field name is borrowed |
| `Map` | `vela_map_get(v, key)`, `vela_map_entry(v, i, &key)` | `vela_map_get` returns borrowed value or `NULL`; iteration order is hash order and has no ordering guarantee |
| `Bytes` | `vela_bytes_len(v)`, `vela_bytes_data(v)` | binary-safe; data is borrowed, length may be 0 |
| `ADT` | `vela_tag_of(v) == VELA_TAG_ADT`, `vela_len`, `vela_at` | constructor arguments can be read by position; the current C API has no accessor for the constructor name |

### 3.3 Complete List / Map / Record examples

```c
VELA_FN(sum_list) {
  if (argc != 1 || vela_tag_of(ARG(0)) != VELA_TAG_LIST) {
    vela_set_error("sum_list: expected List(Int)");
    return NULL;
  }
  const vela_value* xs = ARG(0);
  int64_t total = 0;
  size_t n = vela_len(xs);
  for (size_t i = 0; i < n; ++i) {
    const vela_value* item = vela_at(xs, i);
    int64_t x = 0;
    if (!vela_int_fits(item, &x)) {
      vela_set_error("sum_list: every element must fit in int64");
      return NULL;
    }
    total += x;
  }
  return vela_mk_int(total);
}
```

Map iteration:

```c
VELA_FN(describe_map) {
  if (argc != 1 || vela_tag_of(ARG(0)) != VELA_TAG_MAP) {
    vela_set_error("describe_map: expected Map");
    return NULL;
  }
  const vela_value* m = ARG(0);
  size_t n = vela_len(m);
  for (size_t i = 0; i < n; ++i) {
    const vela_value* key = NULL;
    const vela_value* val = vela_map_entry(m, i, &key);
    if (!key || !val) {
      vela_set_error("describe_map: invalid map entry");
      return NULL;
    }
    /* key and val are borrowed and valid for the duration of this call */
  }
  return vela_mk_nil();
}
```

Record field:

```c
VELA_FN(point_x) {
  if (argc != 1) {
    vela_set_error("point_x: expected a record");
    return NULL;
  }
  const vela_value* p = ARG(0);
  const vela_value* x = vela_field(p, "x");
  if (!x) {
    vela_set_error("point_x: record has no field x");
    return NULL;
  }
  return vela_mk_float(vela_float(x));
}
```

### 3.4 Constructing return values

| C constructor | Result |
|---|---|
| `vela_mk_nil()` | `Nil` |
| `vela_mk_int(int64_t)` | `Int` |
| `vela_mk_int_digits("123...")` | arbitrary-precision `Int` |
| `vela_mk_float(double)` | `Float` |
| `vela_mk_bool(0/1)` | `Bool` |
| `vela_mk_str(const char*)` | NUL-terminated `Str` |
| `vela_mk_str_n(const char*, size_t)` | `Str` of explicit length, supports embedded `\0` |
| `vela_mk_str_own(char*, size_t)` | transfers ownership of a C-allocated buffer |
| `vela_mk_list(const vela_value**, size_t)` | `List`; borrows input handles only during this call |
| `vela_mk_tuple(const vela_value**, size_t)` | `Tuple` |
| `vela_mk_map(const vela_value** keys, const vela_value** vals, size_t)` | `Map` |
| `vela_mk_record(const char* const* names, const vela_value** vals, size_t)` | `Record` |
| `vela_mk_adt(const char* ctor, const vela_value** args, size_t)` | ADT, e.g. `vela_ok(x)` or `vela_err("msg")` |
| `vela_copy(const vela_value*)` | new handle to a borrowed value, safe to return |

`vela_mk_list`, `vela_mk_tuple`, `vela_mk_map`, `vela_mk_record` and
`vela_mk_adt` borrow input `vela_value*` elements only during the call and
construct new values with owned lifetimes. Do not free them after returning.

## 4. Ownership, errors and resources

- **Arguments are borrowed**: values from `ARG(i)`, `vela_at`, `vela_field`,
  `vela_map_get` live only for this call. Never store them or return them
  directly.
- **Return values must be created by the library**: use `vela_mk_*` or
  `vela_copy`; Vela takes ownership of the returned handle.
- **Failure**: call `vela_set_error("message")`, then `return NULL;`. Vela reports
  that message to the caller.
- **Freeing**: `vela_str_free` frees only a decimal string returned by
  `vela_int_digits`. `vela_drop` frees only a handle owned by the library (one
  created by `vela_copy`/`vela_mk_*` but not returned). Never call `vela_drop` on
  a borrowed handle.
- **Arbitrary precision**: `Int` may exceed `int64_t`. Check with
  `vela_int_fits` for machine-word access; use `vela_int_digits` for the full
  decimal representation.
- **Output**: call `vela_flush_all()` before terminating the process.
- **Blocking calls**: native C runs on the calling thread by default. Mark calls
  that may block with `slow` at the end of the Vela declaration:

```vela
fetch(url: Str) -> Result(Str) =
  extern "pkg:native" "vela_fetch" slow
```

- **Long loops**: periodically poll `vela_should_yield()` and call `vela_yield()`
  when it returns non-zero. A C stack frame cannot be suspended mid-call; one
  call cannot resume from a checkpoint. Do not mark calls with external ordering
  requirements (file writes, output) as `slow`.

## 5. Organizing C code in a Vela project

`vela.json` does not need a `native` section. The following are handled
automatically:

- Every `.c` file under the project root is discovered recursively (skipping
  `.git`, `build`, `vela_modules`, `.vela-env`, `dist`, `third_party`,
  `node_modules`, `.venv`).
- `vela init` creates `c/vela.h` immediately; runtime preparation also copies
  `vela.h` into every C source directory, so both the IDE and compiler resolve
  `#include "vela.h"`.
- Every project-aware CLI command prepares the local library before execution
  and writes `.vela-pkg.json`, which `extern "pkg:native" "symbol"` resolves.
- Root and `path` dependencies are rebuilt incrementally when C sources or
  `vela.h` change.

Optional compiler settings can be placed in the `native` object in `vela.json`;
source files still require no registration:

```json
{
  "native": {
    "include": ["c"],
    "defines": ["DEMO_FAST=1"],
    "links": ["m"]
  }
}
```

- `include`: extra `-I` directories relative to the project root.
- `defines`: extra `-D` definitions.
- `links`: extra system libraries, each emitted as `-l<name>`.
- Arbitrary raw compiler command-line arguments are not accepted.
- Without a C compiler, a project with C sources fails with a clear diagnostic.

## 6. Troubleshooting

- **IDE cannot find `vela.h`**: a new project receives `c/vela.h` from
  `vela init`; for an existing project, any Vela CLI run copies it into each C
  source directory. Alternatively, copy `<Vela installation>/include/vela.h`
  into the C source directory.
- **`cannot open external library`**: the local artifact has not been produced;
  run any CLI command from the project root (for example `vela install` or
  `vela check`) and verify the source uses `extern "pkg:native" "symbol"`.
- **`no overload` / argument errors**: the Vela declaration must match what C
  actually reads. Defensively check `argc` and use `vela_tag_of` /
  `vela_int_fits` in C.
- **Crashes or memory corruption**: check for returning a borrowed handle without
  `vela_copy`, or calling `vela_drop`/`free` on a borrowed handle.
- **Big integer conversion errors**: do not call `vela_int(v)` on a huge `Int`;
  use `vela_int_digits(v)`.
- **C changes do not take effect**: ensure the modified `.c` file is inside the
  project and run any Vela CLI command again; the build compares timestamps and
  recompiles automatically.
