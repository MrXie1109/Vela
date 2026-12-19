# 原生 C 扩展（FFI）开发指南

本文是面向项目作者的完整手册：从创建项目、取得参数、构造返回值，到错误处理、
阻塞调用和 IDE 配置。`vela.h` 的注释是接口速查；本文给出可执行的操作步骤和完整
示例。项目清单与全部 CLI 见 [projects.zh.md](projects.zh.md)。

## 1. 三十秒跑通

`vela init example.com/me/demo` 会创建：

```text
demo/
  vela.json
  src/demo.vela
  c/vela.h            # 项目创建时立即生成，IDE 直接识别 #include "vela.h"
```

写出 C 文件（不需要修改 `vela.json`）：

```c
/* c/fast.c */
#include "vela.h"

VELA_DEFINE_API();

VELA_FN(vela_triple) {
  int64_t x;
  if (argc != 1 || !vela_int_fits(ARG(0), &x)) {
    vela_set_error("vela_triple: expected one Int that fits in int64");
    return NULL;
  }
  return vela_mk_int(x * 3);
}
```

```vela
# src/main.vela
triple(x: Int) -> Int = extern "pkg:native" "vela_triple"

main() = print(Str(triple(14)))
```

在项目根直接：

```sh
vela src/main.vela
```

输出 `42`。`vela` 会自动发现并编译项目内所有 `.c` 文件；不需要 `native` 子命令，
也不需要手动运行编译器。`vela check`、`vela fmt`、`vela test`、`vela bench`、
`vela doc` 等所有项目内 CLI 命令都会先做这一步原生准备。

## 2. 外部函数的固定形状

每个 C 导出函数签名固定为：

```c
vela_value* name(const vela_value** argv, size_t argc);
```

用 `VELA_FN(name)` 定义该函数；用 `VELA_DEFINE_API();` 在当前库的任意一个编译
单元里定义一次 API 表指针（通常放在唯一或主要的 `.c` 文件顶部）。`vela_value`
是不透明句柄，不能直接访问其内部字段。

- `argv`：参数句柄数组，只在本次调用期间有效。
- `argc`：参数个数。
- `ARG(i)`：等价于 `vela_arg(argv, argc, i)`；越界时返回 `NULL` 并设置错误。
- 返回值：成功时返回新建句柄；失败时先 `vela_set_error("...")` 再返回 `NULL`。

Vela 侧声明可以指定 C 符号名：

```vela
triple(x: Int) -> Int = extern "pkg:native" "vela_triple"
```

## 3. 如何取参数

### 3.1 先检查个数和类型

```c
VELA_FN(greet) {
  if (argc != 2) {
    vela_set_error("greet: expected (Str, Int)");
    return NULL;
  }

  const vela_value* name_v = ARG(0);
  const vela_value* count_v = ARG(1);
  int64_t count = 0;
  if (vela_tag_of(name_v) != VELA_TAG_STR || !vela_int_fits(count_v, &count)) {
    vela_set_error("greet: expected (Str, Int)");
    return NULL;
  }

  const char* name = vela_str(name_v);
  size_t name_len = vela_str_len(name_v);
  /* 此处使用 name[0..name_len) 与 count */
  return vela_mk_str_n(name, name_len);
}
```

不要对 `name` 调用 `free`：它是 Vela 内部存储的借用指针。字符串可能包含 `\0`，
因此读取内容应始终结合 `vela_str_len`，不要只用 `strlen`。如果只需要可打印文本，
可以用 `vela_mk_str` / `vela_mk_str_n` 接收 C 字符串；二进制数据请用 `vela_mk_str_n`
或 Bytes API。

### 3.2 按类型读取

