/*
 * vela.h — writing an external function for Vela.
 *
 * Vela reaches foreign code through one C ABI. A Vela function whose body is
 * `extern "path/to/lib"` is resolved with dlopen/dlsym; the symbol name is the
 * Vela name. Every external function has the same shape:
 *
 *     vela_value* sym(const vela_value** argv, size_t argc);
 *
 * That is the same move Rcpp makes with `SEXP f(SEXP)`: one uniform entry point,
 * typed accessors on top. Write the body and unwrap what you need:
 *
 *     VELA_DEFINE_API()                  // once per library
 *
 *     VELA_FN(add) {
 *       return vela_mk_int(vela_as_int(ARG(0)) + vela_as_int(ARG(1)));
 *     }
 *
 * `ARG(i)` bounds-checks and sets the error. Arguments are borrowed and live for
 * the duration of the call. Return a value this header made; Vela takes
 * ownership. Return NULL for failure, after vela_set_error.
 *
 * ## Why the indirection
 *
 * The interpreter is not a library — its symbols live in the executable. On
 * Windows a DLL cannot resolve them at link time at all, and on Linux that needs
 * -rdynamic. So nothing here is linked: `VELA_DEFINE_API()` reserves one pointer
 * per library, Vela fills it in right after dlopen, and every `vela_*` in this
 * header is a macro through that pointer. Build the .so without linking anything
 * Vela-specific.
 *
 * ## Types
 *
 * `vela_value` is an opaque handle. An `Int` may be a machine word or an
 * arbitrary-precision number — VELA_TAG_BIGINT says which, and vela_int_digits()
 * reads either one losslessly.
 *
 * ## Slices
 *
 * An external call spends the caller's time slice, and the host cannot preempt
 * inside C code. A long loop should therefore poll `vela_should_yield()` and
 * call `vela_yield()` when it turns true — the same meaning as the language's
 * `yield` statement. Neither can resume a C frame, and both are safe no-ops
 * when the call was marked `slow` and is running on a worker thread.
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

/* 零参数的外部函数不会用到 argv/argc, 别让 -Wextra 为它报警。
 * 这个属性跟编译器走, 不跟平台走 —— MinGW 的 gcc 在 Windows 上也认它。 */
#if defined(__GNUC__) || defined(__clang__)
#define VELA_UNUSED __attribute__((unused))
#else
#define VELA_UNUSED
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef struct vela_value vela_value;

/* VELA_TAG_BIGINT is a representation detail: in the language an
 * arbitrary-precision number and a machine-word number are both `Int` and
 * compare, print and add the same way. It is exposed here because you cannot
 * convert one to int64_t without losing it. */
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

/* Every entry of the table. Same set as the functions below — the table exists
 * so the library needs no link-time dependency on the interpreter. */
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
  /* Record 的第 i 个字段。字段名写进 *name (借用的, 别 free)。 */
  const vela_value*  (*field_at)(const vela_value*, size_t i, const char** name);
  /* Map 的第 i 个条目, 顺序是哈希顺序。给只想遍历的场景用。 */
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
  /* 返回一个新句柄, 指向同一个不可变值。借来的句柄 (at / field / argv)
   * **不能直接当返回值** —— 调用方会 delete 它, delete 一个借用的指针是
   * 未定义行为。要返回借来的东西, 先 copy 一份。 */
  vela_value* (*copy)(const vela_value* v);
  vela_value* (*mk_tuple)(const vela_value** items, size_t n);
  /* `Ok(x)` / `Err(e)`: the constructor name and its arguments. Vela's own
   * checkers never see this call, so an unknown name is your responsibility. */
  vela_value* (*mk_adt)(const char* ctor, const vela_value** args, size_t n);
  vela_value* (*mk_record)(const char* const* names, const vela_value** vals,
                           size_t n);

  /* 把宿主排队的输出全部落地。os.exit 这类"我马上就走"的函数必须先调它,
   * 否则缓冲里没写完的 print 会跟着进程一起消失。 */
  void        (*flush_all)(void);

  /* 把当前时间片剩下的部分交还回去 —— 语言里 `yield` 在 C 这一侧的对应
   * 原语, 语义完全相同: 这次调用返回后, 宿主不再把本片剩下的时间算在这个
   * 执行体头上, 别人有机会先跑。
   *
   * 注意它**不能让正在跑的 C 函数中途挂起**: 栈在 C 里, 交不出去。它做的是
   * "我说完了, 别再往我头上记时间"。慢函数要真正不霸占 nauta, 只有两条路:
   * 标 `slow`(整条调用扔到工作线程), 或者由 Vela 侧切成多次调用。
   *
   * 不在 Vela 线程上 (例如 slow 函数已经跑在 worker 里) 调用是空操作。 */
  void        (*yield_slice)(void);

  /* 当前时间片是不是已经到期。长循环里隔一段查一次, 到点了就该收尾返回,
   * 别把一个 nauta 按住几百毫秒 —— 配合 yield_slice 用。
   * 不在 Vela 线程上调用返回 0。 */
  int         (*should_yield)(void);

  void        (*set_error)(const char* msg);
  const char* (*last_error)(void);
  void        (*str_free)(char* s);
  /* Release a value handle the library owns (from copy / mk_*). Never call it
   * on a borrowed handle (argv[i], vela_at, vela_field ...): those point into
   * the interpreter's own storage. */
  void        (*drop)(vela_value* v);

  /* Bytes (std.memory / serialization). data is borrowed and lives as long
   * as the value. mk_bytes copies the buffer. */
  size_t      (*bytes_len)(const vela_value*);
  const char* (*bytes_data)(const vela_value*);
  vela_value* (*mk_bytes)(const char* data, size_t n);
  /* Build a Map from parallel key/value arrays; both are borrowed. */
  vela_value* (*mk_map)(const vela_value** keys, const vela_value** vals, size_t n);
} vela_api;

/* Put this once in one translation unit of your library. */
#define VELA_DEFINE_API() \
  VELA_EXPORT const vela_api* vela_api_table = 0

/* Vela fills this before the first call. */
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
/* 常用的一对, 省得每次都写 mk_adt。 */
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

/* Shorter spellings for the common direction. */
#define vela_as_int   vela_int
#define vela_as_float vela_float
#define vela_as_bool  vela_bool
#define vela_as_str   vela_str

/* ---------------- entry point ---------------- */

/* Expands to: vela_value* name(const vela_value** argv, size_t argc) */
#define VELA_FN(name)                                             \
  VELA_EXPORT vela_value* name(const vela_value** argv VELA_UNUSED, \
                               size_t argc VELA_UNUSED)

/* argv[i], or NULL when out of range (which also sets the error). */
#define ARG(i) vela_arg(argv, argc, (i))

#ifdef __cplusplus
}
#endif

#endif /* VELA_FFI_H */
