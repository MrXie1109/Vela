# Vela standard library

The module pages are generated from the formal `# ====================` comments in `lib/std/*.vela` by `tools/gen_stdlib_docs.py`. Edit the source comments, then rerun the generator.

Conventions:

- **The collection is the first argument**: `core.map(xs, f)`, `core.has(m, k)`
- **A function that cannot fail returns `T`; a function that can fail returns `Ok(T) | Err(Str)`**
- **Type parameters are written `'T`**: `List('T)`, `Map('K, 'V)`
- `1..10` is a lazy `Range`; `[1..10]` is a `List`

Chinese version: [README.zh.md](README.zh.md)

---

## Modules

| Module | Exports | Contents |
|---|---|---|
| [core](core.md) | 74 | Core collections: the single `Result('T)` definition and its combinators, List functions, Map functions, and the overloads between them |
| [string](string.md) | 40 | Strings: split, find, case, pad, parse |
| [iter](iter.md) | 23 | Lazy iterators: constructors, transforms, terminals (methods and module functions) |
| [set](set.md) | 17 | Set operations over the built-in `Set`: add, remove, union, intersect, fold |
| [math](math.md) | 35 | Math: trig, log, rounding, number theory |
| [random](random.md) | 5 | Random numbers (thread-local generator, no seed) |
| [fs](fs.md) | 24 | File system: read, write, directories, walk, glob |
| [path](path.md) | 12 | Path string operations (no file system access), including relative and match_glob |
| [io](io.md) | 6 | Standard input and output |
| [json](json.md) | 6 | JSON parsing and generation |
| [csv](csv.md) | 3 | CSV parsing and generation (RFC 4180) |
| [time](time.md) | 8 | Clock and elapsed time |
| [date](date.md) | 13 | Dates (UTC) |
| [os](os.md) | 10 | Process and environment |
| [hash](hash.md) | 4 | Hashes: SHA-256, MD5, CRC-32 |
| [crypto](crypto.md) | 4 | SHA-512, HMAC-SHA256, constant-time compare, secure random bytes |
| [net](net.md) | 9 | HTTP and URL encoding |
| [url](url.md) | 13 | URL parsing, rebuilding and query helpers |
| [regex](regex.md) | 8 | Regular expressions (RE2 subset) |
| [encoding](encoding.md) | 6 | Hex, base64 and UTF-8 encoding/decoding |
| [memory](memory.md) | 7 | Mutable atomic cells on the host heap (pointer is an `Int`) |
| [serialize](serialize.md) | 2 | Encode values to `Bytes` and decode them back |
| [stats](stats.md) | 15 | Descriptive statistics and `Dataset`/`Summary` records |
| [cli](cli.md) | 21 | Command-line argument parsing: flags, options, help |
| [log](log.md) | 30 | Leveled logging with immutable `Logger` configuration |
| [process](process.md) | 9 | Run external commands and capture status/stdout/stderr |
| [test](test.md) | 6 | Test assertions: equality, approximate, booleans (for `vela test`) |
| [bench](bench.md) | 1 | Timing helper: `measure` returns min/median/max nanoseconds |

28 modules, **411 exported names** (counted from `export` declarations in
`lib/std/*.vela`, including types and constructors); host builtins are listed
under Globals below and in the language reference.

---

## Globals

These need no import.

### length(x) -> Int
Length of a `List`, `Tuple`, `Map`, `Set`, `Str`, `Bytes` or `Range`. A `Str` counts code points.

```console
vela> print(Str(length([1, 2, 3])))
3
vela> print(Str(length("中文")))
2
```

### append(a: List('T), b: List('T)) -> List('T)
Concatenates two lists. Also concatenates two `Str` or two `Bytes`; mixing kinds is an error.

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
Replaces each `{[index][:spec]}` with the matching argument. Supports fill,
alignment (`<`, `>`, `^`), sign, `#`, zero padding, width, precision and the
types `b B o d x X a A e E f F g G s`. Use `{{` / `}}` for literal braces.
A malformed spec, missing argument or unused argument returns `Err(Str)` (or
panics when the result is not checked).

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
