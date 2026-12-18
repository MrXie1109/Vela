## date

<!-- 由 tools/gen_stdlib_docs.py 从 lib/std/date.vela 的形式化注释自动生成，请勿手改。 -->

## 函数

### now() -> Any

读取宿主时钟的当前时刻并换算为 UTC 日期 record。

**返回值**

`Any`：当前 UTC Date record。

### from_unix_ms(ms: Int) -> Any

把 Unix 毫秒时间戳换算为 UTC 日期 record。

**参数**

- `ms` `Int`：自 1970-01-01T00:00:00.000Z 起的毫秒数，可为负。

**返回值**

`Any`：Date record，含 year、month、day、hour、minute、second、ms、weekday、yday。

### to_unix_ms(d: Any) -> Int

把 UTC 日期 record 换算为 Unix 毫秒时间戳。

**参数**

- `d` `Any`：含 year、month、day、hour、minute、second、ms 的日期 record。

**返回值**

`Int`：自 Unix 纪元起的毫秒数；忽略 weekday 与 yday，不校验字段范围。

### parse(s: Str, f: Str) -> Ok(Any) | Err(Str)

按格式模板把文本解析为 UTC 日期 record。

**参数**

- `s` `Str`：要解析的日期文本。
- `f` `Str`：格式模板；占位符 YYYY、MM、DD、HH、mm、ss、SSS，其余字符须与 s 逐字匹配，未出现的字段默认取 1970-01-01T00:00:00.000。

**返回值**

`Ok(Any) | Err(Str)`：成功为含完整日期字段的 Ok(Any)；尾随输入、字面不符、非数字或字段越界为 Err(Str)。

### add_ms(d: Any, n: Int) -> Any

给 UTC 日期加上指定毫秒数并重新换算各字段。

**参数**

- `d` `Any`：起始 UTC 日期 record。
- `n` `Int`：要增加的毫秒数，可为负。

**返回值**

`Any`：偏移后的 UTC Date record。

### add_days(d: Any, n: Int) -> Any

给 UTC 日期加上指定天数并重新换算各字段。

**参数**

- `d` `Any`：起始 UTC 日期 record。
- `n` `Int`：要增加的天数，可为负；一天按 86400000 毫秒计。

**返回值**

`Any`：偏移后的 UTC Date record。

### diff_ms(a: Any, b: Any) -> Int

计算两个 UTC 日期之间的毫秒差。

**参数**

- `a` `Any`：被减的 UTC 日期 record。
- `b` `Any`：要减去的 UTC 日期 record。

**返回值**

`Int`：a 与 b 的毫秒时间戳之差（a - b）。

### iso(d: Any) -> Str

把 UTC 日期格式化为带毫秒和 Z 后缀的 ISO 8601 文本。

**参数**

- `d` `Any`：要格式化的 UTC 日期 record。

**返回值**

`Str`：公元 0 至 9999 年时形如 `YYYY-MM-DDTHH:mm:ss.SSSZ` 的文本；负数年份的 YYYY 会直接夹入负号而不满足该形式。

### is_leap(year: Int) -> Bool

判断公历年份是否为闰年。

**参数**

- `year` `Int`：要判断的年份。

**返回值**

`Bool`：能被 4 整除且不能被 100 整除，或能被 400 整除时为 true。

### days_in_month(year: Int, month: Int) -> Int

返回指定公历月份的天数。

**参数**

- `year` `Int`：年份，用于判断二月是否为闰月。
- `month` `Int`：月份，取值范围为 1 至 12。

**返回值**

`Int`：该月的天数；二月在闰年为 29，平年为 28。

### weekday_name(d: Any) -> Str

取日期 record 的英文星期全名。

**参数**

- `d` `Any`：含 weekday 字段的 UTC 日期 record，0 表示周日。

**返回值**

`Str`：对应 weekday 的英文全名（Sunday 至 Saturday）。

### month_name(d: Any) -> Str

取日期 record 的英文月份全名。

**参数**

- `d` `Any`：含 month 字段的 UTC 日期 record，月份为 1 至 12。

**返回值**

`Str`：对应月份的英文全名（January 至 December）。

## 值

### format

按模板把 UTC 日期渲染为文本的函数值。
