# 9 Declarations and Bindings

## 9.1 Three Ways to Introduce a Name

9.1.1 This language introduces names through exactly three constructs:

a) **top-level definitions**: `f(a: Int) -> Int = …`, see 9.4;
b) **bindings**: `name = expression` inside a block, see 9.2; a join is the prefix
   `*`, see 9.3;
c) **pattern bindings**: patterns in `match` arms, `for` clauses and parameter
   lists, see Chapter 10.

9.1.2 There is no `let`, `var`, `const` or `def`. The three constructs above are
the only ways a name comes into being.

## 9.2 Launch Binding `=`

9.2.1 `x = e` is a **launch binding**. Its meaning is: start evaluating `e`, hand
"what the result will be" to `x`, and continue with the next statement
**immediately**.

9.2.2 A launch binding MUST NOT block until `e` has finished evaluating (unless the
implementation happens to have finished at that point already).

9.2.3 When `x` is used later, the read MUST obtain the real result of `e` (forcing
per 14.3.2).

9.2.4 A launch binding MAY evaluate `e` on a thread other than the current
execution unit.

9.2.5 Two adjacent launch bindings whose right-hand sides do not depend on each
other MAY be evaluated at the same time:

```vela
a = slow(1)      # starts
b = slow(2)      # starts too, does not wait for a
c = a + b        # waits for both here
```

## 9.3 Join `*`

9.3.1 The prefix `*` is **join**: it makes sure the operand has finished evaluating
and hands over its value (8.5a).

9.3.2 A join MUST block until the result is available. It is the **only**
synchronisation point in the language.

9.3.3 `*` neither changes the value nor unwraps it. What comes out is what the
operand produced:

```vela
import std.fs

r = *fs.read_file("a.txt")     # r is Ok(Str) or Err(Str), not the Str inside
n = *slow()                    # n is the value slow() returns
```

9.3.4 To take the value out of `Ok`, or to handle `Err`, use `match`:

```vela
import std.fs

match *fs.read_file("a.txt")
  Ok(text) => print(text)
  Err(e)   => print("cannot read: " + e)
```

> This is a semantic change from earlier versions: `x <- e` used to unwrap `Ok`
> and abort on `Err`; now `*` only waits, and both unwrapping and error handling
> belong to `match`. The reason is that **one operator does one thing** — "wait"
> and "unwrap and abort on error" are two things, and fusing them removes any way
> to wait without unwrapping.

9.3.5 `_ = *e` means "drop the value but still wait". The waiting MUST NOT be lost
just because the value is dropped.

9.3.6 `_ = e` means "launch but drop the value". It does **not** wait.

9.3.7 On a value that is already computed, a join is a no-op (8.5a.2), so `*` is
always a safe way to say "I need it here".

## 9.4 Top-Level Definitions

9.4.1 A top-level definition is visible by name in the global environment of the
current module.

9.4.2 Definitions MAY refer to each other, including forward references (7.8.3).

9.4.3 Two definitions MUST NOT share a name and signature (7.6.1h).

9.4.4 Evaluating a definition MAY be deferred until first use (lazy), but its
meaning MUST be equivalent to evaluating it at module load time.

## 9.5 Scope

9.5.1 A name is visible for the remainder of the block it is bound in.

9.5.2 An inner block MAY shadow an outer name.

9.5.3 Lookup order: current environment → enclosing environment → global
environment → built-ins.

9.5.4 A name that cannot be found is a diagnostic:

```
TypeError: undefined name: nope (did you mean `type`?)
```

The "did you mean" hint is optional and appears only when a similarly spelled name
exists.

## 9.6 Dependencies

9.6.1 The **dependency set** of a binding `x = e` is the set of names of other
bindings in the same block that are read while evaluating `e`.

9.6.2 The dependency set **determines** the parallel opportunities: two bindings in
one block that are not in each other's dependency set MAY be evaluated in parallel.

9.6.3 An implementation SHOULD be able to report dependency sets (through
`--explain`, see 12.6.2a). That is the precondition for implicit parallelism being
testable.

9.6.4 The dependency set does **not** include function parameters, names from
enclosing scopes, global function names or built-in names. It only draws edges
between bindings of the same block.

## 9.7 Closures

9.7.1 A function value captures the environment of its **definition site**.

9.7.2 What is captured is the environment chain itself, so if a captured binding is
a launch binding, the closure forces it when called (9.2.3).

9.7.3 Values are immutable (8.2.1), so capture cannot create aliasing problems.
