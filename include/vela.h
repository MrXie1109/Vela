/*
 * vela.h — Vela external C ABI / Vela 外部 C 应用二进制接口
 *
 * English
 * -------
 * Vela calls foreign code through one uniform C ABI. A Vela function whose body
 * is `extern "path/to/lib"` is resolved with dlopen/dlsym; the symbol name is
 * the Vela name. Every external function has the same signature:
 *
 *     vela_value* sym(const vela_value** argv, size_t argc);
 *
 * Typed accessors and constructors are provided by this header:
 *
 *     VELA_DEFINE_API()                  // once per library
 *
 *     VELA_FN(add) {
 *       int64_t a, b;
 *       if (!vela_int_fits(ARG(0), &a) || !vela_int_fits(ARG(1), &b)) {
 *         vela_set_error("add: arguments must fit in int64");
 *         return NULL;
 *       }
 *       return vela_mk_int(a + b);
 *     }
 *
 * Arguments are borrowed for the duration of the call. Returned values must be
 * created by this API; Vela takes ownership. Return NULL after vela_set_error on
 * failure.
 *
 * 中文
 * ----
 * Vela 通过统一的 C 应用二进制接口调用外部代码。函数体为
 * `extern "path/to/lib"` 的 Vela 函数在运行时通过 dlopen/dlsym 解析，符号名
 * 与 Vela 函数名一致。每个外部函数的签名固定为：
 *
 *     vela_value* sym(const vela_value** argv, size_t argc);
 *
 * 本头文件提供带类型的访问器与构造器：
 *
 *     VELA_DEFINE_API()                  // 每个库定义一次
 *
 *     VELA_FN(add) {
 *       int64_t a, b;
 *       if (!vela_int_fits(ARG(0), &a) || !vela_int_fits(ARG(1), &b)) {
 *         vela_set_error("add: arguments must fit in int64");
 *         return NULL;
 *       }
 *       return vela_mk_int(a + b);
 *     }
 *
 * 参数为借用值，仅在本次调用期间有效。返回值必须由本接口创建，所有权交给
 * Vela。失败时先调用 vela_set_error，再返回 NULL。
 *
 * Indirection / 间接调用机制
 * --------------------------
 * English: The interpreter is an executable, not a linkable library. DLLs on
 * Windows cannot resolve its symbols at link time, and Linux requires -rdynamic.
 * Therefore no Vela library is linked: VELA_DEFINE_API() reserves one API table
 * pointer per library, Vela fills it immediately after dlopen, and every vela_*
 * macro dispatches through that pointer.
 *
 * 中文：解释器是独立的可执行文件，不是可链接库。Windows 的 DLL 无法在链接期
 * 解析解释器符号，Linux 则需要 -rdynamic。因此外部库不链接任何 Vela 库：
 * VELA_DEFINE_API() 为每个库保留一个 API 表指针，Vela 在 dlopen 之后立即填入
 * 该指针，所有 vela_* 宏均通过该指针分派。
 *
 * Types / 类型
 * ------------
 * English: vela_value is an opaque handle. Int may be a machine word or an
 * arbitrary-precision value; VELA_TAG_BIGINT distinguishes the representation,
 * and vela_int_digits() reads either representation losslessly.
 *
 * 中文：vela_value 是不透明句柄。Int 可能是机器字或任意精度值；
 * VELA_TAG_BIGINT 标识其表示形式，vela_int_digits() 可无损读取两种表示。
 *
 * Time slices / 时间片
 * --------------------
 * English: An external call consumes the caller's time slice. The host cannot
 * preempt native C code. Long loops should poll vela_should_yield() and call
 * vela_yield() when it returns non-zero, matching the language `yield`
 * statement. Neither primitive can suspend a C stack frame; both are safe
 * no-ops when the call is marked `slow` and runs on a worker thread.
 *
 * 中文：外部调用消耗调用方的时间片。宿主无法在原生 C 代码内部抢占。长时间循环
 * 应周期性调用 vela_should_yield()，返回非零时调用 vela_yield()，语义与语言
 * 的 `yield` 语句一致。两者都不能挂起 C 栈帧；当调用标记为 `slow` 并在工作线程
 * 上运行时，两者均为安全的空操作。
 */

#ifndef VELA_FFI_H
#define VELA_FFI_H

#include <stddef.h>
#include <stdint.h>

#ifdef _WIN32
#define VELA_EXPORT __declspec(dllexport)
#else
#define VELA_EXPORT __attribute__((visibility("default")))
#endif

