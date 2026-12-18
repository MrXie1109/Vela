## iter

<!-- 由 tools/gen_stdlib_docs.py 从 lib/std/iter.vela 的形式化注释自动生成，请勿手改。 -->

## 类型

### Iterator

具名惰性迭代器记录，包装一个迭代状态机。

### IterKind

惰性迭代器的状态机，记录数据源、游标或上游待执行的操作。

## 函数

### empty()

构造不含任何元素的空迭代器。

**返回值**

初始状态为 Done 的迭代器。

### from_list(xs)

构造依次产出列表元素的迭代器。

**类型参数**

- `'T`：列表元素的类型。

**参数**

- `xs`：要遍历的列表。

**返回值**

从下标 0 开始读取 xs 的迭代器。

### range(start: Int, stop: Int, step_size: Int = ...)

构造沿指定方向从 start 到 stop（不含）的等差数值迭代器。

**参数**

- `start` `Int`：第一个候选值。
- `stop` `Int`：终点（不包含）；正步长时到 cur >= stop 停止，负步长时到 cur <= stop 停止。
- `step_size` `Int`：相邻值的差，默认 1；为 0 时立即耗尽。

**返回值**

产出该半开区间内数值的惰性迭代器。

### once(x)

构造只产出一个元素的迭代器。

**类型参数**

- `'T`：元素的类型。

**参数**

- `x`：唯一要产出的值。

**返回值**

首次推进得到 x，随后耗尽。

### repeat(x)

构造无限重复同一个值的迭代器。

**类型参数**

- `'T`：元素的类型。

**参数**

- `x`：每次都产出的值。

**返回值**

永不耗尽的迭代器，后续值始终为 x。

### cycle(xs)

构造首尾循环遍历非空序列的无限迭代器。

**参数**

- `xs`：List 或任意迭代器；非 List 会先被完整收集成列表。

**返回值**

反复产出已收集列表元素的迭代器；空序列立即耗尽。

### map

#### map(this: Iterator, f: Any) -> (Iterator, (k: IterKind))

惰性映射迭代器的每个元素。

**参数**

- `this` `Iterator`：接收者，保持不变。
- `f` `Any`：对每个产出值调用的函数。

**返回值**

`(Iterator, (k: IterKind))`：原接收者与新的映射迭代器；值在推进时计算。

#### map(it: Any, f: Any)

对 List 或迭代器的元素进行惰性映射。

**参数**

- `it` `Any`：List 或 Iterator；List 会被包装为从下标 0 开始的迭代器。
- `f` `Any`：对每个产出值调用的函数。

**返回值**

推进时才计算 f 的映射迭代器。

### filter

#### filter(this: Iterator, f: Any) -> (Iterator, (k: IterKind))

惰性保留使谓词为真的元素。

**参数**

- `this` `Iterator`：接收者，保持不变。
- `f` `Any`：接收元素并返回是否保留的谓词。

**返回值**

`(Iterator, (k: IterKind))`：原接收者与新的过滤迭代器；推进时跳过不满足的元素。

#### filter(it: Any, f: Any)

对 List 或迭代器按谓词惰性过滤。

**参数**

- `it` `Any`：List 或 Iterator。
- `f` `Any`：接收元素并返回是否保留的谓词。

**返回值**

推进时跳过不满足 f 的元素的迭代器。

### take

#### take(this: Iterator, n: Int) -> (Iterator, (k: IterKind))

获取最多前 n 个元素。

**参数**

- `this` `Iterator`：接收者，保持不变。
- `n` `Int`：最多产出的元素个数；n <= 0 时不取任何元素。

**返回值**

`(Iterator, (k: IterKind))`：原接收者与最多产出 n 次的新迭代器。

#### take(it: Any, n: Int)

从 List 或迭代器获取最多前 n 个元素。

**参数**

- `it` `Any`：List 或 Iterator。
- `n` `Int`：最多产出的元素个数；n <= 0 时立即耗尽。

**返回值**

最多产出 n 个元素的惰性迭代器。

### take_while

#### take_while(this: Iterator, f: Any) -> (Iterator, (k: IterKind))

获取开头连续满足谓词的元素。

