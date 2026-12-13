/**
 * \file runtime/vp_pool.cpp
 */

#include "vp_pool.h"

#include <cstdint>
#include <cstdlib>

namespace vela {
namespace {

/// 每条线程一份: 每档一条自由链 (链结点就存在块自己的头 8 字节里),
/// 外加每档当前有几个块, 用来卡上限。
struct Pool {
  void*  head[kPoolClasses] = {};
  int    n[kPoolClasses]    = {};
};

thread_local Pool t_pool;

/// 池的开关。`VELA_NO_POOL=1` 时全部退回 operator new / delete ——
/// 用来 A/B 对比"池省了多少"和"跨线程归还贵不贵", 也是池出问题时的逃生口。
/// 进程生命周期内不变, 所以不存在"这块是池分配的、那块不是"的混用。
bool pool_on() {
  static const bool on = [] {
    const char* v = std::getenv("VELA_NO_POOL");
    return !(v && v[0] == '1');
  }();
  return on;
}

inline std::size_t class_of(std::size_t n) { return (n + 15) / 16 - 1; }

}  // namespace

void* pool_alloc(std::size_t n) {
  if (!pool_on() || n > kPoolMaxBlock || n == 0) return ::operator new(n ? n : 1);
  const std::size_t c = class_of(n);
  void* p = t_pool.head[c];
  if (p) {
    t_pool.head[c] = *static_cast<void**>(p);
    --t_pool.n[c];
    return p;
  }
  return ::operator new((c + 1) * 16);
}

void pool_free(void* p, std::size_t n) {
  if (!p) return;
  if (!pool_on() || n > kPoolMaxBlock || n == 0) {
    ::operator delete(p);
    return;
  }
  const std::size_t c = class_of(n);
  if (t_pool.n[c] >= kPoolCapPerClass) {
    // 这一档已经攒够了, 多出来的还给系统 —— 池只保证"热路径不碰 malloc",
    // 不负责把峰值内存钉住。
    ::operator delete(p);
    return;
  }
  *static_cast<void**>(p) = t_pool.head[c];
  t_pool.head[c] = p;
  ++t_pool.n[c];
}

}  // namespace vela