/* English: Zero-argument external functions do not use argv/argc; suppress
 * -Wextra unused-parameter warnings. This attribute follows the compiler, not
 * the platform; MinGW GCC supports it on Windows as well.
 *
 * 中文：零参数外部函数不使用 argv/argc；此属性用于抑制 -Wextra 的未使用参数
 * 警告。该属性取决于编译器而非平台，Windows 上的 MinGW GCC 同样支持。 */
#if defined(__GNUC__) || defined(__clang__)
#define VELA_UNUSED __attribute__((unused))
#else
#define VELA_UNUSED
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef struct vela_value vela_value;

/* English: VELA_TAG_BIGINT is a representation detail. In Vela, arbitrary-
 * precision and machine-word numbers are both Int and have identical comparison,
 * printing and arithmetic semantics. The tag is exposed because conversion to
 * int64_t would lose information.
 *
 * 中文：VELA_TAG_BIGINT 是内部表示细节。在 Vela 中，任意精度整数与机器字整数
 * 都属于 Int，比较、打印和算术语义相同。暴露该标记是因为转换为 int64_t 会
 * 丢失信息。 */
typedef enum {
  VELA_TAG_NIL = 0,
  VELA_TAG_INT,
  VELA_TAG_FLOAT,
  VELA_TAG_BOOL,
  VELA_TAG_STR,
  VELA_TAG_LIST,
  VELA_TAG_TUPLE,
  VELA_TAG_ADT,
  VELA_TAG_RECORD,
  VELA_TAG_MAP,
  VELA_TAG_RANGE,
  VELA_TAG_FN,
  VELA_TAG_BUILTIN,
  VELA_TAG_TYPE,
  VELA_TAG_BIGINT,
  VELA_TAG_BYTES,
  VELA_TAG_SET
} vela_tag;

/* English: Complete API dispatch table. It is filled by the host so the
 * external library has no link-time dependency on the interpreter.
 *
 * 中文：完整的 API 分派表。宿主填入该表，因此外部库在链接期不依赖解释器。 */
