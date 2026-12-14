# Vela 标准库接口

每个函数一行签名、一句说明、一个例子。

约定：

- **集合是第一个参数**：`core.map(xs, f)`、`core.has(m, k)`
- **不会失败返回 `T`，可能失败返回 `Ok(T) | Err(Str)`**
- **类型参数写成 `'T`**：`List('T)`、`Map('K, 'V)`
- `1..10` 是惰性 `Range`；`[1..10]` 是 `List`

英文版：[README.md](README.md)

---

## 模块

| 模块 | 导出数 | 内容 |
|---|---|---|
| [core](core.zh.md) | 74 | 核心集合：唯一的 `Result(T)` 定义与组合子、List 函数、Map 函数，以及它们之间的重载 |
| [string](string.zh.md) | 40 | 字符串：切分、查找、大小写、补齐、解析 |
| [iter](iter.zh.md) | 23 | 惰性迭代器：构造、变换、终结器（成员方法与模块函数） |
| [set](set.zh.md) | 17 | 内置 `Set` 之上的集合运算：增删、并交差、折叠 |
| [math](math.zh.md) | 35 | 数学：三角、对数、取整、数论 |
| [random](random.zh.md) | 5 | 随机数（线程局部发生器，无种子） |
| [fs](fs.zh.md) | 24 | 文件系统：读写、目录、遍历、通配符查找 |
| [path](path.zh.md) | 12 | 路径字符串运算（不碰文件系统），含相对路径与通配符匹配 |
| [io](io.zh.md) | 6 | 标准输入输出 |
| [json](json.zh.md) | 6 | JSON 解析与生成 |
| [csv](csv.zh.md) | 3 | CSV 解析与生成（RFC 4180） |
| [time](time.zh.md) | 8 | 时钟与耗时测量 |
| [date](date.zh.md) | 13 | 日期（UTC） |
| [os](os.zh.md) | 10 | 进程与环境 |
| [hash](hash.zh.md) | 4 | 哈希：SHA-256、MD5、CRC-32 |
| [crypto](crypto.zh.md) | 4 | SHA-512、HMAC-SHA256、恒定时间比较、安全随机字节 |
| [net](net.zh.md) | 9 | HTTP 与 URL 编码 |
| [url](url.zh.md) | 13 | URL 解析、重建与查询串助手 |
| [regex](regex.zh.md) | 8 | 正则（RE2 子集） |
| [encoding](encoding.zh.md) | 6 | hex、base64、UTF-8 编解码 |
| [memory](memory.zh.md) | 7 | 宿主堆上的可变原子槽位（指针是 `Int`） |
| [serialize](serialize.zh.md) | 2 | 值编码成 `Bytes` / 从 `Bytes` 解码 |
| [stats](stats.zh.md) | 15 | 描述统计与 `Dataset`/`Summary` record |
| [cli](cli.zh.md) | 21 | 命令行参数解析：开关、值选项、帮助 |
| [log](log.zh.md) | 30 | 分级日志，`Logger` 配置不可变 |
| [process](process.zh.md) | 9 | 执行外部命令并捕获状态/标准输出/标准错误 |
| [test](test.zh.md) | 6 | 测试断言：相等、近似、真假（配合 `vela test`） |
| [bench](bench.zh.md) | 1 | 计时助手：`measure` 返回最小/中位/最大耗时（ns） |

共 28 个模块，**411 个导出名**（按 `lib/std/*.vela` 里的 `export` 声明统计，
含类型与构造器）；宿主内建列在下面的「全局」一节与语言参考中。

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
