## cli

<!-- 由 tools/gen_stdlib_docs.py 从 lib/std/cli.vela 的形式化注释自动生成，请勿手改。 -->

## 类型

### FlagSpec

布尔开关的声明。

### OptionSpec

值选项的声明。

### Parser

不可变的命令行解析器配置。

### Parsed

一次命令行解析的结果。

## 函数

### parser(prog: Str, desc: Str = ...) -> Parser

创建未声明任何开关和值选项的解析器。

**参数**

- `prog` `Str`：程序名，用于帮助文本。
- `desc` `Str`：程序描述，默认为空串。

**返回值**

`Parser`：新建的解析器配置。

### flag(this: Parser, name: Str, alias: Str, help: Str) -> (Parser, Parser)

追加一个布尔开关声明。

**参数**

- `this` `Parser`：原解析器配置。
- `name` `Str`：开关长名（不含 `--`）。
- `alias` `Str`：开关短名（不含 `-`）；空串表示没有短名。
- `help` `Str`：帮助文本。

**返回值**

`(Parser, Parser)`：二元组两项都是追加开关后的新解析器，原配置不变。

### option(this: Parser, name: Str, alias: Str, default: Str, help: Str) -> (Parser, Parser)

追加一个值选项声明。

**参数**

- `this` `Parser`：原解析器配置。
- `name` `Str`：选项长名（不含 `--`）。
- `alias` `Str`：选项短名（不含 `-`）；空串表示没有短名。
- `default` `Str`：未提供该选项时采用的默认值。
- `help` `Str`：帮助文本，默认值非空时会在帮助中一并显示。

**返回值**

`(Parser, Parser)`：二元组两项都是追加选项后的新解析器，原配置不变。

### parse(this: Parser, argv: List(Str)) -> (Parser, Result(Parsed))

按当前声明解析参数列表。

**参数**

- `this` `Parser`：要使用的解析器配置，不会被修改。
- `argv` `List(Str)`：待解析的参数列表，不含程序名。

**返回值**

`(Parser, Result(Parsed))`：原解析器，以及成功时的 Parsed 或失败时的 Err(Str)。

### parse_args(this: Parser) -> (Parser, Result(Parsed))

按当前声明解析 os.args() 返回的进程参数。

**参数**

- `this` `Parser`：要使用的解析器配置，不会被修改。

**返回值**

`(Parser, Result(Parsed))`：原解析器，以及成功时的 Parsed 或失败时的 Err(Str)。

### help_text(this: Parser) -> (Parser, Str)

生成包含用法、描述、已声明选项和 `-h, --help` 的帮助文本。

**参数**

- `this` `Parser`：要生成帮助的解析器配置。

**返回值**

`(Parser, Str)`：原解析器，以及以换行分隔的帮助文本。

### get_flag(this: Parsed, name: Str) -> (Parsed, Bool)

读取布尔开关的解析值。

**参数**

- `this` `Parsed`：解析结果。
- `name` `Str`：开关长名。

**返回值**

`(Parsed, Bool)`：原解析结果，以及开关值；未知或未出现时为 false。

### get_option(this: Parsed, name: Str) -> (Parsed, Str)

读取值选项的解析值。

**参数**

- `this` `Parsed`：解析结果。
- `name` `Str`：选项长名。

**返回值**

`(Parsed, Str)`：原解析结果，以及选项值；未知或未出现时为空串。

### positionals(this: Parsed) -> (Parsed, List(Str))

返回按出现顺序收集的位置参数。

**参数**

- `this` `Parsed`：解析结果。

**返回值**

`(Parsed, List(Str))`：原解析结果，以及位置参数列表。

### wants_help(this: Parsed) -> (Parsed, Bool)

查询解析时是否遇到 `-h` 或 `--help`。

**参数**

- `this` `Parsed`：解析结果。

**返回值**

`(Parsed, Bool)`：原解析结果，以及帮助标记。

### with_flag(p: Parser, name: Str, alias: Str, help: Str) -> Parser

追加布尔开关并以模块函数形式返回新解析器。

**参数**

- `p` `Parser`：原解析器配置。
- `name` `Str`：开关长名（不含 `--`）。
- `alias` `Str`：开关短名（不含 `-`）；空串表示没有短名。
- `help` `Str`：帮助文本。

**返回值**

`Parser`：追加开关后的新解析器。

### with_option(p: Parser, name: Str, alias: Str, default: Str, help: Str) -> Parser

追加值选项并以模块函数形式返回新解析器。

**参数**

- `p` `Parser`：原解析器配置。
- `name` `Str`：选项长名（不含 `--`）。
- `alias` `Str`：选项短名（不含 `-`）；空串表示没有短名。
- `default` `Str`：未提供该选项时采用的默认值。
- `help` `Str`：帮助文本。

**返回值**

`Parser`：追加选项后的新解析器。

### parse_argv(p: Parser, argv: List(Str)) -> Result(Parsed)

解析给定参数列表并只返回结果。

**参数**

- `p` `Parser`：要使用的解析器配置。
- `argv` `List(Str)`：待解析的参数列表，不含程序名。

**返回值**

`Result(Parsed)`：成功为 Parsed，遇到未知选项、缺值等错误为 Err(Str)。

### parse_env(p: Parser) -> Result(Parsed)

解析 os.args() 返回的进程参数并只返回结果。

**参数**

- `p` `Parser`：要使用的解析器配置。

**返回值**

`Result(Parsed)`：成功为 Parsed，遇到未知选项、缺值等错误为 Err(Str)。

### format_help(p: Parser) -> Str

生成帮助文本并直接返回该文本。

**参数**

- `p` `Parser`：要生成帮助的解析器配置。

**返回值**

`Str`：包含用法、描述、选项表与内置帮助开关的文本。

### parsed_flag(p: Parsed, name: Str) -> Bool

从解析结果读取布尔开关值。

**参数**

- `p` `Parsed`：解析结果。
- `name` `Str`：开关长名。

**返回值**

`Bool`：开关是否出现；未知名称按 false 处理。

### parsed_option(p: Parsed, name: Str) -> Str

从解析结果读取值选项的值。

**参数**

- `p` `Parsed`：解析结果。
- `name` `Str`：选项长名。

**返回值**

`Str`：选项值；未知或未出现时为空串。
