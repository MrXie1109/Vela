# 调 C

Vela 只有一套 C ABI。你写一个动态库，Vela 在运行时加载它、调用它。不用重编解释器，不用为了加一个函数重新构建 Vela。

可跑的样例在 [`examples/ffi/demo.c`](../examples/ffi/demo.c)。

## 外部函数长什么样

```vela
add(a: Int, b: Int) -> Int = extern "build/libdemo.so"
```

声明就这一行。读法是：*调用 `add` 的时候，去 `build/libdemo.so` 里找符号 `add`，把参数交过去。*

两个位置都能写 `extern`：

```vela
# 1. 函数体 —— 常见写法
add(a: Int, b: Int) -> Int = extern "build/libdemo.so"

# 2. 值绑定 —— 同一件事，写成一个带类型的值
take: Fn(List('T), Int) -> List('T) = extern "build/libdemo.so" "take"
```

第二种要显式写符号名；第一种默认用定义自己的名字。

每个外部函数的 C 签名都一样：

```c
vela_value* name(const vela_value** argv, size_t argc);
```

C 侧不用再抄一遍类型化签名。这和 Rcpp 的做法是同一个动作——`SEXP f(SEXP)` 一个统一入口，转换函数叠在上面。类型信息在 Vela 的声明里，检查器看得见。

## 写一个

```c
#include "vela.h"

VELA_DEFINE_API();                       /* 每个库写一次 */

VELA_FN(add) {
  int64_t a, b;
  if (!vela_int_fits(ARG(0), &a) || !vela_int_fits(ARG(1), &b)) {
    vela_set_error("add: arguments must fit in int64");
    return NULL;
  }
  return vela_mk_int(a + b);
}
```

```sh
gcc -std=c11 -shared -Iinclude -o build/libdemo.so demo.c
```

`VELA_FN(name)` 展开成上面那个签名。`ARG(i)` 就是 `argv[i]`，带越界检查，越界时顺手把错误设上。

编的时候不链接任何 Vela 相关的东西。为什么能这样，见下面「为什么不链接」。

## 规矩

**参数是借用的。** 只在这次调用期间有效。别存指针，别 free。

**返回值是你要交出去的。** 用 `vela_mk_*` 造，Vela 接管所有权并释放它。返回之后别再碰。

**失败返回 `NULL`**，返回前先 `vela_set_error("...")`。那条消息就是运行时错误，调用方看到的是你写的文字，不是调用栈。

**把借来的句柄当返回值是 bug。** `vela_at`、`vela_field`、`ARG(i)` 给的都只是借用，调用方会 `delete` 你返回的东西。要返回它们，先 `vela_copy`：

```c
VELA_FN(first) {
  return vela_copy(vela_at(ARG(0), 0));   /* 少了 vela_copy 就是踩内存 */
}
```

## 类型

| Vela | 读 | 造 |
|---|---|---|
| `Int` | `vela_int_fits(v, &out)` / `vela_int_digits(v)` | `vela_mk_int` / `vela_mk_int_digits` |
| `Float` | `vela_float` | `vela_mk_float` |
| `Bool` | `vela_bool` | `vela_mk_bool` |
| `Str` | `vela_str`, `vela_str_len` | `vela_mk_str`, `vela_mk_str_n`, `vela_mk_str_own` |
| `Nil` | — | `vela_mk_nil` |
| `List` / `Tuple` | `vela_len`, `vela_at` | `vela_mk_list`, `vela_mk_tuple` |
| `Record` | `vela_len`, `vela_field_at` | `vela_mk_record` |
| `Map` | `vela_len`, `vela_map_get`, `vela_map_entry` | — |
| `Ok(x)` / `Err(e)` | `vela_tag_of` | `vela_ok`, `vela_err`, `vela_mk_adt` |

`vela_tag_of` 给一个 `vela_tag`，分辨 `Ok` 和 `Err` 也靠它。

### 整数是任意精度的

Vela 的 `Int` 不是一个机器字。装不进 `int64_t` 的数用的是另一种表示，`VELA_TAG_BIGINT` 会说这件事。程序看不见差别——打印、比较、相加都一样——但 C 函数不能假装它们一样宽。

```c
int64_t n;
if (vela_int_fits(ARG(0), &n)) {
  /* 装得下，用 n */
} else {
  char* digits = vela_int_digits(ARG(0));   /* 无损，十进制 */
  ...
  vela_str_free(digits);
}
```

`vela_as_int` 遇到装不下的会设错误并返回 0，绝不静默截断。

