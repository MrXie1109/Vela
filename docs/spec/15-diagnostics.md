# 15 Diagnostics

## 15.1 Five kinds of diagnostic

15.1.1 An implementation **MUST** sort diagnostics into five kinds, each with
its own exception name:

| Name | Produced by | Meaning |
|---|---|---|
| `SyntaxError` | lexer, parser | a token or a structure is not valid |
| `TypeError` | static checks | types do not agree |
| `NameError` | static checks | an undefined name |
| `RuntimeError` | evaluation | evaluation cannot continue |
| `ContractError` | evaluation (contracts) | a `requires` / `ensures` condition is false |

The first four names are the same as Python's, and so is the meaning — they
separate "wrong before it started" from "wrong while running", and that is where
users' intuition for them comes from. `ContractError` is Vela's own contract
abort: like `RuntimeError` it is raised during evaluation with a call stack, but
it classifies contract violations separately so readers can tell a failed
precondition from a failed postcondition (8.14).

15.1.2 The **common requirement** for all five: when a position is known the
line number **MUST** be given; when the source is readable the offending line
**SHOULD** be shown.

## 15.2 Output format

15.2.1 A run-time diagnostic **MUST** take the shape of a Python traceback:

```
Traceback (most recent call last):
  File "<file>", line <N>, in <function>
    <source line>
  File "<file>", line <N>, in <function>
    <source line>
RuntimeError: <message>
```

Frames are ordered **from outermost to innermost**, matching Python's
`most recent call last`. The outermost frame of a batch run is the module body
and is named `<module>`; an anonymous function is named `<lambda>`.

A one-frame run looks like this, verbatim:

```console
vela> 1 + nil
Traceback (most recent call last):
  File "<repl>", line 1, in <module>
    1 + nil
RuntimeError: operator + expected a number, got Int and Nil
```

15.2.2 Syntax errors, name errors and type errors happen before evaluation and
have no call stack:

```
  File "<file>", line <N>
    <source line>
TypeError / NameError: <message>
```

For example:

```console
vela> a = zzz + 1
  File "<repl>", line 1
    a = zzz + 1
NameError: undefined name: zzz
```

15.2.3 A diagnostic without a position (a file that cannot be opened, for
example) gives only the exception name and the message:

```
RuntimeError: cannot load module './nope': file not found (base dir m)
```

15.2.4 A diagnostic **MUST** be written to standard error (1.3.3).

15.2.5 The message **MUST** be in English. That keeps it uniform with toolchain
errors.

> Comments inside the implementation may be in any language; user-facing
> messages are not.

15.2.6 An implementation **MAY** omit the column number. When there is no
column, it **MUST NOT** draw a caret line — a row of `^` that covers the whole
line says exactly what the `File ..., line N` line above already said, and costs
a line. Python draws the same distinction: `~^^~` only when a column is known,
the bare source line otherwise.

15.2.7 The line recorded for a frame is where that frame **stopped** (the call
it was making), not the line the function was defined on.

15.2.8 When a standard library function fails in the Vela source layer, the
position **SHOULD** point at the line inside `lib/std/` that failed, not at the
user's call site. Host C++ builtins (for example `core.sort_by`) and pure
`extern` functions have no `lib/std` frame and are reported at the call site. The
user wants to know who broke, not who touched it:

```
Traceback (most recent call last):
  File "demo.vela", line 3, in main
    print(json.stringify({1: 2}))
  File "lib/std/json.vela", line 372, in jemit_object
  ...
  File "lib/std/json.vela", line 342, in jdiag
    jdiag(msg) = panic(msg)
RuntimeError: stringify: object key must be Str, got 1
```

15.2.9 Code objects that the compiler synthesises for "blocks with bindings" and
for `for` bodies have no name and no parameters; they **MUST NOT** appear in a
call stack — they are not functions the user wrote.

## 15.3 Positions

15.3.1 Line numbers start at 1.

15.3.2 Column numbers **MAY** be omitted. When they are omitted no caret is
drawn (15.2.6).

15.3.3 A position **MUST** point at the line that **reports** the error, not at
a related definition.

15.3.4 When a diagnostic refers to another place, it **SHOULD** mention that
place's line number in the message:

```
TypeError: duplicate definition: f (first defined on line 1)
```

## 15.4 Colour

15.4.1 An implementation **MAY** colour diagnostics.

15.4.2 Colour **MUST NOT** be enabled when standard error is not a terminal —
otherwise logs fill up with escape sequences.

15.4.3 An implementation **SHOULD** honour the `NO_COLOR` environment variable:
when it is present, no colour **MUST** be emitted.

15.4.4 An implementation **MAY** offer a way to force colour, for checking a
palette.

> Implementation note: diagnostics currently follow "stderr is a terminal and
> `NO_COLOR` is unset"; there is no separate force switch for them. The
> interactive line editor honours `VELA_FORCE_COLOR`.

## 15.5 Exit codes

15.5.1 A program that ends normally **MUST** exit with code 0.

15.5.2 Any abort caused by a diagnostic **MUST** exit with a non-zero code.

15.5.3 An implementation is **not** required to use different codes for
different kinds of failure.

## 15.6 When to abort

15.6.1 A lexical error **MUST** abort during lexing and **MUST NOT** proceed to
evaluation.

15.6.2 A syntax error **MUST** abort during parsing.

15.6.3 A type error **MUST** be reported **before** evaluation (7.1.2).

15.6.4 A run-time error **MUST** abort immediately and **MUST NOT** continue with
later bindings.

## 15.7 Stability of messages

15.7.1 The **existence** of a message is a requirement (there is a diagnostic);
its wording is a recommendation.

15.7.2 A program that depends on exact wording (a test fixture matching message
text, for example) **SHOULD** match a key fragment of it, not the whole message.

15.7.3 Changing message wording **does not** constitute an incompatibility.
