# 3 Terms and Definitions

The following terms have the meanings given here whenever they appear in this
document.

## 3.1 Value

3.1.1 A **value** is an entity produced and passed around during execution. Values
are **immutable**: once produced their contents never change. An operation that
looks like a modification (for example `with`) really produces a new value.

3.1.2 The kind of a value is distinguished by its **tag**, see 7.2.

## 3.2 Expression

3.2.1 An **expression** is a syntactic construct that evaluates to a value.

3.2.2 **Every** executable construct in this language is an expression, including
`if`, `match`, `for` and blocks. There is no "statement" category. `yield`,
`break`, `continue` and `syncwall` are expressions evaluating to `nil` (their
control-flow/scheduling semantics still apply).

## 3.3 Binding

3.3.1 A **binding** associates the result of an expression with a name. Its form
is `pattern = expression`.

3.3.2 A **launch binding** is a binding written with `=`. Its expression MUST NOT
be fully evaluated before the binding completes — the result of the binding is
"there will be a value", not the value itself. See 9.2.

3.3.3 A **join** is the prefix `*` applied to an expression. It MUST wait until
the expression has produced a value. See 9.3.

3.3.4 A **join point** is the position of a join, or any construct that needs to
use a value immediately.

## 3.4 Pending Value

3.4.1 A **pending value** is a value that exists but whose contents are not yet
determined. It is one of the value tags (see 7.7).

3.4.2 **Forcing** a pending value means obtaining its contents. Forcing MAY block
the current thread of execution.

## 3.5 Pattern

3.5.1 A **pattern** describes the shape of a value. It appears on the left of a
binding, on the left of a `match` arm, and in a `for` clause.

3.5.2 **Matching** means deciding whether a value fits a pattern, and, if it does,
binding the names in the pattern to the parts of the value.

## 3.6 Type

3.6.1 A **type** is an abstract description of a set of values, used to rule out
some errors before the program runs.

3.6.2 An **annotation** is a type expression written in source code.

3.6.3 **Inference** is the act of determining the type of an expression from its
context. Inference does not change the meaning of a program; it only affects how
strictly the program is checked.

## 3.7 Scope and Closure

3.7.1 An **environment** is a mapping from names to values.

3.7.2 A **scope** is the region of source text in which a name is visible.

3.7.3 A **closure** is a function value that carries the environment of its
definition site.

## 3.8 Execution Unit

3.8.1 An **execution unit** is a piece of code that can be evaluated on its own. A
launch binding, one shard of a `for`, and one function call can each correspond to
an execution unit.

3.8.2 A **frame** is the record of state while an execution unit evaluates. It
holds at least a code position and an environment.

## 3.9 Sharding

3.9.1 **Sharding** means cutting the element sequence of a `for` into several
segments and evaluating the segments independently.

3.9.2 Sharding MUST NOT change the value or the order of the result, see 13.4.3.

## 3.10 Diagnostics

3.10.1 A **diagnostic** is the text an implementation writes to report an error to
the user.

3.10.2 There are four kinds of diagnostic: **syntax diagnostics** (lexical or
grammar errors), **type diagnostics** (inconsistencies found by static checking),
**runtime diagnostics** (aborts that happen during evaluation), and **contract
diagnostics** (a `requires` / `ensures` condition is false).
