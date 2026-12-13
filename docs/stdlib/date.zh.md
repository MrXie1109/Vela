## date

```console
vela> import std.date
vela> print(Str(date.from_unix_ms(0).year))
1970
```

### to_unix_ms(d: Date) -> Int
日期转时间戳。

```console
vela> import std.date
vela> print(Str(date.to_unix_ms(date.from_unix_ms(0))))
0
```

### parse(s: Str, fmt: Str) -> Ok(Date) | Err(Str)
按格式串解析。

```console
vela> import std.date
vela> print(Str(date.parse("2024-01-15", "YYYY-MM-DD")))
Ok((year: 2024, month: 1, day: 15, hour: 0, minute: 0, second: 0, ms: 0, weekday: 1, yday: 15))
```

### format(d: Date, fmt: Str) -> Str
按格式串输出。

```console
vela> import std.date
vela> print(Str(date.format(date.from_unix_ms(0), "YYYY-MM-DD")))
1970-01-01
```

### add_ms(d: Date, n: Int) -> Date
加毫秒（可为负）。

```console
vela> import std.date
vela> print(Str(date.add_ms(date.from_unix_ms(0), 86400000).day))
2
```

### add_days(d: Date, n: Int) -> Date
加天。

```console
vela> import std.date
vela> print(Str(date.add_days(date.from_unix_ms(0), 1).day))
2
```

### diff_ms(a: Date, b: Date) -> Int
`a - b` 的毫秒数。

```console
vela> import std.date
vela> print(Str(date.diff_ms(date.from_unix_ms(1000), date.from_unix_ms(0))))
1000
```

### iso(d: Date) -> Str
ISO 8601 输出：`YYYY-MM-DDTHH:MM:SS.mmmZ`。

```console
vela> import std.date
vela> print(Str(date.iso(date.from_unix_ms(0))))
1970-01-01T00:00:00.000Z
```

### is_leap(year: Int) -> Bool
是不是闰年。

```console
vela> import std.date
vela> print(Str(date.is_leap(2024)))
true
```

### days_in_month(year: Int, month: Int) -> Int
这个月有几天。

```console
vela> import std.date
vela> print(Str(date.days_in_month(2024, 2)))
29
```

### weekday_name(d: Date) -> Str
`"Monday"` 这类全名。

```console
vela> import std.date
vela> print(Str(date.weekday_name(date.from_unix_ms(0))))
Thursday
```

### month_name(d: Date) -> Str
`"January"` 这类全名。

```console
vela> import std.date
vela> print(Str(date.month_name(date.from_unix_ms(0))))
January
```

### 格式串占位符

| 占位 | 含义 | 例子 |
|---|---|---|
| `YYYY` | 四位年 | `2024` |
| `MM` | 两位月 | `01` |
| `DD` | 两位日 | `15` |
| `HH` | 两位时（24） | `13` |
| `mm` | 两位分 | `05` |
| `ss` | 两位秒 | `09` |
| `SSS` | 三位毫秒 | `007` |
| `Z` | 字面量 `Z` | `Z` |

解析和格式化用同一套。格式串里其他字符原样保留。

---
