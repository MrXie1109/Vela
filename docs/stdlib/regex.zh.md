## regex

<!-- 由 tools/gen_stdlib_docs.py 从 lib/std/regex.vela 的形式化注释自动生成，请勿手改。 -->

## 函数

### is_match(pattern: Str, s: Str) -> Ok(Bool) | Err(Str)

判断模式能否在文本的任意位置找到匹配。

**参数**

- `pattern` `Str`：正则表达式（RE2 子集）
- `s` `Str`：待搜索的文本

**返回值**

`Ok(Bool) | Err(Str)`：命中为 Ok(true)，否则为 Ok(false)；模式非法或回溯超过 10 万步上限时为 Err

### find(pattern: Str, s: Str) -> Ok(Str) | Err(Str)

查找第一处匹配的子串。

**参数**

- `pattern` `Str`：正则表达式
- `s` `Str`：待搜索的文本

**返回值**

`Ok(Str) | Err(Str)`：第一处匹配的文本，没有匹配为 Ok("")；模式非法或步数耗尽为 Err

### find_all(pattern: Str, s: Str) -> Ok(List(Str)) | Err(Str)

查找所有不重叠的匹配子串。

**参数**

- `pattern` `Str`：正则表达式
- `s` `Str`：待搜索的文本

**返回值**

`Ok(List(Str)) | Err(Str)`：按出现顺序排列的匹配文本，无匹配为 Ok([])；空匹配会把扫描位置前移一个码点；模式非法或步数耗尽为 Err

### captures(pattern: Str, s: Str) -> Ok(List(Str)) | Err(Str)

取出第一处匹配的全文和各捕获分组。

**参数**

- `pattern` `Str`：正则表达式
- `s` `Str`：待搜索的文本

**返回值**

`Ok(List(Str)) | Err(Str)`：下标 0 为匹配全文，其后依次为各捕获分组的文本（未参与为 ""）；无匹配为 Ok([])；模式非法或步数耗尽为 Err

### capture_all(pattern: Str, s: Str) -> Ok(List(List(Str))) | Err(Str)

取出所有不重叠匹配的全文和捕获分组。

**参数**

- `pattern` `Str`：正则表达式
- `s` `Str`：待搜索的文本

**返回值**

`Ok(List(List(Str))) | Err(Str)`：每个匹配一项，项内下标 0 为全文、其后为各分组文本（未参与为 ""）；无匹配为 Ok([])；模式非法或步数耗尽为 Err

### replace(pattern: Str, s: Str, to: Str) -> Ok(Str) | Err(Str)

替换第一处匹配。

**参数**

- `pattern` `Str`：正则表达式
- `s` `Str`：原文本
- `to` `Str`：替换模板：$0 为匹配全文，$1..$9 为对应分组，$$ 为字面 $，其余字符（含其它 $ 序列）原样保留

**返回值**

`Ok(Str) | Err(Str)`：替换后的文本，无匹配时原样返回 s；模式非法或步数耗尽为 Err

### replace_all(pattern: Str, s: Str, to: Str) -> Ok(Str) | Err(Str)

替换所有不重叠的匹配。

**参数**

- `pattern` `Str`：正则表达式
- `s` `Str`：原文本
- `to` `Str`：替换模板，$0、$1..$9、$$ 的含义同 replace，每个匹配分别展开

**返回值**

`Ok(Str) | Err(Str)`：替换全部匹配后的文本，无匹配时原样返回 s；模式非法或步数耗尽为 Err

### split(pattern: Str, s: Str) -> Ok(List(Str)) | Err(Str)

按模式的所有不重叠匹配把文本切成片段。

**参数**

- `pattern` `Str`：用作分隔符的正则表达式
- `s` `Str`：原文本

**返回值**

`Ok(List(Str)) | Err(Str)`：匹配之间以及首尾的片段（可为空串）；无匹配为 Ok([s])；模式非法或步数耗尽为 Err
