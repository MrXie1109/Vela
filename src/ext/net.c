/* net.* —— HTTP, 底下是 vendored 的 libcurl。
 *
 * 和别的 ext 文件不同, 这一个链接了第三方库 (libcurl), 静态链进同一个
 * libvela —— 库里只是多了几个符号, 外部调用方仍然只需要拿一个 .so。
 *
 * 只做"一次性把响应体拿全": 不流式、不复用连接。五个入口 (get / post / head /
 * request / download) 差别只在"要哪个输出、怎么处理状态码", 网络那一段共用
 * 一个 exchange。
 *
 * 全部标 slow: 网络往返会阻塞, 交给调度器挂到 worker 线程上去。
 */

#include "vela.h"

#include <curl/curl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* 函数表指针由 math.c 定义 —— VELA_DEFINE_API 每个库只能出现一次, 现在大家
 * 编进同一个 .so, 这里就不能再写一遍。 */

/* ---------- 收字节 ---------- */

typedef struct {
  char*  p;
  size_t n, cap;
  int    oom;
} Buf;

static void buf_push(Buf* b, const char* s, size_t n) {
  if (b->oom) return;
  if (b->n + n + 1 > b->cap) {
    size_t nc = b->cap ? b->cap : 4096;
    char* np;
    while (nc < b->n + n + 1) nc *= 2;
    np = (char*)realloc(b->p, nc);
    if (!np) { b->oom = 1; return; }
    b->p = np;
    b->cap = nc;
  }
  memcpy(b->p + b->n, s, n);
  b->n += n;
  b->p[b->n] = 0;
}

static size_t on_body(char* data, size_t sz, size_t n, void* ud) {
  Buf* b = (Buf*)ud;
  buf_push(b, data, sz * n);
  return sz * n;
}

static size_t on_head(char* data, size_t sz, size_t n, void* ud) {
  Buf* b = (Buf*)ud;
  buf_push(b, data, sz * n);
  return sz * n;
}

/* ---------- 一次交换 ---------- */

typedef struct {
  Buf  body;
  Buf  head;
  long status;
  int  net_err;          /* curl 调用本身失败 */
  char errmsg[256];
} Resp;

static void resp_free(Resp* r) {
  free(r->body.p);
  free(r->head.p);
  r->body.p = r->head.p = 0;
}

static int exchange(const char* method, const char* url,
                    struct curl_slist* hs, const char* body,
                    int want_head, int want_body, Resp* r) {
  CURL* h;
  CURLcode rc;
  char errbuf[CURL_ERROR_SIZE];

  memset(r, 0, sizeof *r);
  errbuf[0] = 0;

  h = curl_easy_init();
  if (!h) {
    snprintf(r->errmsg, sizeof r->errmsg, "curl_easy_init failed");
    r->net_err = 1;
    return 0;
  }

  curl_easy_setopt(h, CURLOPT_URL, url);
  curl_easy_setopt(h, CURLOPT_NOSIGNAL, 1L);
  curl_easy_setopt(h, CURLOPT_FOLLOWLOCATION, 1L);
  curl_easy_setopt(h, CURLOPT_TIMEOUT_MS, 30000L);
  curl_easy_setopt(h, CURLOPT_SSL_VERIFYPEER, 1L);
  curl_easy_setopt(h, CURLOPT_SSL_VERIFYHOST, 2L);
  curl_easy_setopt(h, CURLOPT_ERRORBUFFER, errbuf);
  curl_easy_setopt(h, CURLOPT_USERAGENT, "vela/0.1");

  if (want_body) curl_easy_setopt(h, CURLOPT_WRITEFUNCTION, on_body);
  if (want_body) curl_easy_setopt(h, CURLOPT_WRITEDATA, &r->body);
  if (want_head) {
    curl_easy_setopt(h, CURLOPT_HEADERFUNCTION, on_head);
    curl_easy_setopt(h, CURLOPT_HEADERDATA, &r->head);
  }
  if (hs) curl_easy_setopt(h, CURLOPT_HTTPHEADER, hs);
  if (body) {
    curl_easy_setopt(h, CURLOPT_POSTFIELDS, body);
    curl_easy_setopt(h, CURLOPT_POSTFIELDSIZE, (long)strlen(body));
  }
  if (method && strcmp(method, "POST") != 0 && strcmp(method, "GET") != 0) {
    /* HEAD 和自定义动词都走 CUSTOMREQUEST; POST 由 POSTFIELDS 自己带出来。 */
    curl_easy_setopt(h, CURLOPT_CUSTOMREQUEST, method);
    if (strcmp(method, "HEAD") == 0) curl_easy_setopt(h, CURLOPT_NOBODY, 1L);
  }
  if (method && strcmp(method, "POST") == 0 && !body) {
    curl_easy_setopt(h, CURLOPT_POST, 1L);
    curl_easy_setopt(h, CURLOPT_POSTFIELDS, "");
  }

  rc = curl_easy_perform(h);
  curl_easy_getinfo(h, CURLINFO_RESPONSE_CODE, &r->status);
  curl_easy_cleanup(h);

  if (rc != CURLE_OK) {
    snprintf(r->errmsg, sizeof r->errmsg, "%s",
             errbuf[0] ? errbuf : curl_easy_strerror(rc));
    r->net_err = 1;
    return 0;
  }
  return 1;
}

/* ---------- 五个入口 ---------- */

