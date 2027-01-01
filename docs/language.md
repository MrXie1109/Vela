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

Indentation is syntax: lines in a block must align; spaces and tabs are accepted, with two spaces per level recommended. There are no semicolons and no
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

Sixteen kinds, in five groups:

| Group | Values |
|---|---|
| Scalar | `Int` `Float` `Str` `Bool` `Nil` `Bytes` |
| Container | `List` `Tuple` `Record` `Map` `Set` `Range` |
| Algebraic | `Adt` (`Ok(1)`, `Circle(2.0)`) |
| Callable | `Fn` `Builtin` |
| Type | `Type` |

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

Template parameters can also be read in the body, contracts and default
expressions: `'T` is a Type value inferred for this call from the arguments.
Nested annotations such as `List('T)` infer from the elements; when nothing can
be inferred (for example an empty container), the value is `Any`.

[//]: # (language/type_params_read.vela)
```console
vela> describe(n: 'T) = print('T)
describe = fn('T) -> Any
vela> describe(42)
Int
vela> describe("hi")
Str
vela> head_type(xs: List('T)) = print('T)
head_type = fn(List('T)) -> Any
vela> head_type([1, 2])
Int
```

### Types are first-class

A built-in type name like `Int` is a **reserved word** and a Type value (not a
built-in function): it can be passed and called. With no arguments it gives that
type's zero value; with one argument it converts. Because a type is an ordinary
value, a parameter can decide the return type:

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
vela> maybe(t: Type) -> t | Nil = nil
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
vela> maybe(t: Type) -> t | Nil = nil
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
`[]`, `Map()` is `{}`, `Set()` is `{/}`. Records and ADTs have no obvious zero, so those error.
One argument converts: `Int(3.7)` is `3`, `Float(2)` is `2.0`, `Str(42)` is
`"42"`, and `Bool(1)` is `true`. These are Type-value calls, not builtin
functions.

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

### Bytes

Byte strings use `b"..."` with no interpolation; indexing gives an `Int` 0–255,
`append` concatenates, and `\xHH` writes any byte.

[//]: # (language/37.vela)
```console
vela> b"hi"
= b"hi"
vela> length(b"hi")
= 2
vela> b"hi"[0]
= 104
vela> append(b"hi", b" there")
= b"hi there"
vela> b"\x00\xff"
= b"\x00\xff"
```

---

## 3. Bindings: Fork and Join

Block variables may carry a type annotation: `a: Int = 5`; a later `a = "str"`
is a type error, and to change the type write `a: Str = "str"` explicitly. An
unannotated `a = 5` is equivalent to `a: Any = 5`, so a later `a = "str"` is
allowed.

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

If a function declares `-> Nil`, its last expression is still evaluated for side
effects, but its value is discarded and the function returns `nil`; there is no
need to append an extra `nil`. A function without a return annotation still
returns its tail expression's value.

[//]: # (language/nil_return.vela)
```console
vela> show() -> Nil =
  ...   print("hi")
  ...   42
show = fn() -> Nil
vela> show()
hi
vela> type(show())
hi
= Nil
```

Lambda bodies are the same shape with a leading `fn`:

[//]: # (language/14.vela)
```console
vela> import std.core
vela> [1, 2, 3] |> core.map(fn(x) = x * 2)
= [2, 4, 6]
```

### Defaults, varargs and keyword arguments

Parameters may have defaults, `*args` collects a `List`, and `...kw` collects a
`Map(Str, T)`. Calls accept keyword arguments and a unified `...` spread: a
`List` spreads positionally and a `Map` spreads as keywords;
positional arguments fill from the left. (The REPL checker does not carry vararg
arity across chunks, so the example passes the extras by spread.)

[//]: # (language/38.vela)
```console
vela> greet(name, greeting = "hi", *tags, ...extra) = greeting + " " + name
greet = fn(Any, Any) -> Any
vela> greet("Ada")
= "hi Ada"
vela> greet("Ada", "hello")
= "hello Ada"
vela> greet("Ada", "hello", ...["Dr.", "Prof."])
= "hello Ada"
vela> greet("Ada", greeting = "yo")
= "yo Ada"
vela> args = ["hi", "Ada"]
args = ["hi", "Ada"]
vela> greet(...args)
= "Ada hi"
vela> person = {"name": "Ada", "greeting": "hey"}
person = {"greeting": "hey", "name": "Ada"}
vela> greet(...person)
= "hey Ada"
```

Function types are written `Fn(Int) -> Int`; each side may be omitted:
`Fn(Int)`, `Fn -> Int`, and `Fn` mean a function returning `Any`, any arguments
returning `Int`, and any arguments returning `Any` respectively (any number of
positional and keyword arguments).

Tail calls are optimized, and deep non-tail recursion is fine too — execution
state lives on the heap, not the C stack.

### Contracts

A function body may begin with contracts: `requires` is a precondition and
`ensures` is a postcondition. The return value in a postcondition is always
named `retval`; the user does not choose a parameter name for it:

```vela
import std.math

abs(n: Float) -> Float =
  requires !math.is_nan(n)
  ensures retval >= 0
  if n >= 0 then n else -n

first_n(n: Int) -> List(Int) =
  requires n >= 0
  ensures length(retval) == n
  [1..n]
```

`requires` is evaluated before entering the body; `ensures` is evaluated after
the body has produced its result, which is bound to `retval`. Conditions must
be `Bool`. If a precondition or postcondition fails, the program terminates
with `ContractError`, printing a call stack and a diagnostic pointing at the
failing clause; the body does not continue, and no catchable exception value is
produced. A function may have several `requires` clauses and at most one
`ensures`; they sit at the body's indentation level and must precede every
binding or expression of the body.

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

Named records (`type Point = (...)`) are distinguished by name: two named types
with identical fields are different types. Inline anonymous records remain
structural and may be converted to a named type where one is expected. At
runtime a named record carries its type-name tag.

### Methods (OOP-ish)

A top-level function whose first parameter is named `this` and annotated with a
named record type declared in the same file becomes a method. It MUST return
`(new object, return value)`. When the receiver is a variable it is rebound to
the new object and the expression is the second item; an expression receiver
discards the first item. The ordinary call `shift(p, 1.0, 2.0)` returns the
whole tuple.

```vela
type Point = ( x: Float, y: Float )

shift(this: Point, dx: Float, dy: Float) -> (Point, Nil) =
  ((this with x: this.x + dx, y: this.y + dy), nil)

get_x(this: Point) -> (Point, Float) = (this, this.x)

demo(p) =
  r = p.get_x()      # p is rebound, r is the second item
  p.shift(1.0, 2.0)
  (r, p.x, p.y)
```

A method name may not equal a field name, and a type may not have two methods of
the same name. An anonymous record finds the unique named type with the same
field shape and converts to it (zero or several matches are diagnostics).

[//]: # (language/40.vela)
```console
vela> type Point = ( x: Float, y: Float )
vela> shift(this: Point, dx: Float, dy: Float) -> (Point, Nil) = ((this with x: this.x + dx, y: this.y + dy), nil)
shift = fn(Point, Float, Float) -> (Point, Nil)
vela> get_x(this: Point) -> (Point, Float) = (this, this.x)
get_x = fn(Point) -> (Point, Float)
vela> demo(p) =
  ...   r = p.get_x()
  ...   p.shift(1.0, 2.0)
  ...   (r, p.x, p.y)
  ... demo(( x: 1.0, y: 2.0 ))
demo = fn(Any) -> Any
= (1.0, 2.0, 4.0)
```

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

A zero-argument constructor is written `Empty`; the current implementation also accepts `Empty()`.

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

### Constructor names

**Two types may share a constructor name.** `type A = Dup(Int)` and
`type B = Dup(Str)` can coexist; `Dup` is resolved by context — the expected type
if there is one, otherwise the argument types. Same in patterns: matching a value
of type `A` picks `A`'s `Dup`:


### Generics

[//]: # (language/18.vela)
```console
vela> type Result('T) = Ok('T) | Err(Str)
vela> Ok(1)
= Ok(1)
vela> type(Ok("s"))
= Ok
```

Type parameters are not instantiated at runtime: they serve the checker and can
be read as the Type value inferred for the current call (see "Type parameters").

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

`[1..10]` builds a list; `1..10` is a `Range` holding only its two endpoints,
closed at both ends. Creating it expands nothing; operations that iterate or
convert it (such as `for` or `length`) materialize a `List`, and more than
50,000,000 elements fail with `range is too large to materialize`.

### Map

A `Map` is a **persistent hash trie**. `{ k: v }` is a literal; keys may be any
expression. `{1, 2, 3}` is a built-in `Set` literal (deduplicated, unordered,
also HAMT-based); empty `{}` stays an empty `Map`, and `{/}` is the empty `Set`
(`Set()` still works as the type's zero value). `m[k]` reads (a missing key is a runtime diagnostic); `m[k] = v`
rebinds `m` to `core.set(m, k, v)` — there is no mutable state. Both are
O(log32 n) — `set` only copies a path.

[//]: # (language/20.vela)
```console
vela> {"a": 1, "b": 2}
= {"a": 1, "b": 2}
vela> {"a": 1, "b": 2}["a"]
= 1
vela> m = {"a": 1}
m = {"a": 1}
vela> m["a"]
= 1
```

`m[k] = v`, `xs[i] = v` and `t[i] = v` are rebinding sugar and are only available
as binding statements in a block; List/Tuple copy and replace one element, leaving
the old value unchanged:

[//]: # (language/39.vela)
```console
vela> bump(m) =
  ...   m["b"] = 2
  ...   m
  ... bump({"a": 1})
bump = fn(Any) -> Any
= {"a": 1, "b": 2}
```

Iterating a map yields `(key, value)` pairs: `for (k, v) in m => …`. Writing
`for x in m` gives you the tuple, not the key — that trap is easy to fall into.

Iteration order is **hash order, not insertion order** — two maps with equal
contents always print identically, and "which key went in first" is not part of
the value. Structural hashing covers `Int` / `Bool` / `Str` / `Bytes` and
`Tuple` / `List` / `Record` / `ADT` / `Range` / `Set` (shift/xor mixing, consistent with
`==`); unhashable keys (`Float`, `Map`, functions) share one bucket and degrade
`get` toward linear.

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

### Special methods (dunders)

A top-level function named like `__add__`, `__eq__`, `__len__`, `__str__`,
`__getitem__`, `__iter__`, `__next__` or `__call__`, whose first parameter is
`this` and whose type is a named Record or ADT declared in the same file, hooks
into operators and builtins Python-style. **Every member function (special ones
included) returns `(new object/state, value)`**; operations use the second
item. The full mapping is in spec 8.6.3c.

Iterators are lazy: `for` calls `__iter__` once to get an iterator, then calls
`__next__` to advance; `__next__` returns `(next iterator, Ok(value) | Err(...))`
and `Err` ends the loop. Only as many elements as needed are pulled, so an
infinite iterator works with `break`.

[//]: # (language/41.vela)
```console
vela> type Vec = ( x: Int, y: Int )
vela> type VecIter = ( xs: List(Int), i: Int )
vela> __add__(this: Vec, o: Vec) -> (Vec, Vec) = (this, ( x: this.x + o.x, y: this.y + o.y ))
__add__ = fn(Vec, Vec) -> (Vec, Vec)
vela> __str__(this: Vec) -> (Vec, Str) = (this, "(" + Str(this.x) + "," + Str(this.y) + ")")
__str__ = fn(Vec) -> (Vec, Str)
vela> __iter__(this: Vec) -> (Vec, VecIter) = (this, ( xs: [this.x, this.y], i: 0 ))
__iter__ = fn(Vec) -> (Vec, VecIter)
vela> __next__(this: VecIter) -> (VecIter, Any) =
  ...   if this.i >= length(this.xs) then
  ...     (this, Err("done"))
  ...   else
  ...     ((this with i: this.i + 1), Ok(this.xs[this.i]))
  ... a = ( x: 1, y: 2 )
__next__ = fn(VecIter) -> (VecIter, Any)
a = (x: 1, y: 2)
vela> Str(a + ( x: 10, y: 20 ))
= "(11,22)"
vela> Str(a)
= "(1,2)"
vela> xs = for x in a => x
xs = [1, 2]
vela> xs
= [1, 2]
```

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

A missing `else` means `else nil`, so the type is `Int | Nil`. Branches of
different types are legal — the result is a **union**.

Inside an `if` condition, `type(x) == T` (or `type(x) == "T"`, `type(x) != T`,
or the reversed comparison) **narrows** `x`: the true branch drops union arms
that cannot be `T`, and the false branch drops `T`. The following therefore
passes the type checker (`length` also accepts `List`):

```vela
bar(n: Int | List) -> Int =
  if type(n) == Int then n else length(n)
```

The type names usable for narrowing are `Int`, `Float`, `Str`, `Bool`, `Bytes`,
`List`, `Map`, `Set`, `Tuple`, `Record`, `Range`, and `Fn`. The true branches
of `&&`, the false branches of `||`, and `!` combine the narrowing accordingly;
conditions without a type test do not change types. An `if` guard on a `match`
arm or `for` clause narrows for the remainder of that arm/clause when it is
true. Narrowing only changes the static type of that name inside the current
branch scope, never the runtime value.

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
return the same type** — `Ok(x) => [1]` next to `Err(e) => nil` is a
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
`in` clauses, length is the shorter). Several accumulators are allowed:
`for x in xs, n = 0, s = 0 => (n + 1, s + x)`; the body returns a same-length
tuple and so does the whole loop. A custom lazy iterator can zip with a List:
each source yields one element per round and custom iterators stay serial. For a
cartesian product, nest the loops.

### Comprehensions

Lists, sets and maps can be built with a `for` header inside brackets:

[//]: # (language/comprehensions.vela)
```console
vela> [for x in 1..5 => x * x]
= [1, 4, 9, 16, 25]
vela> [for x in 1..8 if x % 2 == 0 => x]
= [2, 4, 6, 8]
vela> {for x in [1, 2, 2, 3] => x % 3}
= {0, 1, 2}
vela> {for i in 1..4 => Str(i): i * i}
= {"1": 1, "4": 16, "2": 4, "3": 9}
```

- `[for ... => e]` is a list comprehension, equivalent to `for ... => e` with
  the same header; it preserves iteration order. The empty result is `[]`.
- `{for ... => e}` is a set comprehension; duplicates are removed and the empty
  result is `{/}`.
- `{for ... => k: v}` is a map (dictionary) comprehension; for duplicate keys
  the **later** entry in iteration order wins. The empty result is `{}`.

The clauses are exactly those of `for`: pattern destructuring, `if` guards,
multiple `in` clauses (zip) and custom iterators. Accumulator clauses are not
allowed (use `for ... , acc = ...` to fold). Several `in` clauses still zip;
use nested comprehensions for a cartesian product.

A comprehension has its own scope; loop variables do not leak and outer
variables are read-only. List comprehensions use the same implicit parallelism
as `for`; set/map comprehensions run serially as accumulator forms so
deduplication and last-key-wins are deterministic.

### break and continue

[//]: # (language/25.vela)
```console
vela> for x in [1..100] => if x >= 5 then break else x * 2
= [2, 4, 6, 8]
vela> for x in [1..6] => if x % 2 == 0 then continue else x
= [1, 3, 5]
```

They apply to the nearest enclosing loop. `break` / `continue` are expressions of
type `Nil` and may appear in any expression position (binding, argument, element,
operand); evaluation immediately transfers control, so later parts of the same
enclosing expression are not evaluated.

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
exact. Precedence, loose to tight: comparison, `|`, `^`, `&`, `..`, additive,
multiplicative. Thus `1 | 2 == 3` is `(1 | 2) == 3` (true), `1 | 2..4` is
`1 | (2..4)` (a type error: a range cannot be ORed), and `2 * 3 | 1` is still
`(2 * 3) | 1` = 7.

---

## 7. Pipes

[//]: # (language/28.vela)
```console
vela> import std.core
vela> [1, 2, 3, 4] |> core.filter(fn(x) = x % 2 == 0) |> core.map(fn(x) = x * x)
= [4, 16]
```

`a |> f(b)` is `f(a, b)`. A pipe line continues while `|>` sits at the end of the
line.

`?` is the ordinary postfix try and applies to the pipe call of the step where it
is written:

- `x |> f? |> g` is `g(f(x)?)`;
- `x |> f |> g?` is `g(f(x))?`;
- `x? |> f |> g` is `g(f(x?))`.

The single-step `x |> f(a)?` is `(x |> f(a))?` and is valid. Note that
`x |> f |> g?` applies `?` only to the final step: if `f(x)` returns `Err`, the
chain does not stop early; `Err` is passed as the ordinary first argument to
`g`, which normally gives a checker `TypeError` or a runtime `RuntimeError`.
Use `?>` for chained error propagation.

`?>` is the **error-propagating pipe** (a bind): for `a ?> f(b)`,

- if `a` is `Ok(x)`, call `f(x, b)`;
- if `a` is `Err(e)`, the whole `?>` chain short-circuits to `Err(e)` and the
  right-hand call does not run;
- otherwise `a` is an ordinary value and `f(a, b)` is called.

The right-hand call's result is the result of the step (normally a `Result`); it
is not unwrapped automatically. Thus `foo(42) ?> bar ?> xyz("hi")` yields a
`Result`; when every step returns `Result`, it is conceptually
`xyz(bar(foo(42)?)?, "hi")`.

To get the success value directly (and return from the current function on
failure), put one `?` after the whole chain: `foo(42) ?> bar ?> xyz("hi")?`,
which is `(foo(42) ?> bar ?> xyz("hi"))?`. That `?` applies to the **whole
chain**, not just the final `xyz("hi")`; `?>` itself handles the intermediate
propagation and short-circuiting.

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
vela> import std.core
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

The form of an import determines which names it binds. `import std.core` binds
the module name only, and exported members are reached as `core.map(...)`;
`import std.core (map, filter)` binds the named members for direct use. A path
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
the amount of work than the clock does. `yield` is an expression evaluating to `nil` that hands back
the unused remainder of the current slice:

```vela
busy(n: Int) -> Int =
  for i in [0..n] =>
    yield
  n
```

It does not affect the result of a program: values and their order are unchanged,
and code following it runs as usual. It is not a coroutine — it takes no input,
produces no output, and cannot be waited on. It evaluates to `nil`; its only
meaning is that the current 5 ms no longer counts against the body from that
statement onward.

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

### Global barrier `syncwall`

`syncwall` is an expression evaluating to `nil`. When executed, every previously
launched navis must finish or also reach `syncwall`, and all submitted IO/parallel
external tasks must complete before later code runs. While waiting, the current
thread helps run queued work to avoid single-thread deadlock.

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

The standard library has 28 modules and 411 exported names (counted from `export`
declarations in `lib/std/*.vela`, including types and constructors); most are
plain Vela source in `lib/std/`, while the rest wrap FFI extensions. `Result(T)`
is declared once in `std.core`; `std.core` is also the single home of the
`List` and `Map` functions, with same-named functions overloaded on their first
argument.

| Module | Contents |
|---|---|
| global builtins | `length` `append` `format` `format_value` `type` `print` `assert` `panic` `char_code` `char_from` |
| `string` | `split` `join` `trim` `upper` `lower` `replace` `starts_with` `ends_with` `contains` `chars` `parse_int` `parse_float` |
| `math` | `abs` `min` `max` `floor` `ceil` `round` `sqrt` `pow` |
| `json` | `parse` `stringify` `pretty` `get_path` `merge` |
| `fs` | `read_file` `write_file` `read_bytes` `write_bytes` `append_bytes` `remove_file` `exists` `list_dir` `glob` |
| `io` | `read_line` `write_err` |
| `time` | `now_ms` `now_us` `now_ns` `monotonic_ms` `sleep_ms` `unix_ms` |
| `net` | `get` `post` `head` `request` `download` |
| `path` | `join` `dirname` `basename` `extension` `normalize` `relative` `match_glob` |
| `os` | `args` `env` `cwd` `chdir` `pid` `platform` `hostname` `exit` |
| `date` | UTC calendar math over epoch milliseconds |
| `hash` | `sha256` `sha256_file` `md5` `crc32` |
| `regex` | `is_match` `find` `captures` `capture_all` `split` `replace` |
| `csv` | `parse` `parse_with` `stringify` |
| `random` | `int` `float` `bool` `choice` `shuffle` |
| `memory` | `alloc` `free` `read` `write` `aread` `awrite` `aexchange` (mutable cells, pointer is `Int`) |
| `serialize` | `encode` `decode` |
| `test` | `eq` `neq` `approx` `is_true` `is_false` `fail` |
| `bench` | `measure` |
| `encoding` | `hex_encode` `hex_decode` `base64_encode` `base64_decode` `utf8_encode` `utf8_decode` |
| `core` | Result: `Result` `Ok` `Err` `is_ok` `is_err` `unwrap` `unwrap_err` `unwrap_or` `unwrap_or_else` `map` `map_err` `and_then` `or_else` `flatten` `collect`; List: `map` `filter` `fold` `reverse` `take` `drop` `concat` `any` `all` `find` `contains` `index_of` `zip` `sort` `sort_by`; Map: `get` `set` `keys` `values` `has` `remove` `merge` `filter` `from_entries` |
| `iter` | `empty` `from_list` `range` `once` `repeat` `cycle` `map` `filter` `take` `take_while` `skip` `zip` `enumerate` `chain` `fold` `collect` `count` `any` `all` `find` `last` |
| `set` | `empty` `singleton` `from_list` `to_list` `contains` `has` `add` `remove` `union` `intersect` `difference` `is_subset` `len` `is_empty` `map` `filter` `fold` |
| `url` | `parse` `build` `query_param` `query_pairs`; `Url` methods `to_str` `with_query` `with_fragment` `with_path` `with_port` `with_scheme` `with_host` `query_get` |
| `crypto` | `sha512` `hmac_sha256` `constant_time_eq` `random_bytes` |
| `stats` | `mean` `median` `mode` `modes` `variance` `stddev` `percentile` `min` `max` `range` `sum` `summary` `dataset`; `Dataset` / `Summary` methods |
| `cli` | `parser` `flag` `option` `parse` `parse_args` `parse_argv` `parse_env` `help_text` `format_help` `get_flag` `get_option` `positionals` `wants_help` `parsed_flag` `parsed_option` |
| `log` | `logger` `debug` `info` `warn` `error` `log` `render` `enabled` `level_name` `parse_level` `should_log` `target_for` `format_line` `render_line` `set_level` `set_target` `set_time` `set_clock` `set_template` `emit` |
| `process` | `run` `run_argv` `shell` `run_raw` `is_success` `require_ok`; `ProcessResult` methods `success` `check` |

The table above is a quick index of module exports. The complete host-builtin
table (including dotted builtins such as `list.sort_by`, `map.get` and
`time.sleep_ms`, with arity, blocking class and side effects) is in the
specification, [16.2 The builtin table](spec/16-stdlib.md#162-the-builtin-table).
`Int`, `Str`, `List` and the other built-in types are Type values, not builtin
functions; `Int(x)` and friends are calls of a Type value.

The collection is always the first argument: `core.map(xs, f)`, `core.has(m, k)`,
`string.split(s, sep)`. An operation that cannot fail returns `T`; one that can
returns `Ok(T) | Err(Str)`.

`Set` is a built-in type: `{1, 2, 3}` is a set literal (deduplicated, unordered,
same persistent HAMT as `Map`), `{/}` is the empty set literal (`Set()` still
works as the type's zero value; `{}` stays an empty `Map`), `type(s) == Set`,
and a set supports `for` iteration, `length`,
structural equality and use as a `Map` key; `std.set` provides module functions
on top of it.

[//]: # (language/35.vela)
```console
vela> import std.core
vela> import std.string
vela> core.map([1, 2], fn(x) = x * 2)
= [2, 4]
vela> string.trim("  hi  ")
= "hi"
vela> format("{} + {} = {}", [1, 2, 3])
= "1 + 2 = 3"
```

A `std.memory` cell lives on the host heap; the pointer is just an `Int` and
must be released with `memory.free`. `std.serialize` encodes allowed values to
`Bytes` and decodes them back:

[//]: # (language/42.vela)
```console
vela> import std.memory
vela> import std.serialize
vela> raw = serialize.encode(( name: "vela", n: 2 ))
raw = b"\x08\x02\x00\x00\x00\x04\x00\x00\x00name\x04\x04\x00\x00\x00vela\x01\x00\x00\x00n\x02\x01\x00\x00\x002"
vela> serialize.decode(raw)
= Ok((name: "vela", n: 2))
vela> mem_demo() =
  ...   p = memory.alloc(b"hi")
  ...   memory.awrite(p, b"ok")
  ...   v = memory.read(p)
  ...   memory.free(p)
  ...   v
  ... mem_demo()
mem_demo = fn() -> Any
= b"ok"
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
| `NameError` | an undefined name |
| `RuntimeError` | something failed while running (divide by zero, out of range, no `match` arm) |
| `ContractError` | a `requires` / `ensures` contract failed (with call stack and failing clause) |

An error raised inside the standard library points at the library's own file, for
example `lib/std/string.vela`. Common messages are at the end of section 15.

---

## 14. Commands

See [projects.md](projects.md) for all `vela.json` fields, project layout and the full CLI.

```sh
vela                        # start the REPL
vela program.vela           # run a file
vela program.vela --explain # attach scheduling stats (stderr)
vela program.vela --no-cache# bypass the compile cache
vela lex program.vela       # dump the token stream
vela check program.vela     # compile without running; report diagnostics (--json for machines)
vela test                   # run test_* functions in *_test.vela under tests/
vela init [IMPORT_PATH]     # create vela.json and entry directory
vela add DEP[@CONSTRAINT] [--path DIR]  # add, solve, lock and install
vela remove DEP             # remove a dependency
vela install                # install lockfile packages and build root native C
vela update                 # re-solve dependencies, rewrite lock and install
vela list                   # print locked packages
vela tree                   # print dependency tree
vela vendor                 # install and mark vendored
vela verify                 # check installed packages against the lock
vela why IMPORT_PATH        # explain which constraints pulled a package in
vela outdated               # git packages newer than the lock pins (report only)
vela doctor                 # check git, C compiler, cache dirs and vela.lock
vela cache list|prune|verify # inspect, prune or verify caches
vela cache list             # how big the git, native and compile caches are
vela doc                    # serve HTML library docs on a free local port and open the browser (--no-open suppresses it)
vela doc --json             # symbol index: signatures and comment summaries
vela bench [--reps N]       # time bench_* functions in *_bench.vela under bench/
vela fmt --check            # format per the style guide (--check reports only; configure via .vela-format.json)
vela env                    # print current project information (name, version, entry, dependencies, lock)
vela env --show|-w KEY=VALUE|-u KEY  # show or change environment settings
vela --version
```

`vela test` loads each test file as a module (imports run, `main` does not) and calls its zero-argument top-level `test_*` functions in definition order; one failure does not stop the rest. Assertions come from `std.test`: `eq`, `neq`, `approx`, `is_true`, `is_false`, `fail`. `vela check` walks the whole import chain; imported modules get the loader's own check (parse + compile), while the files you name also go through the type checker.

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
type Result('T) = Ok('T) | Err(Str)

# bindings
x = expr            # fork: do not wait
y = *expr           # join: wait for it
*x                  # bare join (discard)
_ = expr            # fork and discard

# functions
double = fn(x) = x * 2

# control
if c then a else b
if c then a                     # same as else nil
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

# comprehensions
[for x in xs if p(x) => f(x)]             # list -> List
{for x in xs if p(x) => f(x)}             # set -> Set (deduplicated)
{for (k, v) in m if v > 0 => k: f(v)}     # map -> Map (later duplicate key wins)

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
x ?> f(y)                                  # bind: unwrap x's Ok payload; result is a Result
x ?> f(y) ?> g(z)?                         # trailing ? unwraps the whole chain / returns on failure

# contracts
f(x: Int) -> Int =
  requires x >= 0
  ensures retval >= 0
  x

# modules
import std.core
import std.core (map, filter)
import "./util" as u
export name

# literals
42   3.14   "str"   true   Nil
[1, 2]   [1..5]   (1, "a")   (x: 1)   {k: v}   {1, 2}
f"hi {name}, {n} items"         # interpolation
f"{x:>8.2f}"                     # format spec, same rules as format()
f"literal {{braces}}"            # {{ }} escape

# type queries and conversions
type(a) == Int          # scalars and containers give a type name
type(Ok(1)) == Ok       # ADTs give the constructor name
if type(a) == Int then a else 0    # a narrows to Int in the true branch
Str(42)   Int(3.7)   Float(2)   Bool(1)
type(0)(3.7)            # a type value is itself callable

# type parameters: leading single quote, inferred, no declaration
id(x: 'T) -> 'T = x
describe(n: 'T) = print('T)   # read a template parameter in the body (this call's Type value)

# error propagation
text = fs.read_file(p)?     # Err returns from the current function

# parameters, Bytes, methods
b"bytes"   b"\x00\xff"
greet(name, greeting = "hi", *tags, ...kw) = greeting + " " + name
shift(this: Point) -> (Point, Nil) = (this, nil)
p.shift()                                   # variable receiver rebinds; the expression is the second item
__add__(this: T, o: T) -> (T, T) = (this, ...)
__iter__(this: T) -> (T, I) = (this, it)
__next__(this: I) -> (I, Ok(v) | Err(Str)) = ...
```

### Keywords

The 27 reserved words cannot be used as identifiers:

| Category | Reserved words |
|---|---|
| Declarations and types | `type` |
| Functions | `fn` |
| Control flow | `if` `match` `for` `while` `break` `continue` `yield` `syncwall` |
| Literals | `true` `false` `nil` |
| Built-in types | `Int` `Float` `Str` `Bool` `Bytes` `List` `Tuple` `Record` `Range` `Map` `Set` `Fn` `Type` `Any` |

`nil` is the literal; `Nil` is the type/type value (`type(nil) == Nil`, `type(Nil) == Type`). Built-in type names are Type values, not
builtin functions. `syncwall` is a global-barrier expression returning `nil` that waits for all prior navis/IO to finish.

The 15 contextual keywords have a special meaning only in the listed context
and remain ordinary names elsewhere:

| Word | Context | Meaning |
|---|---|---|
| `then` / `else` | after an `if` condition / before the false branch | start markers for the true and false branches |
| `in` | between the pattern and source of a `for` clause | separates an iteration clause |
| `with` | `( base-expression with field: value, ... )` | immutable record update |
| `as` | `import ... as alias` | import alias |
| `from` | only in the `acc from init` migration diagnostic | no longer legal; only a rewrite hint |
| `requires` / `ensures` | start of an indented function body, before bindings/expressions | precondition / postcondition |
| `extern` | expression position immediately followed by a string literal | external function value |
| `import` / `export` | top level followed by a module path / exported names | import / export declaration |
| `retval` | an `ensures` condition | the fixed implicit binding for the function result |
| `this` | first parameter name + a named `Record` / ADT annotation from the same file | receiver parameter of that method / special method |
| `slow` | end of an `extern "path" ["symbol"]` declaration | marks the external call as possibly blocking |
| `main` | top-level definition name | program entry; zero-argument `main` runs after the top-level code |

`_` is a wildcard token valid only in patterns, not a keyword; special method
names such as `__iter__` and the `test_` test naming convention are covered in
spec 5.3.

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
| `indentation does not match any outer level` | indentation does not align with any enclosing block |
| `full-width '>' (U+FF1E)` | a full-width character used as code |
