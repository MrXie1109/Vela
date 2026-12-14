/* serialize.* — turn a Vela value into Bytes (std.serialize).
 *
 * Format (little-endian):
 *   0x00                         Nil
 *   0x01 <0/1>                   Bool
 *   0x02 <u32 len> <ascii>       Int (also BigInt), decimal digits
 *   0x03 <8 bytes IEEE754>       Float
 *   0x04 <u32 len> <utf8>        Str
 *   0x05 <u32 len> <bytes>       Bytes
 *   0x06 <u32 n> <items...>      List
 *   0x07 <u32 n> <items...>      Tuple
 *   0x08 <u32 n> {<name str> <value>}*   Record
 *   0x09 <u32 n> {<key> <value>}*        Map
 * Allowed: Nil Bool Int Float Str Bytes List Tuple Record Map.
 */

#include "vela.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
  unsigned char* p;
  size_t         n;
  size_t         cap;
  int            oom;
} Buf;

static void put(Buf* b, const void* data, size_t n) {
  if (b->oom) return;
  if (b->n + n > b->cap) {
    size_t nc = b->cap ? b->cap * 2 : 64;
    while (nc < b->n + n) nc *= 2;
    unsigned char* np = (unsigned char*)realloc(b->p, nc);
    if (!np) { b->oom = 1; return; }
    b->p = np;
    b->cap = nc;
  }
  if (n) memcpy(b->p + b->n, data, n);
  b->n += n;
}

static void put_u8(Buf* b, unsigned char v) { put(b, &v, 1); }
static void put_u32(Buf* b, uint32_t v) {
  unsigned char t[4];
  t[0] = (unsigned char)(v & 0xff);
  t[1] = (unsigned char)((v >> 8) & 0xff);
  t[2] = (unsigned char)((v >> 16) & 0xff);
  t[3] = (unsigned char)((v >> 24) & 0xff);
  put(b, t, 4);
}

static void put_str_bytes(Buf* b, const char* s, size_t n) {
  put_u32(b, (uint32_t)n);
  put(b, s, n);
}

static int enc(Buf* b, const vela_value* v);

static int enc_name(Buf* b, const char* name) {
  if (!name) name = "";
  put_str_bytes(b, name, strlen(name));
  return 1;
}

static int enc(Buf* b, const vela_value* v) {
  vela_tag t = v ? vela_tag_of(v) : VELA_TAG_NIL;
  switch (t) {
    case VELA_TAG_NIL:
      put_u8(b, 0x00);
      return 1;
    case VELA_TAG_BOOL:
      put_u8(b, 0x01);
      put_u8(b, vela_as_bool(v) ? 1 : 0);
      return 1;
    case VELA_TAG_INT:
    case VELA_TAG_BIGINT: {
      char* ds = vela_int_digits(v);
      size_t n;
      if (!ds) return 0;
      n = strlen(ds);
      put_u8(b, 0x02);
      put_str_bytes(b, ds, n);
      vela_str_free(ds);
      return 1;
    }
    case VELA_TAG_FLOAT: {
      double d = vela_as_float(v);
      uint64_t bits = 0;
      size_t k;
      memcpy(&bits, &d, 8);
      put_u8(b, 0x03);
      for (k = 0; k < 8; ++k) put_u8(b, (unsigned char)((bits >> (8 * k)) & 0xff));
      return 1;
    }
    case VELA_TAG_STR: {
      size_t n = vela_str_len(v);
      put_u8(b, 0x04);
      put_str_bytes(b, vela_as_str(v), n);
      return 1;
    }
    case VELA_TAG_BYTES: {
      size_t n = vela_bytes_len(v);
      put_u8(b, 0x05);
      put_u32(b, (uint32_t)n);
      put(b, (const void*)(n ? vela_bytes_data(v) : ""), n);
      return 1;
    }
    case VELA_TAG_LIST:
    case VELA_TAG_TUPLE: {
      size_t n = vela_len(v), i;
      put_u8(b, t == VELA_TAG_LIST ? 0x06 : 0x07);
      put_u32(b, (uint32_t)n);
      for (i = 0; i < n; ++i)
        if (!enc(b, vela_at(v, i))) return 0;
      return 1;
    }
    case VELA_TAG_RECORD: {
      size_t n = vela_len(v), i;
      put_u8(b, 0x08);
      put_u32(b, (uint32_t)n);
      for (i = 0; i < n; ++i) {
        const char* name = 0;
        const vela_value* val = vela_field_at(v, i, &name);
        enc_name(b, name);
        if (!enc(b, val)) return 0;
      }
      return 1;
    }
    case VELA_TAG_MAP: {
      size_t n = vela_len(v), i;
      put_u8(b, 0x09);
      put_u32(b, (uint32_t)n);
      for (i = 0; i < n; ++i) {
        const vela_value* key = 0;
        const vela_value* val = vela_map_entry(v, i, &key);
        if (!enc(b, key)) return 0;
        if (!enc(b, val)) return 0;
      }
      return 1;
    }
    default:
      return 0;
  }
}

