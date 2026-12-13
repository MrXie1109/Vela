#pragma once
/**
 * \file runtime/net_curl.h
 * \brief POSIX 上的 HTTP 客户端接口（libcurl 动态加载）。
 *
 * 只在非 Windows 上编。Windows 走 net.cpp 里的 WinHTTP 实现。
 */

#include <string>
#include <utility>
#include <vector>

namespace vela {

/// 运行时找得到 libcurl 吗。找不到时 net.* 一律返回 Err。
bool curl_available();

/// 一次请求。返回 false 表示传输层失败（连线、超时、TLS），out_error 有原因。
/// 返回 true 时 out_status 是 HTTP 状态码，2xx 与否由调用方判。
bool curl_exchange(const std::string& method, const std::string& url,
                   const std::vector<std::pair<std::string, std::string>>& headers,
                   const std::string& body, bool want_headers, bool wait_body,
                   std::string& out_body, std::string& out_headers,
                   long& out_status, std::string& out_error);

}  // namespace vela
