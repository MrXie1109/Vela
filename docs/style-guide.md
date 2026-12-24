# Vela Style Guide

This guide follows the organization of PEP 8 and defines the unified style for
Vela source code and the formatting rules of `vela fmt`.

## 1. Principles

- Readability takes priority over saving lines or visual alignment.
- Stay consistent within a project and module; local inconsistency is not a
  reason to break this guide.
- `vela fmt` must be idempotent, deterministic, and preserve the token stream and
  program semantics.
- `vela fmt` only changes whitespace, indentation, line breaks, blank lines and
  layout that can be safely reflowed. It must not reorder imports, exports, type
  variants, record fields, Map entries, pattern arms or top-level definitions.
- The text of strings, f-strings, byte strings and comments must not be rewritten
  (except trailing whitespace).
- Files use UTF-8 without BOM; repository files use LF line endings; `vela fmt`
  preserves the input file's line-ending style.
- Non-empty files end with exactly one newline; empty files stay empty.
- Remove trailing whitespace.

## 2. Code Layout

### 2.1 Indentation

- The parser supports free indentation but requires alignment: statements in a
  block must start at the same column, and dedenting must match an existing outer
  column. Both spaces and Tabs are accepted.
- A Tab advances to the next 4-column tab stop.
- The recommended style is **2 spaces** per indentation level, with no Tabs.
  `vela fmt` normalizes block levels to 2 spaces.
- Top-level declarations start at column 1.
- A block body is indented one level (2 spaces) deeper than its introducing line.

### 2.2 Line Width

- Maximum line length is **80 display columns**, not 80 Unicode code points or
  bytes.
- Display width is counted per character:
  - ASCII, most Latin letters and narrow characters: 1 column;
  - East Asian Wide / Fullwidth characters (CJK text and fullwidth punctuation):
    2 columns;
  - combining marks and zero-width characters: 0 columns.
- Comments and strings must not be truncated arbitrarily for line width; ordinary
  strings are split according to §4.7.
- Long identifiers, URLs, byte strings and comments may exceed 80 columns; they
  are not forcibly wrapped.

### 2.3 Blank Lines

- Leave **1 blank line** between top-level `type`, function and value definitions.
- Consecutive `import` lines and consecutive `export` lines have no blank lines
  between them.
- Leave 1 blank line after each `import` block and `export` block.
- No blank lines at the beginning or end of a block.
- Logical groups inside a block may be separated by 1 blank line.
- Never allow more than one consecutive blank line anywhere.
- No blank line between a formal doc comment and the definition it documents.

### 2.4 Module Structure

Recommended module order; `vela fmt` does not reorder automatically:

1. Module description comment
2. `import` statements
3. `export` declarations
4. `type` declarations
5. Constants
6. Helper functions
7. Public functions
8. `main` (for executables)

One `import` per line, preserving source order:

```vela
import std.core
import std.string (split, trim)
import "./util" as util
```

One related group of names per `export` line; no automatic alphabetical sorting:

```vela
export Result, Ok, Err
export is_ok, is_err, unwrap, unwrap_err
```

## 3. Whitespace and Punctuation

### 3.1 Operators

- Binary operators have one space on each side:

  ```vela
  a + b
  x == y
  a |> f
  x -> Int
  xs => e
  ```

- Unary prefix operators have no space before their operand: `!ok`, `-n`,
  `*pending`.
- The `..` range operator has no surrounding spaces: `1..10`, `a..b`.
- Type union and pattern or-pattern `|` have one space on each side:
  `Int | Str`, `A(x) | B(y)`.
- `=` in bindings, default values and keyword arguments has one space on each
  side: `a = 1`, `f(x: Int = 0)`, `f(x = 1)`.
- No semicolons.

### 3.2 Parentheses and Delimiters

- No space between a call, field access or index and its target:
  `f(a, b)`, `xs[i]`, `record.field`.
- No padding inside parentheses for tuples `(1, "a")`, lists `[1, 2]`, Sets
  `{1, 2}`, or Maps `{"a": 1}`.
- No padding inside record literals, record types, record patterns or `with`
  updates:

  ```vela
  (x: 1, y: 2)
  (r with x: 1)
  (x: a, y: b)
  type Point = (x: Float, y: Float)
  ```

- No padding inside empty tuples `()`, empty lists `[]`, empty Maps `{}` or empty
  Sets `{/}`.
