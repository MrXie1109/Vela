# 16 标准库

## 16.1 总则

16.1.1 标准库分**两层**，界线只有一条：**需要从宿主取得能力的才做成内建。**

a) **内建层**（由实现用宿主语言提供）：文件、网络、时钟、标准流、
   Unicode 码点编解码、数值表示转换、以及值的内部表示（`length`、`type`、
   `map.*`、`set.*`、`index.set`）。
b) **源码层**（用 Vela 自己写）：凡是能由语言自身的表达式表达的——映射、
   过滤、折叠、去空白、替换、拼接、JSON 解析与生成——都在这一层。

16.1.2 源码层**必须**用 Vela 写，**不得**为了性能或其他理由改用内建。
凡是它想要的表达力，语言自己就得有；写不出来是语言的缺陷，不是标准库的
取舍。

16.1.3 两层对使用者是**透明的**：`import std.core (map)` 之后 `map(xs, f)` 能用；
`core.map(xs, f)` 需要整模块导入 `import std.core`（该形式也会绑定导出裸名，见 11.2.5）。

16.1.4 实现**可以**为某些函数同时提供两层版本；源码层**必须**优先生效。

> 这条不是形式主义。一个「遍历要用 C++ 写」的语言，它的宣传语（简单易用、
> 隐式并行）就没有说服力——用户会问「那我为什么不直接用宿主语言」。

16.1.5 内建函数按模块分组。全局函数不需要 `import`；模块函数需要（11.4）。

16.1.6 内建函数的实参在调用前被解析（14.3.1b）。

16.1.7 源码层函数里的诊断**必须**指向它们自己的源文件（例如 `<std:core>:17`），
**不得**指向调用它的用户文件——否则行号会把用户带到错误的地方。

16.1.8 实参类型不符**必须**是运行时诊断：

```
RuntimeError: length: argument must be List, Tuple, Map, Set or Str, got Int (0)
```

16.1.8a 诊断**应当**给出正确的替代写法，而不只是说"你错了"。把 Map 传给
`length` 现在直接给键数。Record 仍然不收：

```
RuntimeError: length: argument must be List, Tuple, Map, Set or Str, got Record
             ((x: 1)); use record.entries(r) then length(...)
```

16.1.9 内建函数**不得**被重新定义或遮蔽。在模块里定义与内建同名的函数是
**诊断**，不是静默忽略——否则那段代码永远不会被调用，而且看起来完全正常：

```
TypeError: definition of `length` is shadowed by a builtin function;
             it can never be called (builtins take priority, see 16.1.9)
```

16.1.9a 带点的内建（`map.get`、`set.add`、`time.sleep_ms`）**不受**这条限制。
模块的定义名不可能带点，而标准库正是用 `get = __builtins.map.get`、
`sleep_ms = __builtins.time.sleep_ms` 这种写法**认领**它们的——那是显式的，
不算遮蔽。这些带点名是内建名，不是模块命名空间：源码层的函数通过
`core.get`、`set.add`、`time.sleep_ms` 调用。

## 16.2 内建表

16.2.1 实现**必须**提供下列 **21** 个内建函数：**10** 个全局名（不需要
`import`）和 **11** 个带点的模块函数（由 `src/runtime/builtins.cpp` 的
`builtin_table` 决定）。「元数」是位置实参个数；「签名」是检查器使用的
参数/返回类型；「阻塞类别」见 16.2.2；「副作用」是 `builtin_table` 的
`effect` 标记，为「是」表示有外部副作用、调用不能任意乱序（当前是
`print` 与 `os.exit`）。

**全局函数（10 个）**

| 名称 | 元数 | 签名 | 阻塞类别 | 副作用 |
|---|---|---:|---|---|
| `length` | 1 | `Any -> Int` | `Fast` | 否 |
| `append` | 2 | `Any, Any -> Any` | `Linear` | 否 |
| `format` | 2 | `Str, List(Any) -> Str` | `Linear` | 否 |
| `format_value` | 2 | `Any, Str -> Str` | `Linear` | 否 |
| `type` | 1 | `Any -> Type` | `Fast` | 否 |
| `print` | 1 | `Any -> Nil` | `Fast` | 是 |
| `assert` | 2 | `Bool, Str -> Nil` | `Fast` | 否 |
| `panic` | 1 | `Str -> Nil` | `Fast` | 否 |
| `char_code` | 1 | `Str -> Int` | `Fast` | 否 |
| `char_from` | 1 | `Int -> Str` | `Fast` | 否 |

