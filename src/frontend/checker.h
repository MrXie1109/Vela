#pragma once

#include <map>
#include <string>
#include <vector>
#include "ast.h"

/// 启动时类型检查。标注驱动的局部推断, 不做完整的 Hindley-Milner:
///   - 有标注就用标注当边界
///   - 没标注的绑定从初始化表达式推
///   - 推不出来的地方是 Any, Any 与任何类型兼容(不报错); 标注里也能写 Any
///   - 容器里的类型参数只在单个函数体内一致性检查, 跨函数不做
/// 宁可漏检, 不误报: 任何"标注读起来可能是别的东西"的位置一律放行。
///
/// 已经确立的签名, 来自本次检查之前的环境。
///
/// REPL 一段一段地求值, 每段的 Program 里只有这一段自己的定义 —— 调用前几段
/// 定义的函数时, 检查器本该知道那个函数的签名。这里就是那份"外面有什么"的
/// 快照: 类型写成标注文本 (`"List(Int)"`), 和 Definition::param_types 同形。
struct OuterSig {
  // false: 这是个**值**, 只知道名字, 类型不确定。值没有参数列表, 硬塞进
  // 函数签名表会让 `x + 1` 走调用检查, 那比不知道还糟。
  bool                     is_fn = false;
  // 参数名。`-> t` 的 t 要和位置对上, 光有类型看不出来。
  std::vector<std::string> param_names;
  // 这不是签名, 而是一个**已经导入过的模块名**。REPL 一段一段检查, 上一段
  // `import std.json` 之后, 下一段写 `json.parse(...)` 不该被当成未定义。
  bool                     is_module = false;
  std::vector<std::string> params;
  std::string              ret;
  // 上一段 REPL 声明的类型(record): 字段类型按 "name: type" 文本带过来,
  // 让下一段的类型检查器和同一文件里一样认识它。
  bool                     is_type = false;
  bool                     is_record = false;
  std::vector<std::string> record_fields;
};

/// 返回错误消息列表, 空表示通过。消息形如 "<file>:<line>: 类型错误: ..."
///
/// outer 非空时, 这些签名在所有本地定义之前就可见。批处理路径传 nullptr。
std::vector<std::string> check_program(
    const Program& prog, const std::string& file,
    const std::map<std::string, OuterSig>* outer = nullptr);