- No padding inside grouping parentheses: `(a + b) * c`.

### 3.3 Commas, Colons and Types

- No space before a comma; one space after it.
- No trailing commas on single-line constructs; leave none after the last item
  of multi-line containers, records or parameter lists either.
- No space before the colon between a name and its type; one space after:
  `x: Int`, `name: Str`.
- Map and record key colons attach to the key, with one space after:
  `{"k": 1}`, `(x: 1)`.
- Function types use `Fn(Int, Str) -> Bool`; `Fn`, `Fn -> Int` and `Fn(Int)` are
  allowed. Old forms `(Int, Str) -> Bool` and `() -> T` are forbidden.
- Type parameters are quoted type variables: `List('T)`, `Map('K, 'V)`. Both the
  header and body of a `type` declaration use `'T`, never bare `T`.

### 3.4 Keywords

- Keywords use normal spaces around adjacent tokens: `if cond then a else b`,
  `for x in xs => e`, `match value`, `type Name = ...`.

## 4. Line Breaks and Layout

### 4.1 Function Signatures

- No parameters: `main() =`.
- With a return type: `f(a: Int) -> Int =`.
- Default parameters: `f(a: Int, b: Str = "x")`.
- When a signature exceeds 80 display columns, wrap after `(`, put one parameter
  per line indented 2 spaces, and align `)` with the function name:

  ```vela
  summarize(
    values: List(Int),
    prefix: Str = "",
    limit: Int = 10
  ) -> Result(Str) =
    ...
  ```

- A short single-expression function body may stay on one line:
  `double(x: Int) -> Int = x * 2`.
- Multi-statement bodies and multi-line `match`, `if` or `for` bodies move to the
  next line indented 2 spaces.
- The final expression of a function body is its return value; no `return`.

### 4.2 Methods and Special Methods

- A member method's first parameter is `this`, annotated with its named record
  type: `area(this: Shape) -> (Shape, Float)`.
- Special methods use `__iter__`, `__next__`, `__add__` and other double-underscore
  names, with the same signature shape as ordinary functions.
- Leave 1 blank line between methods.

### 4.3 Containers and Records

- Short containers stay on one line: `[1, 2, 3]`, `{"a": 1, "b": 2}`, `(1, "a")`.
- When exceeding 80 display columns, put one element/field per line indented 2
  spaces, align the closing delimiter with the opening line, and omit the trailing
  comma:

  ```vela
  values = [
    1,
    2,
    3
  ]

  record = (
    x: 1,
    y: 2
  )

  type Logger = (
    level: Level,
    name: Str
  )
  ```

- Empty Map is `{}`; empty Set is `{/}`; never use `{}` for an empty Set.
- Record updates use `(r with x: 1, y: 2)`; wrap multiple fields per §4.3.

### 4.4 Type Declarations

- Short records or ADTs stay on one line:

  ```vela
  type Point = (x: Float, y: Float)
  type Result('T) = Ok('T) | Err(Str)
  ```

- When exceeding 80 display columns, put the first variant on the line after `=`
  indented 2 spaces; each following variant gets its own line starting with `|`:

  ```vela
  type Shape =
    Circle(Float)
    | Rect(Float, Float)
    | Empty
  ```

### 4.5 Conditionals, Matching and Loops

- A short `if` may stay on one line: `if n == 0 then 1 else n`.
- Multi-line `if` bodies indent 2 spaces; `else if` and `else` stay at the same
  indentation as `if`:

  ```vela
  if n < 0 then
    Err("negative")
  else if n == 0 then
    Ok(0)
  else
    Ok(n)
  ```

- `match` has one arm per line indented 2 spaces; multi-line arm bodies indent a
  further 2 spaces:

  ```vela
  match value
    Ok(x) => x
    Err(message) =>
      log.error(message)
      0
  ```

- Guards use `pattern if condition => body`; put the wildcard arm `_ =>` last.
- A short loop stays on one line: `for x in xs => x * 2`; loops with filters or
  multiple accumulators follow §4.5 indentation.
- `while condition => body` follows the same rules as `for`; `break` / `continue`
  occupy their own lines.

### 4.6 Pipes and Long Expressions

- Short pipelines stay on one line:
  `xs |> core.filter(pred) |> core.map(f)`.
