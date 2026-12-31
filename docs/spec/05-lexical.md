# 5 Lexical Structure

## 5.1 Source File Encoding

5.1.1 A source file MUST be a byte sequence in UTF-8.

5.1.2 A source file MAY begin with a UTF-8 BOM (`EF BB BF`); the implementation
MUST ignore it.

5.1.3 A line break MAY be `LF` or `CR LF`. `CR LF` MUST be treated as one line
break.

5.1.4 Whether the file ends with a line break does not affect the meaning of the
program.

## 5.2 Identifiers

5.2.1 The **first character** of an identifier MUST be one of:

a) an ASCII letter, `A`–`Z` or `a`–`z`;
b) the underscore `_`;
c) a UTF-8 sequence whose first byte is ≥ `0x80` (that is, any non-ASCII
   character).

5.2.2 The **following characters** of an identifier MUST be from the first-character
set, or an ASCII digit `0`–`9`.

5.2.3 Consequently, **identifiers named in Chinese are legal**:

```vela
学生数 = 42
```

5.2.4 Identifiers SHOULD be compared after NFC normalization as defined by
Unicode. Two identifiers that differ only in normalization form SHOULD be treated
as the same. An implementation MAY normalize during lexical analysis.

> The current implementation compares identifiers **byte by byte** and does not
> apply NFC normalization. This is a deviation from 5.2.4, known and recorded in
> 5.2.5.

5.2.5 An implementation MAY skip NFC normalization; in that case two identifiers
that look alike but have different encodings are distinct names. This deviation
MUST NOT affect ASCII identifiers.

## 5.3 Keywords

5.3.1 The following 27 words are **reserved** and MUST NOT be used as identifiers.
They can start an expression, or are literals / control flow / built-in type
names; without reserving them they would be indistinguishable from ordinary
names and calls:

| Category | Reserved words |
|---|---|
| Declarations and types | `type` |
| Functions | `fn` |
| Control flow | `if` `match` `for` `while` `break` `continue` `yield` `syncwall` |
| Literals | `true` `false` `nil` |
| Built-in types | `Int` `Float` `Str` `Bool` `Bytes` `List` `Tuple` `Record` `Range` `Map` `Set` `Fn` `Type` `Any` |

5.3.2 Reserved words are mostly ASCII lower case; `Nil` and the built-in type
names above start with an upper-case letter. `nil` is the literal; `Nil` is a
type name/type value (`type(nil) == Nil`, `type(Nil) == Type`).
Built-in type names are predefined type values: they cannot be redefined as
user types, variables or functions, but as Type values they remain callable
(7.x, 16.2). Full-width look-alikes are **not** reserved words and are diagnosed
per 5.8.

5.3.3 The following words are **contextual keywords**: they are keywords only
in the listed context and remain ordinary identifiers elsewhere — usable as
variables, parameters, function names or record fields:

| Contextual keyword | Context | Meaning |
|---|---|---|
| `then` | in an `if` expression, between the condition and the true branch | starts the true branch |
| `else` | before the false branch of an `if` expression (may start a line at the same indentation) | starts the false branch; followed by `=` / `:` it is a binding named `else` |
| `in` | in a `for` clause, between the pattern and the source | separates an iteration clause |
| `with` | `( base-expression with field: value, ... )` | immutable record update |
| `as` | `import ... as alias` | import alias |
| `from` | only in the removed `acc from init` migration diagnostic | no longer legal syntax; only prints a rewrite hint |
| `requires` | at the start of an indented function body, before any binding/expression | precondition (8.14) |
| `ensures` | at the start of an indented function body, before any binding/expression | postcondition (8.14) |
| `extern` | in expression position, immediately followed by a string literal | external function value (`extern "path" ["symbol"] [slow]`, see `../ffi.md`) |
| `import` | at top level, followed by a module path (string or module name) | import declaration (9.1) |
| `export` | at top level, followed by exported names | export declaration (11.6) |
| `retval` | the condition expression of an `ensures` clause | the fixed implicit binding for the function's return value; supplied by `ensures`, never by the caller (8.14.3) |
| `this` | the first parameter name of a top-level function, annotated with a named `Record` / ADT type declared in the same file | makes the function a method or special method; `this` is the receiver parameter (8.6.3a, 8.6.3c) |
| `slow` | at the end of an `extern "path" ["symbol"]` declaration | marks the external call as possibly blocking, so the scheduler runs it on a worker thread (see `../ffi.md`) |
| `main` | a top-level definition name, when a file is run | program entry: zero-argument `main` is called after the top-level code (6.12.3) |

5.3.4 The following are not keywords either; they are separate tokens or naming
conventions:

