# 17 Grammar Summary

This chapter collects the rules of chapter 6 into one complete grammar. The
notation is defined in 4.3.

## 17.1 Program

```ebnf
program     = { toplevel } EOF ;
toplevel    = import | export | type-def | definition | NEWLINE ;
```

## 17.2 Import and export

```ebnf
import      = "import" module-path [ "as" ident ]
            | "import" module-path "(" [ ident { "," ident } ] ")" ;
module-path = ident { "." ident } | str-lit ;
export      = "export" ident { "," ident } ;
```

## 17.3 Type definitions

```ebnf
type-def    = "type" TypeName [ type-params ] "=" type-body
            | "type" TypeName [ type-params ] NEWLINE
                INDENT "=" variant { "|" variant } DEDENT ;
type-params = "(" typevar { "," typevar } ")" ;
type-body   = variant { "|" variant } | record-type ;
variant     = TypeName [ "(" type { "," type } ")" ] ;
record-type = "(" field-type { "," field-type } ")" ;
field-type  = ident ":" type ;
```

17.3.1 A record type is written with parentheses, `( x: Float, y: Float )`.
Braces are never a record type — in value position `{ … }` is a Map literal
(or a Set literal `{ e1, e2, … }`; `{/}` is the empty Set literal, `{}` the
empty Map).

17.3.2 `type Result('T) = Ok('T) | Err(Str)` declares a parameterised type. The
parameters are names; there is no separate declaration for them.

## 17.4 Definitions

```ebnf
definition  = ident "(" [ params ] ")" [ "->" type ] "=" [ contract { contract } ] body
            | ident ":" type "=" expr
            | ident "=" expr ;
contract    = "requires" expr | "ensures" expr ;
params      = param { "," param } [ "*" ident ] [ "..." ident ]
            | "*" ident [ "..." ident ]
            | "..." ident ;
param       = ident [ ":" type ] [ "=" expr ] ;
```

17.4.1 Contract clauses appear only at the start of an indented function body,
before any binding or expression; there is at most one `ensures`, and `retval`
is its fixed return-value name (8.14).

## 17.5 Expressions

```ebnf
expr        = pipe ;
pipe        = or { ( "|>" | "?>" ) postfix } [ "?" ] ;
or          = and { "||" and } ;
and         = cmp { "&&" cmp } ;
cmp         = bor { ( "==" | "!=" | "<" | "<=" | ">" | ">=" ) bor } ;
bor         = xor { "|" xor } ;
xor         = band { "^" band } ;
band        = range { "&" range } ;
range       = shift [ ".." shift ] ;
shift       = add { ( "<<" | ">>" ) add } ;
add         = mul { ( "+" | "-" ) mul } ;
mul         = pow { ( "*" | "/" | "%" ) pow } ;
pow         = unary [ "**" pow ] ;          (* right associative *)
unary       = [ "-" | "!" | "*" ] unary ;
postfix     = primary { call | "." ident | "[" expr "]" | "?" } ;
call        = "(" [ expr { "," expr } ] ")" ;

primary     = literal
            | ident
            | TypeName
            | TypeVar
            | "(" expr ")"
            | "(" expr "," expr { "," expr } ")"
            | "(" field-init { "," field-init } ")"
            | "(" expr "with" field-init { "," field-init } ")"
            | "[" "]"
            | "[" expr { "," expr } "]"
            | "[" expr ".." expr "]"
            | "{" "}"
            | "{" expr ":" expr { "," expr ":" expr } "}"
            | "{" expr { "," expr } "}"
            | lambda | match-expr | for-expr | while-expr | if-expr
            | "[" "for" for-clauses "=>" expr "]"
            | "{" "for" for-clauses "=>" expr "}"
            | "{" "for" for-clauses "=>" expr ":" expr "}"
            | typeof-expr | break-expr | continue-expr | yield-expr | syncwall-expr | block ;

field-init  = ident ":" expr ;

literal     = int-lit | float-lit | str-lit | bytes-lit | "true" | "false" | "nil" ;
```

17.4.1 `= expr` in `param` is a default; `*ident` collects extra positional
arguments into a `List`, and `...ident` collects unknown keyword arguments into a
`Map(Str, T)`. At call sites `name = expr` is a keyword argument; `...expr` is
the unified spread: a `List` spreads positional arguments and a `Map` (with
`Str` keys) spreads keyword arguments.

17.5.1 The levels run from loosest to tightest:
`||` `&&` comparisons `|` `^` `&` `..` shift `+ -` `* / %` `**`. The bitwise
operators sit between comparison and the range operator, as in C, so
`2 * 3 | 1` is `(2 * 3) | 1`.

