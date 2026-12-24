# 16 Standard Library

## 16.1 General rules

16.1.1 The standard library has **two layers**, and the line between them is
exactly one rule: **anything that needs a capability from the host is built in.**

a) The **builtin layer** (provided by the implementation in the host language):
   files, network, clock, standard streams, Unicode code point conversion,
   numeric representation conversion, and the internal representation of values
   (`length`, `type`, `map.*`, `set.*`, `index.set`).
b) The **source layer** (written in Vela): everything expressible with the
   language's own expressions — mapping, filtering, folding, trimming,
   replacing, joining, JSON parsing and generation — lives here.

16.1.2 The source layer **MUST** be written in Vela and **MUST NOT** be turned
into builtins for performance or any other reason. Whatever expressiveness it
needs, the language itself must have; failing to write it is a defect of the
language, not a trade-off of the library.

16.1.3 The two layers are **transparent** to users: after `import std.core (map)`,
`map(xs, f)` works; `core.map(xs, f)` needs the whole-module import
`import std.core` (which also binds the exported bare names; see 11.2.5).

16.1.4 An implementation **MAY** provide both layers for the same function; the
source layer **MUST** take precedence.

> This is not formalism. A language that says "write your traversal in C++" has
> no convincing answer when a user asks why they should not just use the host
> language directly.

16.1.5 Builtin functions are grouped by module. Global functions need no
`import`; module functions do (11.4).

16.1.6 The arguments of a builtin are resolved before the call (14.3.1b).

16.1.7 A diagnostic raised inside a source-layer function **MUST** point at that
function's own source file (for example `<std:core>:17`) and **MUST NOT** point at
the user file that called it — otherwise the line number sends the user to the
wrong place.

16.1.8 A wrong argument type **MUST** be a run-time diagnostic:

```
RuntimeError: length: argument must be List, Tuple, Map, Set or Str, got Int (0)
```

16.1.8a A diagnostic **SHOULD** suggest the correct alternative instead of only
saying "you are wrong". A Map passed to `length` now simply yields the number of
keys. A Record is still not accepted:

```
RuntimeError: length: argument must be List, Tuple, Map, Set or Str, got Record
             ((x: 1)); use record.entries(r) then length(...)
```

16.1.9 A builtin function **MUST NOT** be redefined or shadowed. Defining a
function with the same name as a builtin inside a module is a **diagnostic**, not
a silent no-op — otherwise that code is never called and still looks perfectly
fine:

```
TypeError: definition of `length` is shadowed by a builtin function;
             it can never be called (builtins take priority, see 16.1.9)
```

16.1.9a Dotted builtins (`map.get`, `set.add`, `time.sleep_ms`) are **not**
covered by that rule. A module definition name cannot contain a dot, and the
standard library **claims** these entities with definitions such as
`get = __builtins.map.get` and `sleep_ms = __builtins.time.sleep_ms` — that is
explicit and does not count as shadowing. These dotted names are builtin names,
not module namespaces: the source-layer functions are reached as `core.get`,
`set.add`, `time.sleep_ms`.

## 16.2 The builtin table

16.2.1 An implementation **MUST** provide the following **21** builtin functions:
**10** global names (needing no `import`) and **11** dotted module functions
(defined by `builtin_table` in `src/runtime/builtins.cpp`). "Arity" is the
number of positional arguments; "Signature" is the parameter/return type used by
the checker; "Blocking class" is defined in 16.2.2; "Side effect" is the
`effect` flag of `builtin_table`: Yes means the call has external side effects
and must not be reordered (currently `print` and `os.exit`).

**Global functions (10)**

| Name | Arity | Signature | Blocking class | Side effect |
|---|---|---:|---|---|
| `length` | 1 | `Any -> Int` | `Fast` | No |
| `append` | 2 | `Any, Any -> Any` | `Linear` | No |
| `format` | 2 | `Str, List(Any) -> Str` | `Linear` | No |
| `format_value` | 2 | `Any, Str -> Str` | `Linear` | No |
| `type` | 1 | `Any -> Type` | `Fast` | No |
| `print` | 1 | `Any -> Nil` | `Fast` | Yes |
| `assert` | 2 | `Bool, Str -> Nil` | `Fast` | No |
| `panic` | 1 | `Str -> Nil` | `Fast` | No |
| `char_code` | 1 | `Str -> Int` | `Fast` | No |
| `char_from` | 1 | `Int -> Str` | `Fast` | No |

