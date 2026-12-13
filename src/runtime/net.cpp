/**
 * \file runtime/net.cpp
 */

#include "net.h"

#include <fstream>
#include <string>
#include <vector>

#include "builtins.h"
#include "ioengine.h"
#include "value.h"
#include "runtime/net_curl.h"

// 下层是 libcurl(整包 vendor 在 third_party/ 下, 静态链接), 三个平台同一套。
// 这里只做「一次性把响应体拿全」这一种用法: 不做流式、不做连接复用。
//
// 一次交换 (exchange) 是唯一的下层动作: 五个公开入口 (get/post/head/request/
// download) 只是「要哪个输出、怎么处理状态码」不同, 网络那一段不重复写五遍。

namespace {

// 和 builtins.cpp 里那两个同名同形, 但那边是文件内 static, 这里只能自己再写一份。
VP ok(const VP& v) { return mk_adt("Ok", std::vector<VP>{v}); }
VP err(const std::string& m) { return mk_adt("Err", std::vector<VP>{mk_str(m)}); }

struct Response {
  bool        ok = false;
  std::string error;
  long        status = 0;
  std::string reason;
  std::string header_lines;
  std::string body;
};

// headers_text 是 "Name: Value\r\n" 形式的串, 拆回键值对喂给 curl。
bool exchange(const std::string& method, const std::string& url,
              const std::string& headers_text, const std::string& body,
              bool want_headers, bool want_body, Response& r) {
  std::vector<std::pair<std::string, std::string>> hs;
  size_t pos = 0;
  while (pos < headers_text.size()) {
    size_t eol = headers_text.find("\r\n", pos);
    if (eol == std::string::npos) eol = headers_text.size();
    std::string line = headers_text.substr(pos, eol - pos);
    pos = eol + 2;
    size_t colon = line.find(':');
    if (colon == std::string::npos) continue;
    std::string k = line.substr(0, colon);
    std::string v = line.substr(colon + 1);
    while (!v.empty() && v[0] == ' ') v.erase(v.begin());
    hs.emplace_back(std::move(k), std::move(v));
  }
  long status = 0;
  std::string hb, hh;
  if (!vela::curl_exchange(method, url, hs, body, want_headers, want_body,
                     hb, hh, status, r.error))
    return false;
  r.ok = true;
  r.status = status;
  r.body = std::move(hb);
  r.header_lines = std::move(hh);
  return true;
}

// 状态码判定 + 错误消息格式, 五个入口共用。
// 非 2xx 的 Err 里带状态码、原因短语和响应体前 200 字节 —— 排错时这三样够用。
VP finish(const Response& r) {
  if (!r.ok) return err(r.error);
  if (r.status >= 200 && r.status < 300) return ok(mk_str(r.body));
  std::string msg = std::to_string((long long)r.status);
  if (!r.reason.empty()) msg += " " + r.reason;
  msg += ": " + r.body.substr(0, 200);
  return err(msg);
}

// 参数检查: 单独拿出来, 让「类型错」在提交前就报, 而不是变成 Err。
const std::string& want_url(const std::vector<VP>& a, const char* f) {
  if (a.empty() || !a[0] || a[0]->tag != Tag::Str)
    fail(std::string(f) + ": 1st argument must be Str");
  return a[0]->s;
}

std::string lower_ascii(std::string s) {
  for (char& c : s)
    if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
  return s;
}

// Map(Str -> Str) 变成 WinHTTP 要的 "Name: Value\r\n" 块。
// Content-Type 缺省时补 text/plain —— get/post 的老行为就靠这一条保住。
std::string header_block(const std::vector<VP>& a, size_t pos, bool body_present) {
  std::string out;
  bool has_type = false;
  if (a.size() > pos && a[pos] && a[pos]->tag == Tag::Map) {
    for (const auto& e : map_entries(a[pos])) {
      if (!e.first || e.first->tag != Tag::Str)
        fail("net.request: header names must be Str");
      if (!e.second || e.second->tag != Tag::Str)
        fail("net.request: header values must be Str (" + e.first->s + ")");
      if (lower_ascii(e.first->s) == "content-type") has_type = true;
      out += e.first->s;
      out += ": ";
      out += e.second->s;
      out += "\r\n";
    }
  }
  if (body_present && !has_type) out += "Content-Type: text/plain; charset=utf-8\r\n";
  return out;
}

// "Name: Value\r\n..." -> Map。同名头合并成 "a, b" (Set-Cookie 会重复出现,
// 直接塞两份会让 Map 里出现两个同样的键)。
VP header_map(const std::string& lines) {
  std::vector<std::pair<VP, VP>> es;
  size_t pos = 0;
  while (pos < lines.size()) {
    size_t eol = lines.find("\r\n", pos);
    std::string line =
        eol == std::string::npos ? lines.substr(pos) : lines.substr(pos, eol - pos);
    pos = eol == std::string::npos ? lines.size() : eol + 2;
    if (line.empty()) continue;
    size_t colon = line.find(':');
    if (colon == std::string::npos) continue;
    std::string name = line.substr(0, colon);
    std::string val  = line.substr(colon + 1);
    while (!val.empty() && (val.front() == ' ' || val.front() == '\t')) val.erase(val.begin());
    bool merged = false;
    for (auto& e : es) {
      if (e.first->s == name) {
        e.second = mk_str(e.second->s + ", " + val);
        merged = true;
        break;
      }
    }
    if (!merged) es.push_back({mk_str(name), mk_str(val)});
  }
  return mk_map(std::move(es));
}

}  // namespace

