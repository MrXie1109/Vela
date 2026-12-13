# 拿真实程序试了试

六个方向各写一个能跑的程序，边写边记卡在哪里。

结论先说：**能写**。六个都跑通了，没有一个是"语言不支持所以做不了"。但
有几处写起来明显比该有的样子别扭，下面按"硬伤 / 别扭 / 顺手"分。

---

## 写了的

| 程序 | 做什么 | 用到的 |
|---|---|---|
| `wordfreq.vela` | 词频统计，前 10 名 | fs、string、map、list |
| `csv2json.vela` | CSV 转 JSON | fs、csv、json、map |
| `logstat.vela` | 日志按状态码聚合 | fs、string、regex、map、math |
| `dupfind.vela` | 扫目录找重复文件 | fs、hash、map、list |
| `fetch.vela` | 抓页面抠标题和链接 | net、regex、string |
| `stats.vela` | 200k 数据的统计 + 排序 | list、math、time |

---

## 硬伤：做不到

### 1. `break` / `continue` 没有

```
error[type]: undefined name: break
```

`for x in xs` 里想"找到就停"只能换写法：用 `list.find` / `list.take_while`
这类已经封装好的，或者递归。

**大多数时候够用**（因为标准库把常见形状都包了），但写一个"扫到条件满足就
退出"的循环时，得先想"这对应哪个高阶函数"。这不算阻塞，但每次都要转换一次
思路。

### 2. 没有可变状态，累加器只能靠 for 的累积子句

这个设计是对的，但在写 `logstat` 时体会到了代价：**一个循环里想同时维护两个
累加器**（比如"计数"和"最大耗时"），累积子句只能带一个 `acc`。

绕法是 `acc` 用 tuple：

```vela
for x in xs, acc = (0, 0) =>
  (n, mx) = acc
  (n + 1, max(mx, x))
```

能用，但每轮要解构再重建。写复杂聚合时会烦。

---

## 别扭：做得到但绕

### 1. `import std.list` 会把 `map` 绑成函数，顶掉 `std.map`

这是写 `wordfreq` 时第一个撞上的：

```vela
import std.map
import std.list        # ← 这一行的整包导入把 `map` 重新绑成了 list 的 map 函数

map.get(counts, w, 0)  # error: cannot read member `.get` from Fn
```

**整包导入会同时把每个导出绑成裸名**，所以 `std.list` 里的 `map` 函数覆盖了
`std.map` 这个模块名。

绕法：`import std.list (sort_by, take)` 点名导入。

**这个问题每次写都会撞**，因为 `map` 这个名字两边都想要。

### 2. 跨行拼接，运算符不能放行首

```vela
print(a + b +
      c + d)          # ← 可以

print(a +
      b + c)          # ← error: expected )
```

运算符必须在行尾。**这不是不能写，是"排版的自由度被限死了"** —— 长表达式想
对齐时只能把每个 `+` 吊在上一行末尾。

### 3. 多行 lambda 不直观

```vela
to_obj = fn(row) =>
  ...
```
报 `lambda requires =`。正确写法是 `fn(row) =` 加缩进块，但那个 `=` 看起来像
赋值，和调用处的 `=>` 不一致。

写 `csv2json` 时直接改成了具名函数 —— 反而更清楚，但那是绕开而不是解决。

### 4. `Pending` 什么时候自动等，规则不直观

```vela
r = fs.read_file("x")
r.value_or("")      # error: cannot read member `.value_or` from Pending
```

`type(r)` 会自动等，`match r` 现在也会（我改的），但**方法调用 `.foo` 不会**。

写 `logstat` 时踩了两三次。要么记得写 `*`，要么就报个奇怪的错。

### 5. 没有 `break` 时，"找到第一个"要靠 `find` - 但它的返回值设计有坑

