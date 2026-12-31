# 6 Syntax

## 6.1 Notation

6.1.1 The EBNF in this chapter follows 4.3. `INDENT`, `DEDENT` and `NEWLINE` are
the tokens produced by 5.7.

6.1.2 The grammar specifies **only** which token sequences are legal programs.
Precedence and associativity are specified by Chapter 8; the layers in the grammar
(`pipe` → `binary` → `unary` → `postfix`) exist so that precedence is decidable at
the grammar level as well.

## 6.2 Program Structure

```ebnf
program     = { toplevel } EOF ;
toplevel    = import | export | type-def | definition | expr-stmt | NEWLINE ;
expr-stmt   = expr NEWLINE ;
```

6.2.1 A program is zero or more top-level constructs terminated by `EOF`.

6.2.2 A blank line MAY appear between any two top-level constructs.

6.2.3 A top-level construct MUST be at indentation 0. An indented top-level
construct is a syntax error.

## 6.3 Import and Export

```ebnf
import      = "import" module-path [ "as" ident ]
            | "import" module-path "(" ident { "," ident } ")" ;
module-path = ident { "." ident } | str-lit ;
export      = "export" ident { "," ident } ;
```

6.3.1 A module path has two forms: a dotted identifier (`std.core`) or a string
literal (`"./util"`).

6.3.2 The `as` form aliases the whole module; the parenthesised form imports named
identifiers.

6.3.3 `export` MUST appear before the definition being exported (see 11.6.2).

## 6.4 Type Definitions

```ebnf
type-def    = "type" TypeName [ "(" type-param { "," type-param } ")" ]
              "=" type-body ;
type-param  = typevar ;
type-body   = variant { "|" variant } | record-type ;
variant     = TypeName [ "(" type { "," type } ")" ] ;
record-type = "(" field-type { "," field-type } ")" ;
field-type  = ident ":" type ;
```

6.4.1 Every type definition uses `=`. A record body is written as
`( field: T, … )` after the `=`, for example `type Point('T) = ( x: 'T, y: 'T )`.
Type parameters are quoted `'T` in both the header and the body.

## 6.5 Line Continuation

```console
vela> a = 1
a = 1
vela> x = a
x = 1
vela>   |> f
  File "<repl>", line 3
    |> f
SyntaxError: expected an expression
```

6.5.1 A line beginning with `|>` or `?>` does not continue the previous line; it is a
syntax error. Write it on one line, or split out an intermediate variable.

## 6.6 Postfix Expressions

6.6.1 A postfix chain joins calls, field access, indexing and `?`; forms such as
`a.b(c)[i]?` are valid.

6.6.2 Inside the postfix chain, calls, field access, indexing and `?` may be mixed
freely; the chain associates left.

6.6.3 The arguments of `call` MUST be separated by commas; empty parentheses mean a
call with no arguments.

## 6.7 Primary Expressions

```ebnf
primary     = literal
            | ident
            | "(" expr ")"
            | "(" expr "," expr { "," expr ")" }
            | record-lit
            | record-upd
            | "[" "]" | "[" expr { "," expr } "]"
            | "[" expr ".." expr "]"
            | map-lit
            | lambda | match-expr | for-expr | while-expr | if-expr | "yield" | "break" | "continue" | "syncwall" | block ;

record-lit  = "(" field-init { "," field-init } ")" ;
record-upd  = "(" expr "with" field-init { "," field-init } ")" ;
map-lit     = "{" [ expr ":" expr { "," expr ":" expr } ] "}" ;
field-init  = ident ":" expr ;

literal     = int-lit | float-lit | str-lit | "true" | "false" | "nil" ;
```

6.7.1 `(` followed by a single expression with no comma is grouping, not a tuple.

6.7.2 `[a..b]` is a closed interval, both ends included. When `a > b` the result is
the empty list (see 8.8b.3), not an error.

6.7.3 `{ k: v }` is a **Map literal**; `{}` is the empty Map. The empty Set
literal is `{/}` (a `Set` literal `{ e1, e2, … }` with no elements); `Set()`
remains the type's zero value. A key is an arbitrary expression evaluated at run
time:

```console
vela> f(x: Int, x: Int) -> Int = x
  File "<repl>", line 1
    f(x: Int, x: Int) -> Int = x
TypeError: duplicate parameter `x` in f (parameter 1 and 2)
```

6.8.5 A missing `else` is **equivalent to** `else nil`:

```console
vela> print("a")
a
vela> x = 1
x = 1
vela> print(Str(x))
1
```

6.12.3 A program MAY define `main`. With a `main`, the top level runs in order and
then `main` is called; without one there is no error as long as the top level has
bare expressions — that is the entry point itself, as with a Python module. Only
when both are missing is there a diagnostic:

```
RuntimeError: no `main` defined
```

6.12.4 `main` MUST be defined with no parameters. If `main` takes parameters,
running the file calls it with zero arguments and the call fails at run time:

```
RuntimeError: expected 1 arguments, got 0
```

6.12.5 Two definitions MUST NOT share a name and signature. A duplicate is a
diagnostic:

```
TypeError: duplicate definition: f with the same signature (first defined on line 1)
```

## 6.13 Recovering from Syntax Errors

6.13.1 On a syntax error the implementation MUST report it and stop compilation,
and MUST NOT proceed to evaluation.

6.13.2 A diagnostic MUST include a line number. The column MAY be omitted.