VELA_FN(vela_serialize_encode) {
  Buf b;
  vela_value* out;
  if (argc != 1) {
    vela_set_error("serialize.encode: expected 1 argument");
    return NULL;
  }
  memset(&b, 0, sizeof b);
  if (!enc(&b, ARG(0)) || b.oom) {
    free(b.p);
    vela_set_error(b.oom ? "serialize.encode: out of memory"
                         : "serialize.encode: value cannot be serialized");
    return NULL;
  }
  out = vela_mk_bytes((const char*)b.p, b.n);
  free(b.p);
  return out;
}

/* ---------------- decode ---------------- */

typedef struct {
  const unsigned char* p;
  size_t n;
  size_t pos;
  int    depth;
  char   err[160];
} Dec;

static void derr(Dec* d, const char* msg) {
  if (!d->err[0]) {
    size_t k = strlen(msg);
    if (k >= sizeof d->err) k = sizeof d->err - 1;
    memcpy(d->err, msg, k);
    d->err[k] = 0;
  }
}
static int need(Dec* d, size_t k) {
  if (d->pos + k > d->n) { derr(d, "serialize.decode: truncated input"); return 0; }
  return 1;
}
static int get_u8(Dec* d, unsigned char* out) {
  if (!need(d, 1)) return 0;
  *out = d->p[d->pos++];
  return 1;
}
static int get_u32(Dec* d, uint32_t* out) {
  if (!need(d, 4)) return 0;
  {
    const unsigned char* q = d->p + d->pos;
    *out = (uint32_t)q[0] | ((uint32_t)q[1] << 8) | ((uint32_t)q[2] << 16) |
           ((uint32_t)q[3] << 24);
  }
  d->pos += 4;
  return 1;
}

static vela_value* dec_value(Dec* d);

static vela_value* dec_seq(Dec* d, int tuple) {
  uint32_t n = 0, i;
  vela_value** items;
  vela_value* out;
  if (!get_u32(d, &n)) return NULL;
  if (n > 1000000u) { derr(d, "serialize.decode: sequence too long"); return NULL; }
  items = n ? (vela_value**)calloc(n, sizeof *items) : NULL;
  if (n && !items) { derr(d, "serialize.decode: out of memory"); return NULL; }
  for (i = 0; i < n; ++i) {
    items[i] = dec_value(d);
    if (!items[i]) {
      uint32_t k;
      for (k = 0; k < n; ++k) if (items[k]) vela_drop(items[k]);
      free(items);
      return NULL;
    }
  }
  out = tuple ? vela_mk_tuple((const vela_value**)items, n)
              : vela_mk_list((const vela_value**)items, n);
  for (i = 0; i < n; ++i) vela_drop(items[i]);
  free(items);
  return out;
}

