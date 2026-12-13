# The Vela Language

> A tutorial, in learning order. Every `console` block below is a real REPL
> session — the source lives in `doctest/language/` and the output is generated.
> For clause-level definitions see [`spec/`](spec/README.md).

## Contents

1. [Your First Program](#1-your-first-program)
2. [Values](#2-values)
3. [Bindings: Fork and Join](#3-bindings-fork-and-join)
4. [Functions](#4-functions)
5. [Data](#5-data)
6. [Control Flow](#6-control-flow)
7. [Pipes](#7-pipes)
8. [Errors](#8-errors)
9. [Modules](#9-modules)
10. [Parallelism](#10-parallelism)
11. [IO](#11-io)
12. [Standard Library](#12-standard-library)
13. [Reading Errors](#13-reading-errors)
14. [Commands](#14-commands)
15. [Syntax Reference](#15-syntax-reference)

---

## 1. Your First Program

[//]: # (language/01.vela)
```console
vela> print("hello")
hello
```

Indentation is syntax — two spaces per level. There are no semicolons and no
`return`: a function body is an **expression**, and its value is the result.

[//]: # (language/02.vela)
```console
vela> add(a, b) = a + b
add = fn(Any, Any) -> Any
vela> add(1, 2)
= 3
```

---

## 2. Values

Fourteen kinds, in four groups:

| Group | Values |
|---|---|
| Scalar | `Int` `Float` `Str` `Bool` `Nil` |
| Container | `List` `Tuple` `Record` `Map` `Range` |
| Algebraic | `Adt` (`Ok(1)`, `Circle(2.0)`) |
| Callable | `Fn` `Builtin` |

[//]: # (language/03.vela)
```console
vela> 42
= 42
vela> 3.14
= 3.14
vela> "hi"
= "hi"
vela> true
= true
vela> [1, 2]
= [1, 2]
vela> (1, "a")
= (1, "a")
vela> ( x: 1 )
= (x: 1)
vela> {}
= {}
vela> 1..3
= 1..3
```

`Int` is a subtype of `Float`: passing an `Int` where `Float` is expected is fine,
not the other way around.

**Values are immutable.** No in-place mutation; every "change" builds a new value.

### Annotations are optional; checking is not

If you write a type, it is checked — before the program runs:

[//]: # (language/04.vela)
```console
vela> add(a: Int, b: Int) -> Int = a + b
add = fn(Int, Int) -> Int
vela> add("x", 1)
  File "<repl>", line 2
    add("x", 1)
TypeError: call to add: argument 1 expects Int, got Str
```

Values still carry their type at runtime (`type(a) == Int` is a direct question),
and generic types are never instantiated: the `T` in `Result(T)` only affects the
checker. Where the checker cannot infer, it gives `Any` rather than refusing.

### Type parameters

Write `'T` for "any type". No declaration needed — appearing in a signature
declares it, scoped to that signature — and it is inferred from the arguments:

[//]: # (language/05.vela)
```console
vela> head_of(xs: List('T)) -> 'T = xs[0]
head_of = fn(List('T)) -> 'T
vela> head_of([1, 2])
= 1
vela> head_of(["a"])
= "a"
```

If it cannot be inferred, that is an error, not a silent `Any`:

[//]: # (language/06.vela)
```console
vela> make() -> 'T = 1
  File "<repl>", line 1
    make() -> 'T = 1
TypeError: type parameter 'T of make is not determined by any argument
```

### Types are first-class

A type name like `Int` is a **value**, so it can be passed and called. With no
arguments it gives that type's zero value; with one argument it converts. Because
a type is an ordinary value, a parameter can decide the return type:

[//]: # (language/07.vela)
```console
vela> zero(t: Type) -> t = t()
zero = fn(Type) -> t
vela> zero(Int)
= 0
vela> zero(Float)
= 0.0
vela> zero(Str)
= ""
vela> type(zero(Int))
= Int
vela> make(t: Type) -> List(t) = []
make = fn(Type) -> List(t)
vela> maybe(t: Type) -> t | Nil = Nil
maybe = fn(Type) -> t | Nil
vela> box(t: Type) -> ( v: t ) = ( v: 1 )
box = fn(Type) -> (v: t)
```

`-> t` names a parameter, so the result type is whatever type value was passed in.
The return position takes a full type expression, and a parameter name is just an
atom inside it:

[//]: # (language/08.vela)
```console
vela> make(t: Type) -> List(t) = []
make = fn(Type) -> List(t)
vela> maybe(t: Type) -> t | Nil = Nil
maybe = fn(Type) -> t | Nil
vela> box(t: Type) -> ( v: t ) = ( v: 1 )
box = fn(Type) -> (v: t)
vela> type(make(Int))
= List
```

`List(t)` is `List(Int)` once `t` is bound — passing `make(Int)` where
`List(Str)` is expected is a `TypeError`, so the parameter really is substituted
rather than erased to `Any`.

Zero values are the obvious ones: `Int()` is `0`, `Str()` is `""`, `List()` is
`[]`, `Map()` is `{}`. Records and ADTs have no obvious zero, so those error.

### String interpolation

An `f` before the quote turns on interpolation: `{...}` holds any expression,
`{{` and `}}` are literal braces. Everything after `:` is a format spec, using
the same rules as `format` (see below).

[//]: # (language/09.vela)
```console
vela> name = "vela"
name = "vela"
vela> f"hello {name}!"
= "hello vela!"
vela> f"{1 + 2} items"
= "3 items"
vela> f"{42:08d}"
= "00000042"
vela> f"{3.14159:.2f}"
= "3.14"
vela> f"{{literal}}"
= "{literal}"
```

---

## 3. Bindings: Fork and Join

`=` **forks**: it hands the right-hand side to the executor and moves on. `*`
**joins**: it waits there.

[//]: # (language/10.vela)
```console
vela> import std.time
vela> slow() -> Int =
  ...   *time.sleep_ms(50)
  ...   1
  ... a = slow()
slow = fn() -> Int
a = 1
vela> b = slow()
b = 1
vela> a + b
= 2
```

Two things with no `*` relation have no order between them. What `*` controls is
**where** the wait happens:

[//]: # (language/11.vela)
```console
vela> import std.time
vela> tick(n: Int) -> Int =
  ...   *time.sleep_ms(20)
  ...   n
  ... *tick(1)
tick = fn(Int) -> Int
= 1
vela> *tick(2)
= 2
```

At **statement position** (its own line) `*` is a barrier: those two run one after
the other, 200 ms. At **binding position** it is committed with the right-hand
side — `c = *tick(1)` and `d = *tick(2)` are two independent units of work and take
100 ms together. To serialize, make `*` a standalone statement.

Using a value — in arithmetic, as an argument, as something to print — always
awaits it. `*` does not unwrap: after `r = *fs.read_file(p)`, `r` is still
`Ok(Str)` or `Err(Str)`. Use `match`, or `?` (section 8).

[//]: # (language/12.vela)
```console
vela> f() = 1
f = fn() -> Any
vela> *f()
= 1
vela> "discarded"
= "discarded"
```

`*f()` waits and discards; `_ = f()` forks and discards.

---

## 4. Functions

[//]: # (language/13.vela)
```console
vela> import std.math
vela> double(x: Int) -> Int = x * 2
double = fn(Int) -> Int
vela> hypot(a, b) =
  ...   aa = a * a
  ...   bb = b * b
  ...   math.sqrt(Float(aa + bb))
hypot = fn(Any, Any) -> Any
```

A multi-step body is an indented block; the last expression is the result.
Lambdas are the same shape with a leading `fn`:

[//]: # (language/14.vela)
```console
vela> import std.list
vela> [1, 2, 3] |> list.map(fn(x) = x * 2)
= [2, 4, 6]
```

Tail calls are optimized, and deep non-tail recursion is fine too — execution
state lives on the heap, not the C stack.

**Functions may reference each other regardless of order**; **values may not**.
`a = b + 1` with `b` defined later is an error, and a function cannot see a value
written below it.

---

## 5. Data

### Record

[//]: # (language/15.vela)
```console
vela> ( x: 0.0, y: 0.0 )
= (x: 0.0, y: 0.0)
vela> ( ( x: 0.0, y: 0.0 ) with x: 1.0 )
= (x: 1.0, y: 0.0)
```

Field names are part of the type, so `type Point = ( x: Float, y: Float )` makes
`p.x` resolve at compile time. `( r with x: 3 )` changes **existing** fields only;
adding one means building a new record.

### Algebraic types

[//]: # (language/16.vela)
```console
vela> type Shape = Circle(Float) | Rect(Float, Float) | Empty
vela> area(s: Shape) -> Float =
  ...   match s
  ...     Circle(r) => 3.14159 * r * r
  ...     Rect(w, h) => w * h
  ...     Empty => 0.0
area = fn(Shape) -> Float
```

A zero-argument constructor is `Empty`, **not** `Empty()`.

### Constructor names

[//]: # (language/17.vela)
```console
vela> type A = Dup(Int)
vela> type B = Dup(Str)
vela> g(a: A) -> A = a
g = fn(A) -> A
vela> h(b: B) -> B = b
h = fn(B) -> B
vela> g(Dup(1))
= Dup(1)
vela> h(Dup("x"))
= Dup("x")
```
```
```

**Two types may share a constructor name.** `type A = Dup(Int)` and
`type B = Dup(Str)` can coexist; `Dup` is resolved by context — the expected type
if there is one, otherwise the argument types. Same in patterns: matching a value
of type `A` picks `A`'s `Dup`:


### Generics

[//]: # (language/18.vela)
```console
vela> type Result(T) = Ok(T) | Err(Str)
vela> Ok(1)
= Ok(1)
vela> type(Ok("s"))
= Ok
```

Type parameters exist only for the checker; nothing is instantiated at runtime.

### List and Range

[//]: # (language/19.vela)
```console
vela> [1..5]
= [1, 2, 3, 4, 5]
vela> 1..5
= 1..5
vela> type(1..5)
= Range
vela> length(1..5)
= 5
vela> for x in 1..5 => x * x
= [1, 4, 9, 16, 25]
```

`[1..10]` builds a list; `1..10` is a **lazy `Range`** holding only its two
endpoints. A range is closed at both ends and iterates by index — `1..1000000`
costs nothing to create.

### Map

A `Map` is a **persistent hash trie**. `{ k: v }` is a literal; keys may be any
expression. `map.get` and `map.set` are both O(log32 n) — `set` only copies a path.

[//]: # (language/20.vela)
```console
vela> {"a": 1, "b": 2}
= {"a": 1, "b": 2}
vela> import std.map
vela> map.set({"a": 1}, "b", 2)
= {"a": 1, "b": 2}
vela> map.get({"a": 1}, "a", 0)
= 1
```

Iterating a map yields `(key, value)` pairs: `for (k, v) in m => …`. Writing
`for x in m` gives you the tuple, not the key — that trap is easy to fall into.

Iteration order is **hash order, not insertion order** — two maps with equal
contents always print identically, and "which key went in first" is not part of
the value. Keys hash only for `Int` / `Str` / `Bool`; other key types fall into one
bucket and degrade `get` toward linear.

### Tuple

[//]: # (language/21.vela)
```console
vela> t = (1, "a")
t = (1, "a")
vela> t[0]
= 1
vela> describe(t: (Int, Str)) -> Str =
  ...   match t
  ...     (n, s) => s
describe = fn((Int, Str)) -> Str
```

Fixed length, indexable; `match` is the usual way to take one apart.

---

## 6. Control Flow

### if

[//]: # (language/22.vela)
```console
vela> c = 1
c = 1
vela> if c > 0 then "pos" else "neg"
= "pos"
vela> if c > 0 then 1
= 1
vela> if c > 0 then 1 else "s"
= 1
```

A missing `else` means `else Nil`, so the type is `Int | Nil`. Branches of
different types are legal — the result is a **union**.

### match

[//]: # (language/23.vela)
```console
vela> describe(n: Int) -> Str =
  ...   match n
  ...     0 => "zero"
  ...     x if x > 10 => "big"
  ...     _ => "other"
  ... describe(0)
describe = fn(Int) -> Str
= "zero"
vela> describe(11)
= "big"
```

Arms use `=>` (`->` is only for return annotations). Unlike `if`, **all arms must
return the same type** — `Ok(x) => [1]` next to `Err(e) => Nil` is a
`TypeError`, even though `if` would happily union them. Or-patterns work:
`Circle(_) | Square(_) => …`. **Exhaustiveness is not checked** — a missing case
is a runtime error. `_` must go last, or the arms after it never run.

### for

[//]: # (language/24.vela)
```console
vela> for x in [1, 2, 3] => x * x
= [1, 4, 9]
vela> for x in [1, 2, 3, 4] if x % 2 == 0 => x
= [2, 4]
vela> for x in [1, 2, 3], acc = 0 => acc + x
= 6
vela> for a in [1, 2], b in [10, 20] => a + b
= [11, 22]
```

Four shapes: map, filter (an `if` guard), accumulate (`acc =`), and zip (several
`in` clauses, length is the shorter). For a cartesian product, nest the loops.

### break and continue

[//]: # (language/25.vela)
```console
vela> for x in [1..100] => if x >= 5 then break else x * 2
= [2, 4, 6, 8]
vela> for x in [1..6] => if x % 2 == 0 then continue else x
= [1, 3, 5]
```

They apply to the nearest enclosing loop and **produce no value** — the type of
`if c then break else x` is the type of the `x` branch. Using one where a value is
required (binding, argument, element, operand) is an error.

### while

[//]: # (language/26.vela)
```console
vela> i = 100
i = 100
vela> r = while i < 3, i = 0 => i += 1
r = 3
vela> (r, i)
= (3, 100)
```

After the comma is the loop variable's **initial value**; it is evaluated once,
before the loop, and sees the outer `i`. Inside `cond` and `step` the name is the
**loop variable**. The outer `i` is unchanged afterwards — that is why we write
`r = while …`.

Without a loop variable it is an infinite loop: `while j < 3 => j += 1` binds `j`
inside the body and the next condition cannot see it. A loop with no variable is
for pure effects only (`while has_more() => process()`).

### Augmented and bitwise

[//]: # (language/27.vela)
```console
vela> n = 10
n = 10
vela> n += 5
n = 15
vela> n &= 6
n = 6
vela> 6 << 2
= 24
vela> 1 << 70
= 1180591620717411303424
```

`+=` `-=` `*=` `/=` `%=` `^=` `&=` `|=` are sugar for `name = name OP value`.

Bitwise `&` `|` `^` `<<` `>>` work on integers and require them non-negative —
there is no agreed two's-complement reading for negatives, so rather than guess,
it errors. Shifting past 64 bits **promotes to a big integer**, so `1 << 70` is
exact. Precedence follows C: `2 * 3 | 1` is `(2 * 3) | 1` = 7, and `|` `^` `&`
bind looser than comparison but tighter than `..`.

---

## 7. Pipes

[//]: # (language/28.vela)
```console
vela> import std.list
vela> [1, 2, 3, 4] |> list.filter(fn(x) = x % 2 == 0) |> list.map(fn(x) = x * x)
= [4, 16]
```

`a |> f(b)` is `f(a, b)`. A pipe line continues while `|>` sits at the end of the
line.

---

## 8. Errors

There are no exceptions and no `throw`. Errors are **values**:

[//]: # (language/29.vela)
```console
vela> import std.string
vela> string.parse_int("42")
= Ok(42)
vela> match string.parse_int("x")
  ...   Ok(n) => print(Str(n))
  ...   Err(e) => print("failed: " + e)
failed: non-digit characters: x
```

`*` only waits; it does not unwrap. `?` is the shorthand for "take the value on
success, otherwise return this `Err` from the current function":

[//]: # (language/30.vela)
```console
vela> import std.fs
vela> *fs.read_file("nope.txt")
= Err("open failed: nope.txt")
vela> load(p: Str) -> Result(Str) =
  ...   text = fs.read_file(p)?
  ...   Ok(text)
load = fn(Str) -> Result(Str)
```

Only `Ok(...)` is unwrapped; any other value is returned as-is.

---

## 9. Modules

[//]: # (language/31.vela)
```console
vela> import std.list
vela> import std.string (trim)
vela> trim("  hi  ")
= "hi"
```

**A named import overrides a same-named global builtin.** After
`import std.date (format)`, the name `format` is bound to the date formatter
rather than to the global template formatter. A call such as
`format("{}", [1])` then fails *inside the standard library*: the error points at
`date.vela` and carries no indication that a name clash occurred. A bare
`import std.date` is not affected, because it binds only the module name and
leaves the global `format` in place. To avoid the ambiguity, keep the module
prefix instead of importing such a name: `date.format(...)`,
`time.format_ms(...)`.

The form of an import determines which names it binds. `import std.list` binds
the module name only, and exported members are reached as `list.map(...)`;
`import std.list (map, filter)` binds the named members for direct use. A path
import such as `import "./util"` is a **flat import**: every name the imported
module exports is bound directly in the importing module's scope. Those names are
absent from this file's syntax tree, so no undefined-name checking is performed
for that file. `import "./util" as u` binds `u` only. Relative paths are resolved
against the directory of the importing file.

`export helper` in a module exposes a name. Names starting with `std.` are the
standard library; anything else is a `.vela` file.

---

## 10. Parallelism

Parallelism is automatic and **does not change results**. Order is expressed only
by `*`.

[//]: # (language/32.vela)
```console
vela> heavy(n: Int) -> Int = n * 1000
heavy = fn(Int) -> Int
vela> a = heavy(1)
a = 1000
vela> b = heavy(2)
b = 2000
vela> *print(Str(a + b))
3000
```

Two kinds of slowness, two mechanisms:

- **Compute-bound** (a big loop, deep recursion) burns CPU. Execution bodies
  rotate on **time slices of at most 5 ms**, so one long loop cannot starve
  everything else.
- **Blocking** (`sleep_ms`, file reads, HTTP) uses no CPU at all. The body
  suspends immediately and is woken when the underlying wait completes.

One main thread plus several attached threads do the work. A unit of work is a
**navis** (a suspendable body with its own stacks); a thread is a **nauta**. Handoff
is a pointer move, stacks are not copied, and navis share no mutable data, so no
locks are needed.

### Handing back a slice

A slice is a **budget**, and the code occasionally has better information about
the amount of work than the clock does. `yield` is a statement that hands back
the unused remainder of the current slice:

```vela
busy(n: Int) -> Int =
  for i in [0..n] =>
    yield
  n
```

It does not affect the result of a program: values and their order are unchanged,
and code following it runs as usual. It is not a coroutine — it takes no input,
produces no output, and cannot be waited on. Its only meaning is that the current
5 ms no longer counts against the body from that statement onward.

[//]: # (language/36.vela)
```console
vela> xs = for i in [0..3] => yield
xs = [Nil, Nil, Nil, Nil]
vela> length(xs)
= 4
```

It applies in two situations: a section of code whose cost is known to be large,
and a loop that is in substance a wait (repeatedly testing a flag until it
changes). In both, the slice is otherwise spent on work that is not computation.
There is no reason to use it in ordinary code: the 5 ms rule already bounds every
body.

`--explain` reports what actually happened:

[//]: # (language/33.vela)
```console
vela> import std.time
vela> a = time.sleep_ms(10)
a = Nil
vela> b = time.sleep_ms(10)
b = Nil
vela> *print("x")
x
```

Run with `--explain` and stderr gets `binds`, `for`, `navis`, `slice`, `nauta`,
`code`, `cache`, `live`, `io`, `wall` — how many bindings were asynchronous, how
many shards a `for` was split into, average slice length, peak busy threads.

---

## 11. IO

IO forks: the call returns an unready value without waiting for the device.

[//]: # (language/34.vela)
```console
vela> import std.fs
vela> *fs.write_file("build/doctest-a.txt", "hello")
= Ok(Nil)
vela> *fs.read_file("build/doctest-a.txt")
= Ok("hello")
```

Ordering is guaranteed: `print` output follows submission order and each line is
atomic, so two lines never interleave. Pending IO is drained before the process
exits. **Arguments wait, side effects do not** — the `x` in `print(x)` is
evaluated, but `print` returns without waiting for the write.

---

## 12. Standard Library

238 exported functions across 16 modules. Most are ordinary Vela source in
`lib/std/`.

| Module | Contents |
|---|---|
| global | `length` `append` `Str` `print` `assert` `format` `char_code` `char_from` |
| `list` | `map` `filter` `fold` `reverse` `take` `drop` `concat` `any` `all` `find` `contains` `index_of` `zip` `sort` `sort_by` |
| `string` | `split` `join` `trim` `upper` `lower` `replace` `starts_with` `ends_with` `contains` `chars` `parse_int` `parse_float` |
| `map` | `get` `set` `keys` `values` `has` `remove` `merge` `filter` `from_entries` |
| `math` | `abs` `min` `max` `floor` `ceil` `round` `sqrt` `pow` |
| `json` | `parse` `stringify` `pretty` `get_path` `merge` |
| `fs` | `read_file` `write_file` `remove_file` `exists` `list_dir` |
| `io` | `read_line` `write_err` |
| `time` | `now_ms` `now_us` `now_ns` `monotonic_ms` `sleep_ms` `unix_ms` |
| `net` | `get` `post` `head` `request` `download` |
| `path` | `join` `dirname` `basename` `ext` `normalize` |
| `os` | `args` `env` `cwd` `chdir` `pid` `platform` `hostname` `exit` |
| `date` | UTC calendar math over epoch milliseconds |
| `hash` | `sha256` `sha256_file` `md5` |
| `regex` | `is_match` `find` `capture` `capture_all` `split` `replace` |
| `csv` | `parse` `parse_with` `stringify` |
| `random` | `int` `float` `bool` `choice` `shuffle` |

The collection is always the first argument: `list.map(xs, f)`, `map.get(m, k, d)`,
`string.split(s, sep)`. An operation that cannot fail returns `T`; one that can
returns `Ok(T) | Err(Str)`.

[//]: # (language/35.vela)
```console
vela> import std.list
vela> import std.string
vela> list.map([1, 2], fn(x) = x * 2)
= [2, 4]
vela> string.trim("  hi  ")
= "hi"
vela> format("{} + {} = {}", [1, 2, 3])
= "1 + 2 = 3"
```

Full signatures: [`stdlib/`](stdlib/README.md).

---

## 13. Reading Errors

Things that go wrong while running follow Python's shape:

```
Traceback (most recent call last):
  File "demo.vela", line 5, in main
    print(Str(1 / 0))
RuntimeError: division by zero
```

Outermost frame first. Each frame is one `File "…", line N, in name` line followed
by that source line. Things that go wrong **before** running have no call stack —
only a location:

```
  File "demo.vela", line 2
    add("x", 1)
TypeError: call to add: argument 1 expects Int, got Str
```

| Exception | When |
|---|---|
| `SyntaxError` | the line could not be parsed |
| `TypeError` | a type mismatch (call, return, field) |
| `RuntimeError` | something failed while running (divide by zero, out of range, no `match` arm) |

An error raised inside the standard library points at the library's own file, for
example `lib/std/string.vela`. Common messages are at the end of section 15.

---

## 14. Commands

```sh
vela                        # start the REPL
vela program.vela           # run a file
vela program.vela --explain # attach scheduling stats (stderr)
vela program.vela --no-cache# bypass the compile cache
vela lex program.vela       # dump the token stream
vela --version
```

In the REPL, the prompt becomes `  ...` when a continuation is needed and **a
blank line ends the chunk**. Everything works that works in a file, except that
each chunk is its own scope boundary — a function written in one chunk cannot know
who comes later.

| Command | Effect |
|---|---|
| `:env` | list current bindings |
| `:clear` | reset the environment |
| `:help` | show the reminder |
| `:quit` | exit |

---

## 15. Syntax Reference

> A checklist, not a program.

```text
# definitions
f(a, b) = a + b
g(a: Int) -> Int = a * 2
main() = print("hi")

# types
type Point = ( x: Float, y: Float )
type Shape = Circle(Float) | Rect(Float, Float) | Empty
type Result(T) = Ok(T) | Err(Str)

# bindings
x = expr            # fork: do not wait
y = *expr           # join: wait for it
*x                  # bare join (discard)
_ = expr            # fork and discard

# functions
double = fn(x) = x * 2

# control
if c then a else b
if c then a                     # same as else Nil
match x
  0 => "zero"
  n if n > 10 => "big"
  _ => "other"

for x in xs => f(x)                       # map -> List
for x in xs if p(x) => f(x)               # filter
for x in xs, acc = 0 => acc + x           # accumulate
for a in xs, b in ys => (a, b)            # zip
for x in xs => if x > 9 then break else x # early exit
for x in xs => if odd(x) then continue else x

i = 0
i = while i < 10, i = 0 => i += 1
while has_more() => step()

yield                                     # hand back the rest of the slice

# augmented
n += 1   n -= 1   n *= 2   n /= 2   n %= 3   n ^= 2   n &= 3   n |= 4

# bitwise (integers, non-negative; big integers included)
a & b    a | b    a ^ b    a << n    a >> n
1 << 70                  # overflow promotes to BigInt

# ranges
1..10                    # lazy Range
[1..10]                  # List

# pipes
x |> f(y)                                  # f(x, y)

# modules
import std.list
import std.list (map, filter)
import "./util" as u
export name

# literals
42   3.14   "str"   true   Nil
[1, 2]   [1..5]   (1, "a")   (x: 1)   {k: v}
f"hi {name}, {n} items"         # interpolation
f"{x:>8.2f}"                     # format spec, same rules as format()
f"literal {{braces}}"            # {{ }} escape

# type queries and conversions
type(a) == Int          # scalars and containers give a type name
type(Ok(1)) == Ok       # ADTs give the constructor name
Str(42)   Int(3.7)   Float(2)   Bool(1)
type(0)(3.7)            # a type value is itself callable

# type parameters: leading single quote, inferred, no declaration
id(x: 'T) -> 'T = x

# error propagation
text = fs.read_file(p)?     # Err returns from the current function
```

### Common errors

| Message | Meaning |
|---|---|
| `undefined name: x` | use of an unbound name |
| `used before its definition: b` | values cannot forward-reference |
| `no match arm matched X` | `match` did not cover this shape |
| `record has no field z (only ( x: Int ))` | misspelled field; the type is listed |
| `` this module has no member `flter` (did you mean `filter`?) `` | no such export |
| `list index must be Int, got Float` | index must be an integer |
| `division by zero` | integer division by zero |
| `indentation must be a multiple of 2 spaces` | two spaces per level |
| `full-width '>' (U+FF1E)` | a full-width character used as code |
| `` `break` is control flow, not a value `` | `break`/`continue` where a value is required |