## 会阻塞的调用

默认情况下外部调用在调用线程上跑。如果它会阻塞——sleep、读大文件、网络往返——它同时也把别的分支卡住了，Vela 的隐式并行会**悄悄消失**。

那就标一下：

```vela
fetch(url: Str) -> Ok(Str) | Err(Str) = extern "vela:libvela" slow
```

`slow` 的意思是「这个可能要一会儿，别占着主线程」。标了以后调度器能接着干别的：两个 200ms 的调用会重叠；不标就是老老实实一个一个来。

**有副作用、必须保序的调用不要标**（`fs.write_file`、`io.write`）。它们要留在调用线程上，才能保证按写下来的顺序发生。

## 时间片：`vela_should_yield` 与 `vela_yield`

一个外部调用占用发起它的那个执行体的时间片。时间片的上限是 5 毫秒，但抢占只发生在字节码的指令边界上——一旦进入 C 函数，宿主无法把它切开。因此一段耗时几十毫秒的 C 循环会把整个过程一直挂在自己的 nauta 上。

头文件为此提供两个原语，语义与语言里的 `yield` 一致：

| 函数 | 作用 |
| --- | --- |
| `vela_should_yield()` | 当前时间片是否已经到期，到期返回 1 |
| `vela_yield()` | 交还当前时间片尚未使用的部分 |

用法是在长循环里周期性检查，到期后收尾并交还：

```c
VELA_FN(burn) {
  for (long i = 0; i < n; ++i) {
    if (vela_should_yield()) {
      vela_yield();          /* 本次调用结束后, 宿主不再把这一片算在执行体头上 */
      break;
    }
    do_a_little(i);
  }
  return vela_mk_int((int64_t)i);
}
```

两条约束需要明确：

- **无法中途挂起 C 栈。** `vela_yield()` 不会让正在执行的函数停下来，它声明的只是「这一片剩下的部分我不要了」；调用返回后宿主才处理。
- **一次调用是一次性的。** 函数返回即结束，无法从断点续跑。要真正把一个长计算从 nauta 上移走，只有两种做法：标 `slow`（整条调用交给工作线程），或者由 Vela 侧把它切成多次调用。

标了 `slow` 的调用跑在工作线程上，那里没有执行体可以让，两个原语退化为安全空操作：`vela_should_yield()` 返回 0，`vela_yield()` 什么也不做。不依赖 `slow` 的库可以无条件在循环里调用它们，两条路径都成立。

## 为什么不链接

`vela.h` 里没有任何东西需要链接：`VELA_DEFINE_API()` 给每个库留一个指针，Vela 在 `dlopen` 之后填进去。头文件里所有 `vela_*` 都是穿过那个指针的宏。

原因是解释器不是库——它的符号在可执行文件里。Windows 上 DLL 在链接期根本找不到它们，Linux 上要 `-rdynamic`。注入函数表把这两件事都绕开了，构建命令也就还是一个干净的 `gcc -shared`。

`vela_flush_all()` 让宿主把排队的输出全部落地。任何会结束进程的调用之前都要调它。

## 库路径

```vela
extern "build/libdemo.so"        # 相对**进程工作目录**
extern "vela:libvela"            # 可执行文件旁边，扩展名自动补
```

`vela:` 是为了让标准库的绑定不依赖"程序从哪儿启动"，也让同一行源码在三个平台都能用（`libvela.dll` / `libvela.dylib` / `libvela.so`）。

## 标准库的 C 代码在哪

`libvela` 就是那个库：`src/ext/*.c`，`make` 编出来，摆在可执行文件旁边。它装的是标准库里必须碰宿主的那部分——`math.*`、`hash.*`、`fs.*`、`io.*`、`os.*`、`time.*`、`random.*`、`net.*`。

整个项目只产出这一个动态库。`net.*` 底下的 libcurl 是**静态链进去**的，所以使用方仍然只面对一个文件，没有额外的运行时依赖。

其余都是 Vela 写的。`core.take`、`core.zip`、`string.lower`、`core.filter` 就是普通 Vela 源码——它们本来就短，写在 Vela 里还能保住类型参数之间的对应关系。看起来不该留在 C++ 的只有两个：

- `core.get` / `core.set`——持久哈希字典是解释器自己的数据结构，语言层没有能碰到它的原语。
- `core.sort_by`——用 Vela 写会慢一个量级。

规则是：**C 用来换速度和碰宿主，不用来图省事。**