static const char* arg_str(const vela_value** argv, size_t argc, size_t i) {
  const vela_value* v = vela_arg(argv, argc, i);
  if (!v) return 0;
  return vela_str(v);
}

/* 2xx 算成功, 其余包成 Err("status N: ...")。 */
static vela_value* wrap(const Resp* r, int want_status) {
  if (r->net_err) return vela_err(r->errmsg);
  if (r->status < 200 || r->status >= 300) {
    char m[64];
    snprintf(m, sizeof m, "status %ld", r->status);
    return vela_err(m);
  }
  if (want_status) {
    const char* names[2];
    const vela_value* vals[2];
    char* body;
    names[0] = "status";
    names[1] = "body";
    vals[0] = vela_mk_int((int64_t)r->status);
    body = (char*)malloc(r->body.n + 1);
    if (!body) { vela_set_error("out of memory"); return 0; }
    memcpy(body, r->body.p ? r->body.p : "", r->body.n);
    body[r->body.n] = 0;
    vals[1] = vela_mk_str_own(body, r->body.n);
    return vela_ok(vela_mk_record(names, vals, 2));
  }
  {
    char* body = (char*)malloc(r->body.n + 1);
    vela_value* s;
    if (!body) { vela_set_error("out of memory"); return 0; }
    memcpy(body, r->body.p ? r->body.p : "", r->body.n);
    body[r->body.n] = 0;
    s = vela_mk_str_own(body, r->body.n);
    return vela_ok(s);
  }
}

VELA_FN(vela_net_get) {
  Resp r;
  vela_value* out;
  const char* url = arg_str(argv, argc, 0);
  if (!url || !*url) return vela_err("empty url");
  exchange("GET", url, 0, 0, 0, 1, &r);
  out = wrap(&r, 0);
  resp_free(&r);
  return out;
}

VELA_FN(vela_net_post) {
  Resp r;
  vela_value* out;
  const char* url = arg_str(argv, argc, 0);
  const char* body = arg_str(argv, argc, 1);
  if (!url || !*url) return vela_err("empty url");
  exchange("POST", url, 0, body ? body : "", 0, 1, &r);
  out = wrap(&r, 0);
  resp_free(&r);
  return out;
}

VELA_FN(vela_net_head) {
  Resp r;
  vela_value* out;
  const char* url = arg_str(argv, argc, 0);
  if (!url || !*url) return vela_err("empty url");
  exchange("HEAD", url, 0, 0, 1, 0, &r);
  if (r.net_err) { out = vela_err(r.errmsg); resp_free(&r); return out; }
  if (r.status < 200 || r.status >= 300) {
    char m[64];
    snprintf(m, sizeof m, "status %ld", r.status);
    out = vela_err(m);
  } else {
    char* h = (char*)malloc(r.head.n + 1);
    if (!h) { resp_free(&r); vela_set_error("out of memory"); return 0; }
    memcpy(h, r.head.p ? r.head.p : "", r.head.n);
    h[r.head.n] = 0;
    out = vela_ok(vela_mk_str_own(h, r.head.n));
  }
  resp_free(&r);
  return out;
}

VELA_FN(vela_net_request) {
  Resp r;
  vela_value* out;
  const char* method = arg_str(argv, argc, 0);
  const char* url = arg_str(argv, argc, 1);
  const vela_value* hdr = vela_arg(argv, argc, 2);
  const char* body = arg_str(argv, argc, 3);
  struct curl_slist* hs = 0;
  const char* ht = 0;

  if (!url || !*url) return vela_err("empty url");
  /* 第 3 个参数是 Map(Str, Str): 逐个键值取出来拼成 "K: V" */
  if (hdr && vela_len(hdr) > 0) {
    size_t i, n = vela_len(hdr);
    for (i = 0; i < n; ++i) {
      const vela_value* k = 0;
      const vela_value* v = vela_map_entry(hdr, i, &k);
      if (!k || !v) continue;
      {
        char line[1024];
        snprintf(line, sizeof line, "%s: %s", vela_str(k), vela_str(v));
        hs = curl_slist_append(hs, line);
      }
    }
    (void)ht;
  }
  exchange(method ? method : "GET", url, hs, body, 0, 1, &r);
  out = wrap(&r, 1);
  resp_free(&r);
  if (hs) curl_slist_free_all(hs);
  return out;
}

VELA_FN(vela_net_download) {
  Resp r;
  const char* url = arg_str(argv, argc, 0);
  const char* to = arg_str(argv, argc, 1);
  FILE* f;
  vela_value* out;

  if (!url || !*url) return vela_err("empty url");
  if (!to || !*to) return vela_err("empty path");
  exchange("GET", url, 0, 0, 0, 1, &r);
  if (r.net_err) { out = vela_err(r.errmsg); resp_free(&r); return out; }
  if (r.status < 200 || r.status >= 300) {
    char m[64];
    snprintf(m, sizeof m, "status %ld", r.status);
    out = vela_err(m);
    resp_free(&r);
    return out;
  }
  f = fopen(to, "wb");
  if (!f) { resp_free(&r); return vela_err("open failed"); }
  if (r.body.n && fwrite(r.body.p, 1, r.body.n, f) != r.body.n) {
    fclose(f);
    resp_free(&r);
    return vela_err("write failed");
  }
  fclose(f);
  resp_free(&r);
  return vela_ok(vela_mk_nil());
}
