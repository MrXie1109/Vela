# Vela 标准库接口

每个函数一行签名、一句说明、一个例子。

约定：

- **集合是第一个参数**：`list.map(xs, f)`、`map.get(m, k, d)`
- **不会失败返回 `T`，可能失败返回 `Ok(T) | Err(Str)`**
- **类型参数写成 `'T`**：`List('T)`、`Map('K, 'V)`
- `1..10` 是惰性 `Range`；`[1..10]` 是 `List`

英文版：[README.md](README.md)

---

## 模块

| 模块 | 函数数 | 内容 |
|---|---|---|
| [list](list.zh.md) | 45 | 列表：映射、过滤、折叠、切片、排序 |
| [string](string.zh.md) | 40 | 字符串：切分、查找、大小写、补齐、解析 |
| [map](map.zh.md) | 17 | 映射表：读写、合并、变换 |
| [math](math.zh.md) | 35 | 数学：三角、对数、取整、数论 |
| [random](random.zh.md) | 5 | 随机数（线程局部发生器，无种子） |
| [fs](fs.zh.md) | 20 | 文件系统：读写、目录、遍历 |
| [path](path.zh.md) | 10 | 路径字符串运算（不碰文件系统） |
| [io](io.zh.md) | 6 | 标准输入输出 |
| [json](json.zh.md) | 6 | JSON 解析与生成 |
| [csv](csv.zh.md) | 3 | CSV 解析与生成（RFC 4180） |
| [time](time.zh.md) | 8 | 时钟与耗时测量 |
| [date](date.zh.md) | 13 | 日期（UTC） |
| [os](os.zh.md) | 9 | 进程与环境 |
| [hash](hash.zh.md) | 4 | 哈希：SHA-256、MD5、CRC-32 |
| [net](net.zh.md) | 9 | HTTP 与 URL 编码 |
| [regex](regex.zh.md) | 8 | 正则（RE2 子集） |

共 16 个模块，**238 个导出函数**；另有 86 个内建（宿主原语，其中 71 个带模块前缀）。

---

## 全局

这些不需要 import。

### length(x) -> Int
`List` / `Tuple` / `Map` / `Str` 的长度。`Str` 按码点算，`Map` 给键数。

```console
vela> print(Str(length([1, 2, 3])))
3
vela> print(Str(length("中文")))
2
```

### append(a: List('T), b: List('T)) -> List('T)
两个列表拼接。两个 `Str` 也能拼接；两类混用报错。

```console
vela> print(Str(append([1, 2], [3])))
[1, 2, 3]
vela> print(Str(append("ab", "cd")))
abcd
```

### Str(x) -> Str
转成字符串。`Float` 用最短可往返表示。

```console
vela> print(Str(Str(42)))
42
vela> print(Str(Str(1.5)))
1.5
```

### Int(x) -> Int
转成整数。`Float` 向零截断；`Str` 必须是合法十进制。

```console
vela> print(Str(Int(3.7)))
3
vela> print(Str(Int(-3.7)))
-3
```

### Float(x) -> Float
转成浮点。

```console
vela> print(Str(Float(2)))
2.0
```

### Bool(x) -> Bool
转成布尔。`Int` 只有 0 给 `false`；`Str` 必须是 `"true"` 或 `"false"`。

```console
vela> print(Str(Bool(0)))
false
vela> print(Str(Bool("true")))
true
```

### print(x)
写到标准输出。入队即返回，顺序由有序队列保证。

```console
vela> print("hi")
hi
```

### assert(cond: Bool, msg: Str)
条件为假时中止并报 `msg`。

    assert(1 + 1 == 2, "math works")

### format(tpl: Str, args: List(Any)) -> Str
`{}` 按顺序替换。只认裸的 `{}`：`{:<8}` 会原样吐出来，多余的实参被静默
丢弃 —— 格式说明符写错不会报错，只会悄悄少东西。

```console
vela> print(Str(format("{} + {} = {}", [1, 2, 3])))
1 + 2 = 3
```

### type(x) -> Type
值的类型。可以和类型名比较；类型值本身也是函数，`Int` / `Float` / `Bool` / `Str`
这四个能直接调用。

```console
vela> print(Str(type(42) == Int))
true
vela> print(Str(type(42)(3.7)))
3
```

### type_of(x) -> Str
值的类型名。

```console
vela> print(Str(type_of(42)))
Int
```

### char_code(c: Str) -> Int
单个字符的 Unicode 码点。

```console
vela> print(Str(char_code("A")))
65
```

### char_from(n: Int) -> Str
码点转字符。

```console
vela> print(Str(char_from(65)))
A
```

---