VP net_get_builtin(const std::vector<VP>& a) {
  if (a.size() != 1)
    fail("net.get: expected 1 argument, got " + std::to_string(a.size()) + " args");
  const std::string url = want_url(a, "net.get");
  // 走并行 IO 通道: 提交即返回, 真正要结果的时候 (`<-`) 才等。
  return mk_pending(io_parallel([url]() -> VP {
    Response r;
    exchange("GET", url, std::string(), std::string(), false, true, r);
    return finish(r);
  }));
}

VP net_post_builtin(const std::vector<VP>& a) {
  if (a.size() != 2)
    fail("net.post: expected 2 arguments, got " + std::to_string(a.size()) + " args");
  const std::string url = want_url(a, "net.post");
  if (!a[1] || a[1]->tag != Tag::Str) fail("net.post: 2nd argument must be Str");
  const std::string body = a[1]->s;
  return mk_pending(io_parallel([url, body]() -> VP {
    Response r;
    exchange("POST", url, "Content-Type: text/plain; charset=utf-8\r\n", body, false, true, r);
    return finish(r);
  }));
}

VP net_head_builtin(const std::vector<VP>& a) {
  if (a.size() != 1)
    fail("net.head: expected 1 argument, got " + std::to_string(a.size()) + " args");
  const std::string url = want_url(a, "net.head");
  return mk_pending(io_parallel([url]() -> VP {
    Response r;
    exchange("HEAD", url, std::string(), std::string(), true, false, r);
    if (!r.ok) return err(r.error);
    if (r.status < 200 || r.status >= 300) {
      std::string msg = std::to_string((long long)r.status);
      if (!r.reason.empty()) msg += " " + r.reason;
      return err(msg);
    }
    return ok(header_map(r.header_lines));
  }));
}

VP net_request_builtin(const std::vector<VP>& a) {
  if (a.size() != 4)
    fail("net.request: expected 4 arguments, got " + std::to_string(a.size()) + " args");
  if (!a[0] || a[0]->tag != Tag::Str) fail("net.request: 1st argument must be Str");
  const std::string method = a[0]->s;
  // url 是第二个参数, 所以不能借 want_url —— 那个看的是 a[0]。
  if (!a[1] || a[1]->tag != Tag::Str) fail("net.request: 2nd argument must be Str");
  const std::string url = a[1]->s;
  if (!a[2] || a[2]->tag != Tag::Map) fail("net.request: 3rd argument must be Map");
  if (!a[3] || a[3]->tag != Tag::Str) fail("net.request: 4th argument must be Str");
  const std::string body  = a[3]->s;
  const std::string hdrs  = header_block(a, 2, !body.empty());
  const bool        has_body = !body.empty();
  return mk_pending(io_parallel([method, url, hdrs, body, has_body]() -> VP {
    Response r;
    exchange(method, url, hdrs, body, has_body, true, r);
    return finish(r);
  }));
}

VP net_download_builtin(const std::vector<VP>& a) {
  if (a.size() != 2)
    fail("net.download: expected 2 arguments, got " + std::to_string(a.size()) + " args");
  const std::string url = want_url(a, "net.download");
  if (!a[1] || a[1]->tag != Tag::Str) fail("net.download: 2nd argument must be Str");
  const std::string path = a[1]->s;
  return mk_pending(io_parallel([url, path]() -> VP {
    Response r;
    exchange("GET", url, std::string(), std::string(), false, true, r);
    if (!r.ok) return err(r.error);
    if (r.status < 200 || r.status >= 300)
      return err(std::to_string((long long)r.status) +
                 (r.reason.empty() ? "" : " " + r.reason));
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) return err("open failed: " + path);
    out.write(r.body.data(), (std::streamsize)r.body.size());
    out.flush();
    if (!out) return err("write failed: " + path);
    return ok(mk_int((int64_t)r.body.size()));
  }));
}
