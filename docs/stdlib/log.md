## log

Leveled logging. Configuration lives entirely in values: `Logger` is an
immutable record with no global mutable state, so every call site owns its
logger. Member functions return `(Logger, Bool)`; emitting does not change the
configuration.

Levels: `DEBUG(0) < INFO(1) < WARN(2) < ERROR(3)`. Messages below `min_level`
are dropped without formatting or output.

Targets: `"stdout"` sends everything to stdout; `"stderr"` sends everything to
stderr; `"auto"` sends DEBUG/INFO to stdout and WARN/ERROR to stderr.

The default template is `"[{level}] {message}"` with placeholders `{level}`,
`{message}`, `{time}`. With timed output on, a `YYYY-MM-DD HH:MM:SS.SSS ` prefix
is added (and `{time}` expands to it). A `clock >= 0` pins the millisecond
timestamp (reproducible tests); `clock < 0` uses `time.now_ms()`.

```vela
import std.log

l = log.logger(log.INFO, "stdout")
print(log.render_line(l, log.INFO, "hello", 0))     # [INFO] hello
l.with_template("{level}: {message}")
print(l.render(log.WARN, "careful", 0))             # WARN: careful
l.info("hello")                                     # writes [INFO] hello
```

### Constants
`DEBUG = 0`, `INFO = 1`, `WARN = 2`, `ERROR = 3`.

### logger(min_level: Int = INFO, target: Str = "auto") -> Logger
Creates a logger with default template, no timestamp and live clock.

### level_name(n: Int) -> Str
Name for a level number (`"DEBUG"`, `"INFO"`, `"WARN"`, `"ERROR"`, otherwise
`"LEVEL(n)"`).

### parse_level(s: Str) -> Result(Int)
Parses a level name case-insensitively, trimming whitespace; unknown names
give `Err`.

### should_log(level: Int, min_level: Int) -> Bool
Whether `level` passes the threshold.

### target_for(l: Logger, level: Int) -> Str
Effective destination (`"stdout"` or `"stderr"`) for a level.

### format_line(l: Logger, level: Int, msg: Str, at_ms: Int) -> Str
### render_line(l: Logger, level: Int, msg: Str, at_ms: Int) -> Str
Formats one line without writing it.

### Logger methods

#### l.with_level(n: Int) -> (Logger, Logger)
#### l.with_target(target: Str) -> (Logger, Logger)
#### l.with_time(on: Bool) -> (Logger, Logger)
#### l.with_clock(ms: Int) -> (Logger, Logger)
#### l.with_template(t: Str) -> (Logger, Logger)
Return a copy with that setting changed; the variable receiver is rebound.

#### l.enabled(level: Int) -> (Logger, Bool)
Whether a level would pass the threshold.

#### l.render(level: Int, msg: Str, at_ms: Int) -> (Logger, Str)
Formats one line.

#### l.log(level: Int, msg: Str) -> (Logger, Bool)
Writes the formatted line if the level passes; returns whether it was written.

#### l.debug(msg: Str) -> (Logger, Bool)
#### l.info(msg: Str) -> (Logger, Bool)
#### l.warn(msg: Str) -> (Logger, Bool)
#### l.error(msg: Str) -> (Logger, Bool)
Convenience methods for the four levels.

### Module functions

#### set_level(l: Logger, n: Int) -> Logger
#### set_target(l: Logger, target: Str) -> Logger
#### set_time(l: Logger, on: Bool) -> Logger
#### set_clock(l: Logger, ms: Int) -> Logger
#### set_template(l: Logger, t: Str) -> Logger
Non-method setters returning the new `Logger`.

#### emit(l: Logger, level: Int, msg: Str) -> Logger
Writes through `log` and returns the same-configured `Logger`.
