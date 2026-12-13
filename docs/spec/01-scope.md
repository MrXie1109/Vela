# 1 Scope

## 1.1 What Is Covered

This document specifies:

1.1.1 The **lexical structure** of a Vela source file (Chapter 5).

1.1.2 The **grammar** that maps a token sequence to a syntax tree (Chapter 6).

1.1.3 The meaning of type annotations, and how far a program MUST be checked
before it runs (Chapter 7).

1.1.4 The **evaluation semantics** of every expression (Chapter 8).

1.1.5 The two forms of binding and how they differ (Chapter 9).

1.1.6 Pattern matching and exhaustiveness (Chapter 10).

1.1.7 Module resolution, import and export (Chapter 11).

1.1.8 Evaluation order, the conditions under which parallelism is permitted, and
result consistency (Chapters 12 and 13).

1.1.9 The observable order and blocking behaviour of I/O operations (Chapter 14).

1.1.10 The format of diagnostics (Chapter 15).

1.1.11 The signature and semantics of every function in the standard library
(Chapter 16).

## 1.2 What Is Not Covered

1.2.1 **Implementation technique.** Whether the implementation compiles to
bytecode, which algorithm it uses for data-flow analysis, and how many threads its
pool has are free choices. This document constrains an implementation only where
observable behaviour is affected.

1.2.2 **Performance.** This document says nothing about how fast an implementation
MUST be. Chapter 13 specifies the **conditions** under which parallelism is
permitted; it does not require parallelism.

1.2.3 **Tooling.** Build procedure, the exact spelling of command-line options and
IDE integration are out of scope. The minimum command-line contract is in 1.3.

1.2.4 **Details of host interaction.** Filesystem semantics and clock resolution
are decided by the host; this document specifies only the Vela side of the
observable behaviour.

## 1.3 Minimum Requirements on an Implementation

1.3.1 An implementation MUST provide an executable program that accepts a file
path as its first argument and executes `main` in that file. An implementation MAY
also provide other entry forms such as an interactive evaluator (REPL); those extra
forms do not change the observable promises 1.3.2 and 1.3.3 make about "running a
file".

1.3.2 On success the exit status MUST be 0. When the program aborts because of an
error inside the program, the exit status MUST be non-zero.

1.3.3 The standard output of a program MUST contain only what the program itself
writes. Diagnostics MUST NOT be written to standard output; they MUST be written
to standard error.

1.3.4 An implementation MAY provide extra options (for example, dumping scheduling
statistics), but an extra option MUST NOT change the behaviour required by 1.3.2
and 1.3.3.
