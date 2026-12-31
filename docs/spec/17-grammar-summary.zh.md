# 17 语法汇总

本章把第 6 章的各条规则汇总成一份完整语法。记法见第 4.3 节。

## 17.1 程序

```ebnf
program     = { toplevel } EOF ;
toplevel    = import | export | type-def | definition | NEWLINE ;
```

## 17.2 导入与导出

```ebnf
import      = "import" module-path [ "as" ident ]
            | "import" module-path "(" [ ident { "," ident } ] ")" ;
module-path = ident { "." ident } | str-lit ;
export      = "export" ident { "," ident } ;
```

## 17.3 类型定义

```ebnf
type-def    = "type" TypeName [ type-params ] "=" type-body
            | "type" TypeName [ type-params ] NEWLINE
                INDENT "=" variant { "|" variant } DEDENT ;
type-params = "(" typevar { "," typevar } ")" ;
type-body   = variant { "|" variant } | record-type ;
variant     = TypeName [ "(" type { "," type } ")" ] ;
record-type = "(" field-type { "," field-type } ")" ;
field-type  = ident ":" type ;
```

17.3.1 record 类型用圆括号写，`( x: Float, y: Float )`。花括号从来不是 record
类型——值位置上的 `{ … }` 是 Map 字面量（或 Set 字面量 `{ e1, e2, … }`；`{/}`
是空 Set 字面量，`{}` 是空 Map）。

17.3.2 `type Result('T) = Ok('T) | Err(Str)` 声明带参数的类型。参数只是名字，
没有单独的参数声明。

## 17.4 定义

```ebnf
definition  = ident "(" [ params ] ")" [ "->" type ] "=" [ contract { contract } ] body
            | ident ":" type "=" expr
            | ident "=" expr ;
contract    = "requires" expr | "ensures" expr ;
params      = param { "," param } [ "*" ident ] [ "..." ident ]
            | "*" ident [ "..." ident ]
            | "..." ident ;
param       = ident [ ":" type ] [ "=" expr ] ;
```

17.4.1 契约子句只能出现在缩进函数体的开头，必须位于任何绑定或表达式之前；
`ensures` 至多一个，`retval` 是它里面固定的返回值名（8.14）。

## 17.5 表达式

```ebnf
expr        = pipe ;
pipe        = or { ( "|>" | "?>" ) postfix } [ "?" ] ;
or          = and { "||" and } ;
and         = cmp { "&&" cmp } ;
cmp         = bor { ( "==" | "!=" | "<" | "<=" | ">" | ">=" ) bor } ;
bor         = xor { "|" xor } ;
xor         = band { "^" band } ;
band        = range { "&" range } ;
range       = shift [ ".." shift ] ;
shift       = add { ( "<<" | ">>" ) add } ;
add         = mul { ( "+" | "-" ) mul } ;
mul         = pow { ( "*" | "/" | "%" ) pow } ;
pow         = unary [ "**" pow ] ;          (* 右结合 *)
unary       = [ "-" | "!" | "*" ] unary ;
postfix     = primary { call | "." ident | "[" expr "]" | "?" } ;
call        = "(" [ expr { "," expr } ] ")" ;

primary     = literal
            | ident
            | TypeName
            | TypeVar
            | "(" expr ")"
            | "(" expr "," expr { "," expr } ")"
            | "(" field-init { "," field-init } ")"
            | "(" expr "with" field-init { "," field-init } ")"
            | "[" "]"
            | "[" expr { "," expr } "]"
            | "[" expr ".." expr "]"
            | "{" "}"
            | "{" expr ":" expr { "," expr ":" expr } "}"
            | "{" expr { "," expr } "}"
            | lambda | match-expr | for-expr | while-expr | if-expr
            | "[" "for" for-clauses "=>" expr "]"
            | "{" "for" for-clauses "=>" expr "}"
            | "{" "for" for-clauses "=>" expr ":" expr "}"
            | typeof-expr | break-expr | continue-expr | yield-expr | syncwall-expr | block ;

field-init  = ident ":" expr ;

literal     = int-lit | float-lit | str-lit | bytes-lit | "true" | "false" | "nil" ;
```

17.4.1 `param` 的 `= expr` 是默认值；`*ident` 收集多余位置实参成 `List`，
`...ident` 收集未知关键字实参成 `Map(Str, T)`。调用时 `name = expr` 是关键字实参，
`...expr` 统一展开：值为 `List` 时展开位置实参，为 `Map`（键为 `Str`）时展开关键字实参。

17.5.1 各层由松到紧：`||` `&&` 比较 `|` `^` `&` `..` 移位 `+ -` `* / %` `**`。
位运算夹在比较和区间之间，和 C 一致，所以 `2 * 3 | 1` 是 `(2 * 3) | 1`。