| Vela 类型 | 判断/读取方法 | 说明 |
|---|---|---|
| `Nil` | `vela_tag_of(v) == VELA_TAG_NIL` | 无数据 |
| `Int` | `vela_is_int(v)`；`vela_int_fits(v, &out)`；`vela_int_digits(v)` | `vela_int_fits` 只接受机器字 `Int`；大整数用 `vela_int_digits` 取得新分配的十进制字符串，使用后 `vela_str_free`；不要在未检查时调用 `vela_int(v)`，大整数会设置错误并返回 0 |
| `Float` | `vela_float(v)` | 仅对 Float/机器 Int 成功；失败设置错误并返回 0.0 |
| `Bool` | `vela_bool(v)` | 返回 0 或 1；失败设置错误 |
| `Str` | `vela_str(v)`、`vela_str_len(v)` | 借用指针和字节长度；不要释放，不要用 `strlen` 处理二进制内容 |
| `List` / `Tuple` | `vela_tag_of`、`vela_len(v)`、`vela_at(v, i)` | `i` 从 0 开始；越界返回 `NULL`；元素是借用值 |
| `Set` | `vela_tag_of == VELA_TAG_SET`、`vela_len`、`vela_map_entry` | 用 `vela_map_entry` 遍历；顺序未指定 |
| `Record` | `vela_field(v, "field")`、`vela_field_at(v, i, &name)` | 字段不存在或类型错误返回 `NULL`；字段名是借用指针 |
| `Map` | `vela_map_get(v, key)`、`vela_map_entry(v, i, &key)` | `vela_map_get` 返回借用值或 `NULL`；遍历顺序是哈希顺序，未定义顺序语义 |
| `Bytes` | `vela_bytes_len(v)`、`vela_bytes_data(v)` | 二进制安全；数据借用，长度可为 0 |
| `ADT` | `vela_tag_of(v) == VELA_TAG_ADT`、`vela_len`、`vela_at` | 可按位置读取构造器参数；当前 C 接口没有直接读取构造器名的访问器 |

### 3.3 读取一个 List / Map / Record 的完整示例

```c
VELA_FN(sum_list) {
  if (argc != 1 || vela_tag_of(ARG(0)) != VELA_TAG_LIST) {
    vela_set_error("sum_list: expected List(Int)");
    return NULL;
  }
  const vela_value* xs = ARG(0);
  int64_t total = 0;
  size_t n = vela_len(xs);
  for (size_t i = 0; i < n; ++i) {
    const vela_value* item = vela_at(xs, i);
    int64_t x = 0;
    if (!vela_int_fits(item, &x)) {
      vela_set_error("sum_list: every element must fit in int64");
      return NULL;
    }
    total += x;
  }
  return vela_mk_int(total);
}
```

Map 遍历：

```c
VELA_FN(describe_map) {
  if (argc != 1 || vela_tag_of(ARG(0)) != VELA_TAG_MAP) {
    vela_set_error("describe_map: expected Map");
    return NULL;
  }
  const vela_value* m = ARG(0);
  size_t n = vela_len(m);
  for (size_t i = 0; i < n; ++i) {
    const vela_value* key = NULL;
    const vela_value* val = vela_map_entry(m, i, &key);
    if (!key || !val) {
      vela_set_error("describe_map: invalid map entry");
      return NULL;
    }
    /* key 和 val 均为借用值，本次调用期间有效 */
  }
  return vela_mk_nil();
}
```

Record 字段：

```c
VELA_FN(point_x) {
  if (argc != 1) {
    vela_set_error("point_x: expected a record");
    return NULL;
  }
  const vela_value* p = ARG(0);
  const vela_value* x = vela_field(p, "x");
  if (!x) {
    vela_set_error("point_x: record has no field x");
    return NULL;
  }
  return vela_mk_float(vela_float(x));
}
```

### 3.4 构造返回值

| C 构造器 | 结果 |
|---|---|
| `vela_mk_nil()` | `Nil` |
| `vela_mk_int(int64_t)` | `Int` |
| `vela_mk_int_digits("123...")` | 任意精度 `Int` |
| `vela_mk_float(double)` | `Float` |
| `vela_mk_bool(0/1)` | `Bool` |
| `vela_mk_str(const char*)` | NUL 结尾的 `Str` |
| `vela_mk_str_n(const char*, size_t)` | 指定长度的 `Str`，支持嵌入式 `\0` |
| `vela_mk_str_own(char*, size_t)` | 接管由 C 分配的缓冲区所有权 |
| `vela_mk_list(const vela_value**, size_t)` | `List`，复制输入句柄数组中的值 |
| `vela_mk_tuple(const vela_value**, size_t)` | `Tuple` |
| `vela_mk_map(const vela_value** keys, const vela_value** vals, size_t)` | `Map` |
| `vela_mk_record(const char* const* names, const vela_value** vals, size_t)` | `Record` |
| `vela_mk_adt(const char* ctor, const vela_value** args, size_t)` | ADT，例如 `vela_ok(x)`、`vela_err("msg")` |
| `vela_copy(const vela_value*)` | 借用值的新句柄，用于安全返回 |

