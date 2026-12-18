# 0 Foreword

## 0.1 Status of this Document

Vela is a functional programming language aimed at the case where "it reads like a
script and runs like a parallel program". This document describes the **observable
behaviour** of the language: for a given program, the output, exit status and
diagnostics of a conforming implementation MUST match this document. Which data
structures it uses internally, whether it compiles, and how it schedules work are
outside the scope of this document.

The clauses are **normative**; the examples are **informative**.

## 0.2 Two Design Decisions

These two decisions drive every clause that follows, so they come first.

### 0.2.1 Implicit Parallelism, Not Explicit Parallelism

A language cannot make parallelism the default while asking users to write
parallel directives. Vela has **no** parallelism annotation of any kind: no `par`,
no `async`, no thread-pool parameter. The user writes `a = f(x)` and `b = g(y)`;
the implementation decides for itself whether the two can run at the same time.

Consequently every clause about parallelism in this document is **permissive**: an
implementation MAY run things in parallel and MAY run them sequentially, as long
as the observable result is the same. Chapter 13 specifies *when parallelism does
not change the result*, not *that parallelism is required*.

### 0.2.2 Order Is Expressed by the Prefix `*`

Parallelism forces a question: where does order come from?

Vela gives exactly one answer: the prefix `*`. It is the only construct in the
language that means "wait here". Two computations without a `*` between them have
no ordering relation, and the implementation MAY arrange them freely.

`*` only **waits**; it does not unwrap. Handling `Ok`/`Err` is the job of `match`
(9.3.3).

This decision runs through Chapter 9 (bindings), Chapter 13 (parallelism) and
Chapter 14 (I/O).

## 0.3 What Is Not Here

Stated up front so nobody has to look for it:

- No exceptions. Errors are return values (8.3b).
- No mutable variables. Every value is immutable (8.2).
- No `null`. `Nil` is a value, not "the absence of a value" (7.2).
- No inheritance, no generics, no typeclasses.
- No macros.
- No explicit threads, locks or channels.

## 0.4 Version

This document corresponds to implementation version `0.2.0`. Chapter numbers do not
change with the version; new clauses take new numbers and never reuse an old one.
