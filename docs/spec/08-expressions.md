# 8 Expression Semantics

## 8.1 General Rules of Evaluation

8.1.1 Evaluation maps an expression to a value: `e ⇒ v`. Evaluation may abort
(⊥).

8.1.2 Evaluation MUST be deterministic: the same program on the same input MUST
produce the same observable result. Parallel execution does not change this (see
13.4).

8.1.3 An expression MUST NOT be evaluated twice. An implementation MAY delay
evaluation, but MUST NOT repeat it.

## 8.2 Immutability and Equality

8.2.1 Every value is immutable. No operation can modify a value that already
exists.

8.2.2 **Structural equality**: two values are equal if and only if they have the
same tag and recursively equal contents. Numeric values are an exception: `Int`
and `Float` compare numerically (`1 == 1.0` is true); `TypeVal` has a compatibility
comparison with the matching type-name string (`type(1) == "Int"` is true).

8.2.3 `==` and `!=` MUST use structural equality (including the numeric/type
exceptions in 8.2.2). For function values (`Fn`,
`Builtin`) the result of a comparison is **not** specified; an implementation MAY
return `false` or report a diagnostic.

8.2.4 `NaN` MUST compare false against every value, itself included (IEEE 754).

## 8.3 Arithmetic

8.3.1 `+` `-` `*` are defined for both `Int` and `Float`. Different operand types
promote per 7.3.3.

8.3.2 The meaning of `/` depends on the operand type:

a) when both sides are `Int` it is **integer division**, truncated toward zero:
   `7 / 2 ⇒ 3`, `-7 / 2 ⇒ -3`;
b) when either side is `Float` it is floating-point division following IEEE 754
   (7.2.3): `7.0 / 2 ⇒ 3.5`, `1.0 / 0.0 ⇒ inf`, `0.0 / 0.0 ⇒ nan`. Floating-point
   division by zero is **not** an error.

8.3.3 `%` is defined for `Int` only. A non-integer operand is a runtime diagnostic:

```
RuntimeError: `%` only accepts integers
```

8.3.4 **Integer** division by zero is a runtime diagnostic — there is no ∞ to
represent:

```
RuntimeError: division by zero
```

8.3.5 `**` is exponentiation, associating to the right. `Int ** Int ⇒ Int`; other
combinations promote per 7.3.3.

8.3.5a `^` `&` `|` `<<` `>>` are the bitwise operators, defined for integers only
(8.3.7a).

8.3.6 Integer arithmetic that leaves the 64-bit range MUST continue in arbitrary
precision. It MUST NOT wrap and MUST NOT report an error.

Wrapping would turn `9223372036854775807 + 1` into a negative number — a silently
wrong answer. Reporting an error would make factorial, powers and repeated
products unusable, since those naturally grow.

8.3.6a Arbitrary precision is an **implementation detail**; the type stays `Int`:
`type(big) ⇒ Int`, and big and ordinary integers mix freely. An implementation
SHOULD convert back to the ordinary representation once a result fits in int64
(otherwise a number stays big forever and every later operation takes the slow
path).

8.3.6b Comparing two integers beyond int64 MUST use integer comparison and MUST NOT
convert to `Float`: above 2^53 double precision is inexact and would call two
adjacent big integers equal.

8.3.6c `/` and `%` MUST work on big integers with the same meaning as on int64:
truncating division, with the remainder carrying the dividend's sign
(`-7 / 2 ⇒ -3`, `-7 % 2 ⇒ -1`).

8.3.6d An integer literal beyond int64 MUST be writable directly, without
degenerating into a float or yielding a wrong value:

```console
vela> 90000000000000000000 * 2
= 180000000000000000000
```

8.3.6e Multiplication MAY switch to a sub-quadratic algorithm (Karatsuba, say) for
large operands. The threshold is up to the implementation and MUST NOT affect the
result.

8.3.7 Unary `-` is defined for `Int` and `Float`. Unary `!` is defined for `Bool`
only.

8.3.7a The bitwise operators `&` (and), `|` (or), `^` (exclusive or), `<<` and `>>`
(shift) act on integers and yield integers. When both operands are `Int` and the
result fits, the result is `Int`; otherwise it switches to arbitrary precision
(8.3.6) — `1 << 70` is legal, not an overflow.

