# samples 现状与待办

`samples/` 下有十个能直接跑的程序：

| 程序 | 做什么 | 用到的 |
|---|---|---|
| `wordfreq.vela` | 词频统计，前 10 名 | fs、string、core |
| `csv2json.vela` | CSV 转 JSON | fs、csv、json、core |
| `logstat.vela` | 日志按状态码聚合 | fs、string、regex、core、math |
| `dupfind.vela` | 扫目录找重复文件 | fs、hash、core |
| `fetch.vela` | 抓页面抠标题和链接 | net、regex、string |
| `stats.vela` | 200k 数据的统计 + 排序 | core、math、time |
| `grep.vela` | 递归 grep 文本 | fs、string、regex |
| `diff.vela` | 行级 LCS diff | fs、string、core |
| `cal.vela` | 月历 | date、string |
| `todo.vela` | JSON 文件里的待办清单 | fs、json、core、string |

## 旧笔记里已经不再是问题的

- `break` / `continue`：已有，`for` 里能提前退出（8.9b）。
- `import std.core` 覆盖 `map`：已修，整包导入不再覆盖已有名字。
- `core.set` 不是 O(n²)；`fold` 比手写 `for` 快；`while` 是返回值的。
- 可变状态：`std.memory` 提供 `alloc/free/read/write/aread/awrite/aexchange`，
  指针就是 `Int`；不放心的可以用它做显式可变槽位。
- Map 取值/写入有 `m[k]` / `m[k] = v` 的写法（`v` 是重绑定糖，仍然不可变）。
- 函数参数有默认值、`*args`、`...kwargs`、关键字实参、统一的 `...` 展开。
- OOP 风格方法（`this` 首参）、具名 Record 的 tag、特殊方法
  （`__add__`/`__eq__`/`__len__`/`__str__`/`__getitem__`/`__iter__`/`__next__`/`__call__`）
  和惰性迭代协议都已经有了。

## 当前没有已知待办

上面这些别扭和缺口都已经处理：续行、多累加器、`core.find` 返回下标、
Bytes 的 `fs.read_bytes/write_bytes` 与 `std.encoding`、多源惰性 zip、
特殊方法运算符接收者绑回、REPL 跨段方法检查、Map 结构化键哈希。