**参数**

- `this` `Iterator`：接收者，保持不变。
- `f` `Any`：前缀谓词，首次返回假后迭代器永久结束。

**返回值**

`(Iterator, (k: IterKind))`：原接收者与产出条件前缀的惰性迭代器。

#### take_while(it: Any, f: Any)

从 List 或迭代器获取开头连续满足谓词的元素。

**参数**

- `it` `Any`：List 或 Iterator。
- `f` `Any`：前缀谓词，首次为假后永久停止。

**返回值**

产出满足条件前缀的惰性迭代器。

### skip

#### skip(this: Iterator, n: Int) -> (Iterator, (k: IterKind))

跳过前 n 个元素后继续迭代。

**参数**

- `this` `Iterator`：接收者，保持不变。
- `n` `Int`：要跳过的元素个数；n <= 0 时直接沿用上游。

**返回值**

`(Iterator, (k: IterKind))`：原接收者与丢弃前 n 个元素的新迭代器。

#### skip(it: Any, n: Int)

从 List 或迭代器跳过前 n 个元素。

**参数**

- `it` `Any`：List 或 Iterator。
- `n` `Int`：要跳过的元素个数；n <= 0 时不跳过。

**返回值**

跳过前 n 个产出后的惰性迭代器；上游更短时为空。

### zip

#### zip(this: Iterator, other: Any) -> (Iterator, (k: IterKind))

将当前迭代器与另一个序列逐项配成二元组。

**参数**

- `this` `Iterator`：接收者，保持不变。
- `other` `Any`：要配对的 List 或迭代器。

**返回值**

`(Iterator, (k: IterKind))`：原接收者与产出 (当前值, 另一值) 的迭代器；任一上游耗尽即结束。

#### zip(a: Any, b: Any)

将两个序列逐项配成二元组。

**参数**

- `a` `Any`：第一路 List 或 Iterator。
- `b` `Any`：第二路 List 或 Iterator。

**返回值**

产出 (a 值, b 值) 的惰性迭代器；任一上游耗尽即结束。

### enumerate

#### enumerate(this: Iterator) -> (Iterator, (k: IterKind))

为每个元素附加从 0 开始递增的下标。

**参数**

- `this` `Iterator`：接收者，保持不变。

**返回值**

`(Iterator, (k: IterKind))`：原接收者与产出 (下标, 元素) 的迭代器。

#### enumerate(it: Any)

为 List 或迭代器的元素附加从 0 开始递增的下标。

**参数**

- `it` `Any`：List 或 Iterator。

**返回值**

产出 (下标, 元素) 的惰性迭代器。

### chain

#### chain(this: Iterator, other: Any) -> (Iterator, (k: IterKind))

先迭代当前序列，耗尽后继续迭代另一个序列。

**参数**

- `this` `Iterator`：接收者，保持不变，作为第一段。
- `other` `Any`：作为第二段的 List 或迭代器。

**返回值**

`(Iterator, (k: IterKind))`：原接收者与顺序连接两段的惰性迭代器。

#### chain(a: Any, b: Any)

将两个序列按顺序首尾连接。

**参数**

- `a` `Any`：先遍历的 List 或 Iterator。
- `b` `Any`：在 a 耗尽后遍历的 List 或 Iterator。

**返回值**

依次产出 a、b 全部元素的惰性迭代器。

### fold

#### fold(this: Iterator, init: 'U, f: Fn('U, Any) -> 'U) -> (Iterator, 'U)

从左到右用 f 将全部元素折叠为单个值。

**类型参数**

- `'U`：累积值的类型。

**参数**

- `this` `Iterator`：接收者，保持不变；有限序列会被遍历到耗尽。
- `init` `'U`：初始累积值，也是空序列的结果。
- `f` `Fn('U, Any) -> 'U`：接收当前累积值和当前元素，返回新累积值。

**返回值**

`(Iterator, 'U)`：原接收者与折叠结果；无限序列不会返回。

#### fold(it: Any, init: Any, f: Any) -> Any

将 List 或迭代器的全部元素从左到右折叠为单个值。

**参数**