- Use the propagating pipe `?>` for fallible chains:
  `foo(42) ?> bar ?> xyz("hi")` yields a `Result`; add one `?` after the whole
  chain (`... xyz("hi")?`) to get the plain value or propagate its failure.
- Break a long pipeline before `|>`, with continuation lines indented 4 spaces
  from the expression's first line:

  ```vela
  result = values
    |> core.filter(is_valid)
    |> core.map(render)
  ```

- Prefer named intermediate bindings for overly long expressions. When breaking
  at a binary operator, keep the operator at the end of the preceding line and
  indent the continuation 4 spaces from the current block.
- Put one argument per line indented 2 spaces for long calls:

  ```vela
  render(
    record,
    width = 80,
    compact = true
  )
  ```

- Do not add or remove the author's parentheses that express precedence.

### 4.7 String Literals

- Ordinary strings longer than 80 display columns are split into adjacent
  literals joined with `+`. The interpreter folds them into one string literal at
  parse time, so no runtime concatenation occurs:

  ```vela
  message =
    "This is a long explanatory message," +
    " split at spaces into parts with identical content"
  ```

- `vela fmt` splits at whitespace first, keeping the whitespace in one segment,
  without adding or removing any characters.
- Without whitespace, split inside a word according to display width.
- Never split inside an escape sequence (`\xHH`, `\u{...}`, etc.).
- Automatic splitting applies only to ordinary `"..."` strings; `b"..."`,
  f-strings and comments are not split automatically.
- Ordinary strings support `\xHH`; byte strings `b"..."` support `\xHH` but not
  `\u{...}` (unknown escape error).
- Strings, f-strings and byte strings must not span physical lines; use `+` to
  join literals across lines.

### 4.8 Patterns

- Constructor patterns: `Ok(value)`, `Rect(width, height)`; list patterns:
  `[first, rest]`; cons patterns: `[head | tail]`.
- Record patterns: `(x: a, y: b)`.
- Use `_` alone for an ignored binding; every alternative of an or-pattern must
  bind the same names in the same order.
- `vela fmt` does not rewrite pattern structure.

## 5. Declarations

### 5.1 Bindings

- Plain binding: `x = expr`.
- Annotated binding: `x: Int = expr`.
- Destructuring: `(a, b) = pair`; do not add extra spaces before `=` for alignment.
- One binding per line; no trailing `;`.

### 5.2 Functions

- Function names use `snake_case`; parameters and return types are annotated per
  §3.3.
- Public standard-library functions must have formal doc comments (§7.1).
- Avoid long anonymous lambdas; extract complex logic into named functions.
- Lambda syntax is `fn(x) = expr`; short expressions stay on one line, multi-line
  bodies indent per §4.1.

### 5.3 Top-level Definitions

- Leave 1 blank line between `type`, function and value bindings.
- Do not reorder top-level definitions; source order wins when it affects
  evaluation or documentation order.
- Exported names must be declared with `export` before their definitions.

## 6. Naming Conventions

- Module names, functions, values, parameters, local variables and record fields:
  `snake_case`.
- Type names and constructor names: `UpperCamelCase`; acronyms capitalize only the
  first letter, e.g. `Url`, not `URL`.
- Type variables: short capitalized names with a leading quote: `'T`, `'U`, `'K`,
  `'V`, `'E`; the same name in one signature means the same type.
- Boolean predicates use `is_`, `has_`, `can_`, `should_` prefixes; conversions
  use `to_`, `from_` prefixes.
- Constant configuration values use `UPPER_SNAKE_CASE`; ordinary immutable
  bindings still use `snake_case`.
- Special methods use the language-defined double-underscore names; do not invent
  new reserved names.
- No pinyin, meaningless abbreviations, or names like `tmp`, `data2`, `foo`;
  short lambda parameters `x` and loop variables `i`/`n` are allowed.

## 7. Comments and Documentation

### 7.1 Standard Library Formal Comments

Every exported definition in `lib/std` must have a formal comment block directly
above it. The first line is a summary; the second line must be a separator with
exactly 20 equals signs, `# ====================`; then come type parameters,
parameters and return value in order.

```vela
# 判断 Result 是否为 Ok。
# ====================
# 'T -- Result 的 Ok 类型。
# r: Result('T) -- 要判断的 Result。
# return: Bool -- Result 是否为 Ok。
is_ok(r: Result('T)) -> Bool =
  match r
    Ok(_) => true
    Err(_) => false
```

