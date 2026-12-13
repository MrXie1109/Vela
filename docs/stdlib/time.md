## time

```console
vela> import std.time
vela> print(Str(time.from_unix_ms(0)))
(year: 1970, month: 1, day: 1, hour: 0, minute: 0, second: 0, ms: 0, weekday: 4, yday: 1)
```

### format_ms(ms: Int, fmt: Str) -> Str
Formats a timestamp. Placeholders are listed in [date](date.md).

```console
vela> import std.time
vela> print(Str(time.format_ms(0, "YYYY-MM-DD")))
1970-01-01
```

---