```console
vela> 1 << 70
= 1180591620717411303424
vela> 6 & 3
= 2
vela> 6 | 3
= 7
vela> 6 ^ 3
= 5
vela> 7 >> 1
= 3
```

8.3.8 The bitwise operators require **non-negative** operands. Negative numbers
have no agreed two's-complement representation here, so a negative operand is a
runtime diagnostic:

```
RuntimeError: operator & needs non-negative integers
```

8.3.9 A shift count MUST be a non-negative integer and takes no part in the
bitwise operation itself: in `a << b`, `b` is an ordinary integer, not an operand
of the "and".

8.3.10 `>>` is "divide by 2^n, rounding down". For non-negative numbers it agrees
with integer division.

8.3.11 Precedence, from loosest to tightest:

```
||   &&   == != < <= > >=   |   ^   &   ..   << >>   + -   * / %   **
```

`**` associates to the right; prefix `-` `!` `*` bind tighter than `**`. In the
current implementation the chain (loose to tight) is: comparison < `|` < `^` < `&`
< `..` < `<< >>` < `+ -` < `* / %` < `**`. Thus `1 | 2 == 3` is `(1 | 2) == 3`:
unlike C, bitwise operators bind tighter than equality.

```console
vela> 2 * 3 | 1
= 7
vela> 1 + 1 << 3
= 16
vela> 1 | 2 ^ 3 & 1
= 3
vela> 2 ** 3 ** 2
= 512
```

8.3.12 `+=` `-=` `*=` `/=` `%=` `^=` `&=` `|=` are incremental bindings (6.8.11): for example `x &= v` is `x = x & v`.

## 8.3b Error Propagation `?`

8.3b.1 The postfix `?` MAY follow an expression. It evaluates that expression:

- if the value is `Ok(x)`, the value of the whole expression is `x`;
- for any other value, that value is **returned from the current function** and
  the following code does not run.

8.3b.2 "Current function" means the nearest enclosing ordinary function or
lambda frame, not compiler-synthesized frames for argument evaluation, binding
right-hand sides or block bodies. Thus in `f(g()?, h())`, if `g()` yields `Err`,
the enclosing function returns it immediately and `h()` is not evaluated.

```console
vela> s = "中文"
s = "中文"
vela> length(s)
= 2
vela> s[0]
= "中"
vela> length(s[0])
= 1
vela> char_code(s[0])
= 20013
```

## 8.4 Strings and Bytes

8.4.1 `Str` is a UTF-8 byte string; `s[i]` indexes by code point and returns a
single-character `Str`; `length(s)` counts code points, not bytes.
8.4.2 `Bytes` is a byte sequence; `b[i]` returns byte i as an `Int` in 0-255, and
`length(b)` is the byte count.

## 8.5 Indexing, Length and Code Points

8.5.1 An index `xs[i]` MUST be an `Int` in range; negative or out-of-range indices
are runtime diagnostics.
8.5.2 `List` / `Tuple` / `Bytes` / `Range` subscripts start at 0; `Map` is indexed by
key, not by integer position.
8.5.3 `length` counts code points for `Str`, bytes for `Bytes`, elements for
`List`/`Tuple`/`Set`, keys for `Map`, and integers covered by a `Range`.
8.5.4 Subscripting `Bytes` yields `Int`; subscripting `Str` yields a one-character
`Str`; the two are not interchangeable.

8.5.5 The `Str` returned by `s[i]` may therefore occupy 1 to 4 bytes, depending on
the code point. `length(s[i])` is always 1; measuring it in host bytes is
meaningless.

> This is not a detail. If `length` counted code points while `s[i]` counted bytes,
> the bound `0 <= i < length(s)` would be vacuous — the i-th code point might not
> be reachable at all, and what came back would be half a character. Every string
> function built on `s[i]` (splitting, trimming, replacing) would break with it.

## 8.5a Join and `*`

8.5a.1 The prefix `*` is **join**: it makes sure the operand has finished
evaluating and yields its value.

8.5a.2 On a **non-pending** value it is a **no-op** — the value is returned
unchanged, with no error:

```console
vela> *5
= 5
vela> 2 * *4
= 8
```

8.5a.3 Rationale: `*` means "make sure this value is computed", not "this value
must be pending". Reporting an error on a non-pending value would force users to
know whether something is slow before deciding to write `*` — leaking an
implementation detail into the language.

