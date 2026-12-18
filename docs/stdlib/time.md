## time

<!-- 由 tools/gen_stdlib_docs.py 从 lib/std/time.vela 的形式化注释自动生成，请勿手改。 -->

## 函数

### now_ms() -> Int

读取系统墙钟的当前 Unix 时间戳（毫秒）。

**返回值**

`Int`：自 1970-01-01T00:00:00Z 起的毫秒数；会受校时和改钟影响，可能回跳

### now_us() -> Int

读取系统墙钟的当前 Unix 时间戳（微秒）。

**返回值**

`Int`：自 1970-01-01T00:00:00Z 起经过的微秒数；会受校时和改钟影响

### now_ns() -> Int

读取系统墙钟的当前 Unix 时间戳（纳秒）。

**返回值**

`Int`：自 1970-01-01T00:00:00Z 起经过的纳秒数（当前 epoch 下仍在 Int 范围内）；会受校时和改钟影响

### monotonic_ms() -> Int

读取单调时钟的当前毫秒计数，用于测量时间间隔。

**返回值**

`Int`：单调递增的毫秒数，起点任意，保证不倒退；只应作差值使用

### unix_ms() -> Int

unix_ms 是 now_ms 的别名。

**返回值**

`Int`：自 Unix 纪元起的当前毫秒数，语义与 now_ms 相同

### from_unix_ms(ms: Int) -> Any

把 Unix 毫秒时间戳转换为 UTC 日期记录。

**参数**

- `ms` `Int`：自 1970-01-01T00:00:00Z 起的毫秒数，可为负

**返回值**

`Any`：Date record：year、month、day、hour、minute、second、ms、weekday（0 为周日）、yday（从 1 起）

### format_ms(ms: Int, f: Str) -> Str

把 Unix 毫秒时间戳按格式串渲染为 UTC 时间文本。

**参数**

- `ms` `Int`：自 1970-01-01T00:00:00Z 起的毫秒数
- `f` `Str`：格式串，占位符为 YYYY、MM、DD、HH、mm、ss、SSS，其余字符原样输出

**返回值**

`Str`：格式化后的文本，如 "YYYY-MM-DDTHH:mm:ss.SSSZ" 给出 ISO 8601 形式

## 值

### sleep_ms

让当前任务睡眠指定毫秒数，阻塞由调度器登记。
