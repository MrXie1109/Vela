# Vela 语言

> 一份按学习顺序组织的教程。下面每个 `console` 块都是真实的 REPL 会话 ——
> 源码在 `doctest/language/` 里，输出是脚本跑出来的。
> 想要条款级的定义，看 [`spec/`](spec/README.md)。

## 目录

1. [第一个程序](#1-第一个程序)
2. [值](#2-值)
3. [绑定：发射与汇合](#3-绑定发射与汇合)
4. [函数](#4-函数)
5. [数据](#5-数据)
6. [控制流](#6-控制流)
7. [管道](#7-管道)
8. [错误](#8-错误)
9. [模块](#9-模块)
10. [并行](#10-并行)
11. [IO](#11-io)
12. [标准库](#12-标准库)
13. [报错怎么读](#13-报错怎么读)
14. [命令](#14-命令)
15. [语法速查](#15-语法速查)

---

## 1. 第一个程序

[//]: # (language/01.vela)
```console
vela> print("hello")
hello
```

缩进是语法的一部分，两个空格一级。没有分号也没有 `return`：函数体是一个
**表达式**，它的值就是结果。

[//]: # (language/02.vela)
```console
vela> add(a, b) = a + b
add = fn(Any, Any) -> Any
vela> add(1, 2)
= 3
```

---

## 2. 值

十四种，分四组：

| 组 | 值 |
|---|---|
| 标量 | `Int` `Float` `Str` `Bool` `Nil` |
| 容器 | `List` `Tuple` `Record` `Map` `Range` |
| 代数 | `Adt`（`Ok(1)`、`Circle(2.0)`） |
| 可调用 | `Fn` `Builtin` |

[//]: # (language/03.vela)
```console
vela> 42
= 42
vela> 3.14
= 3.14
vela> "hi"
= "hi"
vela> true
= true
vela> [1, 2]
= [1, 2]
vela> (1, "a")
= (1, "a")
vela> ( x: 1 )
= (x: 1)
vela> {}
= {}
vela> 1..3
= 1..3
```

`Int` 是 `Float` 的子类型：需要 `Float` 的地方给 `Int` 没问题，反过来不行。

**值不可变。** 没有原地修改，所有"改"都是造一个新的。

### 标注可选，检查强制

写了的类型会在程序跑起来之前检查：

[//]: # (language/04.vela)
```console
vela> add(a: Int, b: Int) -> Int = a + b
add = fn(Int, Int) -> Int
vela> add("x", 1)
  File "<repl>", line 2
    add("x", 1)
TypeError: call to add: argument 1 expects Int, got Str
```

值在运行时仍然带着自己的类型（`type(a) == Int` 是个直接的问题），泛型也不
实例化：`Result(T)` 里的 `T` 只影响检查器。检查器推不出来的地方给 `Any`，
而不是拒绝编译。

### 类型参数

要表达"任意类型"，写 `'T`。它不需要声明 —— 出现在签名里就是声明，作用域是
那条签名 —— 类型由实参推：

[//]: # (language/05.vela)
```console
vela> head_of(xs: List('T)) -> 'T = xs[0]
head_of = fn(List('T)) -> 'T
vela> head_of([1, 2])
= 1
vela> head_of(["a"])
= "a"
```

推不出来就是错误，不会悄悄退成 `Any`：

[//]: # (language/06.vela)
```console
vela> make() -> 'T = 1
  File "<repl>", line 1
    make() -> 'T = 1
TypeError: type parameter 'T of make is not determined by any argument
```

### 类型是一等对象

`Int` 这样的类型名是**值**，可以传参、可以被调用。零个参数给它自己的零值，
一个参数是转换。正因为类型是普通的值，返回类型可以由参数决定：

[//]: # (language/07.vela)
```console
vela> zero(t: Type) -> t = t()
zero = fn(Type) -> t
vela> zero(Int)
= 0
vela> zero(Float)
= 0.0
vela> zero(Str)
= ""
vela> type(zero(Int))
= Int
vela> make(t: Type) -> List(t) = []
make = fn(Type) -> List(t)
vela> maybe(t: Type) -> t | Nil = Nil
maybe = fn(Type) -> t | Nil
vela> box(t: Type) -> ( v: t ) = ( v: 1 )
box = fn(Type) -> (v: t)
```

`-> t` 写的是参数名，所以返回类型就是传进去的那个类型值。返回位置能写完整
的类型表达式，参数名在里面只是一个原子：

[//]: # (language/08.vela)
```console
vela> make(t: Type) -> List(t) = []
make = fn(Type) -> List(t)
vela> maybe(t: Type) -> t | Nil = Nil
maybe = fn(Type) -> t | Nil
vela> box(t: Type) -> ( v: t ) = ( v: 1 )
box = fn(Type) -> (v: t)
vela> type(make(Int))
= List
```

`t` 一旦绑上，`List(t)` 就是 `List(Int)` —— 把 `make(Int)` 传给要 `List(Str)`
的地方是 `TypeError`，说明它是真替换，不是擦成 `Any`。

零值都是显然的那些：`Int()` 是 `0`、`Str()` 是 `""`、`List()` 是 `[]`、
`Map()` 是 `{}`。Record 和 ADT 没有公认的零值，那些会报错。

### 字符串插值

引号前加 `f` 就是插值：`{...}` 里装任意表达式，`{{` `}}` 是字面花括号。冒号
后面是格式说明符，和 `format` 用同一套规则（见下）。

[//]: # (language/09.vela)
```console
vela> name = "vela"
name = "vela"
vela> f"hello {name}!"
= "hello vela!"
vela> f"{1 + 2} items"
= "3 items"
vela> f"{42:08d}"
= "00000042"
vela> f"{3.14159:.2f}"
= "3.14"
vela> f"{{literal}}"
= "{literal}"
```

---

## 3. 绑定：发射与汇合

`=` 是**发射**：把右边交给执行器，自己往下走。`*` 是**汇合**：在那里等。

[//]: # (language/10.vela)
```console
vela> import std.time
vela> slow() -> Int =
  ...   *time.sleep_ms(50)
  ...   1
  ... a = slow()
slow = fn() -> Int
a = 1
vela> b = slow()
b = 1
vela> a + b
= 2
```

两件没有 `*` 关系的事之间没有顺序。`*` 真正控制的是**等在哪里**：

[//]: # (language/11.vela)
```console
vela> import std.time
vela> tick(n: Int) -> Int =
  ...   *time.sleep_ms(20)
  ...   n
  ... *tick(1)
tick = fn(Int) -> Int
= 1
vela> *tick(2)
= 2
```

写在**语句位置**（独立一行）时，`*` 是屏障：上面两条一个接一个，共 200 毫秒。
写在**绑定位置**时，它跟着右边一起提交 —— `c = *tick(1)` 和 `d = *tick(2)` 是
两个独立的执行单位，一起跑 100 毫秒。要串行就把 `*` 写成独立语句。

一个值只要被**用到** —— 参与算术、当实参、被打印 —— 就一定会等。`*` 也
**不解包**：`r = *fs.read_file(p)` 之后 `r` 仍然是 `Ok(Str)` 或 `Err(Str)`。
要看里面的内容，用 `match` 或者 `?`（第 8 节）。

[//]: # (language/12.vela)
```console
vela> f() = 1
f = fn() -> Any
vela> *f()
= 1
vela> "discarded"
= "discarded"
```

`*f()` 等它完成再丢掉值；`_ = f()` 只发射，不等。

---

## 4. 函数

[//]: # (language/13.vela)
```console
vela> import std.math
vela> double(x: Int) -> Int = x * 2
double = fn(Int) -> Int
vela> hypot(a, b) =
  ...   aa = a * a
  ...   bb = b * b
  ...   math.sqrt(Float(aa + bb))
hypot = fn(Any, Any) -> Any
```

多步骤的体是缩进块，最后一个表达式是结果。lambda 是同一个形状，前面多一个
`fn`：

[//]: # (language/14.vela)
```console
vela> import std.list
vela> [1, 2, 3] |> list.map(fn(x) = x * 2)
= [2, 4, 6]
```

尾调用会被优化；深层非尾递归也不爆栈 —— 执行状态在堆上，不在 C 栈上。

**函数之间可以互相引用，不受书写顺序限制**；**值不行**。`a = b + 1` 而 `b`
写在后面是错误，函数也看不见写在它下面的值。

---

## 5. 数据

### Record

[//]: # (language/15.vela)
```console
vela> ( x: 0.0, y: 0.0 )
= (x: 0.0, y: 0.0)
vela> ( ( x: 0.0, y: 0.0 ) with x: 1.0 )
= (x: 1.0, y: 0.0)
```

字段名是类型的一部分，所以 `type Point = ( x: Float, y: Float )` 之后 `p.x`
在编译期就能解析。`( r with x: 3 )` 只能改**已有**字段，加字段得新建。

### 代数类型

[//]: # (language/16.vela)
```console
vela> type Shape = Circle(Float) | Rect(Float, Float) | Empty
vela> area(s: Shape) -> Float =
  ...   match s
  ...     Circle(r) => 3.14159 * r * r
  ...     Rect(w, h) => w * h
  ...     Empty => 0.0
area = fn(Shape) -> Float
```

零参数构造器写 `Empty`，**不是** `Empty()`。

### 同名构造器

**两个类型可以有同名构造器。** `type A = Dup(Int)` 和 `type B = Dup(Str)` 可
以共存，`Dup` 按上下文分辨归属 —— 有期望类型就按它，没有就按实参类型。模式
里同理：匹配一个 `A` 的值，选中 `A` 的 `Dup`：

[//]: # (language/17.vela)
```console
vela> type A = Dup(Int)
vela> type B = Dup(Str)
vela> g(a: A) -> A = a
g = fn(A) -> A
vela> h(b: B) -> B = b
h = fn(B) -> B
vela> g(Dup(1))
= Dup(1)
vela> h(Dup("x"))
= Dup("x")
```

### 泛型

[//]: # (language/18.vela)
```console
vela> type Result(T) = Ok(T) | Err(Str)
vela> Ok(1)
= Ok(1)
vela> type(Ok("s"))
= Ok
```

类型参数只为检查器存在，运行时什么都不实例化。

### List 与 Range

[//]: # (language/19.vela)
```console
vela> [1..5]
= [1, 2, 3, 4, 5]
vela> 1..5
= 1..5
vela> type(1..5)
= Range
vela> length(1..5)
= 5
vela> for x in 1..5 => x * x
= [1, 4, 9, 16, 25]
```

`[1..10]` 造一张列表；`1..10` 是**惰性 `Range`**，只记住两个端点。区间两端
都闭，迭代时按索引走 —— 造一个 `1..1000000` 不花任何代价。

### Map

`Map` 是**持久化哈希 trie**。`{ k: v }` 是字面量，键可以是任意表达式。
`map.get` 和 `map.set` 都是 O(log32 n) —— `set` 只复制一条路径。

[//]: # (language/20.vela)
```console
vela> {"a": 1, "b": 2}
= {"a": 1, "b": 2}
vela> import std.map
vela> map.set({"a": 1}, "b", 2)
= {"a": 1, "b": 2}
vela> map.get({"a": 1}, "a", 0)
= 1
```

遍历 Map 产出的是 `(key, value)` 元组：`for (k, v) in m => …`。写成
`for x in m` 拿到的是那个元组，不是键 —— 这个坑很容易踩。

迭代顺序是**哈希顺序，不是插入顺序** —— 内容相同的两条 Map 一定打印一样，
而"谁先插的"不是值的一部分。键只有 `Int` / `Str` / `Bool` 有哈希，其它类型
落进同一个桶，`get` 会退化成线性。

### Tuple

[//]: # (language/21.vela)
```console
vela> t = (1, "a")
t = (1, "a")
vela> t[0]
= 1
vela> describe(t: (Int, Str)) -> Str =
  ...   match t
  ...     (n, s) => s
describe = fn((Int, Str)) -> Str
```

定长，可以下标；拆开更常用 `match`。

---

## 6. 控制流

### if

[//]: # (language/22.vela)
```console
vela> c = 1
c = 1
vela> if c > 0 then "pos" else "neg"
= "pos"
vela> if c > 0 then 1
= 1
vela> if c > 0 then 1 else "s"
= 1
```

缺 `else` 等价于 `else Nil`，所以类型是 `Int | Nil`。两支类型不同也合法，
结果是**联合类型**。

### match

[//]: # (language/23.vela)
```console
vela> describe(n: Int) -> Str =
  ...   match n
  ...     0 => "zero"
  ...     x if x > 10 => "big"
  ...     _ => "other"
  ... describe(0)
describe = fn(Int) -> Str
= "zero"
vela> describe(11)
= "big"
```

分支用 `=>`（`->` 只给返回标注用）。和 `if` 不同，**所有分支必须返回同一个
类型** —— `Ok(x) => [1]` 配 `Err(e) => Nil` 是 `TypeError`，而同样的两支写成
`if` 却会合成联合类型。可以写 or-pattern：
`Circle(_) | Square(_) => …`。**不检查穷尽性** —— 漏了分支是运行时错误。
`_` 必须放最后，否则它后面的分支永远跑不到。

### for

[//]: # (language/24.vela)
```console
vela> for x in [1, 2, 3] => x * x
= [1, 4, 9]
vela> for x in [1, 2, 3, 4] if x % 2 == 0 => x
= [2, 4]
vela> for x in [1, 2, 3], acc = 0 => acc + x
= 6
vela> for a in [1, 2], b in [10, 20] => a + b
= [11, 22]
```

四种形态：映射、过滤（`if` 守卫）、累积（`acc =`）、zip（多个 `in` 子句，
长度取短的）。要笛卡尔积就嵌套。

### break 与 continue

[//]: # (language/25.vela)
```console
vela> for x in [1..100] => if x >= 5 then break else x * 2
= [2, 4, 6, 8]
vela> for x in [1..6] => if x % 2 == 0 then continue else x
= [1, 3, 5]
```

作用在最近的一层循环上，而且**不产生值** —— `if c then break else x` 的类型
就是 `x` 那一支的类型。把它们用在需要值的地方（绑定、实参、元素、操作数）
是错误。

### while

[//]: # (language/26.vela)
```console
vela> i = 100
i = 100
vela> r = while i < 3, i = 0 => i += 1
r = 3
vela> (r, i)
= (3, 100)
```

逗号后面是循环变量的**初值**，它在循环之前求值一次，看到的是外层那个 `i`。
`cond` 和 `step` 里的名字是**循环变量**。循环结束后外层 `i` 不变 —— 这就是
要写 `r = while …` 的原因。

不带循环变量就是死循环：`while j < 3 => j += 1` 里的 `j` 是块内绑定，下一轮
的条件看不到它。不带变量的循环只用于纯副作用（`while has_more() => process()`）。

### 增量与位运算

[//]: # (language/27.vela)
```console
vela> n = 10
n = 10
vela> n += 5
n = 15
vela> n &= 6
n = 6
vela> 6 << 2
= 24
vela> 1 << 70
= 1180591620717411303424
```

`+=` `-=` `*=` `/=` `%=` `^=` `&=` `|=` 是 `名字 = 名字 OP 值` 的糖。

位运算 `&` `|` `^` `<<` `>>` 只对整数定义，而且要求非负 —— 负数没有约定的
补码读法，与其猜不如报错。左移超过 64 位会**升级成大整数**，所以 `1 << 70`
是精确的。优先级和 C 一致：`2 * 3 | 1` 是 `(2 * 3) | 1` = 7，`|` `^` `&`
比比较松、比 `..` 紧。

---

## 7. 管道

[//]: # (language/28.vela)
```console
vela> import std.list
vela> [1, 2, 3, 4] |> list.filter(fn(x) = x % 2 == 0) |> list.map(fn(x) = x * x)
= [4, 16]
```

`a |> f(b)` 就是 `f(a, b)`。`|>` 写在行尾时这一行会续下去。

---

## 8. 错误

没有异常，也没有 `throw`。错误是**值**：

[//]: # (language/29.vela)
```console
vela> import std.string
vela> string.parse_int("42")
= Ok(42)
vela> match string.parse_int("x")
  ...   Ok(n) => print(Str(n))
  ...   Err(e) => print("failed: " + e)
failed: non-digit characters: x
```

`*` 只等待，不解包。`?` 是"成功就取值，否则把这个 `Err` 从当前函数返回"的
缩写：

[//]: # (language/30.vela)
```console
vela> import std.fs
vela> *fs.read_file("nope.txt")
= Err("open failed: nope.txt")
vela> load(p: Str) -> Result(Str) =
  ...   text = fs.read_file(p)?
  ...   Ok(text)
load = fn(Str) -> Result(Str)
```

只有 `Ok(...)` 会被解包，别的值原样返回。

---

## 9. 模块

[//]: # (language/31.vela)
```console
vela> import std.list
vela> import std.string (trim)
vela> trim("  hi  ")
= "hi"
```

**点名导入会覆盖同名的全局内建。** 执行 `import std.date (format)` 之后，
`format` 被绑定为日期格式化函数，而非全局的模板格式化函数。此时调用
`format("{}", [1])` 会在**标准库内部**失败：错误信息指向 `date.vela`，且不包含
任何关于名字冲突的说明。不带括号的 `import std.date` 不存在该问题，它只绑定
模块名，全局 `format` 保持有效。为消除歧义，应使用模块前缀而非点名导入：
`date.format(...)`、`time.format_ms(...)`。

导入形式决定绑定了哪些名字。`import std.list` 只绑定模块名，导出的成员通过
`list.map(...)` 访问；`import std.list (map, filter)` 将点名的成员绑定为可直接
使用的名字。路径导入 `import "./util"` 是**平铺导入**：被导入模块导出的全部
名字直接绑定到本模块作用域，这些名字不在本文件的语法树内，因此该文件不进行
未定义名字检查；`import "./util" as u` 只绑定 `u`。相对路径相对发起导入的
文件所在目录解析。

模块里写 `export helper` 暴露一个名字。`std.` 开头的是标准库，其余按路径找
`.vela` 文件。

---

## 10. 并行

并行是自动的，而且**不改变结果**。顺序只由 `*` 表达。

[//]: # (language/32.vela)
```console
vela> heavy(n: Int) -> Int = n * 1000
heavy = fn(Int) -> Int
vela> a = heavy(1)
a = 1000
vela> b = heavy(2)
b = 2000
vela> *print(Str(a + b))
3000
```

两种慢，两套机制：

- **计算型**（大循环、深递归）占着 CPU。执行体按**最多 5 毫秒的时间片**
  轮转，于是一个跑十秒的循环不会让别的活饿死。
- **阻塞型**（`sleep_ms`、读文件、HTTP）压根不占 CPU。执行体发起时立刻挂起，
  底层就绪了才唤醒。

一个主线程加若干附线程干活。工作单元叫 **navis**（可挂起的执行体，带自己的
栈），线程叫 **nauta**。交接是一次指针移动，不复制栈；navis 之间没有共享可
变数据，所以不需要锁。

### 交还时间片

时间片是一份**预算**，而代码有时比时钟更清楚实际的工作量。`yield` 是一条语句，
用于交还当前时间片尚未使用的部分：

```vela
busy(n: Int) -> Int =
  for i in [0..n] =>
    yield
  n
```

它不改变程序的计算结果：结果与顺序一致，其后的代码照常执行。它不是协程，
没有输入也没有输出，无法被等待。它唯一的语义是：当前 5 毫秒自该语句起不再
计入。

[//]: # (language/36.vela)
```console
vela> xs = for i in [0..3] => yield
xs = [Nil, Nil, Nil, Nil]
vela> length(xs)
= 4
```

适用场合有两类：一段计算量明确偏大的逻辑，以及本质上是等待的循环（反复检查
某个标志位直到其状态改变）。两者的共同点是，时间片会被消耗在并非计算的工作
上。对普通代码无需使用：5 毫秒规则已经为每个执行体设定了上界。

`--explain` 报告实际发生了什么：

[//]: # (language/33.vela)
```console
vela> import std.time
vela> a = time.sleep_ms(10)
a = Nil
vela> b = time.sleep_ms(10)
b = Nil
vela> *print("x")
x
```

加 `--explain` 跑，stderr 上会有 `binds`、`for`、`navis`、`slice`、`nauta`、
`code`、`cache`、`live`、`io`、`wall` —— 多少绑定是异步的、`for` 分了几片、
平均每片多长、峰值几个线程在忙。

---

## 11. IO

IO 是发射的：调用立刻返回一个未就绪值，不等外部设备。

[//]: # (language/34.vela)
```console
vela> import std.fs
vela> *fs.write_file("build/doctest-a.txt", "hello")
= Ok(Nil)
vela> *fs.read_file("build/doctest-a.txt")
= Ok("hello")
```

顺序有保证：`print` 的输出按提交顺序，每行原子，两行不会交错。未完成的 IO
在进程退出前排空。**实参会等，副作用不等** —— `print(x)` 里的 `x` 会被求值，
但 `print` 本身不等写完就返回。

---

## 12. 标准库

238 个导出函数，分 16 个模块。大部分是 `lib/std/` 里的普通 Vela 源码。

| 模块 | 内容 |
|---|---|
| 全局 | `length` `append` `Str` `print` `assert` `format` `char_code` `char_from` |
| `list` | `map` `filter` `fold` `reverse` `take` `drop` `concat` `any` `all` `find` `contains` `index_of` `zip` `sort` `sort_by` |
| `string` | `split` `join` `trim` `upper` `lower` `replace` `starts_with` `ends_with` `contains` `chars` `parse_int` `parse_float` |
| `map` | `get` `set` `keys` `values` `has` `remove` `merge` `filter` `from_entries` |
| `math` | `abs` `min` `max` `floor` `ceil` `round` `sqrt` `pow` |
| `json` | `parse` `stringify` `pretty` `get_path` `merge` |
| `fs` | `read_file` `write_file` `remove_file` `exists` `list_dir` |
| `io` | `read_line` `write_err` |
| `time` | `now_ms` `now_us` `now_ns` `monotonic_ms` `sleep_ms` `unix_ms` |
| `net` | `get` `post` `head` `request` `download` |
| `path` | `join` `dirname` `basename` `ext` `normalize` |
| `os` | `args` `env` `cwd` `chdir` `pid` `platform` `hostname` `exit` |
| `date` | 基于 epoch 毫秒的 UTC 日历运算 |
| `hash` | `sha256` `sha256_file` `md5` |
| `regex` | `is_match` `find` `capture` `capture_all` `split` `replace` |
| `csv` | `parse` `parse_with` `stringify` |
| `random` | `int` `float` `bool` `choice` `shuffle` |

集合永远是第一个实参：`list.map(xs, f)`、`map.get(m, k, d)`、
`string.split(s, sep)`。不会失败的返回 `T`，可能失败的返回
`Ok(T) | Err(Str)`。

[//]: # (language/35.vela)
```console
vela> import std.list
vela> import std.string
vela> list.map([1, 2], fn(x) = x * 2)
= [2, 4]
vela> string.trim("  hi  ")
= "hi"
vela> format("{} + {} = {}", [1, 2, 3])
= "1 + 2 = 3"
```

完整签名见 [`stdlib/`](stdlib/README.md)。

---

## 13. 报错怎么读

跑起来之后出的事，照 Python 的样子来：

```
Traceback (most recent call last):
  File "demo.vela", line 5, in main
    print(Str(1 / 0))
RuntimeError: division by zero
```

最外层在前。每一帧是一行 `File "…", line N, in 名字`，下面跟那一行源码。
**跑起来之前**出的事没有调用栈，只有位置：

```
  File "demo.vela", line 2
    add("x", 1)
TypeError: call to add: argument 1 expects Int, got Str
```

| 异常 | 什么时候 |
|---|---|
| `SyntaxError` | 这一行读不懂 |
| `TypeError` | 类型对不上（调用、返回、字段） |
| `RuntimeError` | 跑的时候出事（除零、越界、没有匹配的 `match` 分支） |

标准库里抛出的错误指向标准库自己的文件，比如 `lib/std/string.vela`。常见
消息见第 15 节末尾。

---

## 14. 命令

```sh
vela                        # 进 REPL
vela 程序.vela              # 跑一个文件
vela 程序.vela --explain    # 附带调度统计（走 stderr）
vela 程序.vela --no-cache   # 不走编译缓存
vela lex 程序.vela          # 打印 token 流
vela --version
```

REPL 里需要接续时提示符变成 `  ...`，**空行结束这一段**。文件里能做的都能做，
区别是每段输入是独立的作用域边界 —— 第一段里写的函数不知道后面会有谁。

| 命令 | 作用 |
|---|---|
| `:env` | 列出当前绑定 |
| `:clear` | 清空环境 |
| `:help` | 提示 |
| `:quit` | 退出 |

---

## 15. 语法速查

> 清单，不是可运行的程序。

```text
# 定义
f(a, b) = a + b
g(a: Int) -> Int = a * 2
main() = print("hi")

# 类型
type Point = ( x: Float, y: Float )
type Shape = Circle(Float) | Rect(Float, Float) | Empty
type Result(T) = Ok(T) | Err(Str)

# 绑定
x = expr            # 发射：不等
y = *expr           # 汇合：等它算完
*x                  # 裸汇合（丢掉值）
_ = expr            # 发射并丢掉

# 函数值
double = fn(x) = x * 2

# 控制
if c then a else b
if c then a                     # 等价于 else Nil
match x
  0 => "zero"
  n if n > 10 => "big"
  _ => "other"

for x in xs => f(x)                       # 映射 -> List
for x in xs if p(x) => f(x)               # 过滤
for x in xs, acc = 0 => acc + x           # 累积
for a in xs, b in ys => (a, b)            # zip
for x in xs => if x > 9 then break else x # 提前退出
for x in xs => if odd(x) then continue else x

i = 0
i = while i < 10, i = 0 => i += 1
while has_more() => step()

yield                                     # 交还当前时间片剩下的部分

# 增量
n += 1   n -= 1   n *= 2   n /= 2   n %= 3   n ^= 2   n &= 3   n |= 4

# 位运算（只对整数，非负；大整数一样支持）
a & b    a | b    a ^ b    a << n    a >> n
1 << 70                  # 溢出升级成 BigInt

# 区间
1..10                    # 惰性 Range
[1..10]                  # List

# 管道
x |> f(y)                                  # f(x, y)

# 模块
import std.list
import std.list (map, filter)
import "./util" as u
export name

# 字面量
42   3.14   "str"   true   Nil
[1, 2]   [1..5]   (1, "a")   (x: 1)   {k: v}
f"hi {name}, {n} items"         # 插值
f"{x:>8.2f}"                     # 格式说明符，和 format() 同一套
f"literal {{braces}}"            # {{ }} 转义

# 类型查询与转换
type(a) == Int          # 标量和容器给类型名
type(Ok(1)) == Ok       # ADT 给构造器名
Str(42)   Int(3.7)   Float(2)   Bool(1)
type(0)(3.7)            # 类型值本身可调用

# 类型参数：单引号开头，靠实参推，不用声明
id(x: 'T) -> 'T = x

# 错误传播
text = fs.read_file(p)?     # Err 从当前函数返回
```

### 常见错误

| 消息 | 意思 |
|---|---|
| `undefined name: x` | 用了没绑定的名字 |
| `used before its definition: b` | 值不能前向引用 |
| `no match arm matched X` | `match` 没覆盖这个形状 |
| `record has no field z (only ( x: Int ))` | 字段名打错；括号里是这个类型有哪些字段 |
| `` this module has no member `flter` (did you mean `filter`?) `` | 没有这个导出 |
| `list index must be Int, got Float` | 下标必须是整数 |
| `division by zero` | 整数除以零 |
| `indentation must be a multiple of 2 spaces` | 缩进两个空格一级 |
| `full-width '>' (U+FF1E)` | 把全角字符当代码了 |
| `` `break` is control flow, not a value `` | `break`/`continue` 用在了需要值的地方 |
