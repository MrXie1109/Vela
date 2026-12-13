# Vela standard library

One signature, one sentence, one example per function.

Conventions:

- **The collection is the first argument**: `list.map(xs, f)`, `map.get(m, k, d)`
- **A function that cannot fail returns `T`; a function that can fail returns `Ok(T) | Err(Str)`**
- **Type parameters are written `'T`**: `List('T)`, `Map('K, 'V)`
- `1..10` is a lazy `Range`; `[1..10]` is a `List`

Chinese version: [README.zh.md](README.zh.md)

---

## Modules

| Module | Functions | Contents |
|---|---|---|
| [list](list.md) | 45 | Lists: map, filter, fold, slice, sort |
| [string](string.md) | 40 | Strings: split, find, case, pad, parse |
| [map](map.md) | 17 | Maps: read, write, merge, transform |
| [math](math.md) | 35 | Math: trig, log, rounding, number theory |
| [random](random.md) | 5 | Random numbers (thread-local generator, no seed) |
| [fs](fs.md) | 20 | File system: read, write, directories, walk |
| [path](path.md) | 10 | Path string operations (no file system access) |
| [io](io.md) | 6 | Standard input and output |
| [json](json.md) | 6 | JSON parsing and generation |
| [csv](csv.md) | 3 | CSV parsing and generation (RFC 4180) |
| [time](time.md) | 8 | Clock and elapsed time |
| [date](date.md) | 13 | Dates (UTC) |
| [os](os.md) | 9 | Process and environment |
| [hash](hash.md) | 4 | Hashes: SHA-256, MD5, CRC-32 |
| [net](net.md) | 9 | HTTP and URL encoding |
| [regex](regex.md) | 8 | Regular expressions (RE2 subset) |

16 modules, **238 exported functions**; plus 86 builtins (host primitives, 71 of
them module-prefixed).

---

## Globals

These need no import.

### length(x) -> Int
Length of a `List`, `Tuple`, `Map` or `Str`. A `Str` counts code points.

```console
vela> print(Str(length([1, 2, 3])))
3
vela> print(Str(length("中文")))
2
```

### append(a: List('T), b: List('T)) -> List('T)
Concatenates two lists. Also concatenates two `Str`; mixing the two is an error.

```console
vela> print(Str(append([1, 2], [3])))
[1, 2, 3]
vela> print(Str(append("ab", "cd")))
abcd
```

### Str(x) -> Str
Converts to a string. A `Float` uses the shortest round-trip form.

```console
vela> print(Str(Str(42)))
42
vela> print(Str(Str(1.5)))
1.5
```

### Int(x) -> Int
Converts to an integer. A `Float` truncates toward zero; a `Str` must be a valid
decimal.

```console
vela> print(Str(Int(3.7)))
3
vela> print(Str(Int(-3.7)))
-3
```

### Float(x) -> Float
Converts to a float.

```console
vela> print(Str(Float(2)))
2.0
```

### Bool(x) -> Bool
Converts to a bool. An `Int` gives `false` only for 0; a `Str` must be `"true"`
or `"false"`.

```console
vela> print(Str(Bool(0)))
false
vela> print(Str(Bool("true")))
true
```

### print(x)
Writes to standard output. Returns as soon as the write is queued; the ordered
queue keeps the order.

```console
vela> print("hi")
hi
```

### assert(cond: Bool, msg: Str)
Stops with `msg` when `cond` is false.

    assert(1 + 1 == 2, "math works")

### format(tpl: Str, args: List(Any)) -> Str
Replaces each `{}` with the arguments in order. Only the bare `{}` is
recognised: `{:<8}` is emitted verbatim and extra arguments are silently
dropped, so a stray format spec fails quietly rather than loudly.

```console
vela> print(Str(format("{} + {} = {}", [1, 2, 3])))
1 + 2 = 3
```

### type(x) -> Type
The type of a value. Compares with type names; the value itself is callable for
`Int`, `Float`, `Bool` and `Str`.

```console
vela> print(Str(type(42) == Int))
true
vela> print(Str(type(42)(3.7)))
3
```

### type_of(x) -> Str
Name of the type of a value.

```console
vela> print(Str(type_of(42)))
Int
```

### char_code(c: Str) -> Int
Unicode code point of a single character.

```console
vela> print(Str(char_code("A")))
65
```

### char_from(n: Int) -> Str
Character for a code point.

```console
vela> print(Str(char_from(65)))
A
```

---