**Module functions (11)**

Dotted builtins are obtained through `__builtins.<module>.<name>`; the standard
library claims them in `lib/std`, and users normally call the module export
(for example `core.get(...)` or `time.sleep_ms(...)`).

| Module | Name | Arity | Signature | Blocking class | Side effect |
|---|---|---:|---|---|---|
| `index` | `index.set` | 3 | `List(T) \| Tuple \| Map(K, V), Int \| K, T \| V -> same` | `Linear` | No |
| `list` | `list.sort_by` | 2 | `List(T), fn(T) -> Any -> List(T)` | `Slow` | No |
| `map` | `map.get` | 3 | `Map(K, V), K, V -> V` | `Fast` | No |
| `map` | `map.set` | 3 | `Map(K, V), K, V -> Map(K, V)` | `Linear` | No |
| `os` | `os.args` | 0 | `-> List(Str)` | `Fast` | No |
| `os` | `os.exit` | 1 | `Int -> Nil` | `Slow` | Yes |
| `set` | `set.add` | 2 | `Set(T), T -> Set(T)` | `Linear` | No |
| `set` | `set.from_list` | 1 | `List(T) -> Set(T)` | `Linear` | No |
| `set` | `set.has` | 2 | `Set(T), T -> Bool` | `Fast` | No |
| `set` | `set.remove` | 2 | `Set(T), T -> Set(T)` | `Linear` | No |
| `time` | `time.sleep_ms` | 1 | `Int -> Nil` | `Slow` | No |

`Int`, `Float`, `Str`, `Bool`, `List`, `Map`, `Set`, `Tuple`, `Record`, `Range`,
`Bytes`, `Fn`, `Type` and `Any` are built-in **type names** (reserved words),
not builtin functions (5.3.1); in value position they are Type values.
`Int(x)`, `Float(x)`, `Str(x)` and `Bool(x)` call a Type value: with no
arguments they give that type's zero value, with one argument they convert; a
type value can also come from `type(v)` and be called (`type(0)(3.7)`). Hence
`type_of(x)` is gone (write `Str(type(x))`), as are `int_of_float(x)` (write
`Int(x)`) and `float_of_int(x)` (write `Float(x)`).

16.2.2 Every builtin carries a **blocking class**, used by the scheduler
(13.6.1):

| Class | Meaning |
|---|---|
| `Fast` | returns without waiting, small constant work |
| `Linear` | work proportional to input size, still no waiting |
| `Slow` | may hold the thread: sleep, file, network |
| `Unknown` | not determined |

> This is not cost analysis. Whether user code is fast is decided only by the
> runtime probe of 12.5.5.1. The class answers a factual question about the C++
> implementation: will this call hold the thread.

## 16.3 Global functions and type values

16.3.1 `length(x)` → `Int`

Returns the number of elements of a `List` or a `Tuple`, the number of keys of a
`Map`, the number of characters of a `Str`, or the number of bytes of a `Bytes`.
Any other type is a diagnostic.

```console
vela> length([1, 2, 3])
= 3
vela> length("你好")
= 2
vela> length({"a": 1, "b": 2})
= 2
```

Class: `Fast`. The label only tells the scheduler that the call will not block;
it is not a complexity claim, and `length` on a long `Str` still counts code
points.

16.3.2 `append(a, b)`

Two `List`s give their concatenation; two `Str`s give the concatenated string;
two `Bytes` give their concatenation. Mismatched types are a diagnostic.

```console
vela> append([1], [2])
= [1, 2]
vela> append("ab", "cd")
= "abcd"
```

Class: `Linear`.

16.3.3 Type-value call `Str(x)` (not a builtin function)

`Str`, `Int`, `Float` and `Bool` are built-in type names (5.3.1), not builtin
functions; in value position they are Type values. `Str(x)` calls that Type
value: for a `Str` it returns the string itself (with no quotes), for any other
type it returns a readable representation. `Int(x)`, `Float(x)` and `Bool(x)`
work the same way: no arguments give the type's zero value, one argument
converts.

