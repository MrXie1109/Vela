// 版本与约束。规范的 §4 (版本) 与 §5.3 (约束语法) 落在这里。
//
// 只有两件事: 比较两个版本, 判断一个版本满不满足一条约束。求解器要的全部
// 就这些 —— 它不做回溯, 所以不需要"版本区间代数"那一套。
#ifndef VELA_PKG_VERSION_H
#define VELA_PKG_VERSION_H

#include <string>
#include <vector>

namespace vela {
namespace pkg {

struct Version {
  int         major = 0;
  int         minor = 0;
  int         patch = 0;
  std::string pre;          // 预发布后缀, 空表示正式版

  bool ok() const { return !bad_; }
  const std::string& text() const { return text_; }

  // "1.2.3" / "1.2.3-rc1"。不合法返回 bad 的那个 (ok() 为假)。
  static Version parse(const std::string& s);

  int compare(const Version& o) const;
  bool operator<(const Version& o) const { return compare(o) < 0; }
  bool operator==(const Version& o) const { return compare(o) == 0; }
  bool operator!=(const Version& o) const { return compare(o) != 0; }

 private:
  bool        bad_ = false;
  std::string text_;
};

// 一条约束。解析失败时 ok() 为假, 消息里说明原样是什么。
struct Constraint {
  enum class Op { Any, Caret, Tilde, Gte, Gt, Lte, Lt, Eq };

  struct Term {
    Op      op;
    Version v;
  };

  std::vector<Term> terms;    // 合取
  bool       bad_ = false;
  std::string text_;
  std::string why_;

  bool ok() const { return !bad_; }
  const std::string& text() const { return text_; }
  const std::string& why() const { return why_; }

  // 裸版本号等价于 ^版本号; 空格分隔的多个项是合取。
  static Constraint parse(const std::string& s);

  bool match(const Version& v) const;
};

}  // namespace pkg
}  // namespace vela

#endif  // VELA_PKG_VERSION_H
