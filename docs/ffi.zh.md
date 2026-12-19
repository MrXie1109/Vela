# 原生 C 扩展（FFI）

Vela 的 FFI 是项目的一部分，不需要单独维护一个外部动态库项目。项目结构、完整的
`vela.json` 字段和 CLI 见 [projects.zh.md](projects.zh.md)；本文只讲 C 侧。

## 项目内最小流程

```text
mydemo/
  vela.json
  src/mydemo.vela
  c/demo.c
```

`vela.json`：

```json
{
  "name": "github.com/you/mydemo",
  "version": "0.1.0",
  "entry": "src/mydemo.vela",
  "native": {
    "sources": ["c/demo.c"],
    "include": ["c"],
    "defines": ["DEMO_FAST=1"],
    "links": ["m"]
  }
}
```

`c/demo.c`：

```c
#include "vela.h"

VELA_DEFINE_API();

VELA_FN(vela_add) {
  int64_t a, b;
  if (!vela_int_fits(ARG(0), &a) || !vela_int_fits(ARG(1), &b)) {
    vela_set_error("vela_add: arguments must fit in int64");
    return NULL;
  }
  return vela_mk_int(a + b);
}
```

`src/mydemo.vela`：

```vela
export add

add(a: Int, b: Int) -> Int =
  extern "pkg:native" "vela_add"
```

在项目根运行：

```sh
vela install
vela src/main.vela
```

`vela install` 会编译 `native.sources`，并把当前 Vela 的 `vela.h` 自动复制到每个
C 源文件所在目录（例如 `c/vela.h`），所以 IDE 和编译器都直接认得
`#include "vela.h"`。根项目与 `path` 来源的 C 源每次 `install` 都会重新编译。
运行前必须安装过一次，以便生成 `.vela-pkg.json`（`extern "pkg:native"` 的产物
映射）。

不需要手改 `vela.json` 来登记 C 文件，也可以直接：

```sh
vela native add c/demo.c --include c --define DEMO_FAST=1 --link m
```

该命令会更新 `vela.json` 的 `native` 并立即安装编译。

## C ABI

只需要看 [include/vela.h](../include/vela.h)：开头有示例，API 在 99–252 行。

- 库入口：`VELA_DEFINE_API();` 写一次。
- 导出函数：`VELA_FN(symbol) { ... }`，展开为
  `vela_value* symbol(const vela_value** argv, size_t argc)`。
- 取参数：`ARG(i)` 或 `vela_arg(argv, argc, i)`。
- 报错：`vela_set_error("..."); return NULL;`。

### 读值

| Vela 类型 | C API |
|---|---|
| `Int` | `vela_int_fits(v, &out)`；超机器字用 `vela_int_digits(v)`（用完 `vela_str_free`） |
| `Float` | `vela_float(v)` |
| `Bool` | `vela_bool(v)` |
| `Str` | `vela_str(v)`、`vela_str_len(v)` |
| `List`/`Tuple` | `vela_len(v)`、`vela_at(v, i)` |
| `Record` | `vela_field(v, "name")`、`vela_field_at(v, i, &name)` |
| `Map` | `vela_map_get(v, key)`、`vela_map_entry(v, i, &key)` |
| 类型判断 | `vela_tag_of(v)` 与 `VELA_TAG_*` |

### 造值

`vela_mk_int`、`vela_mk_int_digits`、`vela_mk_float`、`vela_mk_bool`、
`vela_mk_str`、`vela_mk_str_n`、`vela_mk_str_own`、`vela_mk_nil`、
`vela_mk_list`、`vela_mk_tuple`、`vela_mk_record`、`vela_mk_adt`、`vela_ok`、
`vela_err`。

## 所有权与错误

- **参数是借用的**：只在本次调用有效，不能保存，也不能 `free`。
- **返回值归 Vela**：用 `vela_mk_*` 新建；返回借用值前必须 `vela_copy`。
- **失败返回 `NULL`**，返回前先 `vela_set_error("...")`。
- `Int` 是任意精度，不要假设能装进机器字；截断会报错。
- 返回 C 分配字符串用 `vela_mk_str_own(s, len)`（所有权转移给 Vela）。
- 退出进程前调用 `vela_flush_all()`。

## 阻塞与长循环

会阻塞的调用（sleep、网络、大文件）在 Vela 声明末尾加 `slow`，让调度器把它放到
工作线程：

```vela
fetch(url: Str) -> Ok(Str) | Err(Str) =
  extern "pkg:native" "vela_fetch" slow
```

长时间占用 CPU 的 C 循环应周期性检查 `vela_should_yield()`，到期调用
`vela_yield()` 交还剩余时间片；C 栈本身无法被中途挂起。会改变外部状态且必须保序
的调用（写文件、写输出）不要标 `slow`。

## 路径

- `extern "pkg:native" "symbol"`：当前根项目/已安装包自己的 native 产物。
- `extern "vela:libname"`：Vela 可执行文件旁边的库，自动补平台扩展名。
- `extern "path/to/lib"`：相对进程工作目录直接加载。

第三方包使用 `vela add ...` + `vela install` 安装后，其 `pkg:native` 指向包安装时
生成的产物。