```console
vela> Str(42)
= "42"
vela> Str([1, 2])
= "[1, 2]"
vela> Str(true)
= "true"
```

16.3.4 `print(x)`

Writes the textual form of a value to standard output followed by a newline.
Returns an unready value (14.4.1).

Output order matches submission order and each line is atomic (14.4.2, 14.4.3).

Class: `Fast` (the commit itself).

16.3.5 `assert(cond, msg)`

Returns `Nil` when `cond` is `true`; otherwise aborts the program with a
diagnostic that contains `msg`. Its signature is `Bool, Str -> Nil`.

```console
vela> assert(1 + 1 == 2, "arithmetic")
```

Class: `Fast`.

16.3.6 `panic(msg)`

Aborts the program unconditionally with a diagnostic containing `msg`;
equivalent to `assert(false, msg)`. Its signature is `Str -> Nil` (the
checker uses that); it always aborts and never returns normally.

Class: `Fast`.

## 16.4 List functions in `std.core`

`std.core` is the single core module: it exports the `List` functions below,
the `Map` functions of 16.5 and the `Result` type and combinators (16.x). The
full list is in [../stdlib/core.md](../stdlib/core.md). Same-named functions
are overloaded on the type of their first argument (`core.map` on `List` and
`Result`, `core.flatten` on `List` and `Result`, `core.filter` on `List` and
`Map`); there is no `core.list.*` namespace.

16.4.1 `core.map(xs, f)` → `List`

Applies `f` to every element, keeping the order. `f` **MUST** be a one-argument
function.

16.4.2 `core.filter(xs, f)` → `List`

Keeps the elements for which `f` returns `true`, in order.

16.4.3 `core.zip(xs, ys)` → `List(Tuple)`

Pairs elements by position; the length is that of the shorter list.

```console
vela> import std.core
vela> core.zip([1, 2], ["a"])
= [(1, "a")]
```

16.4.4 `core.sort_by(xs, f)` → `List`

Sorts ascending by `f(x)`. All keys **MUST** be numbers or all **MUST** be
`Str`; a mixture is a diagnostic:

```
RuntimeError: core.sort_by: sort keys mix numbers and strings
```

```console
vela> import std.core
vela> core.sort_by([3, 1, 2], fn(x) = x)
= [1, 2, 3]
```

16.4.5 `core.take(xs, n)` → `List`

The first `n` elements. A negative `n` counts as 0; an `n` past the end returns
everything.

## 16.5 Map functions in `std.core`

There is no `core.map.*` namespace: `core.map` is the overloaded function that
maps a `Result` or a `List`; the Map operations below are plain `core.`
functions such as `core.get` and `core.set`.

16.5.1 `m[key]` reads the value; a missing key is a runtime diagnostic.

16.5.2 `m[key] = value` is a rebinding: it desugars to
`m = core.set(m, key, value)`; there is no mutable state.

16.5.2a `core.get(m, key, default)` returns the value for the key, or `default`
when the key is absent. `core.set(m, key, value)` → `Map` returns a **new**
`Map`; `m` is unchanged, an existing key is overwritten. They are the same
operations as `m[key]` / `m[key] = value`.


16.5.4 `core.from_entries(pairs)` → `Map`

Builds a `Map` from a `List` of `(key, value)` pairs. For duplicate keys the
later pair wins; the position is that of the first occurrence. An empty list
gives an empty `Map`.

```console
vela> import std.core
vela> core.from_entries([("a", 1), ("b", 2)])
= {"a": 1, "b": 2}
```

To build from two lists in one step, use
`core.from_entries(core.zip(ks, vs))`.

16.5.5 `Map` **has a literal** `{k: v, ...}` whose keys may be arbitrary
expressions. `{}` is the empty `Map`; the empty `Set` literal is `{/}` (8.6.5).

```console
vela> m = {"a": 1, "b": 2}   # {k: v} is a Map literal
m = {"a": 1, "b": 2}
vela> m
= {"a": 1, "b": 2}
vela> {}
= {}
```

