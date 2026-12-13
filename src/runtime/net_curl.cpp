/**
 * \file runtime/net_curl.cpp
 * \brief HTTP/HTTPS 客户端，三个平台共用一套 libcurl。
 *
 * libcurl 的源码在 third_party/curl-8.11.1，静态链接。TLS 后端按平台选：
 * Windows 用 Schannel（系统自带），Linux 用 OpenSSL，macOS 用 SecureTransport
 * ——都在 third_party/build_curl.sh 里配。
 *
 * 许可：libcurl 是 MIT/X derivative（https://curl.se/docs/copyright.html），
 * 可以商用、可以改、可以闭源，条件只是保留版权声明。这里没有改它。
 *
 * 为什么整包 vendor 而不是找系统库：三个平台的 soname、头文件位置、TLS 后端
 * 都不一样，靠 pkg-config 或 dlopen 猜一遍比直接编一份确定的多。代价是仓库
 * 大 30MB。
 */

#include "runtime/net_curl.h"

#include <curl/curl.h>

#include <mutex>
#include <string>
#include <vector>

namespace vela {

namespace {

size_t on_body(char* p, size_t sz, size_t n, void* ud) {
  static_cast<std::string*>(ud)->append(p, sz * n);
  return sz * n;
}

size_t on_header(char* p, size_t sz, size_t n, void* ud) {
  static_cast<std::string*>(ud)->append(p, sz * n);
  return sz * n;
}

// 只在第一次调用时做全局初始化。curl_global_init 不是线程安全的，用
// call_once 兜住 —— 这个函数会被多个 nauta 同时进来。
void ensure_global_init() {
  static std::once_flag once;
  std::call_once(once, [] { curl_global_init(CURL_GLOBAL_DEFAULT); });
}

}  // namespace

bool curl_available() { return true; }

bool curl_exchange(const std::string& method, const std::string& url,
                   const std::vector<std::pair<std::string, std::string>>& headers,
                   const std::string& body, bool want_headers, bool wait_body,
                   std::string& out_body, std::string& out_headers,
                   long& out_status, std::string& out_error) {
  ensure_global_init();
  CURL* h = curl_easy_init();
  if (!h) {
    out_error = "net: curl_easy_init failed";
    return false;
  }

  std::string bodybuf, headbuf;
  curl_easy_setopt(h, CURLOPT_URL, url.c_str());
  curl_easy_setopt(h, CURLOPT_NOSIGNAL, 1L);
  curl_easy_setopt(h, CURLOPT_FOLLOWLOCATION, 1L);
  curl_easy_setopt(h, CURLOPT_TIMEOUT_MS, 30000L);
  curl_easy_setopt(h, CURLOPT_SSL_VERIFYPEER, 1L);
  curl_easy_setopt(h, CURLOPT_SSL_VERIFYHOST, 2L);
  curl_easy_setopt(h, CURLOPT_WRITEFUNCTION, &on_body);
  curl_easy_setopt(h, CURLOPT_WRITEDATA, &bodybuf);
  if (want_headers) {
    curl_easy_setopt(h, CURLOPT_HEADERFUNCTION, &on_header);
    curl_easy_setopt(h, CURLOPT_HEADERDATA, &headbuf);
  }
  if (!method.empty() && method != "GET") {
    curl_easy_setopt(h, CURLOPT_CUSTOMREQUEST, method.c_str());
  }
  if (!body.empty()) {
    curl_easy_setopt(h, CURLOPT_POSTFIELDS, body.data());
    curl_easy_setopt(h, CURLOPT_POSTFIELDSIZE, (long)body.size());
  }
  if (!wait_body) curl_easy_setopt(h, CURLOPT_NOBODY, 1L);

  curl_slist* hs = nullptr;
  for (auto& kv : headers) {
    std::string line = kv.first + ": " + kv.second;
    hs = curl_slist_append(hs, line.c_str());
  }
  if (hs) curl_easy_setopt(h, CURLOPT_HTTPHEADER, hs);

  CURLcode rc = curl_easy_perform(h);
  long status = 0;
  curl_easy_getinfo(h, CURLINFO_RESPONSE_CODE, &status);
  if (hs) curl_slist_free_all(hs);
  curl_easy_cleanup(h);

  if (rc != CURLE_OK) {
    out_error = std::string("net: ") + curl_easy_strerror(rc);
    return false;
  }
  out_status = status;
  out_body = std::move(bodybuf);
  out_headers = std::move(headbuf);
  return true;
}

}  // namespace vela
