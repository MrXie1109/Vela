# 7 Type System

## 7.1 The Role of Types

7.1.1 In this language a type is a **tool for static checking**, not a run-time
tag. Run-time values do carry tags (7.2), but that is for dispatch, not for
checking.

7.1.2 Type checking MUST complete before evaluation. When a type error exists,
evaluation MUST NOT start.

7.1.3 The checker MAY let through cases it cannot decide (see 7.6). The parts it
lets through dispatch on tags at run time, and a mismatch becomes a runtime
diagnostic.

## 7.2 Kinds of Value

7.2.1 An implementation MUST distinguish the following value tags:

| Tag | Type name | Meaning |
|---|---|---|
| Int | `Int` | signed integer, arbitrary precision |
| Float | `Float` | IEEE 754 binary64 |
| Bool | `Bool` | |
| Str | `Str` | UTF-8 text |
| Bytes | `Bytes` | immutable byte sequence |
| Nil | `Nil` | the one empty value (literal `nil`) |
| List | `List(T)` | ordered, variable length |
| Tuple | `(T1, T2, …)` | fixed length, positional access |
| Record | `( x: T, … )` | named fields |
| Range | `Range` | lazy integer interval |
| Adt | **constructor name** (`Ok` / `Circle` / `Empty`) | tagged union |
| Map | `Map(K, V)` | key-value pairs |
| Set | `Set(T)` | unique elements (unordered, persistent HAMT) |
| Fn | function | closure |
| Builtin | built-in function | standard library |
| Pending | — | pending value, see 7.7 |

The implementation MAY represent integers outside 64 bits with a separate
internal tag; the type of such a value is still `Int` (8.3.6a).

7.2.2 Every integer in the range −2⁶³ to 2⁶³−1 MUST be represented exactly.
Arithmetic that leaves that range does not wrap and is not an error: it continues
in arbitrary precision (8.3.6).

7.2.3 `Float` MUST follow IEEE 754 binary64. `NaN` compares false against `NaN`;
any arithmetic involving `NaN` produces `NaN`.

7.2.4 The content of a `Str` is a byte sequence. `length` on a `Str` returns the
number of **characters** (UTF-8 code points), not the number of bytes.

7.2.5 `nil` is the unique value of type `Nil`, not "missing"; `Nil` is a type value (`type(Nil) == Type`). There are no uninitialized bindings.

7.2.6 `List`, `Tuple`, `Record`, `Map` and `Set` are immutable (see 3.1.1).

7.2.7 **Pending** is the tag of a pending value, see 7.7. It is not a type that
user code can construct.

## 7.3 Numbers and the Subtype Relation

7.3.1 `Int` is a **subtype** of `Float`: a position that expects `Float` MUST
accept `Int`. The annotation does not coerce — no conversion is inserted, and the
value keeps its own tag. Promotion happens inside arithmetic (7.3.3), not at the
annotation:

```console
vela> f(x: Float) -> Float = x
f = fn(Float) -> Float
vela> f(1)
= 1
vela> type(f(1))
= Int
```

7.3.2 The reverse does **not** hold: a position that expects `Int` MUST NOT accept
`Float`.

```console
vela> g(x: Int) -> Int = x
g = fn(Int) -> Int
vela> g(1.5)
  File "<repl>", line 2
    g(1.5)
TypeError: call to g: argument 1 expects Int, got Float
```

7.3.3 When the two sides of an arithmetic operator differ, `Int` is promoted to
`Float` and the result is `Float`.

7.3.4 The checker MUST treat `Int` and `Float` as one numeric subset and MUST NOT
reject the conversion of 7.3.1 on the grounds that "`Int` is not `Float`".

## 7.4 Type Parameters of Containers

7.4.1 In `List(T)`, `T` is the element type. The element type of the empty list
`[]` is undetermined.

7.4.2 A position that expects `List(T)` MUST reject an argument whose element type
is incompatible.

7.4.3 Nested containers MUST be compared layer by layer: `List(List(Int))` and
`List(List(Str))` are incompatible.

7.4.4 A `Tuple` type MUST be compared by length and position by position.

7.4.5 A `Record` type MUST be compared field by field by name. A different number
of fields, or the same name with a different type, is incompatible.

7.4.5a A named `Record` type declared by `type T = ( … )` is distinguished by its
name: two named record types are never the same type, even with isomorphic
fields (same-named types in different modules are unrelated). Anonymous record
types written inline as `( … )` remain structural per 7.4.5.

7.4.5b An anonymous record value MAY be converted to a named record type at a
position expecting that name (parameter, return, annotated top-level constant);
a named record value MUST NOT be implicitly converted to another named type. At
runtime a named record value carries a tag derived from the type name and its
module.