- `it` `Any`：List 或 Iterator，需为有限序列。
- `init` `Any`：初始累积值，也是空序列的结果。
- `f` `Any`：接收当前累积值和当前元素并返回新累积值的函数。

**返回值**

`Any`：遍历耗尽后的最终累积值。

### collect

#### collect(this: Iterator) -> (Iterator, List(Any))

将迭代器剩余的全部元素收集成列表。

**参数**

- `this` `Iterator`：接收者，保持不变；有限序列会被遍历到耗尽。

**返回值**

`(Iterator, List(Any))`：原接收者与按产出顺序排列的元素列表。

#### collect(it: Any) -> Any

将 List 或迭代器的全部元素收集成列表。

**参数**

- `it` `Any`：List 或 Iterator，需为有限序列。

**返回值**

`Any`：按产出顺序排列的 List(Any)。

### count

#### count(this: Iterator) -> (Iterator, Int)

统计迭代器产出并耗尽的元素个数。

**参数**

- `this` `Iterator`：接收者，保持不变；无限序列不会返回。

**返回值**

`(Iterator, Int)`：原接收者与遍历到的元素总数。

#### count(it: Any) -> Int

统计 List 或迭代器中的元素个数。

**参数**

- `it` `Any`：List 或 Iterator；无限序列不会返回。

**返回值**

`Int`：遍历到耗尽的元素总数。

### any

#### any(this: Iterator, f: Any) -> (Iterator, Bool)

判断序列中是否存在使谓词为真的元素。

**参数**

- `this` `Iterator`：接收者，保持不变。
- `f` `Any`：接收元素并返回真值的谓词。

**返回值**

`(Iterator, Bool)`：原接收者与判定结果；遇到首个为真的元素即返回 true，耗尽则为 false。

#### any(it: Any, f: Any) -> Bool

判断 List 或迭代器是否存在使谓词为真的元素。

**参数**

- `it` `Any`：List 或 Iterator。
- `f` `Any`：接收元素并返回真值的谓词。

**返回值**

`Bool`：存在满足元素时为 true，耗尽仍无则为 false；首个为真处即停。

### all

#### all(this: Iterator, f: Any) -> (Iterator, Bool)

判断序列中是否所有元素都使谓词为真。

**参数**

- `this` `Iterator`：接收者，保持不变。
- `f` `Any`：接收元素并返回真值的谓词。

**返回值**

`(Iterator, Bool)`：原接收者与判定结果；遇到首个为假的元素即返回 false，空序列为 true。

#### all(it: Any, f: Any) -> Bool

判断 List 或迭代器的所有元素是否都使谓词为真。

**参数**

- `it` `Any`：List 或 Iterator。
- `f` `Any`：接收元素并返回真值的谓词。

**返回值**

`Bool`：所有元素均满足时为 true，空序列为 true；首个不满足处即停。

### find

#### find(this: Iterator, f: Any) -> (Iterator, Any)

查找第一个使谓词为真的元素。

**参数**

- `this` `Iterator`：接收者，保持不变。
- `f` `Any`：接收元素并返回真值的谓词。

**返回值**

`(Iterator, Any)`：原接收者与 Ok(首个满足的元素)；耗尽时第二项为 Err("iter: not found")。

#### find(it: Any, f: Any) -> Any

在 List 或迭代器中查找第一个满足谓词的元素。

**参数**

- `it` `Any`：List 或 Iterator。
- `f` `Any`：接收元素并返回真值的谓词。

**返回值**

`Any`：找到时为 Ok(首个满足的元素)，否则为 Err("iter: not found")。

### last

#### last(this: Iterator) -> (Iterator, Any)

取出有限序列的最后一个元素。

**参数**

- `this` `Iterator`：接收者，保持不变；需遍历至耗尽。

**返回值**

`(Iterator, Any)`：原接收者与 Ok(最后一个元素)；空序列为 Err("iter: empty")。

#### last(it: Any) -> Any

取出 List 或有限迭代器的最后一个元素。

**参数**

- `it` `Any`：List 或 Iterator，需为有限序列。

**返回值**

`Any`：非空时为 Ok(最后一个元素)，否则为 Err("iter: empty")。
