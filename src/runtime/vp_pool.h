#pragma once
/**
 * \file runtime/vp_pool.h
 * \brief 定长块池 + 给 shared_ptr 用的分配器。
 *
 * 为什么需要它: Env 节点和 Value 是全解释器最烫的两个分配点 ——
 *   每轮 for 循环 2 个 Env (循环变量 + 累加变量), 每层函数调用每个实参 1 个;
 *   每个整数运算结果 1 个 Value。一个 200000 元素的 qsort 要分配回收上千万次,
 *   实测 30% 的 CPU 时间花在内核里 (页错误 + malloc 的大块 mmap/munmap)。
 *
 * 做法: 按请求字节数分档 (16..512), 每档一条线程局部自由链。分配退化成一次
 * 链表 pop, 释放退化成一次 push, 没有 malloc/free, 也就没有随之而来的缺页。
 * 超过 512 字节的照旧走 operator new —— 大对象 (List 的 items 之类) 不是热点,
 * 池化它们只会把内存钉住。
 *
 * **不碰引用计数**: 池只管内存, shared_ptr 的控制块和原子计数原样保留。Env
 * 会被 navis 带着跨 nauta 搬移, 语义必须还是 shared_ptr 那一套。
 *
 * 跨线程: 池是线程局部的, 在哪条线程上释放就回哪条线程的表。这不需要任何
 * 同步 —— 一条链只被一条线程碰。
 */

#include <cstddef>
#include <new>

namespace vela {

/// 单档自由链的上限。超了就把块还给系统, 免得长时间运行的进程把峰值钉住。
constexpr int kPoolCapPerClass = 4096;

/// 池能服务的最大块 (含)。再大的走 operator new。
constexpr std::size_t kPoolMaxBlock = 512;

/// 块大小分档数 (16 字节一档)。
constexpr std::size_t kPoolClasses = kPoolMaxBlock / 16;

void* pool_alloc(std::size_t n);
void pool_free(void* p, std::size_t n);

/// 给 std::allocate_shared / 容器用的分配器。无状态 (所有实例等价),
/// 内存来自线程局部池。
template <class T>
struct PoolAlloc {
  using value_type = T;

  PoolAlloc() = default;
  template <class U>
  PoolAlloc(const PoolAlloc<U>&) {}

  T* allocate(std::size_t n) {
    return static_cast<T*>(pool_alloc(n * sizeof(T)));
  }
  void deallocate(T* p, std::size_t n) {
    pool_free(p, n * sizeof(T));
  }

  template <class U>
  bool operator==(const PoolAlloc<U>&) const { return true; }
  template <class U>
  bool operator!=(const PoolAlloc<U>&) const { return false; }
};

}  // namespace vela
