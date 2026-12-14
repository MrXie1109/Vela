/* memory.* — mutable state for Vela.
 *
 * A Pointer is just an Int: the address of a Cell allocated here. A Cell
 * holds one owned Bytes handle. read/write use relaxed atomics; the a*
 * operations use sequentially consistent atomics (the "atomic" promise is
 * about the cell's pointer swap, which is what threads actually race on).
 *
 * Cells are malloc'd, so they must be released with memory.free(). A small
 * live-pointer registry turns stale/double free into a diagnostic instead of
 * a use-after-free.
 */

#include "vela.h"

#include <stdatomic.h>
#include <stdint.h>
#include <stdlib.h>

typedef struct Cell {
  _Atomic(vela_value*) v;
} Cell;

static Cell**  g_cells;
static size_t  g_n;
static size_t  g_cap;
static atomic_flag g_lock = ATOMIC_FLAG_INIT;

static void reg_lock(void) {
  while (atomic_flag_test_and_set_explicit(&g_lock, memory_order_acquire)) {
  }
}
static void reg_unlock(void) { atomic_flag_clear_explicit(&g_lock, memory_order_release); }

static int reg_add(Cell* c) {
  reg_lock();
  if (g_n == g_cap) {
    size_t nc = g_cap ? g_cap * 2 : 16;
    Cell** np = (Cell**)realloc(g_cells, nc * sizeof *np);
    if (!np) {
      reg_unlock();
      return 0;
    }
    g_cells = np;
    g_cap = nc;
  }
  g_cells[g_n++] = c;
  reg_unlock();
  return 1;
}

static int reg_has(Cell* c) {
  size_t i;
  int found = 0;
  reg_lock();
  for (i = 0; i < g_n; ++i)
    if (g_cells[i] == c) { found = 1; break; }
  reg_unlock();
  return found;
}

static int reg_remove(Cell* c) {
  size_t i;
  int found = 0;
  reg_lock();
  for (i = 0; i < g_n; ++i) {
    if (g_cells[i] == c) {
      g_cells[i] = g_cells[--g_n];
      found = 1;
      break;
    }
  }
  reg_unlock();
  return found;
}

static Cell* cell_of(const vela_value* p, const char* fn) {
  int64_t addr = 0;
  Cell* c;
  if (!p || !vela_is_int(p) || !vela_int_fits(p, &addr) || addr == 0) {
    vela_set_error(fn);
    return NULL;
  }
  c = (Cell*)(intptr_t)addr;
  if (!reg_has(c)) {
    vela_set_error(fn);
    return NULL;
  }
  return c;
}

VELA_FN(vela_memory_alloc) {
  Cell* c;
  if (argc != 1 || !ARG(0) || vela_tag_of(ARG(0)) != VELA_TAG_BYTES) {
    vela_set_error("memory.alloc: argument must be Bytes");
    return NULL;
  }
  c = (Cell*)malloc(sizeof *c);
  if (!c) {
    vela_set_error("out of memory");
    return NULL;
  }
  atomic_init(&c->v, vela_copy(ARG(0)));
  if (!reg_add(c)) {
    vela_drop(atomic_load(&c->v));
    free(c);
    vela_set_error("out of memory");
    return NULL;
  }
  return vela_mk_int((int64_t)(intptr_t)c);
}

VELA_FN(vela_memory_free) {
  Cell* c;
  vela_value* v;
  if (argc != 1) { vela_set_error("memory.free: expected 1 argument"); return NULL; }
  c = cell_of(ARG(0), "memory.free: invalid pointer");
  if (!c) return NULL;
  if (!reg_remove(c)) { vela_set_error("memory.free: invalid pointer"); return NULL; }
  v = atomic_load_explicit(&c->v, memory_order_relaxed);
  if (v) vela_drop(v);
  free(c);
  return vela_mk_nil();
}

VELA_FN(vela_memory_read) {
  Cell* c;
  if (argc != 1) { vela_set_error("memory.read: expected 1 argument"); return NULL; }
  c = cell_of(ARG(0), "memory.read: invalid pointer");
  if (!c) return NULL;
  return vela_copy(atomic_load_explicit(&c->v, memory_order_relaxed));
}

VELA_FN(vela_memory_write) {
  Cell* c;
  vela_value* old;
  vela_value* nv;
  if (argc != 2 || !ARG(1) || vela_tag_of(ARG(1)) != VELA_TAG_BYTES) {
    vela_set_error("memory.write: second argument must be Bytes");
    return NULL;
  }
  c = cell_of(ARG(0), "memory.write: invalid pointer");
  if (!c) return NULL;
  nv = vela_copy(ARG(1));
  old = atomic_exchange_explicit(&c->v, nv, memory_order_relaxed);
  if (old) vela_drop(old);
  return vela_mk_nil();
}

VELA_FN(vela_memory_aread) {
  Cell* c;
  if (argc != 1) { vela_set_error("memory.aread: expected 1 argument"); return NULL; }
  c = cell_of(ARG(0), "memory.aread: invalid pointer");
  if (!c) return NULL;
  return vela_copy(atomic_load_explicit(&c->v, memory_order_seq_cst));
}

VELA_FN(vela_memory_awrite) {
  Cell* c;
  vela_value* old;
  vela_value* nv;
  if (argc != 2 || !ARG(1) || vela_tag_of(ARG(1)) != VELA_TAG_BYTES) {
    vela_set_error("memory.awrite: second argument must be Bytes");
    return NULL;
  }
  c = cell_of(ARG(0), "memory.awrite: invalid pointer");
  if (!c) return NULL;
  nv = vela_copy(ARG(1));
  old = atomic_exchange_explicit(&c->v, nv, memory_order_seq_cst);
  if (old) vela_drop(old);
  return vela_mk_nil();
}

VELA_FN(vela_memory_aexchange) {
  Cell* c;
  vela_value* nv;
  if (argc != 2 || !ARG(1) || vela_tag_of(ARG(1)) != VELA_TAG_BYTES) {
    vela_set_error("memory.aexchange: second argument must be Bytes");
    return NULL;
  }
  c = cell_of(ARG(0), "memory.aexchange: invalid pointer");
  if (!c) return NULL;
  nv = vela_copy(ARG(1));
  return atomic_exchange_explicit(&c->v, nv, memory_order_seq_cst);
}