8.5a.4 Prefix and infix are told apart by **position**; lexically there is only one
`*` token:

- in a position where an operand is expected → prefix join
- in a position where a left operand already exists → infix multiply

## 8.6 Containers

8.6.1 The subscript `xs[i]` on a `List` MUST use an `Int`. Out of range is a
diagnostic:

```
RuntimeError: index 10 out of range (length 3)
```

8.6.2 The subscript on a `Tuple` likewise MUST be an `Int` within range.

8.6.2a Inside a block binding statement, `a[i] = v` is rebinding sugar: for `Map`
it expands to `a = set(a, i, v)` (any key); for `List` / `Tuple` it copies and
replaces element `i`, rebinding `a` (the old value is unchanged — no in-place
mutation). Top-level expression positions do not provide this sugar.

8.6.3 Field access `r.f` on a `Record` is resolved at compile time. A field that
does not exist is a type diagnostic.

8.6.3a A top-level function whose first parameter is named `this` and annotated
with a named `Record` type `T`, declared in the same module (file) as `T`, is a
**method** of `T`. A method MUST return the 2-tuple `(new object, return value)`:
the first item has type `T`; with no return value the second item is `Nil`. The
method name MUST NOT equal a field of `T`, and a given `T` may have only one
method of a given name (duplicates are type diagnostics). A method is also an
ordinary function: `name(p, …)` returns the whole tuple.

8.6.3b A member call `p.name(args…)` resolves fields first: if the receiver has a
field `name`, it is an ordinary field access followed by a call. Otherwise the
method of the receiver's type is used (a named record looks in its module; an
anonymous record looks for the unique named type with the same field structure
and is converted to it; zero or several candidates are diagnostics). The call
passes `(receiver, args…)` and evaluates the receiver once; its value is the
second item of the returned 2-tuple. When the receiver is a variable it is also
rebound to the first item; when it is an expression the first item is discarded:
`a = m.expr().foo()` is `(_, a) = m.foo(m.expr())`, and `a = p.foo()` is
`(p, a) = foo(p)`.