7.4.6 `Map(K, V)` MUST be compared on both the key and the value side. `Set(T)` MUST be compared as a key set, independent of order; an empty Set (written `{/}`) is not equal to an empty Map (`{}`).


7.4.7 A function type is written `Fn(T1, T2, …) -> R`; omitting the return type
means `R = Any`, and `Fn(...)` alone also returns `Any`. `Fn(Int)` is a
one-parameter function; `Fn(Int) -> Int` takes `Int` and returns `Int`. The four forms `Fn`, `Fn(...)`, `Fn -> ...`, and `Fn(...) -> ...` are each
a single type-value expression; in value position they evaluate to a Type value
(`type(Fn(Int) -> Str) == Type`) and `Fn(...)` is not parsed as a call first.

7.4.8 Omitting the parameter list (`Fn` or `Fn -> R`) means any number of
positional and keyword arguments, all of type `Any`; an omitted return type is
`Any`. `Fn()` is explicitly zero positional parameters, not arbitrary arity.

## 7.5 Where Annotations May Appear

7.5.1 A type annotation MAY be written in these positions:

a) function parameter: `f(a: Int) = …`;
b) function return: `f(a: Int) -> Str = …`;
c) constant definition: `x: Int = …`;
d) block variable binding: `a: Int = 5`.

7.5.2 A block variable may carry a type annotation. A later unannotated rebind
`a = v` MUST have `v` accepted by the current annotated type, otherwise it is a
type diagnostic; to change the type explicitly write `a: Str = "str"` again.
An unannotated `a = 5` is equivalent to `a: Any = 5`: later rebinds such as
`a = "str"` do not report a type error (reads still use the inferred value type).

7.5.3 Without an annotation the type is determined by inference; a type that
cannot be inferred falls under 7.6.

## 7.6 How Far Checking Goes

7.6.1 This section gives the **lower bound** of checking: the following MUST be
rejected.

a) at a call, an argument type incompatible with the parameter annotation
   (including container elements, record fields and the type arguments of a named
   type);
b) a function body whose actual return type is incompatible with the return
   annotation (except a `Nil` return annotation: the function always returns
   `Nil` and discards the tail value, see 12.3.6);
c) the arms of a `match` whose types differ and cannot form a union (different branches form a union, 7.9; type difference alone is not rejected);
d) the two branches of an `if` whose types differ and cannot form a union;
e) a reference to an undefined name;
f) use of a record field that does not exist;
g) an undefined constructor name, or the wrong number of arguments for one;
h) two definitions with the same name and signature;
i) a type parameter of a definition that no parameter determines (7.10.3);
j) a type parameter that cannot be inferred at a call site (7.10.4);
k) within one call or one annotation check, the same type variable `'T` must not
   be inferred as two different types: `Fn('T, 'T) -> 'T` must reject
   `(Int, Str) -> Int`, and a generic `f(x: 'T, y: 'T)` must reject
   `f(1, "s")`. A type variable must not degrade to `Any` on an inference
   conflict; only an explicit `Any` disables checking.

7.6.2 An implementation MAY let the following through (this is not a defect):

a) `Fn` / `Fn -> T` with an omitted parameter list only requires a function
   value; any parameters are accepted, while the return type is still compared;
b) the type arguments of a named type are compared only when both sides spell them
   out: `Result(Int)` against `Result(Str)` MUST be rejected, while a bare
   `Result` against `Result(Int)` compares names only. A type whose structure is
   incomplete (`Err("x")` infers `Result(Any)`) is accepted in argument position
   without further comparison;
c) a union type (`A | B`) maps as a whole to undetermined; branches are not
   compared one by one;
d) a lambda's parameter types are not propagated inwards, so inside its body its
   parameters have undetermined type;
e) an unannotated function has parameters of undetermined type, and an argument at
   a call site is not fed back;
f) a list whose element type is undetermined (for example `[1, "a"]`) is not
   checked on later use;
g) when a named type is expected and the argument is a non-constructor value, no
   shape comparison is made;
h) when a type parameter name appears in a type declaration (`'T` in
   `type Result('T)`), it is treated as undetermined everywhere inside that
   declaration and takes no part in comparison;
i) a position annotated `Any` is not type-checked.

7.6.3 An implementation MUST NOT reject a legal program from 7.6.2 in order to be
"stricter". A false positive is a defect; a false negative is not.

## 7.7 Pending Values

7.7.1 A value MAY be in the pending state (tag `Pending`); its content is not yet
determined.

7.7.2 A pending value MAY appear wherever any value may appear.

7.7.3 Any operation that needs to read the content of a value MUST force it first
(see 14.3.2).