- Type parameter line: `# 'T -- description.`
- Parameter line: `# name: Type -- description.`
- Return line: `# return: Type -- description.`
- No blank line between the formal comment and the definition.
- Old comments must be merged into the summary or removed; they must not appear
  before `# ====================`.
- Formal comments are the data source for `vela doc --json` and
  `tools/gen_stdlib_docs.py`; rerun `python tools/gen_stdlib_docs.py` after edits.

### 7.2 Ordinary Comments

- Full-line comments start with `#` followed by one space; the formal separator
  line and a lone `#` are exceptions.
- Inline comments have 2 spaces between code and `#`, and one space after `#`:
  `x = 1  # initial value`.
- Comments explain reasons, invariants and edge conditions, not restate code.
- TODOs use `# TODO(owner): ...`; avoid context-free `# fixme`.
- Comment language matches the file: Chinese for Chinese docs/stdlib, English for
  English docs/examples.
- No large ASCII decoration boxes.

## 8. `vela fmt` Rules

`vela fmt` must implement these rules:

1. Validate UTF-8, preserve input line endings, strip trailing whitespace, add one
   final newline, and trim leading/trailing blank lines.
2. Normalize parsed block levels to 2 spaces per level; expand input Tabs at
   4-column tab stops first; do not touch string or comment contents.
3. Collapse consecutive blank lines to at most 1; follow §2.3 for blank lines
   between top-level definitions.
4. Normalize spaces around operators, punctuation, parentheses, `=`, `=>`, `->`
   per §3; no padding inside record literals/types/patterns or `with` updates.
5. Omit trailing commas in both single-line and multi-line constructs (the parser
   accepts them; the formatter removes them).
6. Normalize spacing for `=` bindings, default arguments and keyword arguments
   without changing names or values.
7. Expand long function signatures per §4.1, long containers/records per §4.3,
   long type declarations per §4.4, multi-line control flow per §4.5, and long
   pipelines/calls per §4.6.
8. Split ordinary strings over 80 display columns into `"..." + "..."` per §4.7:
   prefer whitespace, otherwise split inside words by display width, preserving
   the value.
9. Normalize spacing in full-line and inline comments per §7.2 without changing
   text.
10. Do not reorder imports, exports, type variants, record fields, Map entries,
    pattern arms, or top-level definitions; do not merge or split short lines
    (except long strings and long structures that need wrapping).
11. On parse failure, write no file and report file name and position; never
    output a guess that could change semantics.

## 9. `.vela-format.json` Configuration

Place `.vela-format.json` in the project root, target directory, or any parent
directory to override defaults; `vela fmt --config FILE` selects an explicit
file. The configuration is a JSON object; keys also accept kebab-case:

| Key | Default | Meaning |
|---|---:|---|
| `indent_width` / `indent` | `2` | Spaces per indentation level |
| `use_tabs` | `false` | Emit Tab indentation |
| `tab_width` | `4` | Columns per Tab |
| `line_width` | `80` | Maximum display columns (wide characters count 2) |
| `max_line_length` / `width` / `print_width` | same as `line_width` | Common aliases |
| `trailing_comma` | `false` | Keep trailing commas on multi-line items |
| `string_wrap` | `true` | Automatically split long ordinary strings |

Example:

```json
{
  "indent_width": 4,
  "use_tabs": false,
  "line_width": 100,
  "trailing_comma": false,
  "string_wrap": true
}
```

Invalid configuration (not an object, invalid indentation/line width) makes
`vela fmt` leave files untouched and exit non-zero.

## 10. Checklist

- [ ] Each indentation level is 2 spaces; no trailing whitespace, Tab indentation
      or consecutive blank lines.
- [ ] Lines are at most 80 display columns (except unbreakable strings/comments).
- [ ] Operator, comma, colon, parenthesis and keyword spacing follows §3.
- [ ] No padding inside record literals, record types, record patterns or `with`
      updates.
- [ ] Type parameters use `'T`; function types use `Fn(...)`; no bare `T` in `type`
      declarations.
- [ ] Long strings are split per §4.7 with unchanged content.
- [ ] Exported stdlib definitions have 20-equals formal comments matching the
      implementation.
- [ ] Rerun `python tools/gen_stdlib_docs.py` after changing `lib/std` formal comments.
- [ ] Run `vela fmt --check <files>`, `vela check <files>` and the relevant tests.