8.6.3c A **special method** (dunder) is a top-level function whose name looks
like `__name__`, whose first parameter is named `this` and annotated with a
named Record or ADT type declared in the same file. Like every member function
it **returns `(new object/state, value)`**; operations and builtins use the
second item, and the iterator protocol uses the first item as the next state.
Just like a member call, when an implicit receiver is a variable (`p + q`,
`-p`, `p[i]`), the first tuple item is bound back to that variable (a reflected
call binds back to the right operand's variable). Special methods are called
implicitly, only for user-defined types (builtins cannot be overridden).

| Position | Names |
|---|---|
| `+ - * / % ** & \| ^ << >>` | `__add__` `__sub__` `__mul__` `__truediv__` `__mod__` `__pow__` `__and__` `__or__` `__xor__` `__lshift__` `__rshift__` (right side falls back to `__radd__` etc.) |
| `== != < <= > >=` | `__eq__` `__ne__` `__lt__` `__le__` `__gt__` `__ge__` (must return `Bool`) |
| unary `-` | `__neg__` |
| `length(x)` | `__len__` (returns `Int`) |
| `Str(x)`, `print(x)` | `__str__` (or `__repr__`; returns `Str`) |
| `x[i]` | `__getitem__` |
| `for x in obj` | `__iter__` returns `(receiver, iterator)`; the iterator is advanced by `__next__` returning `(next iterator, Ok(value) | Err(…))`, and `Err` ends the loop |
| `obj(args…)` | `__call__` |

When no special method exists the ordinary builtin operation or diagnostic
applies. Duplicate special methods on the same type are diagnostics. `a != b`
uses `__ne__` when present, otherwise the negation of `__eq__`.

8.6.4 `( r with f: e )` produces a new record: every field of `r` is kept and the
named fields take new values. `r` itself is unchanged. If `r` is not a record it is
a runtime diagnostic:

```
RuntimeError: `with` only applies to records, got Int
RuntimeError: `with` cannot add field z: record has no such field
```

A record update keeps every other field and leaves the original alone:

```console
vela> p = ( x: 1, y: 2 )
p = (x: 1, y: 2)
vela> q = ( p with x: 9 )
q = (x: 9, y: 2)
vela> p
= (x: 1, y: 2)
vela> q
= (x: 9, y: 2)
```

8.6.5 `{ k: v }` is a Map literal and `{}` is the empty `Map` (6.7.3); `{ e1, e2, … }` is a `Set` literal with duplicates removed, `{/}` is the empty `Set` literal, and `Set()` remains the type's zero value (empty `{}` stays a `Map`). A subscript
on a non-indexable value is a runtime diagnostic:

```
RuntimeError: cannot index into Int
```

8.6.6 Map key comparison uses structural equality (8.2.2).

8.6.7 A `Bytes` index `bs[i]` MUST be an `Int` and gives byte `i` as an `Int`
in 0-255; out of range is the diagnostic `index <i> out of range (length <n>)`.

## 8.7 Conditionals

8.7.1 In `if c then a else b`, `c` MUST be `Bool`.

8.7.2 Only the selected branch is evaluated.

8.7.3 When the branch types differ but form a union (7.9.3), the result is that
union; only an unmergeable pair is a type error.

## 8.8 match

8.8.1 `match v` tries the arms in written order: match the pattern, then evaluate
the guard, and only then evaluate the arm body.

8.8.2 The first arm that succeeds determines the result. The remaining arms are not
evaluated.

8.8.3 When no arm matches, it is a runtime diagnostic:

```
RuntimeError: no match arm matched Square(2.0)
```

8.8.4 When arm bodies have different types that form a union (7.9.3), the result
is that union; only an unmergeable set of types is a type error.

8.8.5 Exhaustiveness of `match` SHOULD be checked; the current implementation does
**not** enforce it and relies on the runtime diagnostic of 8.8.3 as a backstop.

## 8.8b Range

8.8b.1 `lo..hi` is a `Range` value holding only its two endpoints; creating it
does not expand a sequence. Operations that iterate or convert it (such as `for`
or `length`) first materialize a `List`; more than 50,000,000 elements fail with
`range is too large to materialize`.

```console
vela> r = 1..10
r = 1..10
vela> type(r)
= Range
vela> length(r)
= 10
vela> for x in 1..10 => x * 2
= [2, 4, 6, 8, 10, 12, 14, 16, 18, 20]
```

8.8b.2 `[lo..hi]` is still a `List`. The brackets ask for a concrete table:

```console
vela> [1..5]
= [1, 2, 3, 4, 5]
vela> type([1..5])
= List
```

8.8b.3 A range is closed. `lo > hi` is an empty range, not an error.

8.8b.4 `..` binds tighter than the comparison operators: `r == 1..10` is
`r == (1..10)`.

8.8b.5 A range is determined by its two endpoints only: `1..10 == 1..10` is always
true, regardless of how it was built.

## 8.9 for

8.9.1 `for p in xs => e` matches `p` against each element of `xs`, evaluates `e`
where matching succeeds, and collects the results into a `List` in the original
order.

8.9.2 `xs` MUST be iterable: a `List`, `Tuple`, `Map`, `Set`, `Str`, `Bytes` or `Range`, or a value
whose type defines `__iter__(this: T) -> (T, I)` where iterator type `I` defines
`__next__(this: I) -> (I, Ok(value) | Err(…))`. `for` calls `__next__` once per
round: `Ok` yields the element and `Err` ends the loop. After `break` no further
`__next__` call is made, so infinite iterators work. With several `in` clauses
each source yields one element per round (zip, stopping when any source ends);
custom iterators can be mixed with other sources and remain serial, never
sharded. Anything else is a runtime diagnostic:

```
RuntimeError: for cannot iterate over a value of type Int
```

The message then continues with a hint naming the protocol:
"define `__iter__(this: Type) -> (Type, Iter)` to make it iterable".

Iterating a `Str` yields one-character `Str` values; iterating a `Map` yields
`(key, value)` pairs.

8.9.3 The `if` clause is a filter: elements whose condition is false do **not**
enter the result, and `e` is not evaluated for them.

8.9.4 `for p in xs, acc = init => e` is a fold: `acc` is bound in turn to the
previous result, starting from `init`, and the last value of `e` is the value of
the whole expression. The accumulator is local to the `for` and does not leak
outwards. Several accumulator clauses `, a = initA, b = initB` are allowed: the
body reads `a`/`b` and returns a same-length tuple of their next values; the value
of the whole `for` is the final tuple.

8.9.5 A `for` with an accumulator gives no parallel-evaluation guarantee (see
13.5.3).

## 8.9a Comprehensions

8.9a.1 `[for ... => e]` is a **list comprehension**, equivalent to
`for ... => e` with the same header. Its result is a `List` preserving iteration
order; the empty result is `[]`.

8.9a.2 `{for ... => e}` is a **set comprehension**: `e` is evaluated for every
iteration that passes pattern matching and guards, and the result is the `Set`
of those values (duplicates collapse); the empty result is `{/}`.

8.9a.3 `{for ... => k: v}` is a **map (dictionary) comprehension**: for each
accepted iteration, `k` and `v` are evaluated in iteration order and `k -> v` is
inserted into the resulting `Map`. For duplicate keys the **later** entry in
iteration order wins. The empty result is `{}`.

8.9a.4 A comprehension header is the same as a `for` expression: pattern
destructuring, `if` guards, multiple `in` clauses (zip) and custom iterators are
supported; accumulator clauses (`acc = ...`) are **not**. Multiple `in` clauses
still zip; use nested comprehensions for a cartesian product.

8.9a.5 A comprehension introduces its own scope: loop variables do not leak,
outer variables are readable but MUST NOT be rebound inside the comprehension.
A comprehension is an expression, not a statement block.

8.9a.6 List comprehensions follow the map form of `for` (they MAY run in
parallel and preserve order); set/map comprehensions are evaluated as
accumulator forms and MUST run serially (12.5.5.4), so deduplication and
last-key-wins are deterministic.

## 8.9b break and continue

8.9b.1 `break` and `continue` MAY appear in the body of a `for` and act on the
**innermost** enclosing `for`:

- `break` ends the loop; the results produced so far are the final result;
- `continue` skips the current round; that round produces no result.

```vela
for x in [1..10] => if x > 3 then break else x * 2      # [2, 4, 6]
for x in [1..6] => if x % 2 == 0 then continue else x    # [1, 3, 5]
for x in [1..10], acc = 0 => if x > 4 then break else acc + x   # 10
```

8.9b.2 They are **expressions of type `Nil`** with control-flow semantics to the
nearest `for`: they may appear in any expression position (binding right-hand
side, call argument, container element, operator operand). Evaluation immediately
performs the `break`/`continue` transfer, so later parts of the same enclosing
expression are not evaluated.

8.9b.3 A jump discards the intermediate values computed so far in the current round
(the bindings earlier in the block). The result of the loop collects only rounds
that ran to completion.

8.9b.4 Appearing outside a `for` is a runtime diagnostic:

```
RuntimeError: `break` outside a for
```

## 8.9c Global Barrier `syncwall`

8.9c.1 `syncwall` is an expression evaluating to `nil`. When evaluated, the
current execution body enters a global barrier: every other body (navis) launched
before it must finish or also reach a `syncwall`; all submitted ordered/parallel
IO and blocking external tasks must complete before code after the barrier runs.

8.9c.2 While waiting, the current nauta may execute queued bodies (so a single
thread cannot deadlock on its own queue). Bodies reaching `syncwall` together
are released by the waiting count.

## 8.10 Pipes

8.10.1 `x |> f` is equivalent to `f(x)`.

8.10.2 `x |> f(a, b)` is equivalent to `f(x, a, b)`: `x` becomes the **first**
argument.

8.10.3 Pipe associates to the left: `x |> f |> g` is equivalent to `g(f(x))`.

8.10.4 A pipe MUST NOT span lines (6.6.1).

8.10.5 `?>` is the error-propagating pipe (a bind). For `x ?> f(a)`:

- when `x` is `Ok(v)`, call `f(v, a)` with `v` as the first argument;
- when `x` is `Err(e)`, the whole `?>` chain results in `Err(e)` and `f` is not
  called;
- otherwise `f(x, a)` is called with the ordinary value.

The right-hand call's result is the result of the step and is **not** unwrapped.
`?>` associates to the left, so `foo(42) ?> bar ?> xzy("hi")` binds twice and
its result is a `Result`. When every step returns `Result`, its semantics are
equivalent to `xzy(bar(foo(42)?)?, "hi")`; the inner `?` denotes bind
unwrapping/short-circuiting, not a postfix `?`.

8.10.6 A `?>` chain may end with one `?`, which applies to the **whole chain**:
`foo(42) ?> bar ?> xzy("hi")?` is equivalent to
`(foo(42) ?> bar ?> xzy("hi"))?`. It evaluates to the success value, or returns
from the current function when the chain result is `Err`. Intermediate steps
must not carry their own `?`; `?>` already propagates and short-circuits between
them.

8.10.7 After a plain `|>`, `?` is the ordinary postfix try and applies to the
pipe call of that step: `x |> f? |> g` is `g(f(x)?)`, `x |> f |> g?` is
`g(f(x))?`, and `x? |> f |> g` is `g(f(x?))`. Hence `x |> f(a)?` is equivalent
to `(x |> f(a))?` and is valid. Note that `x |> f |> g?` applies `?` only to
the final step: the `Err` from `f(x)` is passed as an ordinary argument to `g`
and does not terminate the chain early. Chained error propagation MUST use
`?>` (8.10.5, 8.10.6).

## 8.11 Calls

8.11.1 Arguments MUST be evaluated left to right. The evaluation order of the
callee is **not** specified.

> Why only arguments: an argument may perform I/O
> (`f(print("a"), print("b"))`), and the order of those two `print`s is
> observable. The callee is usually just a name, so its evaluation order is not
> observable; this implementation's bytecode engine evaluates the callee after the
> arguments to suit a stack machine's calling convention, which is legal because
> 8.11.1 does not require otherwise.

8.11.2 The callee MUST be a function value (`Fn`, `Builtin`, or something that
forces to one). Otherwise it is a runtime diagnostic:

```
RuntimeError: not callable: 42
```

8.11.3 Calls bind arguments using the parameter rules: default parameters, keyword
arguments, `*rest` and `...kw` are supported. Too few, too many or unknown keyword
arguments are diagnostics. Direct calls to known functions report
`TypeError: call to f: expected ... arguments, got ...` during type checking; only
dynamic calls through a function value reach the runtime
`RuntimeError: expected ... arguments, got ...`.

8.11.4 Calls MUST be tail-call optimised: when a call's result is returned directly
as the current function's value, the implementation SHOULD reuse the current frame.
Deep recursion SHOULD NOT fail from stack exhaustion.

8.11.5 The arguments of a built-in function (Chapter 16) MAY be forced before the
call (see 14.3.2), because built-ins read value contents.

## 8.12 Blocks

8.12.1 The bindings of a block are executed in written order.

8.12.2 The value of a block is the value of the tail expression; with no tail
expression it is `Nil`.

8.12.3 The names bound inside a block are in scope for the rest of the block,
including the tail expression.

8.12.4 A block MUST establish a new environment level at evaluation time; an inner
binding of the same name MAY shadow an outer one.

## 8.13 Error Propagation

8.13.1 When evaluation aborts (⊥), the whole program MUST terminate with a
non-zero exit status (1.3.2).

8.13.2 An abort MUST NOT be caught by user code. This language has no exceptions
(0.3).

8.13.3 A join (`*`) does **not** handle `Err` automatically: it only waits (9.3.3),
and whether an error aborts is decided by `match`.

## 8.14 Contracts

8.14.1 At the beginning of a function body there MAY be zero or more
`requires expr` clauses and at most one `ensures expr` clause. They sit at the
same indentation level as the body and must precede every executable binding or
expression; `requires` / `ensures` anywhere else is a syntax error.

8.14.2 `requires expr` is a precondition, evaluated in source order before
entering the body; the condition MUST be `Bool`. If any precondition is false,
the body does not run and the program terminates with `ContractError`.

8.14.3 `ensures expr` is a postcondition. After the body normally produces a
value `r`, `r` is bound to the fixed name `retval` and the condition is evaluated;
if true the function returns `r`, and if false the program terminates with
`ContractError`. `retval` is not a user-declared parameter; it is not in scope in
`requires` or in the body, and callers do not supply it.

8.14.4 `ContractError` is an uncatchable runtime abort like `panic`: the program
exits non-zero, and the diagnostic names the function and whether its
precondition or postcondition failed, with a source location pointing at the
failing clause and a call stack.
