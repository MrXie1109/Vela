// JSON: 包管理只用到这一个数据格式 (vela.json / vela.lock / env.json).
//
// 不引第三方库的理由和 curl 那条不一样 —— 这里不是"vendored 一份很重的东西",
// 是这个子集小到手写更省事: 包管理要读的 JSON 全是自己写的文本, 没有流式、
// 没有超大文档、没有注释和尾逗号。手写的代价是必须严格 —— 报错要带行列,
// 不能"读不动就跳过"。
//
// 对象保留插入顺序。锁文件的 diff 要干净, 靠的就是"写回去的顺序和读进来时
// 一样", 而不是把键排序。
#ifndef VELA_PKG_JSON_H
#define VELA_PKG_JSON_H

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace vela {
namespace pkg {

class Json {
 public:
  enum class Type { Null, Bool, Num, Str, Arr, Obj };

  Json() = default;

  static Json null();
  static Json boolean(bool b);
  static Json number(double d);
  static Json integer(int64_t i);
  static Json string(std::string s);
  static Json array();
  static Json object();

  Type type() const { return t_; }
  bool is_null() const { return t_ == Type::Null; }
  bool is_bool() const { return t_ == Type::Bool; }
  bool is_num() const { return t_ == Type::Num; }
  bool is_str() const { return t_ == Type::Str; }
  bool is_arr() const { return t_ == Type::Arr; }
  bool is_obj() const { return t_ == Type::Obj; }

  bool         as_bool() const { return b_; }
  double       as_num() const { return num_; }
  bool         is_int() const { return is_int_; }
  int64_t      as_int() const { return i_; }
  const std::string& as_str() const { return s_; }

  // 数组
  const std::vector<Json>& items() const { return arr_; }
  void push(Json v) { arr_.push_back(std::move(v)); }

  // 对象。顺序是插入顺序, 查找是线性 —— 这些文档都只有几个键。
  const std::vector<std::pair<std::string, Json>>& entries() const { return obj_; }
  bool has(const std::string& k) const { return find(k) != nullptr; }
  const Json* find(const std::string& k) const;
  bool set(std::string k, Json v);          // 已存在则替换, 保持原位置

  // 解析。失败抛 VelaError, 消息里带 "file:line:col: ..."。
  static Json parse(const std::string& text, const std::string& file);

  // 序列化。indent < 0 表示压成一行。
  std::string dump(int indent = 2) const;

 private:
  Type        t_ = Type::Null;
  bool        b_ = false;
  double      num_ = 0;
  bool        is_int_ = false;
  int64_t     i_ = 0;
  std::string s_;
  std::vector<Json>                              arr_;
  std::vector<std::pair<std::string, Json>>      obj_;

  void dump_to(std::string& out, int indent, int depth) const;
};

}  // namespace pkg
}  // namespace vela

#endif  // VELA_PKG_JSON_H
