## cli

命令行参数解析。`Parser` 是不可变配置：每次 `flag` / `option` 都返回新的
`Parser`（成员方法返回 `(新 parser, 新 parser)`，变量接收者会重绑，方便链式
绑定）。`parse` 不改 `Parser`，失败报 `Err(Str)`。

支持的语法：`--flag` / `-v` 布尔开关；`--out file` 与 `--out=file` 值选项；
`-o file` / `-o=file` 短选项；`--` 之后的全部算位置参数；`-h` / `--help` 只把
`help` 置为 `true`，由调用方决定是否打印；位置参数保持出现顺序；不认识的选项
给 `Err`，不悄悄忽略。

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
创建一个没有任何开关和选项的解析器。

### Parser 方法

#### p.flag(name: Str, alias: Str, help: Str) -> (Parser, Parser)
声明布尔开关；`alias` 可以是 `""` 表示不要短选项。

#### p.option(name: Str, alias: Str, default: Str, help: Str) -> (Parser, Parser)
声明值选项；没出现时用 `default`。

#### p.parse(argv: List(Str)) -> (Parser, Result(Parsed))
解析参数列表（不含程序名）。

#### p.parse_args() -> (Parser, Result(Parsed))
解析 `os.args()`。

#### p.help_text() -> (Parser, Str)
生成用法、描述和选项表。

### Parsed 方法

#### parsed.get_flag(name: Str) -> (Parsed, Bool)
开关的布尔值；未知或没出现给 `false`。

#### parsed.get_option(name: Str) -> (Parsed, Str)
选项的值；没出现或未知给 `""`。

#### parsed.positionals() -> (Parsed, List(Str))
按顺序返回位置参数。

#### parsed.wants_help() -> (Parsed, Bool)
是否出现了 `-h` / `--help`。

### 模块函数

#### flag(p, name, alias, help) -> Parser
#### option(p, name, alias, default, help) -> Parser
非方法形式的构造器，只返回新 `Parser`。

#### parse(p: Parser, argv: List(Str)) -> Result(Parsed)
#### parse_argv(p: Parser, argv: List(Str)) -> Result(Parsed)
#### parse_env(p: Parser) -> Result(Parsed)
解析入口，只返回 `Result`（`parse_env` 读 `os.args()`）。

#### help_text(p: Parser) -> Str
#### format_help(p: Parser) -> Str
帮助文本，直接给 `Str`。

#### get_flag(p: Parsed, name: Str) -> Bool
#### get_option(p: Parsed, name: Str) -> Str
#### positionals(p: Parsed) -> List(Str)
#### wants_help(p: Parsed) -> Bool
#### parsed_flag(p: Parsed, name: Str) -> Bool
#### parsed_option(p: Parsed, name: Str) -> Str
接收 `Parsed` 值的模块级访问器。
