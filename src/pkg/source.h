// 来源: 导入路径怎么变成一个可以 clone 的地址, 以及缓存里的那个裸仓库怎么用。
// 规范 §9 (来源与镜像) 与 §8.2 (缓存布局)。
#ifndef VELA_PKG_SOURCE_H
#define VELA_PKG_SOURCE_H

#include <string>
#include <vector>

namespace vela {
namespace pkg {

// github.com/acme/json -> https://github.com/acme/json.git
// 已以 .git 结尾的原样用; 配了镜像就换主机前缀 (路径不变)。
std::string url_for(const std::string& import_path);

// 这个地址在我们自己这边的目录名: <cache>/git/<host>/<owner>/<repo>.git
std::string repo_cache_dir(const std::string& url);

struct TagRef {
  std::string        ref;    // refs/tags/v1.2.0
  std::string        sha;    // 40 位
  std::string        name;   // v1.2.0
};

// 远端有哪些 tag。不 clone, 一条 ls-remote。
std::vector<TagRef> list_tags(const std::string& url);

// 确保缓存里有这个提交的对象。spec 可以是 ref 名或 40 位提交号。
void fetch_spec(const std::string& url, const std::string& spec);

// 从缓存读某个提交里的一个文件。不存在返回空串。
std::string show_file(const std::string& url, const std::string& commit,
                      const std::string& path);

// 把提交导出成一个干净的目录 (不含 .git)。
void export_tree(const std::string& url, const std::string& commit,
                 const std::string& dest);

// 缓存里已经有这个提交了吗。
bool have_commit(const std::string& url, const std::string& commit);

}  // namespace pkg
}  // namespace vela

#endif  // VELA_PKG_SOURCE_H
