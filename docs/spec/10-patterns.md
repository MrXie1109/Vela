# 10 Pattern Matching

## 10.1 What patterns are for

10.1.1 A pattern describes the shape of a value. When it matches, the variables
inside it are bound to the matching parts of that value.

10.1.2 A pattern appears in exactly three positions: the left side of a `match`
arm, a clause of `for`, and the left side of a binding. A definition's parameter
list takes plain names, not patterns (6.5).

10.1.3 In this chapter "pattern" means `pat-atom` (6.10). The or-pattern
`p1 | p2` is allowed only on the left side of a `match` arm.

## 10.2 Kinds of pattern

10.2.1 The **wildcard** `_` matches any value and binds no name.

10.2.1a Arms are tried in **source order**. `_` and variable patterns match every
value, so any arm written after them can never run. An implementation **MUST**
report that instead of silently accepting it:

```console
vela> match 1
  ...   _ => "any"
  ...   0 => "zero"
  File "<repl>", line 2
    _ => "any"
TypeError: unreachable match arm: `_` matches everything, so the 1 arm(s) after it can never run (put it last)
```

10.2.2 A **variable pattern** (a lower-case identifier) matches any value and
binds it to that name.

10.2.3 A **literal pattern** matches a value structurally equal to the literal.
It applies to `Int`, `Float`, `Str`, `Bool` and `Nil`.

10.2.4 A **constructor pattern** `Ctor(p1, …, pn)` matches a value whose tag is
that constructor, whose arity is n, and whose arguments match `pi`. `Ctor`
**MUST** be a defined variant (10.4.1).

10.2.5 A **tuple pattern** `(p1, …, pn)` matches a tuple of length n, position by
position.

10.2.6 **List patterns**:

a) `[]` matches the empty list;
b) `[p1, …, pn]` matches a list of exactly n elements;
c) `[h | rest]` matches a non-empty list; `h` matches the first element and
   `rest` matches the list of the remaining elements (10.5).

10.2.7 A **record pattern** `{ f1: p1, …, fn: pn }` matches a value that has
these fields, each matching its pattern. The field set need **not** be exactly
equal — extra fields are ignored.

## 10.3 Rules of matching

10.3.1 Matching **MUST** be deterministic: one value against one pattern has
exactly one outcome.

10.3.2 Matching **MUST NOT** evaluate anything when there is no guard. Guard
evaluation is described in 10.6.

10.3.3 When a match fails, names already bound inside the pattern **MUST NOT**
leak into the following code.

10.3.4 When a match succeeds, every variable pattern in it **MUST** be bound.

## 10.4 Constructor patterns

10.4.1 The name in a constructor pattern **MUST** be defined where it is used
(same module, or imported). An undefined name is a name diagnostic (`NameError`).

10.4.2 When the arity of a constructor pattern does not match the variant
definition, **that arm does not match** and the next arm is tried. It is **not**
an error:

a) a zero-argument variant is written `Empty`, not `Empty()`; the parenthesised
   form is a **syntax error** (see below), not a pattern that never matches;
b) a variant with arguments is written `Ctor(p, …)`; a different arity simply
   does not match.

```
SyntaxError: constructor pattern () has no sub-patterns
```

> This is the general rule for pattern matching: a shape mismatch means "no
> match", and the next arm or 8.8.3 handles it. Only an **undefined**
> constructor name is a type diagnostic (10.4.1).

10.4.3 Apart from the definition check in 10.4.1, a constructor pattern performs
no shape checking — one constructor name has one shape.

## 10.5 List patterns

10.5.1 The cons form is `[h | rest]`: one head element plus the tail. The `|`
**MUST** be the last separator in the pattern.

10.5.2 `rest` binds a **new** list holding the remaining elements. `rest`
**MAY** be `_`.

> Implementation note: the parser also accepts `[p1, …, pn | rest]`, but the
> matcher currently honours only the first element and the tail; the extra head
> names are reported as undefined at run time. Until that is fixed, write the
> single-head form.

10.5.3 Positional list matching is exact: `[a, b]` matches lists of length
exactly 2 and nothing else.

## 10.6 Guards

10.6.1 A `match` arm **MAY** carry a guard: `pattern if cond => body`.

10.6.2 The guard is evaluated **after** the pattern has matched.

10.6.3 A guard **MUST** evaluate to `Bool`.

10.6.4 When the guard is false, the arm is skipped and the next arm is tried.

10.6.5 Guard evaluation **MAY** have side effects (through `print`, for
example). Guards are then evaluated in arm order.

> The arm arrow is `=>`, never `->` (6.8.9). `if` before the arrow is the
> guard; `if` inside a `for` clause is a filter (6.8.6). It is the same keyword
> with the same meaning in both positions.

## 10.7 Or-patterns

10.7.1 On the left of a `match` arm, `p1 | p2` means "either alternative may
match".

10.7.2 An or-pattern **MUST** expand into several arms that share one guard and
one body (6.8.4).

10.7.3 The names bound by the alternatives **SHOULD** be the same set. The
current implementation does not enforce equal sets, but referencing a name bound
only by some alternatives is normally reported by the static checker as
`NameError: undefined name`; only names missed by static analysis reach the
runtime diagnostic.

## 10.8 Patterns on the left of a binding

10.8.1 The left side of `pattern = e` **MUST** be a single pattern atom (6.10)
and **MUST NOT** contain `|`:

```
SyntaxError: or-pattern (p1 | p2) is only allowed on the left of a match arm
```

10.8.2 When the left side is not a plain variable, a failed match **MUST** be a
run-time diagnostic:

```
RuntimeError: pattern did not match: [1, 2, 3]
```

10.8.3 A variable pattern on the left side never fails; every value binds.

## 10.9 Exhaustiveness

10.9.1 An implementation **SHOULD** check that a `match` covers every possible
shape. The current implementation does not.

10.9.2 An uncovered shape is caught at run time by 8.8.3.

10.9.3 An implementation **MUST NOT** reject a program that is in fact
exhaustive on the grounds that it "might not be".
