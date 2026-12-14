# Calling into C

Vela reaches foreign code through one C ABI. You write a shared library, Vela
loads it at run time and calls it. No recompiling the interpreter, no rebuilding
Vela to add a function.

There is a working example in [`examples/ffi/demo.c`](../examples/ffi/demo.c).

## The shape of an external function

```vela
add(a: Int, b: Int) -> Int = extern "build/libdemo.so"
```

That is the whole declaration. Read it as: *when `add` is called, look up the
symbol `add` in `build/libdemo.so` and hand the arguments over.*

Two positions take `extern`:

```vela
# 1. function body — the usual form
add(a: Int, b: Int) -> Int = extern "build/libdemo.so"

# 2. value binding — same thing, written as a typed value
take: Fn(List('T), Int) -> List('T) = extern "build/libdemo.so" "take"
```

The second form needs the explicit symbol name; the first takes it from the
definition.

Every external function has the same C signature:

```c
vela_value* name(const vela_value** argv, size_t argc);
```

No typed signature to repeat on the C side. That is the same move Rcpp makes
with `SEXP f(SEXP)`: one uniform entry point, typed accessors on top of it. The
types live in the Vela declaration, where the checker can see them.

## Writing one

```c
#include "vela.h"

VELA_DEFINE_API();                       /* once per library */

VELA_FN(add) {
  int64_t a, b;
  if (!vela_int_fits(ARG(0), &a) || !vela_int_fits(ARG(1), &b)) {
    vela_set_error("add: arguments must fit in int64");
    return NULL;
  }
  return vela_mk_int(a + b);
}
```

```sh
gcc -std=c11 -shared -Iinclude -o build/libdemo.so demo.c
```

`VELA_FN(name)` expands to the signature above. `ARG(i)` is `argv[i]` with a
bounds check that sets the error for you.

Build it without linking anything Vela-specific. See *Why the indirection*
below for why that works.

## The rules

**Arguments are borrowed.** They live for the duration of the call. Do not keep
a pointer to one, do not free it.

**The return value is yours to hand over.** Make it with `vela_mk_*`; Vela takes
ownership and frees it. Do not touch it after returning.

**Return `NULL` for failure**, after `vela_set_error("...")`. The message
becomes the runtime error; the caller sees your text, not a stack trace.

**Returning a borrowed value is a bug.** `vela_at`, `vela_field`, `ARG(i)` all
hand back borrowed handles — the caller will `delete` whatever you return. If
you want to return one of those, `vela_copy` it first:

```c
VELA_FN(first) {
  return vela_copy(vela_at(ARG(0), 0));   /* wrong without vela_copy */
}
```

## Types

| Vela | Read with | Build with |
|---|---|---|
| `Int` | `vela_int_fits(v, &out)` / `vela_int_digits(v)` | `vela_mk_int` / `vela_mk_int_digits` |
| `Float` | `vela_float` | `vela_mk_float` |
| `Bool` | `vela_bool` | `vela_mk_bool` |
| `Str` | `vela_str`, `vela_str_len` | `vela_mk_str`, `vela_mk_str_n`, `vela_mk_str_own` |
| `Nil` | — | `vela_mk_nil` |
| `List` / `Tuple` | `vela_len`, `vela_at` | `vela_mk_list`, `vela_mk_tuple` |
| `Record` | `vela_len`, `vela_field_at` | `vela_mk_record` |
| `Map` | `vela_len`, `vela_map_get`, `vela_map_entry` | — |
| `Ok(x)` / `Err(e)` | `vela_tag_of` | `vela_ok`, `vela_err`, `vela_mk_adt` |

`vela_tag_of` returns a `vela_tag`, which is also how you tell `Ok` from `Err`.

### Integers are arbitrary precision

`Int` in Vela is not a machine word. A number too large for `int64_t` is stored
differently, and `VELA_TAG_BIGINT` says so. Programs never see the difference —
both print, compare and add the same way — but a C function cannot pretend they
are the same width.

```c
int64_t n;
if (vela_int_fits(ARG(0), &n)) {
  /* fits: use n */
} else {
  char* digits = vela_int_digits(ARG(0));   /* lossless, decimal */
  ...
  vela_str_free(digits);
}
```