**模块函数（11 个）**

带点内建通过 `__builtins.<模块>.<名称>` 取得；标准库在 `lib/std` 里认领
它们，日常写模块导出（例如 `core.get(...)`、`time.sleep_ms(...)`）。

| 模块 | 名称 | 元数 | 签名 | 阻塞类别 | 副作用 |
|---|---|---:|---|---|---|
| `index` | `index.set` | 3 | `List(T) \| Tuple \| Map(K, V), Int \| K, T \| V -> same` | `Linear` | 否 |
| `list` | `list.sort_by` | 2 | `List(T), fn(T) -> Any -> List(T)` | `Slow` | 否 |
| `map` | `map.get` | 3 | `Map(K, V), K, V -> V` | `Fast` | 否 |
| `map` | `map.set` | 3 | `Map(K, V), K, V -> Map(K, V)` | `Linear` | 否 |
| `os` | `os.args` | 0 | `-> List(Str)` | `Fast` | 否 |
| `os` | `os.exit` | 1 | `Int -> Nil` | `Slow` | 是 |
| `set` | `set.add` | 2 | `Set(T), T -> Set(T)` | `Linear` | 否 |
| `set` | `set.from_list` | 1 | `List(T) -> Set(T)` | `Linear` | 否 |
| `set` | `set.has` | 2 | `Set(T), T -> Bool` | `Fast` | 否 |
| `set` | `set.remove` | 2 | `Set(T), T -> Set(T)` | `Linear` | 否 |
| `time` | `time.sleep_ms` | 1 | `Int -> Nil` | `Fast` | 否 |

`Int`、`Float`、`Str`、`Bool`、`List`、`Map`、`Set`、`Tuple`、`Record`、
`Range`、`Bytes`、`Fn`、`Type`、`Any` 是内建**类型名**（保留字），不是内建
函数（5.3.1）；它们在值位置是 Type 值。`Int(x)`、`Float(x)`、`Str(x)`、
`Bool(x)` 是调用 Type 值：零参给该类型的零值，单参做转换；类型值也可以由
`type(v)` 得到并调用（`type(0)(3.7)`）。因此不再提供 `type_of(x)`（写
`Str(type(x))`）、`int_of_float(x)`（写 `Int(x)`）和 `float_of_int(x)`（写
`Float(x)`）。

16.2.2 每个内建函数带一个**阻塞类别**，供调度器使用（13.6.1）：

| 类别 | 含义 |
|---|---|
| `Fast` | 不等待就返回，常数级的少量工作 |
| `Linear` | 工作量与输入规模相关，同样不等待 |
| `Slow` | 可能挂住线程：睡眠、文件、网络 |
| `Unknown` | 未判定 |

> 这不是代价分析。用户代码快不快只由 12.5.5.1 的运行期探针决定。这个类别
> 回答的是一个事实问题：这次调用会不会把线程攥住。

## 16.3 全局函数与类型值

16.3.1 `length(x)` → `Int`

返回 `List` 或 `Tuple` 的元素数、`Map` 的键数、`Set` 的元素数、`Range` 的整数个数、`Str` 的码点数、`Bytes` 的字节数。其他类型是诊断。

```console
vela> length([1, 2, 3])
= 3
vela> length("你好")
= 2
vela> length({"a": 1, "b": 2})
= 2
```

类别：`Fast`。这个标签只告诉调度器这次调用不会挂住线程，不是复杂度论断；
对长 `Str` 求 `length` 照样要数码点。

16.3.2 `append(a, b)`

两个 `List` 时返回拼接结果；两个 `Str` 时返回拼接字符串；两个 `Bytes` 时返回拼接后的字节串。类型不一致是诊断。

```console
vela> append([1], [2])
= [1, 2]
vela> append("ab", "cd")
= "abcd"
```

类别：`Linear`。

16.3.3 类型值调用 `Str(x)`（不是内建函数）

`Str`、`Int`、`Float`、`Bool` 是内建类型名（5.3.1），不是内建函数；它们在
值位置是 Type 值。`Str(x)` 调用这个 Type 值：对 `Str` 返回其本身（不加
引号），对其他类型返回可读表示。`Int(x)`、`Float(x)`、`Bool(x)` 同理：
零参得到该类型的零值，单参做转换。

