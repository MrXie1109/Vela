#ifndef VELA_PKG_ERROR_H
#define VELA_PKG_ERROR_H

#include <stdexcept>
#include <string>

namespace vela {
namespace pkg {

// 包管理的错误。刻意不继承 VelaError: 那一套是给"程序自己的语法/类型/运行时"
// 用的, 走的是诊断渲染链 (源码位置、片段、着色)。包管理的错误发生在程序跑起来
// 之前, 也没有 Vela 源码位置可言, 一行 "vela: ..." 就是它能给的全部。
struct PkgError : std::runtime_error {
  explicit PkgError(const std::string& m) : std::runtime_error(m) {}
};

[[noreturn]] inline void pkg_fail(const std::string& msg) { throw PkgError(msg); }

}  // namespace pkg
}  // namespace vela

#endif  // VELA_PKG_ERROR_H