`list.find(xs, pred, default)` 找不到时给 `default`。如果元素类型本身可以为
`Nil`，就没法区分"找到 Nil"和"没找到"。要 `position` + 下标或者 `Option`。

---

## 顺手：比预期好

### 1. `for` 的累积子句写聚合很顺

```vela
counts = for w in words, acc = {} =>
  map.set(acc, w, map.get(acc, w, 0) + 1)
```

一行就是词频统计。这是 Vela 设计得最好的地方之一。

### 2. 错误用 `Ok`/`Err` + `match` 处理，读起来清楚

```vela
text = match fs.read_file(path)
  Ok(s) => s
  Err(m) => assert(false, "read failed: " + m)
```

没有异常的那种"不知道从哪冒出来"的感觉。

### 3. 并行是免费的

`dupfind.vela` 里给一堆文件算 SHA-256：

```vela
pairs = for p in cand => (p, sha256_or_empty(root, p))
```

没写任何并行相关的东西，`for` 的映射形态自己分片。**这是 Vela 的核心卖点，
确实兑现了。**

### 4. record 的 `(x: 1, y: 2)` + 字段赋值 `p.x = v` 读起来舒服

比 Map 字面量清楚，比"一堆 map.set"短。

### 5. `import std.string` 之后 `string.contains` / `string.pad_end` 这些名字起得好

不用查文档就知道大概干什么。

---

## 汇总

| 类别 | 数量 | 代表 |
|---|---|---|
| 硬伤（做不到） | 2 | break/continue、多累加器、while 无返回值 |
| 别扭（能做但绕） | 5 | import 名字冲突、续行限制、lambda 语法、Pending 规则、find 的 Nil 歧义、fold 慢 |
| 顺手 | 5 | 累积子句、Err/match、免费并行、record 字面量、字符串函数命名 |

**最该先修的**：

**`import std.list` 覆盖 `map`** —— 每次写都会撞，绕法要记。已经修了（整包
导入不再覆盖已存在的名字）。

`break`/`continue` 反倒不急：标准库已经把常见形状覆盖得差不多，真需要时递归
也不难写。

---

## 三处我报错了，更正一下

### `fold` 没有效率问题

我写的是"200k 个 Float 求和 423ms，sort 才 85ms，fold 慢 5 倍"。

**错了**。那是**第一次跑就测**的结果。同一个程序连跑三轮：

```
round 1: for 174 ms, fold 278 ms
round 2: for   9 ms, fold   7 ms
round 3: for   9 ms, fold   7 ms
```

预热之后 `fold` **比手写的 for 还快**（7ms vs 9ms），因为它的循环体是
`f(acc, x)`，而手写那份每轮要多做一次累加赋值。

第一轮的 174/278ms 是冷启动（首次访问内存页、CPU 从低频爬起来），和语言
无关。**教训是基准要预热再测** —— 我把一次冷启动当成了语言缺陷。

### `map.set` 不是 O(n²)

`set` 每次返回**新 Map**，看着像是"复制一份"，我怀疑它是 O(n²)。实测：

```
20000 次 set:  5 ms
80000 次 set: 16 ms
```

4 倍数据 3.2 倍时间，线性。内部应该是持久化结构（或写时复制 + 结构共享），
不是全量拷贝。

### `while` 是返回值的

我写的是"`while` 不返回值，只能靠 for 或递归"。**错了**：

```vela
i = 0
r = while i < 3, i = 0 => i + 1    # r == 3
```

它和 `for` 一样能当表达式用。`docs/language.md` 里写得很清楚，是我没查就写了。

---

## 剩下来还是问题的那条

`import std.list` 把 `map` 顶掉 —— 已经修好。整包导入现在**不覆盖已存在
的名字**，要 list 的 map 就写 `list.map(...)` 或点名导入。

修完之后：

```vela
import std.map
import std.list

map.get({"a": 1}, "a", 0)          # 1
list.map([1, 2], fn(x) = x * 2)    # [2, 4]
```