typedef struct vela_api {
  vela_tag    (*tag_of)(const vela_value*);
  const char* (*type_name)(const vela_value*);

  int         (*is_int)(const vela_value*);
  int         (*int_fits)(const vela_value*, int64_t* out);
  int64_t     (*as_int)(const vela_value*);
  char*       (*int_digits)(const vela_value*);
  double      (*as_float)(const vela_value*);
  int         (*as_bool)(const vela_value*);
  const char* (*as_str)(const vela_value*);
  size_t      (*str_len)(const vela_value*);

  size_t             (*len)(const vela_value*);
  const vela_value*  (*at)(const vela_value*, size_t i);
  const vela_value*  (*field)(const vela_value*, const char* name);
  /* English: Field i of a Record. The field name is written to *name; it is
   * borrowed and must not be freed.
   *
   * 中文：读取 Record 的第 i 个字段。字段名写入 *name；该指针为借用值，不得
   * 释放。 */
  const vela_value*  (*field_at)(const vela_value*, size_t i, const char** name);
  /* English: Entry i of a Map in hash iteration order. Intended for traversal.
   *
   * 中文：读取 Map 的第 i 个条目，顺序为哈希迭代顺序，适用于遍历。 */
  const vela_value*  (*map_entry)(const vela_value*, size_t i,
                                  const vela_value** key);
  const vela_value*  (*map_get)(const vela_value*, const vela_value* key);
  const vela_value*  (*arg)(const vela_value** argv, size_t argc, size_t i);

  vela_value* (*mk_nil)(void);
  vela_value* (*mk_int)(int64_t i);
  vela_value* (*mk_int_digits)(const char* dec);
  vela_value* (*mk_float)(double f);
  vela_value* (*mk_bool)(int b);
  vela_value* (*mk_str)(const char* s);
  vela_value* (*mk_str_n)(const char* s, size_t n);
  vela_value* (*mk_str_own)(char* s, size_t n);
  vela_value* (*mk_list)(const vela_value** items, size_t n);
  /* English: Return a new handle to the same immutable value. A borrowed handle
   * (at / field / argv) must not be returned directly: the caller deletes the
   * returned handle, and deleting a borrowed pointer is undefined behavior.
   * Copy borrowed values before returning them.
   *
   * 中文：返回指向同一不可变值的新句柄。借用句柄（at / field / argv）不得直接
   * 作为返回值：调用方会释放返回的句柄，释放借用指针属于未定义行为。返回借用值
   * 前必须先复制。 */
  vela_value* (*copy)(const vela_value* v);
  vela_value* (*mk_tuple)(const vela_value** items, size_t n);
  /* English: Construct `Ok(x)` / `Err(e)` or another ADT from its constructor
   * name and arguments. Vela's checker does not inspect this call, so the caller
   * is responsible for using a valid constructor name.
   *
   * 中文：根据构造器名与参数构造 `Ok(x)` / `Err(e)` 或其它 ADT。Vela 的检查器
   * 不检查此调用，调用方负责提供有效的构造器名。 */
  vela_value* (*mk_adt)(const char* ctor, const vela_value** args, size_t n);
  vela_value* (*mk_record)(const char* const* names, const vela_value** vals,
                           size_t n);

  /* English: Flush all queued host output. Functions that terminate the process,
   * such as os.exit wrappers, must call this first; otherwise buffered output
   * is lost with the process.
   *
   * 中文：刷新宿主队列中的全部输出。会终止进程的函数（例如 os.exit 的封装）
   * 必须先调用此函数，否则缓冲区中未写出的输出会随进程一起丢失。 */
  void        (*flush_all)(void);

  /* English: Return the unused portion of the current time slice. This is the
   * C-side counterpart of the language `yield` statement: after this call
   * returns, the host no longer charges the remaining slice to the current
   * execution body, allowing another body to run.
   *
   * This function cannot suspend a running C function: the C stack cannot be
   * transferred. It only declares that the caller has finished using the rest of
   * the slice. To move a long-running call off a nauta, mark the Vela declaration
   * `slow` (the whole call runs on a worker thread) or split it into multiple
   * Vela calls.
   *
   * Calling this on a thread that is not executing a Vela body (for example, a
   * `slow` call already on a worker thread) is a no-op.
   *
   * 中文：交还当前时间片尚未使用的部分。这是语言 `yield` 语句在 C 侧的对应
   * 原语：本次调用返回后，宿主不再把该时间片剩余部分计入当前执行体，其它执行体
   * 可以获得运行机会。
   *
   * 此函数无法挂起正在执行的 C 函数：C 栈无法转移。它只声明调用方不再使用
   * 本时间片的剩余部分。若要让长调用不占用 nauta，应在 Vela 声明中标记
   * `slow`（整个调用在工作线程上运行），或由 Vela 侧拆分为多次调用。
   *
   * 在非 Vela 执行线程（例如已运行于工作线程的 `slow` 调用）上调用时为空操作。 */
  void        (*yield_slice)(void);

  /* English: Return non-zero when the current time slice has expired. Poll this
   * periodically in long loops together with yield_slice. Calling it outside a
   * Vela body returns 0.
   *
   * 中文：当前时间片到期时返回非零值。长时间循环应周期性检查，并与
   * yield_slice 配合使用。在非 Vela 执行线程上调用返回 0。 */
  int         (*should_yield)(void);

  void        (*set_error)(const char* msg);
  const char* (*last_error)(void);
  void        (*str_free)(char* s);
  /* English: Release a value handle owned by the library (created by copy or
   * mk_*). Never call this on a borrowed handle (argv[i], vela_at, vela_field,
   * ...): those refer to interpreter-owned storage.
   *
   * 中文：释放由库拥有的值句柄（由 copy 或 mk_* 创建）。不得对借用句柄
   * （argv[i]、vela_at、vela_field 等）调用此函数；这些句柄指向解释器管理的
   * 存储。 */
  void        (*drop)(vela_value* v);

  /* English: Bytes access for std.memory and serialization. data is borrowed and
   * remains valid for the lifetime of the value. mk_bytes copies the buffer.
   *
   * 中文：用于 std.memory 与序列化的字节访问。data 为借用指针，在值存活期间
   * 有效。mk_bytes 会复制缓冲区。 */
  size_t      (*bytes_len)(const vela_value*);
  const char* (*bytes_data)(const vela_value*);
  vela_value* (*mk_bytes)(const char* data, size_t n);
  /* English: Build a Map from parallel key/value arrays; both arrays are
   * borrowed.
   *
   * 中文：由平行的键数组和值数组构造 Map；两个数组均为借用。 */
  vela_value* (*mk_map)(const vela_value** keys, const vela_value** vals, size_t n);
} vela_api;

/* English: Define this macro once in one translation unit of the library.
 *
 * 中文：在库的某一个编译单元中定义一次该宏。 */
#define VELA_DEFINE_API() \
  VELA_EXPORT const vela_api* vela_api_table = 0

/* English: Vela fills this table before the first call.
 *
 * 中文：Vela 在首次调用前填入该表。 */
VELA_EXPORT extern const vela_api* vela_api_table;