7.7.4 A pending value MUST NOT be constructed or recognised by user code. It is an
implementation mechanism.

## 7.8 Order of Type Checking

7.8.1 Checking MUST proceed in dependency order: a definition is checked after the
definitions it refers to.

7.8.2 Once determined, a definition's signature is frozen and is not re-inferred at
call sites.

7.8.3 Therefore forward references MAY be supported (the implementation collects
all signatures first), but type information is not fed back across functions
(7.6.2e).

## 7.9 Union Types

7.9.1 The type of a value MAY be the union of several types: `Int | Str`.

7.9.2 A union appears in:

- type annotations (parameters, returns, inside type definitions): `f(x: Int | Str)`
- the two branches of an `if` when their types differ (6.8.5, 8.7.3)

7.9.3 Building a union MUST converge:

- identical types merge: `Int | Int` ⇒ `Int`
- flattening: `(Int | Str) | Int` ⇒ `Int | Str`
- if any branch is `Any`, the whole is `Any`

7.9.4 Checking rules:

- when the expected type is a union, **any one** branch matching is enough
- when the argument is a union, **every** branch must be accepted by the parameter

7.9.5 Type-test narrowing: in `if type(x) == T then A else B`, where `T` is a
type name from 7.9.6 (or the corresponding type-name string), the type of `x` in
the true branch is the intersection of its previous type with `T`, and the false
branch drops the arm corresponding to `T`; `type(x) != T` swaps the two branches.
The comparison may also be written reversed as `T == type(x)`. The true branches
of `&&`, the false branches of `||`, and `!` combine narrowing logically. When
an `if` guard on a `match` arm or `for` clause is true, narrowing applies from
after the guard onward as for a true branch.

7.9.6 Type names usable as narrowing targets are `Int`, `Float`, `Str`, `Bool`,
`Bytes`, `List`, `Map`, `Set`, `Tuple`, `Record`, `Range`, and `Fn`. From `Any`,
`List` / `Map` / `Set` yield a container whose element types are unknown, while
`Tuple` / `Record` / `Range` / `Fn` stay `Any`. Narrowing affects only the static
type of that name in the current branch scope; it does not change the runtime
value, other names, or types outside the branch.

```console
vela> a = { "x": 1, "y": 2 }
a = {"y": 2, "x": 1}
vela> b = { "y": 2, "x": 1 }
b = {"y": 2, "x": 1}
vela> a == b
= true
vela> a
= {"y": 2, "x": 1}
vela> b
= {"y": 2, "x": 1}
```

## 7.10 Generic Type Parameters

7.10.1 `'T` in a type annotation is a type variable; equal names within one
function/type signature denote the same type.
7.10.2 A type declaration such as `type Result('T) = Ok('T) | Err(Str)` MUST spell
the parameter as a quoted `'T` in both the header and the body; bare `T` is a
syntax error.
7.10.3 Every type variable of a function signature MUST occur in at least one
parameter annotation; one that occurs only in the return type is a diagnostic.
7.10.4 Failure to infer/unify a type variable from the arguments at a call site is
a type diagnostic.
7.10.5 Within one call or annotation check, repeated occurrences of one type
variable MUST denote the same concrete type; a conflict MUST NOT degrade to `Any`
(see 7.6.1k).
7.10.6 A `'T` declared in a function signature MAY appear in value position in
that function's body, contract conditions (`requires` / `ensures`) and default
expressions. Evaluating it yields a Type value: the concrete type inferred for
`'T` on this call. It is not a bindable variable name.
7.10.7 Runtime type arguments are inferred from actual arguments and parameter
annotations: a bare `'T` takes the argument's runtime type; `List('T)` /
`Set('T)` use an element; `Map('K, 'V)` use a key/value pair; tuple and record
types use their elements/fields; `Result('T)` uses the `Ok` payload. When a
variable cannot be inferred (an empty container, a payload that does not carry
it, a variable only in the return annotation, etc.), its value is `Any`. Runtime
inference does not replace static checking: 7.10.3–7.10.5 still apply.

## 7.11 Map Order and Hashing

7.11.1 A `Map` gives no ordering guarantee for traversal; code that needs an order
MUST sort explicitly.
7.11.2 Keys are hashed structurally; supported kinds include `Int`, `Str`, `Bool`,
`Bytes`, `Tuple`, `List`, `Range`, `ADT`, `Record`, `Set` and other immutable
structural values.
7.11.3 JSON object keys have no semantics: `json.stringify` sorts Map keys, while
Record fields keep their declared/record order.
7.11.4 The older implementation hashed only `Int` / `Str` / `Bool`; the current
implementation also handles the structural values in 7.11.2.