`vela_as_int` on a value that does not fit sets an error and returns 0. It never
truncates silently.

## Blocking calls

By default an external call runs on the calling thread. If it blocks — a sleep,
a large read, a network round trip — it also blocks every other branch that
could have been running, and Vela's implicit parallelism silently disappears.

Say so:

```vela
fetch(url: Str) -> Ok(Str) | Err(Str) = extern "vela:libvela" slow
```

`slow` means "this may take a while, run it off the main thread". The scheduler
can then keep going elsewhere. Mark it and a pair of 200ms calls overlaps;
leave it off and they run one after the other.

Do **not** mark calls with side effects you need ordered (`fs.write_file`,
`io.write`). Those have to stay on the calling thread so they happen in the order
they were written.

## Slices: `vela_should_yield` and `vela_yield`

An external call spends the time slice of the body that made it. A slice is at
most 5 milliseconds, but preemption happens only at bytecode instruction
boundaries — once control is inside a C function, the host cannot cut it. A C
loop that runs for tens of milliseconds therefore keeps its nauta for that long.

The header exposes two primitives with the same meaning as the language-level
`yield`:

| Function | Effect |
| --- | --- |
| `vela_should_yield()` | 1 when the current slice has expired |
| `vela_yield()` | hand back the unused remainder of the current slice |

The usage is to test periodically inside a long loop and settle up when it is
time:

```c
VELA_FN(burn) {
  for (long i = 0; i < n; ++i) {
    if (vela_should_yield()) {
      vela_yield();          /* the host stops charging this slice after the call */
      break;
    }
    do_a_little(i);
  }
  return vela_mk_int((int64_t)i);
}
```

Two limits are worth stating plainly:

- **A C stack cannot be suspended mid-frame.** `vela_yield()` does not stop the
  running function; it declares that the rest of the slice is no longer wanted,
  and the host acts on that when the call returns.
- **A call is one shot.** The function cannot be resumed from where it stopped.
  To move a long computation off a nauta entirely there are two options: mark the
  call `slow` (the whole call goes to a worker thread), or split it into several
  calls from the Vela side.

A call marked `slow` runs on a worker thread, where there is no body to yield for;
both primitives degrade to safe no-ops — `vela_should_yield()` returns 0 and
`vela_yield()` does nothing. A library that wants to work either way can call
them unconditionally inside its loops.

## Sharing state with the interpreter

Nothing in `vela.h` needs linking: `VELA_DEFINE_API()` reserves one pointer per
library, and Vela fills it in right after `dlopen`. Every `vela_*` in the header
is a macro through that pointer.

The reason is that the interpreter is not a library — its symbols live in the
executable. A DLL cannot resolve them at link time on Windows at all, and on
Linux it needs `-rdynamic`. Injecting the table sidesteps both, and keeps the
build command to a plain `gcc -shared`.

`vela_flush_all()` asks the host to finish any queued output. Call it before
anything that ends the process.

## Library paths

```vela
extern "build/libdemo.so"        # relative to the *process* working directory
extern "vela:libvela"            # next to the vela executable, extension filled in
```

`vela:` exists so that standard-library bindings do not depend on where the
program was started from, and so that one source line works on all three
platforms (`libvela.dll` / `libvela.dylib` / `libvela.so`).

## Where the standard library's C code lives

`libvela` is that library: `src/ext/*.c`, built by `make`, sitting next to the
executable. It holds the parts of the standard library that must touch the host —
`math.*`, `hash.*`, `fs.*`, `io.*`, `os.*`, `time.*`, `random.*`, `net.*`.

The project produces exactly one shared library. The libcurl underneath `net.*`
is linked **statically**, so a consumer still deals with a single file and no
extra runtime dependency.

Everything else is written in Vela. `core.take`, `core.zip`, `string.lower`,
`core.filter` are ordinary Vela source — they are short, and writing them in Vela
keeps the type parameters connected. Only two things stay in C++ that do not look
like they should:

- `core.get` / `core.set` — the persistent hash trie is the interpreter's own data
  structure; the language has no primitive that reaches it.
- `core.sort_by` — an order of magnitude slower written in Vela.

That is the rule: **C is for speed and for reaching the host, not for
convenience.**
