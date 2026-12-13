// 文件系统的几件小事。包管理要建目录、读文件、判断存在, 这些在 <filesystem>
// 里都有 —— 但那条路会把 GCC 8 之前的工具链和一部分 MinGW 挡在门外, 而
// 这个仓库的其余部分一直是裸 <cstdio> + <windows.h>/<dirent.h>。
// 几十行手写换"什么编译器都能编", 值。
#ifndef VELA_PKG_FSUTIL_H
#define VELA_PKG_FSUTIL_H

#include <string>
#include <vector>

namespace vela {
namespace pkg {

// 掐掉首尾空白与换行 —— 外部命令的输出直接进诊断时要用。
std::string trim_newlines(const std::string& s);

std::string path_join(const std::string& a, const std::string& b);
std::string dir_name(const std::string& p);
std::string base_name(const std::string& p);
std::string absolute(const std::string& p);      // 不做 .. 归一, 只接上当前目录
std::string normalize(const std::string& p);     // 折叠 . 与 .., 统一分隔符

bool exists(const std::string& p);
bool is_dir(const std::string& p);
bool is_file(const std::string& p);

void mkdir_p(const std::string& p);
std::string read_file(const std::string& p);      // 失败抛 PkgError
void write_file(const std::string& p, const std::string& data);
void remove_all(const std::string& p);

// 递归复制。目标目录会先被清空 —— install 是"装成这个样子", 不是"往里加"。
void copy_tree(const std::string& from, const std::string& to);

// 递归列出目录下所有文件的相对路径 (正斜杠)。目录本身不出现。
std::vector<std::string> walk_files(const std::string& root);

}  // namespace pkg
}  // namespace vela

#endif  // VELA_PKG_FSUTIL_H
