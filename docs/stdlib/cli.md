## cli

Command-line argument parsing. `Parser` is immutable configuration: each
`flag` / `option` returns a new `Parser` (member methods return `(new parser,
new parser)` so a variable receiver rebinds and chains). `parse` never mutates
the parser and reports failure as `Err(Str)`.

Supported syntax: `--flag` / `-v` boolean switches; `--out file` and
`--out=file` value options; `-o file` and `-o=file` short forms; `--` ends
option parsing (the rest are positional); `-h` / `--help` just set `help` to
`true` for the caller to print; positional arguments keep their order; unknown
options give `Err` rather than being ignored.

```vela
import std.cli

p = cli.parser("demo", "demo tool")
p.flag("verbose", "v", "verbose output")
p.option("out", "o", "out.txt", "output file")
match p.parse(["-v", "--out=res.txt", "in1"])
  Ok(parsed) =>
    print(Str(parsed.get_flag("verbose")))   # true
    print(parsed.get_option("out"))          # res.txt
    print(Str(parsed.positionals()))         # ["in1"]
  Err(e) => print(e)
```

### Records
- `FlagSpec = ( name: Str, alias: Str, help: Str )`
- `OptionSpec = ( name: Str, alias: Str, default: Str, help: Str )`
- `Parser = ( prog: Str, desc: Str, flags: List(FlagSpec), opts: List(OptionSpec) )`
- `Parsed = ( flags: Map(Str, Bool), opts: Map(Str, Str), args: List(Str), help: Bool )`

### parser(prog: Str, desc: Str = "") -> Parser
Creates a parser with no flags or options.

### Parser methods

#### p.flag(name: Str, alias: Str, help: Str) -> (Parser, Parser)
Declares a boolean switch; `alias` may be `""` for no short form.

#### p.option(name: Str, alias: Str, default: Str, help: Str) -> (Parser, Parser)
Declares a value option; `default` is used when the option is absent.

#### p.parse(argv: List(Str)) -> (Parser, Result(Parsed))
Parses an argument list (without the program name).

#### p.parse_args() -> (Parser, Result(Parsed))
Parses `os.args()`.

#### p.help_text() -> (Parser, Str)
Renders usage, description and options.

### Parsed methods

#### parsed.get_flag(name: Str) -> (Parsed, Bool)
Boolean value of a flag; unknown or absent flags give `false`.

#### parsed.get_option(name: Str) -> (Parsed, Str)
Value of an option; absent or unknown options give `""`.

#### parsed.positionals() -> (Parsed, List(Str))
Positional arguments in order.

#### parsed.wants_help() -> (Parsed, Bool)
Whether `-h` / `--help` appeared.

### Module functions

#### flag(p, name, alias, help) -> Parser
#### option(p, name, alias, default, help) -> Parser
Non-method builders returning just the new `Parser`.

#### parse(p: Parser, argv: List(Str)) -> Result(Parsed)
#### parse_argv(p: Parser, argv: List(Str)) -> Result(Parsed)
#### parse_env(p: Parser) -> Result(Parsed)
Parsing entry points returning just the `Result` (`parse_env` reads
`os.args()`).

#### help_text(p: Parser) -> Str
#### format_help(p: Parser) -> Str
Help text as a plain `Str`.

#### get_flag(p: Parsed, name: Str) -> Bool
#### get_option(p: Parsed, name: Str) -> Str
#### positionals(p: Parsed) -> List(Str)
#### wants_help(p: Parsed) -> Bool
#### parsed_flag(p: Parsed, name: Str) -> Bool
#### parsed_option(p: Parsed, name: Str) -> Str
Module-level accessors taking a `Parsed` value.