17.5.2 `**` 右结合，比任何二元运算符都紧；前缀的 `-`、`!`、`*` 更紧：
`-2 ** 2` 是 `(-2) ** 2`。

17.5.3 `*` 是同一个 token 的两种读法，靠位置消歧：在需要操作数的位置是前缀
汇合，已经有一个左操作数的位置是乘号。

17.5.4 `1..10` 是**惰性区间**；`[1..10]` 是 `List`。两种形态在语法位置上不同，
不用猜。

17.5.5 `( e )` 是分组，`( a, b )` 是元组，`( x: 1 )` 是 record 字面量，
`( r with x: 1 )` 是不可变 record 更新。`{ k: v }` 是 Map 字面量。

17.5.6 `e?` 是后缀的尝试运算符：`e` 是 `Err` 时把这个值从当前函数返回。它和
其他后缀运算符一样可以连写，所以 `f(x)?.y` 能解析。

17.5.7 `?>` 是 bind 管道：`x ?> f(a)` 在 `x=Ok(v)` 时调用 `f(v, a)`，在
`x=Err(e)` 时短路为 `Err(e)`，普通值原样传给 `f(x, a)`；链的结果是 `Result`
（8.10.5）。`?>` 左结合；每步都返回 `Result` 时，`foo(42) ?> bar ?> xyz("hi")`
语义上相当于 `xyz(bar(foo(42)?)?, "hi")`。在整条 `?>` 链末尾写一个 `?` 时，
它作用于整条链：`foo(42) ?> bar ?> xyz("hi")?` 等价于
`(foo(42) ?> bar ?> xyz("hi"))?`（8.10.6）；中间的步骤不写 `?`。普通 `|>` 后
的 `?` 是普通后缀 try：`x |> f(a)?` 等价于 `(x |> f(a))?`；而
`x |> f |> g?` 只在最后一步应用 `?`，`f(x)` 的 `Err` 会作为普通实参传给 `g`
（8.10.7）。

17.5.8 函数签名里声明的类型变量可以在函数体、契约和默认值表达式的值位置
写 `'T`（7.10.6、7.10.7）；它求值为本次调用的具体 Type 值。

17.5.9 推导式：`[for ... => e]` 是列表、`{for ... => e}` 是集合、
`{for ... => k: v}` 是字典（8.9a）。`for` 头与 `for` 表达式相同；不支持累加
子句。集合/字典推导式按迭代顺序累加，重复键后者覆盖。

## 17.6 lambda 与控制

```ebnf
lambda      = "fn" lambda-params "=" body ;
lambda-params = [ ident ]
              | "(" [ params ] ")" ;

match-expr  = "match" expr { arm } ;
arm         = pat-or [ "if" expr ] "=>" body ;

for-expr    = "for" clause { "," clause } "=>" loop-body ;
clause      = pattern "in" expr [ "if" expr ]
            | ident "=" expr ;

while-expr  = "while" expr [ "," ident "=" expr ] "=>" loop-body ;

if-expr     = "if" expr "then" body [ "else" body ] ;

typeof-expr = "type" "(" expr ")" ;

loop-body   = body | ident ( "=" | "+=" | "-=" | "*=" | "/=" | "%=" | "^="
                           | "&=" | "|=" ) expr ;

break-expr  = "break" ;
continue-expr = "continue" ;
yield-expr  = "yield" ;
syncwall-expr = "syncwall" ;
```

17.6.1 lambda 写成 `fn(x) = body`、`fn() = body` 或 `fn x = body`；体是表达式
或缩进块。顶层的 `f(x) = body` 完全同形——区别只在行首有没有 `fn`。

17.6.2 分支箭头是 `=>`。分支里写 `->` 是语法错误。

17.6.3 循环体要么是块，要么是单条绑定的步进（`i = i + 1`、`acc += i`）。
步进把名字绑给下一轮，它的值就是这一轮的值。

17.6.4 `break` 和 `continue` 是**表达式**，类型为 `Nil`。可以出现在任何
表达式位置，例如 `if x == 3 then break else x`；求值到它们时立即跳转，
同层后续表达式不再求值。`yield` 与 `syncwall` 也是值为 `nil` 的表达式。

17.6.5 表达式位置的 `type(expr)` 是类型查询。它不会和类型定义混淆——类型定义
以 `type TypeName` 开头。

17.6.6 `else` 可以省略：`if c then a` 就是 `if c then a else nil`。

## 17.7 块与绑定

```ebnf
block       = INDENT { binding } [ expr ] DEDENT ;
body        = expr | block ;
binding     = pattern "=" expr ;
```

17.7.1 块至少要有一个绑定或一个尾部表达式。

