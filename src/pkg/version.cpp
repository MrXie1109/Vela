#include "pkg/version.h"

#include <cctype>
#include <cstdio>
#include <cstdlib>

namespace vela {
namespace pkg {
namespace {

// 预发布标识的比较 (semver 2.0 §11): 点分, 两两比较; 都是数字按数值比,
// 否则按字节比; 数字段优先级低于含字母的段; 段数少的一方更小。
int cmp_pre(const std::string& a, const std::string& b) {
  if (a.empty() && b.empty()) return 0;
  if (a.empty()) return 1;    // 正式版 > 预发布
  if (b.empty()) return -1;
  size_t i = 0, j = 0;
  for (;;) {
    const size_t ie = a.find('.', i);
    const size_t je = b.find('.', j);
    const std::string x = a.substr(i, ie == std::string::npos ? std::string::npos : ie - i);
    const std::string y = b.substr(j, je == std::string::npos ? std::string::npos : je - j);
    const bool xn = !x.empty() && x.find_first_not_of("0123456789") == std::string::npos;
    const bool yn = !y.empty() && y.find_first_not_of("0123456789") == std::string::npos;
    if (xn && yn) {
      const long long xi = std::strtoll(x.c_str(), nullptr, 10);
      const long long yi = std::strtoll(y.c_str(), nullptr, 10);
      if (xi != yi) return xi < yi ? -1 : 1;
    } else if (xn != yn) {
      return xn ? -1 : 1;     // 数字段优先级低
    } else if (x != y) {
      return x < y ? -1 : 1;
    }
    const bool a_done = ie == std::string::npos;
    const bool b_done = je == std::string::npos;
    if (a_done && b_done) return 0;
    if (a_done) return -1;
    if (b_done) return 1;
    i = ie + 1;
    j = je + 1;
  }
}

bool all_digits(const std::string& s) {
  if (s.empty()) return false;
  for (size_t i = 0; i < s.size(); ++i)
    if (!std::isdigit(static_cast<unsigned char>(s[i]))) return false;
  return true;
}

}  // namespace

Version Version::parse(const std::string& s) {
  Version v;
  v.text_ = s;
  if (s.empty()) {
    v.bad_ = true;
    return v;
  }
  std::string core = s;
  const size_t dash = s.find('-');
  if (dash != std::string::npos) {
    core = s.substr(0, dash);
    v.pre = s.substr(dash + 1);
    if (v.pre.empty()) {
      v.bad_ = true;
      return v;
    }
  }
  int  parts[3] = {0, 0, 0};
  int  n = 0;
  size_t i = 0;
  while (i <= core.size()) {
    const size_t dot = core.find('.', i);
    const std::string seg = core.substr(i, dot == std::string::npos ? std::string::npos : dot - i);
    if (!all_digits(seg) || n >= 3) {
      v.bad_ = true;
      return v;
    }
    parts[n++] = std::atoi(seg.c_str());
    if (dot == std::string::npos) break;
    i = dot + 1;
  }
  if (n != 3) {
    v.bad_ = true;
    return v;
  }
  v.major = parts[0];
  v.minor = parts[1];
  v.patch = parts[2];
  return v;
}

int Version::compare(const Version& o) const {
  if (major != o.major) return major < o.major ? -1 : 1;
  if (minor != o.minor) return minor < o.minor ? -1 : 1;
  if (patch != o.patch) return patch < o.patch ? -1 : 1;
  return cmp_pre(pre, o.pre);
}

Constraint Constraint::parse(const std::string& s) {
  Constraint c;
  c.text_ = s;
  if (s.empty()) {
    c.bad_ = true;
    c.why_ = "empty constraint";
    return c;
  }
  size_t i = 0;
  for (;;) {
    while (i < s.size() && s[i] == ' ') ++i;
    if (i >= s.size()) break;
    const size_t start = i;
    while (i < s.size() && s[i] != ' ') ++i;
    const std::string tok = s.substr(start, i - start);

    Term t{Op::Caret, Version()};
    std::string rest = tok;
    if (tok == "*") {
      t.op = Op::Any;
      c.terms.push_back(t);
      continue;
    }
    if (rest.compare(0, 2, ">=") == 0) {
      t.op = Op::Gte;
      rest = rest.substr(2);
    } else if (rest.compare(0, 2, "<=") == 0) {
      t.op = Op::Lte;
      rest = rest.substr(2);
    } else if (rest.compare(0, 1, ">") == 0) {
      t.op = Op::Gt;
      rest = rest.substr(1);
    } else if (rest.compare(0, 1, "<") == 0) {
      t.op = Op::Lt;
      rest = rest.substr(1);
    } else if (rest.compare(0, 1, "=") == 0) {
      t.op = Op::Eq;
      rest = rest.substr(1);
    } else if (rest.compare(0, 1, "^") == 0) {
      t.op = Op::Caret;
      rest = rest.substr(1);
    } else if (rest.compare(0, 1, "~") == 0) {
      t.op = Op::Tilde;
      rest = rest.substr(1);
    } else {
      t.op = Op::Caret;        // 裸版本号
    }
    t.v = Version::parse(rest);
    if (!t.v.ok()) {
      c.bad_ = true;
      c.why_ = "\"" + rest + "\" is not a version";
      return c;
    }
    c.terms.push_back(t);
  }
  if (c.terms.empty()) {
    c.bad_ = true;
    c.why_ = "no version in constraint";
  }
  return c;
}

bool Constraint::match(const Version& v) const {
  // 规范 §4.4: 预发布版本只有在被精确点名 (Eq) 时才参与匹配。否则一个
  // ">=1.0.0" 会顺手把 2.0.0-rc1 也算进去 —— 那不是任何人的意思。
  if (!v.pre.empty()) {
    bool named = false;
    for (size_t i = 0; i < terms.size(); ++i)
      if (terms[i].op == Op::Eq && terms[i].v == v) named = true;
    if (!named) return false;
  }
  for (size_t i = 0; i < terms.size(); ++i) {
    const Term& t = terms[i];
    const int cmp = v.compare(t.v);
    switch (t.op) {
      case Op::Any:   break;
      case Op::Eq:    if (cmp != 0) return false; break;
      case Op::Gte:   if (cmp < 0) return false; break;
      case Op::Gt:    if (cmp <= 0) return false; break;
      case Op::Lte:   if (cmp > 0) return false; break;
      case Op::Lt:    if (cmp >= 0) return false; break;
      case Op::Caret:
        // ^1.2.3 -> >=1.2.3 <2.0.0; 但 0.x 语义收紧: ^0.2.3 -> >=0.2.3 <0.3.0
        if (cmp < 0) return false;
        if (t.v.major != 0) {
          if (v.major != t.v.major) return false;
        } else if (t.v.minor != 0) {
          if (v.major != 0 || v.minor != t.v.minor) return false;
        } else {
          if (v.major != 0 || v.minor != 0 || v.patch != t.v.patch) return false;
        }
        break;
      case Op::Tilde:
        // ~1.2.3 -> >=1.2.3 <1.3.0
        if (cmp < 0) return false;
        if (v.major != t.v.major || v.minor != t.v.minor) return false;
        break;
    }
  }
  return true;
}

}  // namespace pkg
}  // namespace vela
