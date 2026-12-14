/* encoding.* —— hex / base64 / 严格 UTF-8 编解码。 */
#include "vela.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char* HEX = "0123456789abcdef";

VELA_FN(vela_enc_hex_encode) {
  const vela_value* b = ARG(0);
  if (vela_tag_of(b) != VELA_TAG_BYTES) return vela_err("hex_encode expects Bytes");
  size_t n = vela_bytes_len(b);
  const unsigned char* d = (const unsigned char*)vela_bytes_data(b);
  char* out = (char*)malloc(n * 2 + 1);
  if (!out && n) return vela_err("out of memory");
  for (size_t i = 0; i < n; ++i) {
    out[i * 2] = HEX[d[i] >> 4];
    out[i * 2 + 1] = HEX[d[i] & 15];
  }
  out[n * 2] = 0;
  vela_value* r = vela_mk_str_n(out, n * 2);
  free(out);
  return r;
}

static int hexval(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

VELA_FN(vela_enc_hex_decode) {
  const char* s = vela_as_str(ARG(0));
  size_t n = vela_str_len(ARG(0));
  if (!s) return vela_err("hex_decode expects Str");
  if (n % 2) return vela_err("hex_decode: odd length");
  char* out = (char*)malloc(n / 2 + 1);
  if (!out && n) return vela_err("out of memory");
  for (size_t i = 0; i < n; i += 2) {
    int hi = hexval(s[i]), lo = hexval(s[i + 1]);
    if (hi < 0 || lo < 0) {
      free(out);
      char msg[64];
      snprintf(msg, sizeof msg, "hex_decode: invalid hex digit at offset %zu", i);
      return vela_err(msg);
    }
    out[i / 2] = (char)((hi << 4) | lo);
  }
  vela_value* r = vela_ok(vela_mk_bytes(out, n / 2));
  free(out);
  return r;
}

static const char* B64 = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

VELA_FN(vela_enc_base64_encode) {
  const vela_value* b = ARG(0);
  if (vela_tag_of(b) != VELA_TAG_BYTES) return vela_err("base64_encode expects Bytes");
  size_t n = vela_bytes_len(b);
  const unsigned char* d = (const unsigned char*)vela_bytes_data(b);
  size_t outn = ((n + 2) / 3) * 4;
  char* out = (char*)malloc(outn + 1);
  if (!out && outn) return vela_err("out of memory");
  size_t i = 0, j = 0;
  while (i < n) {
    unsigned a = d[i++];
    unsigned bb = i < n ? d[i++] : 0;
    unsigned c = i < n ? d[i++] : 0;
    unsigned v = (a << 16) | (bb << 8) | c;
    out[j++] = B64[(v >> 18) & 63];
    out[j++] = B64[(v >> 12) & 63];
    out[j++] = B64[(v >> 6) & 63];
    out[j++] = B64[v & 63];
  }
  size_t pad = n % 3 == 1 ? 2 : (n % 3 == 2 ? 1 : 0);
  for (size_t k = 0; k < pad; ++k) out[outn - 1 - k] = '=';
  out[outn] = 0;
  vela_value* r = vela_mk_str_n(out, outn);
  free(out);
  return r;
}

static int b64val(char c) {
  if (c >= 'A' && c <= 'Z') return c - 'A';
  if (c >= 'a' && c <= 'z') return c - 'a' + 26;
  if (c >= '0' && c <= '9') return c - '0' + 52;
  if (c == '+') return 62;
  if (c == '/') return 63;
  return -1;
}

VELA_FN(vela_enc_base64_decode) {
  const char* s = vela_as_str(ARG(0));
  size_t n = vela_str_len(ARG(0));
  if (!s) return vela_err("base64_decode expects Str");
  if (n % 4 != 0) return vela_err("base64_decode: length is not a multiple of 4");
  size_t pad = 0;
  while (pad < 2 && pad < n && s[n - 1 - pad] == '=') ++pad;
  size_t outn = (n / 4) * 3 - pad;
  char* out = (char*)malloc(outn + 1);
  if (!out && outn) return vela_err("out of memory");
  size_t j = 0;
  for (size_t i = 0; i < n; i += 4) {
    int v[4];
    for (int k = 0; k < 4; ++k) {
      char c = s[i + k];
      if (c == '=') {
        if (i + 4 != n || k < 2) {
          free(out);
          char msg[64];
          snprintf(msg, sizeof msg, "base64_decode: invalid padding at offset %zu", i + (size_t)k);
          return vela_err(msg);
        }
        v[k] = 0;
      } else {
        int x = b64val(c);
        if (x < 0) {
          free(out);
          char msg[64];
          snprintf(msg, sizeof msg, "base64_decode: invalid character at offset %zu", i + (size_t)k);
          return vela_err(msg);
        }
        v[k] = x;
      }
    }
    unsigned x = ((unsigned)v[0] << 18) | ((unsigned)v[1] << 12) |
                 ((unsigned)v[2] << 6) | (unsigned)v[3];
    if (j < outn) out[j++] = (char)((x >> 16) & 255);
    if (j < outn) out[j++] = (char)((x >> 8) & 255);
    if (j < outn) out[j++] = (char)(x & 255);
  }
  vela_value* r = vela_ok(vela_mk_bytes(out, outn));
  free(out);
  return r;
}

VELA_FN(vela_enc_utf8_encode) {
  const char* s = vela_as_str(ARG(0));
  size_t n = vela_str_len(ARG(0));
  if (!s) return vela_err("utf8_encode expects Str");
  return vela_mk_bytes(s, n);
}

VELA_FN(vela_enc_utf8_decode) {
  const vela_value* b = ARG(0);
  if (vela_tag_of(b) != VELA_TAG_BYTES) return vela_err("utf8_decode expects Bytes");
  size_t n = vela_bytes_len(b);
  const unsigned char* d = (const unsigned char*)vela_bytes_data(b);
  size_t i = 0;
  while (i < n) {
    unsigned char c = d[i];
    size_t need;
    unsigned cp;
    if (c < 0x80) { need = 0; cp = c; }
    else if ((c & 0xE0) == 0xC0) { need = 1; cp = c & 0x1F; }
    else if ((c & 0xF0) == 0xE0) { need = 2; cp = c & 0x0F; }
    else if ((c & 0xF8) == 0xF0) { need = 3; cp = c & 0x07; }
    else {
      char msg[64];
      snprintf(msg, sizeof msg, "utf8_decode: invalid UTF-8 at offset %zu", i);
      return vela_err(msg);
    }
    if (i + need >= n + (need ? 0 : 1)) {
      char msg[64];
      snprintf(msg, sizeof msg, "utf8_decode: truncated UTF-8 at offset %zu", i);
      return vela_err(msg);
    }
    for (size_t k = 1; k <= need; ++k) {
      if (i + k >= n || (d[i + k] & 0xC0) != 0x80) {
        char msg[64];
        snprintf(msg, sizeof msg, "utf8_decode: invalid UTF-8 at offset %zu", i);
        return vela_err(msg);
      }
      cp = (cp << 6) | (d[i + k] & 0x3F);
    }
    int overlong = (need == 1 && cp < 0x80) || (need == 2 && cp < 0x800) ||
                   (need == 3 && cp < 0x10000);
    if (overlong || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) {
      char msg[64];
      snprintf(msg, sizeof msg, "utf8_decode: invalid UTF-8 at offset %zu", i);
      return vela_err(msg);
    }
    i += need + 1;
  }
  return vela_ok(vela_mk_str_n((const char*)d, n));
}