`vela_mk_list`、`vela_mk_tuple`、`vela_mk_map`、`vela_mk_record` 和
`vela_mk_adt` 只在本调用期间借用传入的 `vela_value*` 元素，并构造出拥有所有权
的新值。返回值之后不要再释放它们。

## 4. 所有权、错误与资源

- **参数是借用值**：`ARG(i)`、`vela_at`、`vela_field`、`vela_map_get` 的返回值只在
  本次调用期间有效；不能保存到全局变量，也不能作为返回值直接返回。
- **返回值必须由库创建**：用 `vela_mk_*` 或 `vela_copy` 产生新句柄；Vela 接管其
  所有权。
- **失败**：调用 `vela_set_error("message")`，然后 `return NULL;`。Vela 运行时
  会把这句话作为错误显示给调用方。
- **释放**：`vela_str_free` 只释放 `vela_int_digits` 返回的 C 字符串；
  `vela_drop` 只释放库自己拥有的句柄（`vela_copy`/`vela_mk_*` 创建但未返回的）。
  不要对借用句柄调用 `vela_drop`。
- **任意精度**：`Int` 可能超出 `int64_t`；需要机器字时先 `vela_int_fits`，需要
  完整十进制表示时使用 `vela_int_digits`。
- **输出**：退出进程前调用 `vela_flush_all()`。
- **窗口/线程**：外部 C 代码默认在调用线程执行；需要移出执行体的阻塞调用在 Vela
  声明末尾加 `slow`：

```vela
fetch(url: Str) -> Result(Str) =
  extern "pkg:native" "vela_fetch" slow
```

- **长循环**：周期性检查 `vela_should_yield()`，到期调用 `vela_yield()` 交还本片
  剩余时间。C 栈无法中途挂起；一次调用不能从断点恢复。写文件等必须保持外部顺序
  的调用不要标记 `slow`。

## 5. 在 Vela 项目中组织 C 代码

项目根的 `vela.json` 不需要 `native` 字段。下面这些目录/文件会被自动处理：

- 递归扫描项目根下所有 `.c` 文件（跳过 `.git`、`build`、`vela_modules`、
  `.vela-env`、`dist`、`third_party`、`node_modules`、`.venv`）。
- `vela init` 立即生成 `c/vela.h`；运行时也会把 `vela.h` 复制到每个 C 源所在
  目录，所以编辑器和编译器都能解析 `#include "vela.h"`。
- 自动构建会在项目内任何 CLI 命令执行前准备好本地库，并写入 `.vela-pkg.json`，
  供 `extern "pkg:native" "符号"` 解析。
- 根项目和 `path` 依赖的 C 源按修改时间增量编译；修改 C 源或 `vela.h` 后自动重建。

需要额外编译选项时，可以在 `vela.json` 中加可选的 `native` 对象；不需要登记源
文件：

```json
{
  "native": {
    "include": ["c"],
    "defines": ["DEMO_FAST=1"],
    "links": ["m"]
  }
}
```

- `include`：额外的 `-I` 目录，相对项目根。
- `defines`：额外的 `-D` 定义。
- `links`：额外的系统库，每项生成 `-l<name>`。
- 不接受任意编译器命令行参数。
- 没有 C 编译器时，含 C 源的项目会报错并说明缺少编译器。

## 6. 常见问题与排查

- **IDE 报找不到 `vela.h`**：新项目由 `vela init` 在 `c/vela.h` 生成；已有项目
  执行任意 Vela CLI 命令会自动复制到每个 C 源目录。也可以把
  `<Vela 安装目录>/include/vela.h` 复制到 C 源目录。
- **`cannot open external library`**：本地产物尚未生成；先在项目根执行任意 CLI
  命令（例如 `vela install` 或 `vela check`），并确认源码使用
  `extern "pkg:native" "symbol"`。
- **`no overload` / 参数错误**：Vela 侧声明的参数个数、类型必须与 C 侧实际读取
  一致；C 侧用 `argc` 和 `vela_tag_of` / `vela_int_fits` 做防御性检查。
- **运行时崩溃/随机错误**：检查是否返回了借用句柄而没有 `vela_copy`，或对借用
  句柄调用了 `vela_drop`/`free`。
- **返回大整数错误**：不要调用 `vela_int(v)` 读取超大 `Int`；使用
  `vela_int_digits(v)`。
- **C 代码修改后没生效**：确认修改的是项目内自动发现的 `.c` 文件，并重新执行任意
  Vela CLI 命令；构建会按文件时间戳重新编译。