static vela_value* dec_value(Dec* d) {
  unsigned char tag = 0;
  vela_value* out = NULL;
  if (++d->depth > 256) { derr(d, "serialize.decode: nesting too deep"); d->depth--; return NULL; }
  if (!get_u8(d, &tag)) goto done;
  switch (tag) {
    case 0x00: out = vela_mk_nil(); break;
    case 0x01: {
      unsigned char b = 0;
      if (!get_u8(d, &b) || (b != 0 && b != 1)) { derr(d, "serialize.decode: bad Bool"); break; }
      out = vela_mk_bool(b != 0);
      break;
    }
    case 0x02: {
      uint32_t len = 0;
      char buf[80];
      if (!get_u32(d, &len)) break;
      if (len == 0 || len > 64 || !need(d, len)) { derr(d, "serialize.decode: bad Int"); break; }
      memcpy(buf, d->p + d->pos, len);
      buf[len] = 0;
      d->pos += len;
      out = vela_mk_int_digits(buf);
      if (!out) derr(d, "serialize.decode: bad Int digits");
      break;
    }
    case 0x03: {
      double fv = 0.0;
      if (!need(d, 8)) break;
      memcpy(&fv, d->p + d->pos, 8);
      d->pos += 8;
      out = vela_mk_float(fv);
      break;
    }
    case 0x04: {
      uint32_t len = 0;
      if (!get_u32(d, &len) || !need(d, len)) break;
      out = vela_mk_str_n((const char*)d->p + d->pos, len);
      d->pos += len;
      break;
    }
    case 0x05: {
      uint32_t len = 0;
      if (!get_u32(d, &len) || !need(d, len)) break;
      out = vela_mk_bytes((const char*)d->p + d->pos, len);
      d->pos += len;
      break;
    }
    case 0x06: out = dec_seq(d, 0); break;
    case 0x07: out = dec_seq(d, 1); break;
    case 0x08: {
      uint32_t n = 0, i;
      char** names;
      vela_value** vals;
      int ok = 1;
      if (!get_u32(d, &n)) break;
      if (n > 1000000u) { derr(d, "serialize.decode: record too long"); break; }
      names = n ? (char**)calloc(n, sizeof *names) : NULL;
      vals = n ? (vela_value**)calloc(n, sizeof *vals) : NULL;
      if (n && (!names || !vals)) {
        derr(d, "serialize.decode: out of memory");
        free(names);
        free(vals);
        break;
      }
      for (i = 0; i < n; ++i) {
        uint32_t len = 0;
        if (!get_u32(d, &len) || !need(d, len)) { ok = 0; break; }
        names[i] = (char*)malloc((size_t)len + 1);
        if (!names[i]) { derr(d, "serialize.decode: out of memory"); ok = 0; break; }
        memcpy(names[i], d->p + d->pos, len);
        names[i][len] = 0;
        d->pos += len;
        vals[i] = dec_value(d);
        if (!vals[i]) { ok = 0; break; }
      }
      if (ok)
        out = vela_mk_record((const char* const*)names, (const vela_value**)vals, n);
      for (i = 0; i < n; ++i) {
        if (names) free(names[i]);
        if (vals && vals[i]) vela_drop(vals[i]);
      }
      free(names);
      free(vals);
      break;
    }
    case 0x09: {
      uint32_t n = 0, i;
      vela_value** ks;
      vela_value** vs;
      int ok = 1;
      if (!get_u32(d, &n)) break;
      if (n > 1000000u) { derr(d, "serialize.decode: map too long"); break; }
      ks = n ? (vela_value**)calloc(n, sizeof *ks) : NULL;
      vs = n ? (vela_value**)calloc(n, sizeof *vs) : NULL;
      if (n && (!ks || !vs)) {
        derr(d, "serialize.decode: out of memory");
        free(ks);
        free(vs);
        break;
      }
      for (i = 0; i < n; ++i) {
        ks[i] = dec_value(d);
        if (!ks[i]) { ok = 0; break; }
        vs[i] = dec_value(d);
        if (!vs[i]) { ok = 0; break; }
      }
      if (ok)
        out = vela_mk_map((const vela_value**)ks, (const vela_value**)vs, n);
      for (i = 0; i < n; ++i) {
        if (ks && ks[i]) vela_drop(ks[i]);
        if (vs && vs[i]) vela_drop(vs[i]);
      }
      free(ks);
      free(vs);
      break;
    }
    default:
      derr(d, "serialize.decode: unknown tag");
      break;
  }
done:
  d->depth--;
  return out;
}

VELA_FN(vela_serialize_decode) {
  Dec d;
  vela_value* v;
  if (argc != 1 || !ARG(0) || vela_tag_of(ARG(0)) != VELA_TAG_BYTES) {
    vela_set_error("serialize.decode: argument must be Bytes");
    return NULL;
  }
  memset(&d, 0, sizeof d);
  d.p = (const unsigned char*)vela_bytes_data(ARG(0));
  d.n = vela_bytes_len(ARG(0));
  v = dec_value(&d);
  if (!v) return vela_err(d.err[0] ? d.err : "serialize.decode: invalid input");
  if (d.pos != d.n) {
    vela_drop(v);
    return vela_err("serialize.decode: trailing bytes after value");
  }
  {
    const vela_value* args[1];
    vela_value* boxed;
    args[0] = v;
    boxed = vela_mk_adt("Ok", args, 1);
    vela_drop(v);
    return boxed;
  }
}