17.5.2 `**` is right associative and binds tighter than any binary operator,
while the prefix operators `-`, `!` and `*` bind tighter still: `-2 ** 2` is
`(-2) ** 2`.

17.5.3 `*` is a single token with two readings, disambiguated by position: where
an operand is expected it is the prefix join, and where a left operand already
exists it is multiplication.

17.5.4 `1..10` is a **lazy range**; `[1..10]` is a `List`. The two forms sit in
different syntactic positions, so nothing has to be guessed.

17.5.5 `( e )` is grouping, `( a, b )` is a tuple, `( x: 1 )` is a record
literal and `( r with x: 1 )` is an immutable record update. `{ k: v }` is a Map
literal.

17.5.6 `e?` is the postfix try operator: if `e` is an `Err`, that value is
returned from the enclosing function. It chains like any other postfix operator,
so `f(x)?.y` parses.

17.5.7 `?>` is a bind pipe: `x ?> f(a)` calls `f(v, a)` when `x=Ok(v)`,
short-circuits to `Err(e)` when `x=Err(e)`, and passes an ordinary value to
`f(x, a)`; the chain's result is a `Result` (8.10.5). `?>` associates to the
left; when every step returns `Result`, `foo(42) ?> bar ?> xyz("hi")` is
conceptually `xyz(bar(foo(42)?)?, "hi")`. A `?` after the whole `?>` chain
applies to that whole chain: `foo(42) ?> bar ?> xyz("hi")?` is
`(foo(42) ?> bar ?> xyz("hi"))?` (8.10.6); intermediate steps do not take `?`.
After a plain `|>`, `?` is the ordinary postfix try: `x |> f(a)?` is
`(x |> f(a))?`; in `x |> f |> g?` the `?` applies only to the final step, and
an `Err` from `f(x)` is passed as an ordinary argument to `g` (8.10.7).

17.5.8 A type variable declared by a function signature may be written as `'T`
in value position in its body, contracts and default expressions (7.10.6,
7.10.7); it evaluates to the concrete Type value for that call.

17.5.9 Comprehensions: `[for ... => e]` is a list, `{for ... => e}` is a set,
and `{for ... => k: v}` is a map (8.9a). The `for` header is the same as in a
`for` expression; accumulator clauses are not allowed. Set/map comprehensions
accumulate in iteration order, with later duplicate keys winning.

## 17.6 Lambda and control flow

```ebnf
lambda      = "fn" lambda-params "=" body ;
lambda-params = [ ident ]
              | "(" [ params ] ")" ;

match-expr  = "match" expr { arm } ;
arm         = pat-or [ "if" expr ] "=>" body ;

for-expr    = "for" clause { "," clause } "=>" loop-body ;
clause      = pattern "in" expr [ "if" expr ]
            | ident "=" expr ;

while-expr  = "while" expr [ "," ident "=" expr ] "=>" loop-body ;

if-expr     = "if" expr "then" body [ "else" body ] ;

typeof-expr = "type" "(" expr ")" ;

loop-body   = body | ident ( "=" | "+=" | "-=" | "*=" | "/=" | "%=" | "^="
                           | "&=" | "|=" ) expr ;

break-expr  = "break" ;
continue-expr = "continue" ;
yield-expr  = "yield" ;
syncwall-expr = "syncwall" ;
```

17.6.1 A lambda is written `fn(x) = body`, `fn() = body`, or `fn x = body`; the
body is an expression or an indented block. `f(x) = body` at top level has the
same shape — the only difference is the leading `fn`.

17.6.2 Match arrows are `=>`. `->` in an arm is a syntax error.

17.6.3 A loop body is either a block or a single binding step
(`i = i + 1`, `acc += i`). The step binds the name for the next round and its
value is the round's value.

17.6.4 `break` and `continue` are **expressions** of type `Nil`. They may appear
wherever an expression may, for example `if x == 3 then break else x`;
evaluation immediately transfers control, so later parts of the same enclosing
expression are not evaluated. `yield` and `syncwall` are also `nil` expressions.

17.6.5 `type(expr)` in expression position is the type query. It cannot be
confused with a type definition, which starts with `type TypeName`.

17.6.6 `else` may be omitted: `if c then a` is `if c then a else nil`.

## 17.7 Blocks and bindings

```ebnf
block       = INDENT { binding } [ expr ] DEDENT ;
body        = expr | block ;
binding     = pattern "=" expr ;
```

17.7.1 A block needs at least one binding or one trailing expression.

