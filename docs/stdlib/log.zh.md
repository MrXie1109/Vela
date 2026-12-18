## log

<!-- 由 tools/gen_stdlib_docs.py 从 lib/std/log.vela 的形式化注释自动生成，请勿手改。 -->

## 类型

### Logger

不可变的日志器配置。

## 函数

### logger(min_level: Int = ..., target: Str = ...) -> Logger

创建使用默认模板、不显示时间戳、使用真实时钟的日志器。

**参数**

- `min_level` `Int`：最低输出等级，默认为 INFO。
- `target` `Str`：输出目标，默认为 `auto`。

**返回值**

`Logger`：新日志器配置，模板为 `[{level}] {message}`，clock 为 -1。

### level_name(n: Int) -> Str

把日志等级数值转换为名称。

**参数**

- `n` `Int`：等级数值。

**返回值**

`Str`：n ≤ 0 为 DEBUG，1、2、3 依次为 INFO、WARN、ERROR，其他数值为 `LEVEL(n)`。

### parse_level(s: Str) -> Result(Int)

解析日志等级名称，忽略首尾空白与 ASCII 大小写。

**参数**

- `s` `Str`：等级名称，如 `debug`、`INFO`、`Warn`、`error`。

**返回值**

`Result(Int)`：识别成功为对应等级常量；未知名称（包括额外文字）为 Err(Str)。

### should_log(level: Int, min_level: Int) -> Bool

判断消息等级是否达到最低输出阈值。

**参数**

- `level` `Int`：消息等级。
- `min_level` `Int`：最低输出等级。

**返回值**

`Bool`：level ≥ min_level 时为 true，否则为 false。

### target_for(l: Logger, level: Int) -> Str

决定指定等级的消息应写入哪个标准流。

**参数**

- `l` `Logger`：日志器配置。
- `level` `Int`：消息等级。

**返回值**

`Str`：目标为 `stdout` 或 `stderr` 时照用；否则 WARN 及以上返回 `stderr`，其余返回 `stdout`。

### format_line(l: Logger, level: Int, msg: Str, at_ms: Int) -> Str

按日志器模板渲染一行日志，不写出也不附加换行。

**参数**

- `l` `Logger`：日志器配置，提供模板、时间戳格式与固定时钟。
- `level` `Int`：消息等级，用于展开 `{level}`。
- `msg` `Str`：消息正文，用于展开 `{message}`。
- `at_ms` `Int`：未设置固定时钟时用于 `{time}` 的毫秒时间戳。

**返回值**

`Str`：替换占位符后的文本；启用 timed 时以 `YYYY-MM-DD HH:mm:ss.SSS ` 开头，否则 `{time}` 展开为空串。

### render_line(l: Logger, level: Int, msg: Str, at_ms: Int) -> Str

渲染一行日志文本，不写出。

**参数**

- `l` `Logger`：日志器配置。
- `level` `Int`：消息等级。
- `msg` `Str`：消息正文。
- `at_ms` `Int`：未设置固定时钟时使用的时间戳。

**返回值**

`Str`：与 format_line 相同的格式化文本，不含末尾换行。

### with_level(this: Logger, n: Int) -> (Logger, Logger)

返回修改最低输出等级后的新日志器。

**参数**

- `this` `Logger`：原日志器配置，不会被修改。
- `n` `Int`：新的最低输出等级。

**返回值**

`(Logger, Logger)`：二元组两项都是修改后的新 Logger。

### with_target(this: Logger, target: Str) -> (Logger, Logger)

返回修改输出目标后的新日志器。

**参数**

- `this` `Logger`：原日志器配置，不会被修改。
- `target` `Str`：新的输出目标：`stdout`、`stderr` 或 `auto`。

**返回值**

`(Logger, Logger)`：二元组两项都是修改后的新 Logger。

### with_time(this: Logger, on: Bool) -> (Logger, Logger)

返回开启或关闭时间戳后的新日志器。

**参数**

- `this` `Logger`：原日志器配置，不会被修改。
- `on` `Bool`：true 表示在行首附加时间戳并把 `{time}` 展开为时间文本。

**返回值**

`(Logger, Logger)`：二元组两项都是修改后的新 Logger。

### with_clock(this: Logger, ms: Int) -> (Logger, Logger)

返回设置固定时钟后的新日志器。

**参数**

- `this` `Logger`：原日志器配置，不会被修改。
- `ms` `Int`：固定毫秒时间戳；负数表示使用实时时钟（写出时）或调用方时间（渲染时）。

**返回值**

`(Logger, Logger)`：二元组两项都是修改后的新 Logger。

### with_template(this: Logger, t: Str) -> (Logger, Logger)

返回更换消息模板后的新日志器。

