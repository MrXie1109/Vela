## log

分级日志。配置全在值里：`Logger` 是不可变 record，没有全局可变状态，每个调用点
自己拿着自己的 logger。成员函数返回 `(Logger, Bool)`，写日志不改配置。

等级：`DEBUG(0) < INFO(1) < WARN(2) < ERROR(3)`。低于 `min_level` 的消息直接
丢掉，既不格式化也不输出。

目标：`"stdout"` 全部写 stdout；`"stderr"` 全部写 stderr；`"auto"` 让
DEBUG/INFO 走 stdout，WARN/ERROR 走 stderr。

默认模板 `"[{level}] {message}"`，可用占位符 `{level}`、`{message}`、`{time}`。
开启时间戳时行首加 `YYYY-MM-DD HH:MM:SS.SSS ` 前缀（`{time}` 也展开成它）。
`clock >= 0` 时用固定毫秒时间戳（测试可复现）；`clock < 0` 时取 `time.now_ms()`。

```vela
import std.log

l = log.logger(log.INFO, "stdout")
print(log.render_line(l, log.INFO, "hello", 0))     # [INFO] hello
l.with_template("{level}: {message}")
print(l.render(log.WARN, "careful", 0))             # WARN: careful
l.info("hello")                                     # 写出 [INFO] hello
```

### 常量
`DEBUG = 0`、`INFO = 1`、`WARN = 2`、`ERROR = 3`。

### logger(min_level: Int = INFO, target: Str = "auto") -> Logger
创建 logger：默认模板、不开时间戳、使用真实时钟。

### level_name(n: Int) -> Str
等级数字转名字（`"DEBUG"`、`"INFO"`、`"WARN"`、`"ERROR"`，其他给
`"LEVEL(n)"`）。

### parse_level(s: Str) -> Result(Int)
解析等级名，忽略大小写并去掉首尾空白；未知名字给 `Err`。

### should_log(level: Int, min_level: Int) -> Bool
该等级能否通过阈值。

### target_for(l: Logger, level: Int) -> Str
某等级实际去的目标（`"stdout"` 或 `"stderr"`）。

### format_line(l: Logger, level: Int, msg: Str, at_ms: Int) -> Str
### render_line(l: Logger, level: Int, msg: Str, at_ms: Int) -> Str
只格式化一行，不写出。

### Logger 方法

#### l.with_level(n: Int) -> (Logger, Logger)
#### l.with_target(target: Str) -> (Logger, Logger)
#### l.with_time(on: Bool) -> (Logger, Logger)
#### l.with_clock(ms: Int) -> (Logger, Logger)
#### l.with_template(t: Str) -> (Logger, Logger)
返回改过该项配置的副本；变量接收者会被重绑。

#### l.enabled(level: Int) -> (Logger, Bool)
该等级能否通过阈值。

#### l.render(level: Int, msg: Str, at_ms: Int) -> (Logger, Str)
格式化一行。

#### l.log(level: Int, msg: Str) -> (Logger, Bool)
等级通过就写出格式化后的行；返回是否真的写出。

#### l.debug(msg: Str) -> (Logger, Bool)
#### l.info(msg: Str) -> (Logger, Bool)
#### l.warn(msg: Str) -> (Logger, Bool)
#### l.error(msg: Str) -> (Logger, Bool)
四个等级的便捷方法。

### 模块函数

#### set_level(l: Logger, n: Int) -> Logger
#### set_target(l: Logger, target: Str) -> Logger
#### set_time(l: Logger, on: Bool) -> Logger
#### set_clock(l: Logger, ms: Int) -> Logger
#### set_template(l: Logger, t: Str) -> Logger
非方法形式的 setter，返回新 `Logger`。

#### emit(l: Logger, level: Int, msg: Str) -> Logger
经 `log` 写出后返回配置不变的 `Logger`。
