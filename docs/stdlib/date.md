## date

```console
vela> import std.date
vela> print(Str(date.from_unix_ms(0).year))
1970
```

### to_unix_ms(d: Date) -> Int
Date to a timestamp.

```console
vela> import std.date
vela> print(Str(date.to_unix_ms(date.from_unix_ms(0))))
0
```

### parse(s: Str, fmt: Str) -> Ok(Date) | Err(Str)
Parses with the format string.

```console
vela> import std.date
vela> print(Str(date.parse("2024-01-15", "YYYY-MM-DD")))
Ok((year: 2024, month: 1, day: 15, hour: 0, minute: 0, second: 0, ms: 0, weekday: 1, yday: 15))
```

### format(d: Date, fmt: Str) -> Str
Formats with the format string.

```console
vela> import std.date
vela> print(Str(date.format(date.from_unix_ms(0), "YYYY-MM-DD")))
1970-01-01
```

### add_ms(d: Date, n: Int) -> Date
Adds milliseconds; `n` may be negative.

```console
vela> import std.date
vela> print(Str(date.add_ms(date.from_unix_ms(0), 86400000).day))
2
```

### add_days(d: Date, n: Int) -> Date
Adds days.

```console
vela> import std.date
vela> print(Str(date.add_days(date.from_unix_ms(0), 1).day))
2
```

### diff_ms(a: Date, b: Date) -> Int
`a - b` in milliseconds.

```console
vela> import std.date
vela> print(Str(date.diff_ms(date.from_unix_ms(1000), date.from_unix_ms(0))))
1000
```

### iso(d: Date) -> Str
ISO 8601 output: `YYYY-MM-DDTHH:MM:SS.mmmZ`.

```console
vela> import std.date
vela> print(Str(date.iso(date.from_unix_ms(0))))
1970-01-01T00:00:00.000Z
```

### is_leap(year: Int) -> Bool
Whether the year is a leap year.

```console
vela> import std.date
vela> print(Str(date.is_leap(2024)))
true
```

### days_in_month(year: Int, month: Int) -> Int
Number of days in that month.

```console
vela> import std.date
vela> print(Str(date.days_in_month(2024, 2)))
29
```

### weekday_name(d: Date) -> Str
Full name such as `"Monday"`.

```console
vela> import std.date
vela> print(Str(date.weekday_name(date.from_unix_ms(0))))
Thursday
```

### month_name(d: Date) -> Str
Full name such as `"January"`.

```console
vela> import std.date
vela> print(Str(date.month_name(date.from_unix_ms(0))))
January
```

### Format placeholders

| Placeholder | Meaning | Example |
|---|---|---|
| `YYYY` | four-digit year | `2024` |
| `MM` | two-digit month | `01` |
| `DD` | two-digit day | `15` |
| `HH` | two-digit hour (24) | `13` |
| `mm` | two-digit minute | `05` |
| `ss` | two-digit second | `09` |
| `SSS` | three-digit millisecond | `007` |
| `Z` | the literal `Z` | `Z` |

Parsing and formatting share the same set. Any other character is copied as it
is.

---
