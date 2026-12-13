## csv

```console
vela> import std.csv
vela> print(Str(csv.parse("a,b\n1,2")))
Ok([["a", "b"], ["1", "2"]])
```

### stringify(rows: List(List(Str))) -> Str
Writes the table, quoting fields where needed.

```console
vela> import std.csv
vela> print(Str(csv.stringify([["a", "b"]])))
a,b
```

### parse_with(s: Str, delim: Str) -> Ok(List(List(Str))) | Err(Str)
Same as `parse` with another separator.

```console
vela> import std.csv
vela> print(Str(csv.parse_with("a;b", ";")))
Ok([["a", "b"]])
```

---