**参数**

- `this` `Logger`：原日志器配置，不会被修改。
- `t` `Str`：新模板，可含 `{level}`、`{message}`、`{time}`。

**返回值**

`(Logger, Logger)`：二元组两项都是修改后的新 Logger。

### enabled(this: Logger, level: Int) -> (Logger, Bool)

查询指定等级是否达到当前日志器的输出阈值。

**参数**

- `this` `Logger`：日志器配置。
- `level` `Int`：要检查的消息等级。

**返回值**

`(Logger, Bool)`：原日志器，以及 level ≥ min_level 的判断结果。

### render(this: Logger, level: Int, msg: Str, at_ms: Int) -> (Logger, Str)

按当前配置渲染一行日志文本，不写出。

**参数**

- `this` `Logger`：日志器配置。
- `level` `Int`：消息等级。
- `msg` `Str`：消息正文。
- `at_ms` `Int`：未设置固定时钟时使用的时间戳。

**返回值**

`(Logger, Str)`：原日志器，以及不含末尾换行的格式化文本。

### log(this: Logger, level: Int, msg: Str) -> (Logger, Bool)

等级达到阈值时格式化并写出日志。

**参数**

- `this` `Logger`：日志器配置，不会被修改。
- `level` `Int`：消息等级。
- `msg` `Str`：消息正文。

**返回值**

`(Logger, Bool)`：原日志器，以及是否实际写出；低于阈值时不格式化也不输出。

### debug(this: Logger, msg: Str) -> (Logger, Bool)

以 DEBUG 等级写出日志。

**参数**

- `this` `Logger`：日志器配置。
- `msg` `Str`：消息正文。

**返回值**

`(Logger, Bool)`：原日志器，以及是否实际写出。

### info(this: Logger, msg: Str) -> (Logger, Bool)

以 INFO 等级写出日志。

**参数**

- `this` `Logger`：日志器配置。
- `msg` `Str`：消息正文。

**返回值**

`(Logger, Bool)`：原日志器，以及是否实际写出。

### warn(this: Logger, msg: Str) -> (Logger, Bool)

以 WARN 等级写出日志。

**参数**

- `this` `Logger`：日志器配置。
- `msg` `Str`：消息正文。

**返回值**

`(Logger, Bool)`：原日志器，以及是否实际写出。

### error(this: Logger, msg: Str) -> (Logger, Bool)

以 ERROR 等级写出日志。

**参数**

- `this` `Logger`：日志器配置。
- `msg` `Str`：消息正文。

**返回值**

`(Logger, Bool)`：原日志器，以及是否实际写出。

### set_level(l: Logger, n: Int) -> Logger

以模块函数形式返回修改最低输出等级后的新日志器。

**参数**

- `l` `Logger`：原日志器配置。
- `n` `Int`：新的最低输出等级。

**返回值**

`Logger`：修改后的新日志器。

### set_target(l: Logger, target: Str) -> Logger

以模块函数形式返回修改输出目标后的新日志器。

**参数**

- `l` `Logger`：原日志器配置。
- `target` `Str`：新的输出目标：`stdout`、`stderr` 或 `auto`。

**返回值**

`Logger`：修改后的新日志器。

### set_time(l: Logger, on: Bool) -> Logger

以模块函数形式返回开启或关闭时间戳后的新日志器。

**参数**

- `l` `Logger`：原日志器配置。
- `on` `Bool`：是否在行首附加时间戳并展开 `{time}`。

**返回值**

`Logger`：修改后的新日志器。

### set_clock(l: Logger, ms: Int) -> Logger

以模块函数形式返回设置固定时钟后的新日志器。

**参数**

- `l` `Logger`：原日志器配置。
- `ms` `Int`：固定毫秒时间戳；负数表示不固定时钟。

**返回值**

`Logger`：修改后的新日志器。

### set_template(l: Logger, t: Str) -> Logger

以模块函数形式返回更换消息模板后的新日志器。

**参数**

- `l` `Logger`：原日志器配置。
- `t` `Str`：新模板，可含 `{level}`、`{message}`、`{time}`。

**返回值**

`Logger`：修改后的新日志器。

### emit(l: Logger, level: Int, msg: Str) -> Logger

尝试按指定等级写出日志，并返回配置不变的日志器。

**参数**

- `l` `Logger`：日志器配置。
- `level` `Int`：消息等级。
- `msg` `Str`：消息正文。

**返回值**

`Logger`：配置不变的日志器；是否写出由阈值决定并在此处被忽略。

## 值

### DEBUG

DEBUG 日志等级常量。

### INFO

INFO 日志等级常量。

### WARN

WARN 日志等级常量。

### ERROR

ERROR 日志等级常量。