16.5.6 A `Record` uses parentheses, `(f: v, ...)`, and is updated with
`(r with f: v)` or `r.f = v`. Record field names are identifiers known at
compile time; Map keys are runtime values — that is the syntactic divide between
them.

Class: `Linear` for `core.set` (it copies one path of the trie).

> Implementation note: a `Map` is a **persistent hash trie** (a HAMT): `core.set`
> copies one path of the trie instead of the whole table, so an old `Map` stays
> valid and shares structure with the new one. Lookup is O(1) on the key's hash
> rather than a scan.
>
> Consequently the iteration order of a `Map` (and therefore what `Str(m)` and
> `core.keys(m)` print) is the trie's order, **not** insertion order. It is
> stable for a given set of keys but carries no meaning: programs **MUST NOT**
> depend on it.

## 16.6 `std.string`

The module exports 40 functions; see
[../stdlib/string.md](../stdlib/string.md).

16.6.1 `string.split(s, sep)` → `List(Str)`

Splits on the separator. `sep` **MUST** be non-empty.

```console
vela> import std.string
vela> string.split("a,b,c", ",")
= Ok(["a", "b", "c"])
```

16.6.2 `string.lower(s)` → `Str`

Lower-cases ASCII letters only.

16.6.3 `string.parse_int(s)` → `Ok(Int) | Err(Str)`

Parses a decimal integer. On failure it returns `Err` whose payload is the
reason:

- sign with no digits: `sign without digits: -`
- a non-digit character: `non-digit characters: 12x`
- outside the `Int` range: `out of Int range: 99999999999999999999`

## 16.7 `std.fs`

The module exports 20 functions; see [../stdlib/fs.md](../stdlib/fs.md).

16.7.1 `fs.read_file(path)` → `Ok(Str) | Err(Str)`

Reads a whole file. On failure it returns `Err` and does **not** abort (14.5.4).
Returns an unready value (14.2.1).

Class: `Slow`.

16.7.2 `fs.write_file(path, content)` → `Ok(Nil) | Err(Str)`

Writes the whole file, replacing it. Returns an unready value.

16.7.3 `fs.remove_file(path)` → `Ok(Nil) | Err(Str)`

Removes the file.

16.7.4 The order between these three operations is expressed **only** by the
prefix `*` (14.5.2).

## 16.8 `std.time`

The module exports 8 functions; see [../stdlib/time.md](../stdlib/time.md).

16.8.1 `time.now_ms()` → `Int`

Milliseconds of the current time. The epoch is implementation-defined; the value
**MUST** be non-decreasing (2.4).

16.8.2 `time.sleep_ms(n)`

Sleeps `n` milliseconds. Returns `Nil`.

Class: `Slow`.

16.8.3 The real resolution of `sleep_ms` is up to the host and **MAY** be
coarser than `n`.

## 16.9 Observable properties of builtins

16.9.1 A builtin **MUST NOT** modify any existing value (8.2.1).

16.9.2 Apart from 16.3.4 and the write operations in 16.7, a builtin has no
observable side effects.

16.9.3 The result of a builtin **MAY** be an unready value (14.2.1). The caller
**MUST NOT** rely on "it is finished when the call returns".

## 16.x Result and cross-module types

16.x.1 A standard library function that can fail returns `Ok(T) | Err(Str)`.
`Result('T) = Ok(T) | Err(Str)` is declared exactly once, in `std.core`; every
other standard library file imports `Result` from `std.core` (`import std.core
(Result)`), so its signature can say `Result('T)` instead of `Any` and all
`Ok` / `Err` values share one type.

16.x.2 When a module is imported, the checker resolves its annotations with
**that file's own** type declarations. Without this, `Ok(Str)` in
`fs.read_file` would degrade to `Any` because the current file does not declare
`Ok`, and the `Result` in the module signature would be worthless.

16.x.3 A module's type declarations are **not** merged into the current file.
The user's `Err` may be a constructor of their own ADT, and merging would make
`Err(Empty)` collide with the library's `Err(Str)` — a false positive is worse
than a missed check. Bindings matched out of a `Result` are still `Any`: the
names line up, precise value types are not propagated.