17.7.2 块里的 `p.x = v` 和 `a.b.c = v` 是
`p = (p with x: v)` 与 `a = (a with b: (a.b with c: v))` 的语法糖。

## 17.8 模式

```ebnf
pat-or      = pat-atom { "|" pat-atom } ;      (* 只在 match 分支左侧 *)
pattern     = pat-atom ;
pat-atom    = "_"
            | literal
            | ident
            | TypeName [ "(" pat-atom { "," pat-atom } ")" ]
            | "(" pat-atom [ "," pat-atom { "," pat-atom } ] ")"
            | "{" ident ":" pat-atom { "," ident ":" pat-atom } "}"
            | "[" [ pat-atom { "," pat-atom } [ "|" pat-atom ] ] "]" ;
```

17.8.1 单层括号的模式是分组；`(p)` 就是 `p`。

17.8.2 `[h | rest]` 里的 `|` 把剩余元素作为一个列表交给 `rest`（10.5）。

## 17.9 类型表达式

```ebnf
type        = type-fun ;
type-fun    = type-union [ "->" type-fun ] ;
type-union  = type-atom { "|" type-atom } ;
type-atom   = TypeName [ "(" type { "," type } ")" ]
            | "'" TypeVar
            | "Nil"
            | "(" ")"
            | "(" type ")"
            | "(" type "," type { "," type } ")"
            | "(" field-type { "," field-type } ")" ;
```

17.9.1 类型变量用前导单引号写，`'T`。它不需要声明，也不是类型参数声明，
只说「这里放某个类型」。

17.9.2 `( x: Int, y: Int )` 是 record 类型。`{ x: Int }` 被拒绝——花括号在
值位置是 Map。

## 17.10 词法终结符

```ebnf
ident       = ident-start { ident-cont } ;
ident-start = "A".."Z" | "a".."z" | "_" | (* 任意非 ASCII 字符 *) ;
ident-cont  = ident-start | "0".."9" ;

TypeName    = (* 首字母大写的 ident *) ;
TypeVar     = "'" ident ;

int-lit     = digit { digit }
            | "0" ( "x" | "X" ) hex-digit { hex-digit } ;

float-lit   = digit { digit } "." [ digit { digit } ]
              [ ( "e" | "E" ) [ "+" | "-" ] digit { digit } ]
            | digit { digit } ( "e" | "E" ) [ "+" | "-" ] digit { digit } ;

str-lit     = '"' { str-char | escape | interpolation } '"' ;
str-char    = (* 除 '"'、'\'、换行外的任意字符 *) ;
escape      = "\n" | "\t" | "\r" | "\0" | "\\" | '\"' | "\'"
            | "\u{" hex-digit { hex-digit } "}" ;
interpolation = "{" expr [":" spec] "}" ;   (* 只在 f 字符串里 *)

NEWLINE     = (* 逻辑行结束 *) ;
INDENT      = (* 缩进加深 *) ;
DEDENT      = (* 缩进变浅 *) ;
```

17.10.1 缩进宽度自由（空格和 Tab 都接受，Tab 按 4 列制表位），但同一块必须对齐（5.7）；推荐风格是每层 2 个空格。

17.10.2 全角标点（`：`、`（`、`）`、`，`、`＝`、`＜`、`＞`）会被拒绝，消息里
给出该用的 ASCII 字符。

17.10.3 `f` 字符串里的 `{ … }` 在解析阶段展开成字符串拼接。

## 17.11 读这份语法能得到的结论

17.11.1 **定义只有一种形状**：`名字 = 右边`。左边是 `ident`（带不带参数都行，
见 17.4），不是模式。模式解构只发生在块内绑定（17.7）和 `match` 分支左侧，
顶层定义左边写 `(a, b)` 之类会被拒绝。

17.11.2 **没有 `let`、没有 `return`、没有分号、没有语句**。块里只有绑定和
表达式。`break` 和 `continue` 是表达式，不是语句（17.6.4）。

17.11.3 **缩进是语法的一部分**，由 `INDENT`/`DEDENT` 表达。

17.11.4 **绑定只有一种**：`=` 发射；汇合是表达式前缀 `*`。

17.11.5 **类型语法有六种形态**：命名类型、类型变量、元组、record、和类型、
函数类型。没有指针、引用、生命周期。

17.11.6 **`if`、`match`、`for`、`while`、`fn` 都是表达式**，都有值。

17.11.7 **管道不跨行**（6.6.1）：`NEWLINE` 结束一个 `pipe`，所以把 `|>` 或
`?>` 写在下一行是语法错误。

17.11.8 **`if` 同时是 `for` 和 `match` 的守卫关键字**（6.8.2、6.8.6）。