```console
vela> Str(42)
= "42"
vela> Str([1, 2])
= "[1, 2]"
vela> Str(true)
= "true"
```

16.3.4 `print(x)`

把一个值的文本形式写到标准输出，后跟一个换行。返回未就绪值（14.4.1）。

输出顺序与提交顺序一致，整行原子（14.4.2、14.4.3）。

类别：`Fast`（提交本身）。

16.3.5 `assert(cond, msg)`

`cond` 为 `true` 时返回 `Nil`；否则中止程序，诊断包含 `msg`。签名是
`Bool, Str -> Nil`。

```console
vela> assert(1 + 1 == 2, "arithmetic")
```

类别：`Fast`。

16.3.6 `panic(msg)`

无条件中止程序，诊断包含 `msg`；等价于 `assert(false, msg)`。签名是
`Str -> Nil`（检查器据此推断）；它始终中止，不会正常返回。

类别：`Fast`。

## 16.4 `std.core` 里的 List 函数

`std.core` 是唯一的核心模块：导出下面的 `List` 函数、16.5 的 `Map` 函数，
以及 `Result` 类型与组合子（16.x）。完整清单见
[../stdlib/core.zh.md](../stdlib/core.zh.md)。同名函数按第一个实参的类型
重载（`core.map` 有 `List` 和 `Result` 两版，`core.flatten` 有 `List` 和
`Result` 两版，`core.filter` 有 `List` 和 `Map` 两版）；没有 `core.list.*`
命名空间。

16.4.1 `core.map(xs, f)` → `List`

对每个元素应用 `f`，结果按原顺序。`f` **必须**是一元函数。

16.4.2 `core.filter(xs, f)` → `List`

保留 `f` 返回 `true` 的元素，顺序不变。

16.4.3 `core.zip(xs, ys)` → `List(Tuple)`

按位置配对，长度取两者较短者。

```console
vela> import std.core
vela> core.zip([1, 2], ["a"])
= [(1, "a")]
```

16.4.4 `core.sort_by(xs, f)` → `List`

按 `f(x)` 的升序排序。键**必须**全是数字或全是 `Str`；混合是诊断：

```
RuntimeError: core.sort_by: sort keys mix numbers and strings
```

```console
vela> import std.core
vela> core.sort_by([3, 1, 2], fn(x) = x)
= [1, 2, 3]
```

16.4.5 `core.take(xs, n)` → `List`

取前 `n` 个元素。`n` 为负时按 0 处理；`n` 超过长度时返回全部。

## 16.5 `std.core` 里的 Map 函数

没有 `core.map.*` 命名空间：`core.map` 是被重载的那个函数（映射 `Result` 或
`List`）；下面的 Map 操作都是普通的 `core.` 函数，如 `core.get`、`core.set`。

16.5.1 `m[key]` 取键对应的值；键不存在是运行时诊断。

16.5.2 `m[key] = value` 是重绑定：展开成 `m = core.set(m, key, value)`，
没有可变状态。

16.5.2a `core.get(m, key, default)` 返回键对应的值；不存在时返回 `default`。
`core.set(m, key, value)` → `Map` 返回**新的** `Map`，`m` 不变，键已存在时覆盖。
它们与 `m[key]` / `m[key] = value` 是同一件事，后者是常用写法。

16.5.4 `core.from_entries(pairs)` → `Map`

从 `(key, value)` 对的 `List` 构造 `Map`。键重复时后出现的覆盖先出现的，
位置保留第一次出现的地方。空列表给空 `Map`。

```console
vela> import std.core
vela> core.from_entries([("a", 1), ("b", 2)])
= {"a": 1, "b": 2}
```

需要"两个列表一步构造"时用 `core.from_entries(core.zip(ks, vs))`。

16.5.5 `Map` **有字面量** `{k: v, ...}`，键可以是任意表达式。空 `{}` 是空
`Map`；空 `Set` 字面量是 `{/}`（8.6.5）。

```console
vela> m = {"a": 1, "b": 2}   # {k: v} is a Map literal
m = {"a": 1, "b": 2}
vela> m
= {"a": 1, "b": 2}
vela> {}
= {}
```