#define vela_tag_of(v)          (vela_api_table->tag_of(v))
#define vela_type_name(v)       (vela_api_table->type_name(v))
#define vela_is_int(v)          (vela_api_table->is_int(v))
#define vela_int_fits(v, o)     (vela_api_table->int_fits((v), (o)))
#define vela_int(v)             (vela_api_table->as_int(v))
#define vela_int_digits(v)      (vela_api_table->int_digits(v))
#define vela_float(v)           (vela_api_table->as_float(v))
#define vela_bool(v)            (vela_api_table->as_bool(v))
#define vela_str(v)             (vela_api_table->as_str(v))
#define vela_str_len(v)         (vela_api_table->str_len(v))
#define vela_len(v)             (vela_api_table->len(v))
#define vela_at(v, i)           (vela_api_table->at((v), (i)))
#define vela_field(v, n)        (vela_api_table->field((v), (n)))
#define vela_field_at(v, i, n)  (vela_api_table->field_at((v), (i), (n)))
#define vela_map_entry(v, i, k) (vela_api_table->map_entry((v), (i), (k)))
#define vela_map_get(v, k)      (vela_api_table->map_get((v), (k)))
#define vela_arg(a, c, i)       (vela_api_table->arg((a), (c), (i)))
#define vela_mk_nil()           (vela_api_table->mk_nil())
#define vela_mk_int(i)          (vela_api_table->mk_int(i))
#define vela_mk_int_digits(s)   (vela_api_table->mk_int_digits(s))
#define vela_mk_float(f)        (vela_api_table->mk_float(f))
#define vela_mk_bool(b)         (vela_api_table->mk_bool(b))
#define vela_mk_str(s)          (vela_api_table->mk_str(s))
#define vela_mk_str_n(s, n)     (vela_api_table->mk_str_n((s), (n)))
#define vela_mk_str_own(s, n)   (vela_api_table->mk_str_own((s), (n)))
#define vela_mk_list(x, n)      (vela_api_table->mk_list((x), (n)))
#define vela_copy(v)            (vela_api_table->copy(v))
#define vela_mk_tuple(x, n)     (vela_api_table->mk_tuple((x), (n)))
#define vela_mk_adt(c, a, n)    (vela_api_table->mk_adt((c), (a), (n)))
#define vela_mk_record(f, v, n) (vela_api_table->mk_record((f), (v), (n)))
/* English: Convenience wrappers for the common Result constructors; equivalent
 * to calling vela_mk_adt directly.
 *
 * 中文：常用 Result 构造器的便捷封装，等价于直接调用 vela_mk_adt。 */
#define vela_ok(v)              vela_mk_adt("Ok", (const vela_value*[]){ (v) }, 1)
#define vela_err(s)             vela_mk_adt("Err", (const vela_value*[]){ vela_mk_str(s) }, 1)
#define vela_flush_all()        (vela_api_table->flush_all())
#define vela_yield()            (vela_api_table->yield_slice())
#define vela_should_yield()     (vela_api_table->should_yield())
#define vela_set_error(m)       (vela_api_table->set_error(m))
#define vela_last_error()       (vela_api_table->last_error())
#define vela_str_free(s)        (vela_api_table->str_free(s))
#define vela_drop(v)            (vela_api_table->drop((v)))
#define vela_bytes_len(v)       (vela_api_table->bytes_len((v)))
#define vela_bytes_data(v)      (vela_api_table->bytes_data((v)))
#define vela_mk_bytes(d, n)     (vela_api_table->mk_bytes((d), (n)))
#define vela_mk_map(k, v, n)    (vela_api_table->mk_map((k), (v), (n)))

/* English: Short aliases for the common conversion directions.
 *
 * 中文：常用转换方向的短别名。 */
#define vela_as_int   vela_int
#define vela_as_float vela_float
#define vela_as_bool  vela_bool
#define vela_as_str   vela_str

/* ---------------- entry point / 入口 ---------------- */

/* English: Expands to `vela_value* name(const vela_value** argv, size_t argc)`.
 *
 * 中文：展开为 `vela_value* name(const vela_value** argv, size_t argc)`。 */
#define VELA_FN(name)                                             \
  VELA_EXPORT vela_value* name(const vela_value** argv VELA_UNUSED, \
                               size_t argc VELA_UNUSED)

/* English: Return argv[i], or NULL when the index is out of range (which also
 * sets the error).
 *
 * 中文：返回 argv[i]；下标越界时返回 NULL，并同时设置错误。 */
#define ARG(i) vela_arg(argv, argc, (i))

#ifdef __cplusplus
}
#endif

#endif /* VELA_FFI_H */
