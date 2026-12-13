// 包管理需要的那一点点 HTTP: 下载 release 里的预编译产物。
//
// 直接借运行时的 net.get —— 它已经把 WinHTTP / libcurl 两套平台差异吃掉了。
// 包管理不另起一套。
#ifndef VELA_PKG_HTTP_H
#define VELA_PKG_HTTP_H

#include <string>

namespace vela {
namespace pkg {

// 成功返回 true。body 是原始字节 (二进制安全); 失败时 err 带原因。
bool http_get(const std::string& url, std::string* body, std::string* err);

}  // namespace pkg
}  // namespace vela

#endif  // VELA_PKG_HTTP_H