16.5.6 `Record` 用圆括号 `(f: v, ...)`，更新用 `(r with f: v)` 或
`r.f = v`。`Record` 的字段名是编译期已知的标识符，`Map` 的键是运行期的值
—— 这是两者语法的分界。

类别：`core.set` 是 `Linear`（它复制 trie 的一条路径）。

> 实现注记：`Map` 是**持久化哈希 trie**（HAMT）。`core.set` 只复制 trie 的
> 一条路径而不是整张表，所以旧 `Map` 依然有效，并与新表共享结构。查找按
> 键的哈希走，是 O(1)，不是扫描。
>
> 由此，`Map` 的遍历顺序（也就是 `Str(m)` 和 `core.keys(m)` 的输出）是 trie
> 的顺序，**不是**插入顺序。同一组键下它稳定，但不带任何含义：程序
> **不得**依赖它。

## 16.6 `std.string`

本模块导出 40 个函数，见 [../stdlib/string.md](../stdlib/string.md)。

16.6.1 `string.split(s, sep)` → `List(Str)`

按分隔符切分。`sep` **必须**非空。

```console
vela> import std.string
vela> string.split("a,b,c", ",")
= Ok(["a", "b", "c"])
```

16.6.2 `string.lower(s)` → `Str`

只把 ASCII 字母转成小写。

16.6.3 `string.parse_int(s)` → `Ok(Int) | Err(Str)`

解析十进制整数。失败时返回 `Err`，内容是失败原因：

- 只有符号位：`sign without digits: -`
- 含非数字字符：`non-digit characters: 12x`
- 超出 `Int` 范围：`out of Int range: 99999999999999999999`

## 16.7 `std.fs`

本模块导出 20 个函数，见 [../stdlib/fs.md](../stdlib/fs.md)。

16.7.1 `fs.read_file(path)` → `Ok(Str) | Err(Str)`

读取整个文件。失败时返回 `Err`，**不**中止（14.5.4）。返回未就绪值
（14.2.1）。

类别：`Slow`。

16.7.2 `fs.write_file(path, content)` → `Ok(Nil) | Err(Str)`

覆盖写入整个文件。返回未就绪值。

16.7.3 `fs.remove_file(path)` → `Ok(Nil) | Err(Str)`

删除文件。

16.7.4 三个操作之间的顺序**只**由前缀 `*` 表达（14.5.2）。

## 16.8 `std.time`

本模块导出 8 个函数，见 [../stdlib/time.md](../stdlib/time.md)。

16.8.1 `time.now_ms()` → `Int`

返回当前时间的毫秒数。具体起点由实现决定；**必须**单调不减（2.4）。

16.8.2 `time.sleep_ms(n)`

发起一个异步睡眠，立即返回未就绪的 `Nil`；需要等待时写 `*time.sleep_ms(n)`。
汇合后得到 `Nil`。

类别：`Fast`（本身不阻塞当前执行体，等待由 `*` 负责）。

16.8.3 `sleep_ms` 的实际精度由宿主决定，**可以**大于 `n`。

## 16.9 内建函数的可观察性质

16.9.1 内建函数**不得**修改任何已存在的值（8.2.1）。

16.9.2 除 16.3.4、16.7 的写操作外，内建函数没有可观察副作用。

16.9.3 内建函数的返回值**可以**是未就绪值（14.2.1）。调用方**不得**依赖
「返回时已经完成」。

## 16.x Result 与跨模块类型

16.x.1 会失败的标准库函数返回 `Ok(T) | Err(Str)`。`Result('T) = Ok(T) | Err(Str)`
只在 `std.core` 声明一次；其他标准库文件从 `std.core` 导入 `Result`
（`import std.core (Result)`），所以它的签名里写的就是 `Result('T)`，不是
`Any`，所有 `Ok` / `Err` 共享同一个类型。

16.x.2 导入模块时，检查器用**那个文件自己的**类型声明去解析它的标注 ——
不这么做的话，`fs.read_file` 的 `Ok(Str)` 会因为当前文件没声明 `Ok` 而退化成
`Any`，模块签名里的 `Result` 就白写了。

16.x.3 模块的类型声明**不**并进当前文件。用户的 `Err` 可能是他自己 ADT 的
构造子，并进来会让 `Err(Empty)` 撞上标准库的 `Err(Str)` —— 误报比漏检糟。
调用方 `match` 解出来的绑定仍然是 `Any`；名字对得上，值类型的精确化不做。
