#pragma once

#include <vector>
#include "value.h"

// HTTP 的两个入口。实现在 src/net.cpp，内建注册在 builtins.cpp 的表里。
//
// 只做客户端，只做 GET/POST，只处理「拿到完整响应体」这一种用法。
// 不支持 PUT/DELETE、不支持流式、不支持自定义证书。够用为止。
//
// Windows 上用 WinHTTP (系统自带, 链接 -lwinhttp)，所以 https 可用。

/// net.get(url) -> Ok(Str) | Err(Str)
/// 状态码非 2xx 时返回 Err, 内容是 "<code> <reason>: <body 前若干字节>"。
VP net_get_builtin(const std::vector<VP>& a);

/// net.post(url, body) -> Ok(Str) | Err(Str)
/// body 以 Content-Type: text/plain 发送。
VP net_post_builtin(const std::vector<VP>& a);