17.7.2 `p.x = v` and `a.b.c = v` inside a block are sugar for
`p = (p with x: v)` and `a = (a with b: (a.b with c: v))`.

## 17.8 Patterns

```ebnf
pat-or      = pat-atom { "|" pat-atom } ;      (* only left of a match arm *)
pattern     = pat-atom ;
pat-atom    = "_"
            | literal
            | ident
            | TypeName [ "(" pat-atom { "," pat-atom } ")" ]
            | "(" pat-atom [ "," pat-atom { "," pat-atom } ] ")"
            | "{" ident ":" pat-atom { "," ident ":" pat-atom } "}"
            | "[" [ pat-atom { "," pat-atom } [ "|" pat-atom ] ] "]" ;
```

17.8.1 A single parenthesised pattern is grouping; `(p)` is `p`.

17.8.2 In `[h | rest]` the `|` passes the remaining elements to `rest` as one
list (10.5).

## 17.9 Type expressions

```ebnf
type        = type-fun ;
type-fun    = type-union [ "->" type-fun ] ;
type-union  = type-atom { "|" type-atom } ;
type-atom   = TypeName [ "(" type { "," type } ")" ]
            | "'" TypeVar
            | "Nil"
            | "(" ")"
            | "(" type ")"
            | "(" type "," type { "," type } ")"
            | "(" field-type { "," field-type } ")" ;
```

17.9.1 A type variable is written with a leading apostrophe, `'T`. It needs no
declaration and is not a type parameter declaration; it only says "some type
goes here".

17.9.2 `( x: Int, y: Int )` is a record type. `{ x: Int }` is rejected — braces
mean Map in value position.

## 17.10 Lexical terminals

```ebnf
ident       = ident-start { ident-cont } ;
ident-start = "A".."Z" | "a".."z" | "_" | (* any non-ASCII character *) ;
ident-cont  = ident-start | "0".."9" ;

TypeName    = (* an ident whose first character is upper case *) ;
TypeVar     = "'" ident ;

int-lit     = digit { digit }
            | "0" ( "x" | "X" ) hex-digit { hex-digit } ;

float-lit   = digit { digit } "." [ digit { digit } ]
              [ ( "e" | "E" ) [ "+" | "-" ] digit { digit } ]
            | digit { digit } ( "e" | "E" ) [ "+" | "-" ] digit { digit } ;

str-lit     = '"' { str-char | escape | interpolation } '"' ;
str-char    = (* anything but '"', '\' and a newline *) ;
escape      = "\n" | "\t" | "\r" | "\0" | "\\" | '\"' | "\'"
            | "\u{" hex-digit { hex-digit } "}" ;
interpolation = "{" expr [":" spec] "}" ;   (* only in f-strings *)

NEWLINE     = (* end of a logical line *) ;
INDENT      = (* indentation gets deeper *) ;
DEDENT      = (* indentation gets shallower *) ;
```

17.10.1 Indentation width is free (spaces and tabs are accepted; a tab advances to the next 4-column stop), but lines in one block MUST align (5.7). Two spaces per level is recommended style.

17.10.2 Full-width punctuation such as `：`, `（`, `）`, `，`, `＝`, `＜`, `＞` is
rejected with a message naming the ASCII character to use.

17.10.3 `{ … }` inside an `f`-string is expanded at parse time into string
concatenation.

## 17.11 What this grammar tells you

17.11.1 **A definition has exactly one shape**: `name = right-hand side`. The
left side is an `ident` (with or without parameters, see 17.4), not a pattern.
Pattern destructuring happens only in block bindings (17.7) and on the left of a
`match` arm; writing `(a, b) = …` at top level is rejected.

17.11.2 **There is no `let`, no `return`, no semicolon and no statement.** A
block contains bindings and expressions. `break` and `continue` are expressions,
not statements (17.6.4).

17.11.3 **Indentation is part of the grammar**, expressed by `INDENT`/`DEDENT`.

17.11.4 **There is one binding form**: `=` emits; joining is the expression
prefix `*`.

17.11.5 **The type syntax has six forms**: a named type, a type variable, a
tuple, a record, a union and a function type. There are no pointers, no
references and no lifetimes.

17.11.6 **`if`, `match`, `for`, `while` and `fn` are expressions** and all have
values.

17.11.7 **A pipe does not cross lines** (6.6.1): a `NEWLINE` ends a `pipe`, so
`|>` or `?>` on the next line is a syntax error.

17.11.8 **`if` is the guard keyword for both `for` and `match`** (6.8.2, 6.8.6).