- `_`: lexed as its own wildcard token, valid only in pattern position; it
  cannot be used as an identifier or expression (6.10, 10.1).
- `__iter__`, `__next__`, `__add__`, etc.: special method names (8.6.3c,
  8.9.2).
- A top-level zero-argument function whose name starts with `test_`: the test
  naming convention of `vela test` (18.11.6).
- `__builtins`: the implementation-internal namespace exposing standard-library
  primitives; it is not a user API.

## 5.4 Operators and Delimiters

5.4.1 The following two-character tokens are **operators**. They are recognised by
longest match first:

```
==  !=  <=  >=  ..  ->  =>  ?>  |>  &&  ||  **  <<  >>
+=  -=  *=  /=  %=  ^=  &=  |=  <-
```

5.4.2 The following single-character tokens are operators or delimiters:

```
=  <  >  +  -  *  /  %  ^  |  &  .  :  ,  (  )  [  ]  {  }  !  @  ?
```

5.4.3 Recognition order MUST be: try two characters first (5.4.1), and only if
nothing matches take one character (5.4.2). The old form `x <- e` has been
removed: it is still lexed, but parsing reports a dedicated error telling the user
to write the prefix `*` instead (see 9.3.1).

5.4.4 `@` is a reserved token that currently produces no construct. It is a syntax
error in expression position (see 6.13.1).

5.4.5 A single quote followed by an identifier forms a **type parameter** token
(6.11.5). The quote itself is not part of the name:

```
'T      'U      'Item
```

A single quote anywhere else is a lexical error:

```
SyntaxError: ' must be followed by a type parameter name
```

## 5.5 Comments

5.5.1 A comment starts with `#` and ends at the end of the line.

5.5.2 A comment produces no token (other than a possible `NEWLINE`, see 5.7).

5.5.3 There are no block comments.

## 5.6 Literals

### 5.6.1 Integer Literals

5.6.1.1 A decimal integer has the form `digit { digit }` and may have any number
of digits.

5.6.1.2 A hexadecimal integer has the form `"0x" hexdigit { hexdigit }` or
`"0X" …`.

5.6.1.3 An integer literal has arbitrary precision: a value that does not fit in
64 bits MUST be represented exactly and MUST NOT be rounded, wrapped or rejected
(see 8.3.6d). Its type is still `Int` (8.3.6a).

5.6.1.4 There are no negative literals. `-7` is the unary `-` applied to `7`.

### 5.6.2 Float Literals

5.6.2.1 A float literal has one of two forms:

a) `digit { digit } "." { digit }`, where the `.` MUST NOT be followed by another
   `.` (that would be the range operator of 5.6.2.3);
b) form a) followed by an exponent `( "e" | "E" ) [ "+" | "-" ] digit { digit }`.

5.6.2.2 A number is a `Float` only when it carries a fractional part or an
exponent. `1` is `Int`, `1.0` is `Float`, `1e3` is `Float`.

5.6.2.3 The `1..` in `[1..10]` MUST NOT be read as a float: `..` wins as the range
operator.

### 5.6.3 String Literals

5.6.3.1 A string is surrounded by a pair of `"`. A string MUST NOT span lines: a
line break in the middle is a diagnostic:

```
SyntaxError: string literal cannot span lines
```

5.6.3.2 The following escape sequences may appear inside a string:

| Form | Meaning |
|---|---|
| `\n` | line feed (U+000A) |
| `\t` | tab (U+0009) |
| `\r` | carriage return (U+000D) |
| `\0` | NUL (U+0000) |
| `\\` | backslash |
| `\"` | double quote |
| `\'` | single quote |
| `\$` | dollar sign (suppresses interpolation, 5.6.3.8) |
| `\xHH` | exactly two hex digits, one byte |
| `\u{XXXX}` | code point, 1–6 hex digits |

5.6.3.3 The code point of `\u{…}` MUST NOT exceed `U+10FFFF`; the content MUST be
all hex digits and MUST NOT be empty. Each violation has its own diagnostic:

```
SyntaxError: \u{...} allows at most 6 hex digits
SyntaxError: \u{...} code point exceeds U+10FFFF
SyntaxError: \u{} has no digits
```

5.6.3.4 An escape that is not listed (for example `\q`) is a diagnostic:

```
SyntaxError: unknown escape \q
```

5.6.3.5 A string literal has type `Str`. Its content is not interpreted beyond the
escapes above, except that plain strings still accept legacy `${expr}`
interpolation; `\$` disables dollar interpolation.

5.6.3.6 A string prefixed with `f` MAY contain interpolation: `{` expression `}`. The
whole span,
including any strings and brackets nested inside, belongs to the string literal
and is not scanned by the outer scanner — otherwise a `"` inside the fragment
would cut the outer string short:

