# 4 Notation

## 4.1 Clause Numbering

4.1.1 A clause number has the form `chapter.section.clause`, for example `5.3.2`
is chapter 5, section 3, clause 2.

4.1.2 Enumerations inside one clause are marked `a)`, `b)`, `c)`.

4.1.3 A number, once published, is never reused. A deleted clause keeps its number
and is marked "withdrawn".

## 4.2 Normative Verbs

| Verb | Meaning | Strength |
|---|---|---|
| MUST / MUST NOT | requirement; failing it means the implementation does not conform | highest |
| SHOULD / SHOULD NOT | recommendation; deviation needs a reason | medium |
| MAY | permission; not a requirement | none |

No modal verb outside this table carries normative force in this document. The
words "will", "does" and "does not" describe facts only; they state no
requirement.

## 4.3 Grammar Notation

4.3.1 Grammar is described in EBNF with the following conventions:

| Notation | Meaning |
|---|---|
| `=` | definition |
| `;` | end of rule |
| `\|` | alternative |
| `[ x ]` | optional |
| `{ x }` | zero or more |
| `( x )` | grouping |
| `"x"` | terminal (appears literally in source) |
| `x` | non-terminal |
| `(* … *)` | comment |

4.3.2 Terminals are always quoted. Non-terminals are lower case with hyphens, see
4.3.3.

4.3.3 Tokens produced by indentation are written with upper-case names: `INDENT`,
`DEDENT`, `NEWLINE`.

4.3.4 The grammar does **not** describe precedence or associativity; Chapter 8
specifies both in terms of meaning. Where precedence must be visible in the
grammar, the rules are layered (`pipe`, `binary`, `unary`).

## 4.4 Semantic Notation

4.4.1 "⇒" means "evaluates to".

4.4.2 "`e ⇒ v`" means the expression `e` evaluates to the value `v`.

4.4.3 "⊥" means evaluation aborts (no value is produced because of an error).

## 4.5 Examples

4.5.1 A code block marked as an example is informative, not part of this
document.

4.5.2 The output of an example is shown with the comment `# =>`, for example:

```vela
length([1, 2, 3])    # => 3
```

4.5.3 Every example has been verified against the implementation. If an example
and a clause conflict, the clause wins, and the documentation defect SHOULD be
reported.
