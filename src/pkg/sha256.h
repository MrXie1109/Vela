// SHA-256。只为一件事: 校验 release 里下载回来的预编译产物 (规范 §6.4)。
// 标准算法, 不引库 —— 引一个加密库只为算一个摘要, 不划算。
#ifndef VELA_PKG_SHA256_H
#define VELA_PKG_SHA256_H

#include <string>

namespace vela {
namespace pkg {

// 小写十六进制摘要, 64 个字符。
std::string sha256_hex(const std::string& data);

}  // namespace pkg
}  // namespace vela

#endif  // VELA_PKG_SHA256_H