```vela
f"hello {name}"
f"{a} + {b} = {a + b}"
f"nested { if flag then "yes" else "no" }"
```

5.6.3.7 Interpolation is expanded during **parsing**: a fragment becomes
`Str(expr)`, the literal parts stay as they are, and the pieces are joined left to
right with `+`. A fragment with a format spec becomes `format_value(expr, spec)`
instead, so `f"{x:>8}"` and `format("{:>8}", [x])` agree. Either way the expanded
expression has type `Str`.

5.6.3.8 Double the brace to write one literally: `{{` is `{`, `}}` is `}`. In a
plain (non-`f`) string braces have no special meaning by themselves, but legacy
`${expr}` interpolation is still accepted (`\$` disables it):

```vela
"costs \$5"       # content is costs $5
x = 7
"plain ${x}"       # content is plain 7
"plain {x}"        # content is plain {x}
f"literal {{x}}"   # content is literal {x}
```

5.6.3.9 Two string literals joined with `+` are folded by the parser into **one**
string literal; no runtime string concatenation is executed. Ordinary strings
accept `\xHH` (short/non-hex digits report `\\x needs exactly two hex digits`).

```vela
message = "first" + "second"   # parsed as one string literal
```

### 5.6.4 Booleans and Null

5.6.4.1 `true` and `false` are `Bool` literals.

5.6.4.2 `nil` is the only value of type `Nil`; `Nil` is a type value (`TypeVal("Nil")`, whose type is `Type`).

### 5.6.5 Bytes literals

5.6.5.1 A bytes literal is written `b"..."` and has type `Bytes`. Its content is
raw bytes; no interpolation; it **MUST NOT** span lines (diagnostic
`bytes literal cannot span lines`).

5.6.5.2 Allowed escapes: `\n` `\t` `\r` `\0` `\\` `\"` `\'`, and the hex
escape `\xHH` (exactly two hex digits, one byte). A short or non-hex `\x` is a
diagnostic; bytes strings do **not** support `\u{...}`, and other escapes are
`unknown escape \q`.

```vela
b"AB\x00\xff"   # bytes A B 00 FF
```

## 5.7 Indentation and Line Breaks

5.7.1 Vela uses indentation to express block structure. The lexer turns it into
three kinds of token:

| Token | Emitted when |
|---|---|
| `NEWLINE` | a logical line ends |
| `INDENT` | the next line is indented **deeper** than the current level |
| `DEDENT` | the next line is indented **shallower** than the current level |

5.7.2 Indentation width is free but MUST align: leading spaces and tabs are both
accepted, with a tab advancing to the next 4-column tab stop. All statements in
one block MUST begin at the same column. Two spaces per level is the recommended
style, not a grammar requirement.

5.7.3 A line's indentation column MUST match the current block or an enclosing
block. Going deeper opens one `INDENT` level; going shallower closes levels and
emits `DEDENT` for each. If no enclosing column matches, report:

```
SyntaxError: indentation does not match any outer level, this line has 2 columns
```

5.7.5 Blank lines and comment-only lines do **not** produce `INDENT` / `DEDENT`,
though they MAY produce `NEWLINE`.

5.7.6 At the end of the file every unclosed `DEDENT` MUST be supplied.

## 5.8 Full-Width Characters

5.8.1 Full-width punctuation (U+FF00–U+FF5E) MUST NOT be used as a syntax token.
For the seven characters below the diagnostic MUST name the ASCII character to use
instead:

| Full-width | Code point | ASCII |
|---|---|---|
| `：` | U+FF1A | `:` |
| `（` | U+FF08 | `(` |
| `）` | U+FF09 | `)` |
| `＜` | U+FF1C | `<` |
| `＝` | U+FF1D | `=` |
| `＞` | U+FF1E | `>` |
| `，` | U+FF0C | `,` |

```
SyntaxError: full-width '>' (U+FF1E); use the ASCII '>' here
```

Any other full-width character is likewise not a syntax token; it is scanned as an
identifier character (5.2.1c) or reported as an ordinary syntax error.

5.8.2 A full-width character inside a string literal **is** legal, because there it
is just content.

5.8.3 A full-width character in identifier position **is** legal (5.2.1c), because
it is a non-ASCII character.

## 5.9 Token Sequence

5.9.1 The output of lexical analysis is a **token sequence** terminated by `EOF`.

5.9.2 Every token MUST carry the line number in the source file (starting at 1).

5.9.3 A lexical error MUST be reported at its first occurrence and MUST stop
analysis; an implementation MAY keep scanning to report more errors, but MUST NOT
proceed to evaluation while a lexical error exists.
