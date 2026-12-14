#pragma once
/**
 * \file backend/bc_cache.h
 * \brief 编译缓存的对外接口。
 * 缓存是**优化**, 不是正确性依赖: 任何一个函数都可能失败、拒绝、什么都不做,
 * 调用方必须能在返回"没有"的时候照常走编译路径, 且行为完全一样。所以这里所有
 * 接口只回答"有没有命中", 不抛异常, 不打印, 不改变运行语义。
 * 存的是 BcModule 编译产物的一份**段**:
 * funcs / consts / names / fields / pats / fordescs 六张池里本次编译追加的那
 * 一段 + defs + imports (+ 模块的 exports) + 统计。命中时把这段按原逻辑追加
 * 回 g_base 并按下标差改写成操作数, 效果等价于"再编译一遍", 但没走 lex /
 * parse / check / compile。
 * 键 = 源文件路径 + 内容 sha256 + kCompilerFp。mtime 不参与 —— 内容相同就该
 * 命中, 内容变了就失效, mtime 会骗人。
 * 键之外还有一份**依赖清单**: 这个文件 import 到的全部模块的规范化路径 + 内容
 * sha256 (递归, 平铺成一张表)。命中前逐个核对, 任何一个变了或没了就是 miss。
 * 理由见 bc_cache.cpp 顶部第 6 条: 只按自己的内容哈希命中, 会让"主程序没变、
 * 被导入模块的 export 变了"这种情形跳过检查器, 同一个程序于是有两种诊断。
 * 依赖清单是递归的, 所以主文件的条目里也记着二级、三级依赖。
 */

#include <cstddef>
#include <memory>
#include <string>
#include <vector>

#include "bc.h"

/// --no-cache。定义在 bc_cache.cpp; main.cpp 从 argv 里摘掉这个开关后置位。
extern bool g_cache_off;

/// 代码库六张池的写入位置快照: "这次编译从哪儿开始追加"。
struct BcPoolMark {
  size_t funcs = 0;
  size_t consts = 0;
  size_t names = 0;
  size_t fields = 0;
  size_t pats = 0;
  size_t fordescs = 0;
};

/// 当前 g_base 的位置。g_base 还没建时返回全 0。
BcPoolMark bc_pool_mark();

/// 一次编译/缓存读写的内容单位。exports 只有导入模块用得上 (主文件不 export)。
struct BcCacheUnit {
  std::vector<BcModule::TypeInfo> types;   // ADT 类型表, 迭代协议按它分派
  std::vector<BcModule::RecordInfo> records;
  std::vector<BcModule::TopDef> defs;
  std::vector<ImportDecl>       imports;
  std::vector<std::string>      exports;
};

enum class BcCacheResult { Off, Hit, Miss };

/// 主文件: 命中则把段追加进 g_base, 返回模块; 未命中返回空。
std::shared_ptr<BcModule> bc_cache_load_main(const std::string& path, const std::string& src,
                                            BcCacheResult* res);

/// 主文件编译完之后**先扣在内存里**, 不落盘。原因是依赖清单: 主文件 import 的
/// 模块这会儿还没加载, 它们各自的依赖也就还不知道; 现在写出去只能写半张表。
/// 等 bc_run 把模块都加载完, 由 bc_cache_commit_main 一次性写出去。
void bc_cache_store_main(const std::string& path, const std::string& src,
                         const BcPoolMark& mark, const std::shared_ptr<BcModule>& m);

/// 跑完之后收尾: 把本次所有未落盘的条目 (主文件 + 各导入模块) 连同**完整**的
/// 依赖清单写进缓存。依赖收不齐的条目直接不写 —— 宁可下次重编, 不写半张表。
/// 没调用它就等于本次不写缓存, 下次照常 miss, 行为不变。
void bc_cache_commit_main();

/// 导入模块: 命中返回 true 并填好 out; 未命中返回 false, 调用方照常 lex/parse。
bool bc_cache_load_module(const std::string& abs, const std::string& src, BcCacheUnit* out);

/// 导入模块编译完之后交出去 (同样在 commit 时才真正落盘)。
void bc_cache_store_module(const std::string& abs, const std::string& src,
                           const BcPoolMark& mark, const BcCacheUnit& unit);

/// --explain 用: 主文件的结果 + 模块命中计数 (自上次 reset 起)。
BcCacheResult bc_cache_last();
long          bc_cache_module_hits();
long          bc_cache_module_misses();
long          bc_cache_last_deps();
const char*   bc_cache_result_name(BcCacheResult r);
void          bc_cache_reset_stats();

/// 缓存目录 (跟着可执行文件所在的 BUILD 目录走)。出错时返回一个仍可尝试的路径。
std::string bc_cache_dir();

/// 一个 `.vbc` 条目里记录的源文件路径 (文件头里的那个 `path`), 给 `vela cache`
/// 判断"这个条目对应的源文件还在不在"用。读不出来、魔数/长度/校验对不上 (损坏)
/// 返回空串。不要求编译器指纹匹配: 旧编译器留下的条目仍是合法条目, 只是会 miss。
std::string bc_cache_entry_source(const std::string& path);
