#pragma once

#include <string>
#include <vector>

/// 词法单元。缩进敏感: 每行行首按 2 空格一级产出 Indent/Dedent。
struct Token {
  enum class K {
    Int, Float, Str, Bytes, // 字面量
    Ident,                // 小写开头 或 非拉丁
    TypeName,             // 大写开头
    TypeVar,              // 单引号开头: 'T —— 类型参数, 只出现在标注里
    Kw,                   // 关键字
    Op,                   // 运算符
    Newline, Indent, Dedent,
    Eof
  };
  K           kind;
  std::string text;       // 字面量保留原文(字符串已解转义)
  int         line = 0;
};

std::vector<Token> lex(const std::string& src, const std::string& file);
