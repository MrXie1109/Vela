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

缩进是语法的一部分：同一块内要求对齐，空格和 Tab 都可以，推荐每层两个空格。没有分号也没有 `return`：函数体是一个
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

十六种，分五组：

| 组 | 值 |
|---|---|
| 标量 | `Int` `Float` `Str` `Bool` `Nil` `Bytes` |
| 容器 | `List` `Tuple` `Record` `Map` `Set` `Range` |
| 代数 | `Adt`（`Ok(1)`、`Circle(2.0)`） |
| 可调用 | `Fn` `Builtin` |
| 类型 | `Type` |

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

函数体、契约和默认值里也能读模板参数：`'T` 是本次调用根据实参推出来的
Type 值。`List('T)` 这类嵌套标注从元素推；空容器等推不出来的情况给 `Any`。

[//]: # (language/type_params_read.vela)
```console
vela> describe(n: 'T) = print('T)
describe = fn('T) -> Any
vela> describe(42)
Int
vela> describe("hi")
Str
vela> head_type(xs: List('T)) = print('T)
head_type = fn(List('T)) -> Any
vela> head_type([1, 2])
Int
```

### 类型是一等对象

`Int` 这样的内建类型名是**保留字**，也是 Type 值（不是内建函数）：可以传参、
可以被调用。零个参数给它自己的零值，一个参数是转换。正因为类型是普通的值，
返回类型可以由参数决定：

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
vela> maybe(t: Type) -> t | Nil = nil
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
vela> maybe(t: Type) -> t | Nil = nil
maybe = fn(Type) -> t | Nil
vela> box(t: Type) -> ( v: t ) = ( v: 1 )
box = fn(Type) -> (v: t)
vela> type(make(Int))
= List
```

`t` 一旦绑上，`List(t)` 就是 `List(Int)` —— 把 `make(Int)` 传给要 `List(Str)`
的地方是 `TypeError`，说明它是真替换，不是擦成 `Any`。

零值都是显然的那些：`Int()` 是 `0`、`Str()` 是 `""`、`List()` 是 `[]`、
`Map()` 是 `{}`，`Set()` 是 `{/}`。Record 和 ADT 没有公认的零值，那些会报错。
一个参数是转换：`Int(3.7)` 是 `3`、`Float(2)` 是 `2.0`、`Str(42)` 是
`"42"`、`Bool(1)` 是 `true`。这些是 Type 值调用，不是内建函数。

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

### Bytes

字节串用 `b"..."`，没有插值；下标得到 0–255 的 `Int`，`append` 拼接，`\xHH` 表示任意字节。

[//]: # (language/37.vela)
```console
vela> b"hi"
= b"hi"
vela> length(b"hi")
= 2
vela> b"hi"[0]
= 104
vela> append(b"hi", b" there")
= b"hi there"
vela> b"\x00\xff"
= b"\x00\xff"
```

---

## 3. 绑定：发射与汇合

`=` 是**发射**：把右边交给执行器，自己往下走。`*` 是**汇合**：在那里等。

块里的变量可以写类型标注：`a: Int = 5`；之后 `a = "str"` 会报类型错误，要换类型
就显式写 `a: Str = "str"`。不写标注的 `a = 5` 等价于 `a: Any = 5`，之后可以
`a = "str"`。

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

多步骤的体是缩进块，最后一个表达式是结果。

如果函数声明了 `-> Nil`，最后一个表达式仍然求值（副作用保留），但它的值被
丢弃，函数返回 `nil`；不必在末尾补一个 `nil`。没有返回标注的函数仍返回尾
表达式的值。

[//]: # (language/nil_return.vela)
```console
vela> show() -> Nil =
  ...   print("hi")
  ...   42
show = fn() -> Nil
vela> show()
hi
vela> type(show())
hi
= Nil
```

lambda 是同一个形状，前面多一个 `fn`：

[//]: # (language/14.vela)
```console
vela> import std.core
vela> [1, 2, 3] |> core.map(fn(x) = x * 2)
= [2, 4, 6]
```

### 默认参数、可变参数与关键字实参

形参可以有默认值，`*args` 收成 `List`，`...kw` 收成 `Map(Str, T)`。调用时可以写关键字实参，也可以用 `...` 展开：给 `List` 就展开成位置实参，给 `Map` 就展开成关键字实参；位置实参从左边开始填。
（可变参数在 REPL 跨段时检查器不懂它的 arity，下面用展开传多出来的值验证。）

[//]: # (language/38.vela)
```console
vela> greet(name, greeting = "hi", *tags, ...extra) = greeting + " " + name
greet = fn(Any, Any) -> Any
vela> greet("Ada")
= "hi Ada"
vela> greet("Ada", "hello")
= "hello Ada"
vela> greet("Ada", "hello", ...["Dr.", "Prof."])
= "hello Ada"
vela> greet("Ada", greeting = "yo")
= "yo Ada"
vela> args = ["hi", "Ada"]
args = ["hi", "Ada"]
vela> greet(...args)
= "Ada hi"
vela> person = {"name": "Ada", "greeting": "hey"}
person = {"greeting": "hey", "name": "Ada"}
vela> greet(...person)
= "hey Ada"
```

函数类型写作 `Fn(Int) -> Int`；返回类型和参数都可省：`Fn(Int)`、`Fn -> Int`、`Fn`
分别表示返回 `Any`、任意实参返回 `Int`、任意实参返回 `Any`（任意数量位置/关键字
实参）。

尾调用会被优化；深层非尾递归也不爆栈 —— 执行状态在堆上，不在 C 栈上。

### 契约

函数体前面可以写契约：`requires` 是前置条件，`ensures` 是后置条件。后置条件
里的返回值固定叫 `retval`，不需要用户再给它起名字：

```vela
import std.math

abs(n: Float) -> Float =
  requires !math.is_nan(n)
  ensures retval >= 0
  if n >= 0 then n else -n

first_n(n: Int) -> List(Int) =
  requires n >= 0
  ensures length(retval) == n
  [1..n]
```

`requires` 在进入函数体之前求值；`ensures` 在函数体算出结果之后求值，结果
已经绑定为 `retval`。条件必须是 `Bool`。前置或后置条件不成立时程序以
`ContractError` 终止，并给出调用栈和一个指向失败子句的诊断；函数体不会
继续执行，也不会有可捕获的异常值。可以有多个 `requires`，`ensures` 至多
一个；它们都写在函数体同一个缩进层，且必须出现在任何绑定或表达式之前。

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

具名 Record（`type Point = (...)`）按名字区分：两个字段完全一样的具名类型也不是
同一类型；直接写出的匿名 Record 仍按结构比较，并且可以在期望具名类型的位置转换过
去。具名 Record 的值运行时带类型名 tag。

### 方法（模仿 OOP）

首参名为 `this`、类型是同一文件里声明的具名 Record 类型的顶层函数，可以作为方法
调用。方法必须返回 `(新对象, 返回值)` 二元组。接收者是变量时重绑定为新对象，整个
表达式的值是第二项；接收者是表达式时第一项丢弃。普通调用 `shift(p, 1.0, 2.0)`
原样得到整个二元组。

```vela
type Point = ( x: Float, y: Float )

shift(this: Point, dx: Float, dy: Float) -> (Point, Nil) =
  ((this with x: this.x + dx, y: this.y + dy), nil)

get_x(this: Point) -> (Point, Float) = (this, this.x)

demo(p) =
  r = p.get_x()      # p 重绑定，r 是第二项
  p.shift(1.0, 2.0)
  (r, p.x, p.y)
```

方法名不能和字段名重名，同一类型上也不能有两个同名方法；匿名 Record 会按字段形状
找唯一的具名类型再转换（找不到或撞多个都是诊断）。

[//]: # (language/40.vela)
```console
vela> type Point = ( x: Float, y: Float )
vela> shift(this: Point, dx: Float, dy: Float) -> (Point, Nil) = ((this with x: this.x + dx, y: this.y + dy), nil)
shift = fn(Point, Float, Float) -> (Point, Nil)
vela> get_x(this: Point) -> (Point, Float) = (this, this.x)
get_x = fn(Point) -> (Point, Float)
vela> demo(p) =
  ...   r = p.get_x()
  ...   p.shift(1.0, 2.0)
  ...   (r, p.x, p.y)
  ... demo(( x: 1.0, y: 2.0 ))
demo = fn(Any) -> Any
= (1.0, 2.0, 4.0)
```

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

零参数构造器写 `Empty`；当前实现也接受 `Empty()`，两种写法均可。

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
vela> type Result('T) = Ok('T) | Err(Str)
vela> Ok(1)
= Ok(1)
vela> type(Ok("s"))
= Ok
```

类型参数不做运行时实例化：它们供检查器使用，也可以在函数体里读取本次调用
推出来的 Type 值（见「类型参数」）。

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

`[1..10]` 造一张列表；`1..10` 是只记住两个端点的 `Range`，区间两端都闭。
创建本身不展开元素；`for`、`length` 等需要遍历或转列表的操作会把它物化成
`List`，元素数超过 50,000,000 时报 `range is too large to materialize`。

### Map

`Map` 是**持久化哈希 trie**。`{ k: v }` 是字面量，键可以是任意表达式。`{1, 2, 3}` 是内置 `Set` 字面量（去重、无序，同样用 HAMT）；空 `{}` 仍是空 `Map`，空集合字面量是 `{/}`（`Set()` 仍可作为类型的零值）。
`m[k]` 取值，键不存在是运行时诊断；`m[k] = v` 是重绑定，展开成
`m = core.set(m, k, v)` —— 没有可变状态。两者都是 O(log32 n)，`set` 只复制一条路径。

[//]: # (language/20.vela)
```console
vela> {"a": 1, "b": 2}
= {"a": 1, "b": 2}
vela> {"a": 1, "b": 2}["a"]
= 1
vela> m = {"a": 1}
m = {"a": 1}
vela> m["a"]
= 1
```

`m[k] = v` 以及 `xs[i] = v` / `t[i] = v` 都是重绑定糖，只能放在块的绑定语句里；
List/Tuple 会复制后替换一个元素，旧值保持不变：

[//]: # (language/39.vela)
```console
vela> bump(m) =
  ...   m["b"] = 2
  ...   m
  ... bump({"a": 1})
bump = fn(Any) -> Any
= {"a": 1, "b": 2}
```

遍历 Map 产出的是 `(key, value)` 元组：`for (k, v) in m => …`。写成
`for x in m` 拿到的是那个元组，不是键 —— 这个坑很容易踩。

迭代顺序是**哈希顺序，不是插入顺序** —— 内容相同的两条 Map 一定打印一样，
而"谁先插的"不是值的一部分。键的结构哈希覆盖 `Int` / `Bool` / `Str` / `Bytes`
和 `Tuple` / `List` / `Record` / `ADT` / `Range` / `Set`（按位移 + 异或混合，和 `==`
一致）；不可哈希的值（如 `Float` / `Map` / 函数）落进同一个桶，`get` 退化
成线性。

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

### 特殊方法（dunder）

名字形如 `__add__`、`__eq__`、`__len__`、`__str__`、`__getitem__`、`__iter__`、
`__next__`、`__call__` 的顶层函数，首参 `this`、类型是同一文件的具名 Record 或
ADT，就按 Python 风格挂到运算符和内建上。**所有成员函数（包括特殊方法）都返回
`(新对象/新状态, 返回值)` 二元组**，运算取第二项。常见映射见规范 8.6.3c。

迭代器是惰性的：`for` 先调 `__iter__` 拿迭代器，之后每轮用 `__next__` 推进；
`__next__` 返回 `(新迭代器, Ok(值) | Err(...))`，`Err` 结束循环。只要几个元素就只
取几个，所以无限迭代器可以配 `break` 用。

[//]: # (language/41.vela)
```console
vela> type Vec = ( x: Int, y: Int )
vela> type VecIter = ( xs: List(Int), i: Int )
vela> __add__(this: Vec, o: Vec) -> (Vec, Vec) = (this, ( x: this.x + o.x, y: this.y + o.y ))
__add__ = fn(Vec, Vec) -> (Vec, Vec)
vela> __str__(this: Vec) -> (Vec, Str) = (this, "(" + Str(this.x) + "," + Str(this.y) + ")")
__str__ = fn(Vec) -> (Vec, Str)
vela> __iter__(this: Vec) -> (Vec, VecIter) = (this, ( xs: [this.x, this.y], i: 0 ))
__iter__ = fn(Vec) -> (Vec, VecIter)
vela> __next__(this: VecIter) -> (VecIter, Any) =
  ...   if this.i >= length(this.xs) then
  ...     (this, Err("done"))
  ...   else
  ...     ((this with i: this.i + 1), Ok(this.xs[this.i]))
  ... a = ( x: 1, y: 2 )
__next__ = fn(VecIter) -> (VecIter, Any)
a = (x: 1, y: 2)
vela> Str(a + ( x: 10, y: 20 ))
= "(11,22)"
vela> Str(a)
= "(1,2)"
vela> xs = for x in a => x
xs = [1, 2]
vela> xs
= [1, 2]
```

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

缺 `else` 等价于 `else nil`，所以类型是 `Int | Nil`。两支类型不同也合法，
结果是**联合类型**。

`if` 条件里的 `type(x) == T`（或 `type(x) == "T"`、`type(x) != T`、反向比较）
会**收窄** `x` 的类型：真分支把联合里不属于 `T` 的分支去掉，假分支把 `T`
去掉。因此下面这段能通过类型检查（`length` 也接受 `List`）：

```vela
bar(n: Int | List) -> Int =
  if type(n) == Int then n else length(n)
```

可收窄的类型名有 `Int`、`Float`、`Str`、`Bool`、`Bytes`、`List`、`Map`、
`Set`、`Tuple`、`Record`、`Range`、`Fn`。`&&` 的真分支、`||` 的假分支和
`!` 会相应组合收窄；没有类型测试的条件不改变类型。`match` 分支和 `for`
子句的 `if` 守卫也为真时收窄，作用范围是守卫后面的部分。收窄只改当前分支
作用域里那个名字的静态类型，不影响运行时的值。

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
类型** —— `Ok(x) => [1]` 配 `Err(e) => nil` 是 `TypeError`，而同样的两支写成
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
长度取短的）。累积可以写多个：`for x in xs, n = 0, s = 0 => (n + 1, s + x)`，
body 返回等长元组，最终值也是元组。zip 的自定义惰性迭代器可以和 List 混用，
每轮每个源各取一个，仍然串行。要笛卡尔积就嵌套。

### 推导式

列表、集合和字典都可以用 `for` 头写推导式：

[//]: # (language/comprehensions.vela)
```console
vela> [for x in 1..5 => x * x]
= [1, 4, 9, 16, 25]
vela> [for x in 1..8 if x % 2 == 0 => x]
= [2, 4, 6, 8]
vela> {for x in [1, 2, 2, 3] => x % 3}
= {0, 1, 2}
vela> {for i in 1..4 => Str(i): i * i}
= {"1": 1, "4": 16, "2": 4, "3": 9}
```

- `[for ... => e]`：列表推导式，和同头的 `for ... => e` 等价，结果保持迭代
  顺序；空结果是 `[]`。
- `{for ... => e}`：集合推导式，结果去重；空结果是 `{/}`。
- `{for ... => k: v}`：字典（`Map`）推导式；重复键按迭代顺序**后者覆盖**；
  空结果是 `{}`。

子句语法与 `for` 完全相同：模式解构、`if` 守卫、多个 `in` 子句（zip）、
自定义迭代器。不支持累加子句（要折叠就用 `for ... , acc = ...`）。多个
`in` 仍是 zip；笛卡尔积用嵌套推导式。

推导式有自己的作用域，循环变量不外泄；外层变量只读。列表推导式沿用 `for`
的隐式并行；集合/字典推导式按累加形式串行执行，保证去重和“后者覆盖”的
确定性。

### break 与 continue

[//]: # (language/25.vela)
```console
vela> for x in [1..100] => if x >= 5 then break else x * 2
= [2, 4, 6, 8]
vela> for x in [1..6] => if x % 2 == 0 then continue else x
= [1, 3, 5]
```

作用在最近的一层循环上；`break` / `continue` 是值为 `nil` 的表达式，
可以出现在任何表达式位置（绑定、实参、元素、操作数）；求值到它们时立即跳转，
所以同层后面的表达式不会继续求值。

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
是精确的。当前优先级从松到紧为：比较、`|`、`^`、`&`、`..`、加减、乘除。
所以 `1 | 2 == 3` 是 `(1 | 2) == 3`（true），`1 | 2..4` 是 `1 | (2..4)`
（范围不能做位或，报类型错误）；`2 * 3 | 1` 仍是 `(2 * 3) | 1` = 7。

---

## 7. 管道

[//]: # (language/28.vela)
```console
vela> import std.core
vela> [1, 2, 3, 4] |> core.filter(fn(x) = x % 2 == 0) |> core.map(fn(x) = x * x)
= [4, 16]
```

`a |> f(b)` 就是 `f(a, b)`。`|>` 写在行尾时这一行会续下去。

`?` 是普通后缀 try，写在哪一步就作用于那一步的管道调用：

- `x |> f? |> g` 等价于 `g(f(x)?)`；
- `x |> f |> g?` 等价于 `g(f(x))?`；
- `x? |> f |> g` 等价于 `g(f(x?))`。

单步 `x |> f(a)?` 就是 `(x |> f(a))?`，合法。注意 `x |> f |> g?` 只在最后一步
应用 `?`：`f(x)` 若返回 `Err`，它不会提前终止，而是作为普通第一个实参传给
`g`，通常会在检查期报 `TypeError`，或在运行期报 `RuntimeError`。需要链式错误
传播时用 `?>`。

`?>` 是**错误传播管道**（bind）：对 `a ?> f(b)`，

- `a` 是 `Ok(x)`：调用 `f(x, b)`；
- `a` 是 `Err(e)`：整条 `?>` 链短路为 `Err(e)`，右侧不调用；
- `a` 是普通值：调用 `f(a, b)`。

右侧调用的结果原样成为这一步的结果（通常是 `Result`），不会自动展开。所以
`foo(42) ?> bar ?> xyz("hi")` 得到的是 `Result`；当每步都返回 `Result` 时，
语义上相当于 `xyz(bar(foo(42)?)?, "hi")`。

要直接拿成功值（失败则从当前函数返回），在整条链末尾加一个 `?`：
`foo(42) ?> bar ?> xyz("hi")?`，它等价于
`(foo(42) ?> bar ?> xyz("hi"))?`。这个 `?` 作用于**整条链**，不是最右边的
`xyz("hi")`；链中间的传播与短路由 `?>` 自己完成。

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
vela> import std.core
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

导入形式决定绑定了哪些名字。`import std.core` 只绑定模块名，导出的成员通过
`core.map(...)` 访问；`import std.core (map, filter)` 将点名的成员绑定为可直接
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

时间片是一份**预算**，而代码有时比时钟更清楚实际的工作量。`yield` 是值为 `nil` 的表达式，
用于交还当前时间片尚未使用的部分：

```vela
busy(n: Int) -> Int =
  for i in [0..n] =>
    yield
  n
```

它不改变程序的计算结果：结果与顺序一致，其后的代码照常执行。它不是协程，
没有输入也没有输出，无法被等待。它求值为 `nil`，唯一的语义是：当前 5 毫秒
自该语句起不再计入。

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

### 全局屏障 syncwall

`syncwall` 是值为 `nil` 的表达式。执行到它时，此前启动的所有 navis 必须全部
完成或也到达 `syncwall`，所有已提交 IO/并行外部任务也必须完成，之后的代码才
继续。等待期间当前线程会顺手执行队列中的任务以避免单线程死锁。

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

标准库有 28 个模块、411 个导出名（按 `lib/std/*.vela` 的 `export` 声明统计，含类型与构造器），大部分是 `lib/std/` 里的普通 Vela 源码，其余包一层 FFI 扩展。`Result(T)` 只在 `std.core` 声明一次；`std.core` 也是 `List` 与 `Map` 函数唯一的家，同名函数按第一个实参重载。

| 模块 | 内容 |
|---|---|
| 全局内建 | `length` `append` `format` `format_value` `type` `print` `assert` `panic` `char_code` `char_from` |
| `string` | `split` `join` `trim` `upper` `lower` `replace` `starts_with` `ends_with` `contains` `chars` `parse_int` `parse_float` |
| `math` | `abs` `min` `max` `floor` `ceil` `round` `sqrt` `pow` |
| `json` | `parse` `stringify` `pretty` `get_path` `merge` |
| `fs` | `read_file` `write_file` `read_bytes` `write_bytes` `append_bytes` `remove_file` `exists` `list_dir` `glob` |
| `io` | `read_line` `write_err` |
| `time` | `now_ms` `now_us` `now_ns` `monotonic_ms` `sleep_ms` `unix_ms` |
| `net` | `get` `post` `head` `request` `download` |
| `path` | `join` `dirname` `basename` `extension` `normalize` `relative` `match_glob` |
| `os` | `args` `env` `cwd` `chdir` `pid` `platform` `hostname` `exit` |
| `date` | 基于 epoch 毫秒的 UTC 日历运算 |
| `hash` | `sha256` `sha256_file` `md5` `crc32` |
| `regex` | `is_match` `find` `captures` `capture_all` `split` `replace` |
| `csv` | `parse` `parse_with` `stringify` |
| `random` | `int` `float` `bool` `choice` `shuffle` |
| `memory` | `alloc` `free` `read` `write` `aread` `awrite` `aexchange`（可写槽位，指针是 `Int`） |
| `serialize` | `encode` `decode` |
| `test` | `eq` `neq` `approx` `is_true` `is_false` `fail` |
| `bench` | `measure` |
| `encoding` | `hex_encode` `hex_decode` `base64_encode` `base64_decode` `utf8_encode` `utf8_decode` |
| `core` | Result：`Result` `Ok` `Err` `is_ok` `is_err` `unwrap` `unwrap_err` `unwrap_or` `unwrap_or_else` `map` `map_err` `and_then` `or_else` `flatten` `collect`；List：`map` `filter` `fold` `reverse` `take` `drop` `concat` `any` `all` `find` `contains` `index_of` `zip` `sort` `sort_by`；Map：`get` `set` `keys` `values` `has` `remove` `merge` `filter` `from_entries` |
| `iter` | `empty` `from_list` `range` `once` `repeat` `cycle` `map` `filter` `take` `take_while` `skip` `zip` `enumerate` `chain` `fold` `collect` `count` `any` `all` `find` `last` |
| `set` | `empty` `singleton` `from_list` `to_list` `contains` `has` `add` `remove` `union` `intersect` `difference` `is_subset` `len` `is_empty` `map` `filter` `fold` |
| `url` | `parse` `build` `query_param` `query_pairs`；`Url` 方法 `to_str` `with_query` `with_fragment` `with_path` `with_port` `with_scheme` `with_host` `query_get` |
| `crypto` | `sha512` `hmac_sha256` `constant_time_eq` `random_bytes` |
| `stats` | `mean` `median` `mode` `modes` `variance` `stddev` `percentile` `min` `max` `range` `sum` `summary` `dataset`；`Dataset` / `Summary` 方法 |
| `cli` | `parser` `flag` `option` `parse` `parse_args` `parse_argv` `parse_env` `help_text` `format_help` `get_flag` `get_option` `positionals` `wants_help` `parsed_flag` `parsed_option` |
| `log` | `logger` `debug` `info` `warn` `error` `log` `render` `enabled` `level_name` `parse_level` `should_log` `target_for` `format_line` `render_line` `set_level` `set_target` `set_time` `set_clock` `set_template` `emit` |
| `process` | `run` `run_argv` `shell` `run_raw` `is_success` `require_ok`；`ProcessResult` 方法 `success` `check` |

上表是模块导出的速查。宿主内建的完整清单（含 `list.sort_by`、`map.get`、
`time.sleep_ms` 等带点内建、参数个数、阻塞类别和副作用）见规范
[16.2 内建表](spec/16-stdlib.zh.md#162-内建表)。`Int`、`Str`、`List` 等
是内建类型（Type 值），不是内建函数；`Int(x)` 这类写法是调用 Type 值。

集合永远是第一个实参：`core.map(xs, f)`、`core.has(m, k)`、
`string.split(s, sep)`。不会失败的返回 `T`，可能失败的返回
`Ok(T) | Err(Str)`。

`Set` 是内置类型：`{1, 2, 3}` 是集合字面量（自动去重、无序、和 `Map` 共用持久 HAMT），
`{/}` 是空集字面量（`Set()` 仍可作为类型的零值；`{}` 仍是空 `Map`），`type(s) == Set`，可以直接 `for` 迭代、取
`length`、做结构相等比较，也能当 `Map` 的键；`std.set` 在它上面提供模块函数。

[//]: # (language/35.vela)
```console
vela> import std.core
vela> import std.string
vela> core.map([1, 2], fn(x) = x * 2)
= [2, 4]
vela> string.trim("  hi  ")
= "hi"
vela> format("{} + {} = {}", [1, 2, 3])
= "1 + 2 = 3"
```

`std.memory` 的槽位在宿主堆上，指针就是 `Int`，用完必须 `memory.free`；
`std.serialize` 把允许的值编码成 `Bytes` / 从 `Bytes` 解码回来：

[//]: # (language/42.vela)
```console
vela> import std.memory
vela> import std.serialize
vela> raw = serialize.encode(( name: "vela", n: 2 ))
raw = b"\x08\x02\x00\x00\x00\x04\x00\x00\x00name\x04\x04\x00\x00\x00vela\x01\x00\x00\x00n\x02\x01\x00\x00\x002"
vela> serialize.decode(raw)
= Ok((name: "vela", n: 2))
vela> mem_demo() =
  ...   p = memory.alloc(b"hi")
  ...   memory.awrite(p, b"ok")
  ...   v = memory.read(p)
  ...   memory.free(p)
  ...   v
  ... mem_demo()
mem_demo = fn() -> Any
= b"ok"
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
| `NameError` | 名字未定义 |
| `RuntimeError` | 跑的时候出事（除零、越界、没有匹配的 `match` 分支） |
| `ContractError` | `requires` / `ensures` 契约不成立（附调用栈和失败子句） |

标准库里抛出的错误指向标准库自己的文件，比如 `lib/std/string.vela`。常见
消息见第 15 节末尾。

---

## 14. 命令

`vela.json` 字段、项目结构和完整 CLI 说明见 [projects.zh.md](projects.zh.md)。

```sh
vela                        # 进 REPL
vela 程序.vela              # 跑一个文件
vela 程序.vela --explain    # 附带调度统计（走 stderr）
vela 程序.vela --no-cache   # 不走编译缓存
vela lex 程序.vela          # 打印 token 流
vela check 程序.vela        # 只编译不执行，报告诊断（--json 机器可读）
vela test                   # 跑 tests/ 下 *_test.vela 里的 test_* 函数
vela init [导入路径]         # 新建 vela.json 和入口目录
vela add 依赖[@约束] [--path DIR]  # 加依赖并自动求解、更新锁、安装
vela remove 依赖             # 删除依赖
vela install                # 按锁安装依赖并编译根项目 native C
vela update                 # 重新求解依赖、更新锁并安装
vela list                   # 打印锁文件中的包
vela tree                   # 打印依赖树
vela vendor                 # 安装并标记 vendored
vela verify                 # 按锁检查已安装依赖
vela why 包路径              # 解释某个包被哪些约束、经由哪条链拉进来
vela outdated               # 锁里的 git 包有没有更新的版本（只报告）
vela doctor                 # 检查 git、C 编译器、缓存目录、vela.lock
vela cache list|prune|verify # 查看、清理或校验缓存
vela cache list             # 缓存（git 包、native 产物、编译缓存）有多大
vela doc                    # 在空闲端口启动本地 HTML 文档服务并打开浏览器（--no-open 不打开）
vela doc --json             # 导出公开接口的符号索引（给脚本使用）
vela bench [--reps N]       # 给 bench/ 下 *_bench.vela 里的 bench_* 函数计时
vela fmt --check            # 按代码风格指南格式化（--check 只报告，不改文件；配置见 .vela-format.json）
vela env                    # 打印当前项目信息（名称、版本、入口、依赖、锁定包）
vela env --show|-w KEY=VALUE|-u KEY  # 查看或修改环境设置
vela --version
```

`vela test` 把测试文件当模块加载（导入照跑，不跑 `main`），顶层 `test_*` 零参函数按定义顺序逐个调用，一条失败不影响后面的；断言用 `std.test` 的 `eq` / `neq` / `approx` / `is_true` / `is_false` / `fail`（见标准库）。`vela check` 走完整条导入链，导入的模块按加载器的检查程度（语法 + 编译）过，被点名的文件再多过一层类型检查。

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
type Result('T) = Ok('T) | Err(Str)

# 绑定
x = expr            # 发射：不等
y = *expr           # 汇合：等它算完
*x                  # 裸汇合（丢掉值）
_ = expr            # 发射并丢掉

# 函数值
double = fn(x) = x * 2

# 控制
if c then a else b
if c then a                     # 等价于 else nil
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

# 推导式
[for x in xs if p(x) => f(x)]             # 列表 -> List
{for x in xs if p(x) => f(x)}             # 集合 -> Set（去重）
{for (k, v) in m if v > 0 => k: f(v)}     # 字典 -> Map（重复键后者覆盖）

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
x ?> f(y)                                  # bind: 解包 x 的 Ok 载荷; 结果是 Result
x ?> f(y) ?> g(z)?                         # 链末尾 ?: 展开整条链 / 失败返回

# 契约
f(x: Int) -> Int =
  requires x >= 0
  ensures retval >= 0
  x

# 模块
import std.core
import std.core (map, filter)
import "./util" as u
export name

# 字面量
42   3.14   "str"   true   Nil
[1, 2]   [1..5]   (1, "a")   (x: 1)   {k: v}   {1, 2}
f"hi {name}, {n} items"         # 插值
f"{x:>8.2f}"                     # 格式说明符，和 format() 同一套
f"literal {{braces}}"            # {{ }} 转义

# 类型查询与转换
type(a) == Int          # 标量和容器给类型名
type(Ok(1)) == Ok       # ADT 给构造器名
if type(a) == Int then a else 0    # 真分支里 a 收窄成 Int
Str(42)   Int(3.7)   Float(2)   Bool(1)
type(0)(3.7)            # 类型值本身可调用

# 类型参数：单引号开头，靠实参推，不用声明
id(x: 'T) -> 'T = x
describe(n: 'T) = print('T)   # 函数体里读模板参数（本次调用的 Type 值）

# 错误传播
text = fs.read_file(p)?     # Err 从当前函数返回

# 参数、Bytes 与方法
b"bytes"   b"\x00\xff"
greet(name, greeting = "hi", *tags, ...kw) = greeting + " " + name
shift(this: Point) -> (Point, Nil) = (this, nil)
p.shift()                                   # 变量接收者重绑定, 表达式取第二项
__add__(this: T, o: T) -> (T, T) = (this, ...)
__iter__(this: T) -> (T, I) = (this, it)
__next__(this: I) -> (I, Ok(v) | Err(Str)) = ...
```

### 关键字

27 个保留字，不能用作标识符：

| 类别 | 保留字 |
|---|---|
| 声明与类型 | `type` |
| 函数 | `fn` |
| 控制流 | `if` `match` `for` `while` `break` `continue` `yield` `syncwall` |
| 字面量 | `true` `false` `nil` |
| 内建类型 | `Int` `Float` `Str` `Bool` `Bytes` `List` `Tuple` `Record` `Range` `Map` `Set` `Fn` `Type` `Any` |

`nil` 是字面量，`Nil` 是类型名/类型值（`type(nil) == Nil`，`type(Nil) == Type`）；内建类型名是 Type 值，不是内建函数。`syncwall` 是全局屏障表达式（返回 `nil`），等待此前所有 navis/IO 完成。

15 个上下文关键字只在特定位置有特殊含义，其他位置仍可作普通名字：

| 词 | 生效位置 | 含义 |
|---|---|---|
| `then` / `else` | `if` 条件之后 / 假分支之前 | 真、假分支的起始标记 |
| `in` | `for` 的模式与来源之间 | 迭代子句的分隔标记 |
| `with` | `( 基础表达式 with 字段: 值, ... )` | 不可变 record 更新 |
| `as` | `import ... as 别名` | 导入别名 |
| `from` | 只用于 `acc from init` 迁移诊断 | 不再合法，只给改写提示 |
| `requires` / `ensures` | 缩进函数体开头、绑定/表达式之前 | 前置条件 / 后置条件 |
| `extern` | 表达式位置且后跟字符串字面量 | 外部函数值 |
| `import` / `export` | 顶层且后跟模块路径 / 导出名 | 导入 / 导出声明 |
| `retval` | `ensures` 条件 | 函数返回值的固定隐式绑定 |
| `this` | 首参名 + 同文件具名 `Record` / ADT 类型标注 | 方法 / 特殊方法的接收者参数 |
| `slow` | `extern "路径" ["符号"]` 末尾 | 标记外部调用可能阻塞 |
| `main` | 顶层定义名 | 程序入口；零参 `main` 在顶层代码之后调用 |

`_` 是只在模式位置合法的通配符记号，不是关键字；`__iter__` 等特殊方法名和
`test_` 测试命名约定见规范 5.3。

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
| `indentation does not match any outer level` | 缩进没有和任何外层对齐 |
| `full-width '>' (U+FF1E)` | 把全角字符当代码了 |
