# 6 语法

## 6.1 记法

6.1.1 本章的 EBNF 遵循第 4.3 节。`INDENT`、`DEDENT`、`NEWLINE` 是 5.7
产生的记号。

6.1.2 语法**只**规定什么样的记号序列是合法程序。优先级和结合性由第 8 章
规定；语法中的分层（`pipe` → `binary` → `unary` → `postfix`）是为了让
优先级在语法层就可判定。

## 6.2 程序结构

```ebnf
program     = { toplevel } EOF ;
toplevel    = import | export | type-def | definition | expr-stmt | NEWLINE ;
expr-stmt   = expr NEWLINE ;
```

6.2.1 一个程序是零个或多个顶层构造，以 `EOF` 结束。

6.2.2 空行**可以**出现在任何两个顶层构造之间。

6.2.3 顶层构造的缩进**必须**为 0。缩进的顶层构造是语法错误。

## 6.3 导入与导出

```ebnf
import      = "import" module-path [ "as" ident ]
            | "import" module-path "(" ident { "," ident } ")" ;
module-path = ident { "." ident } | str-lit ;
export      = "export" ident { "," ident } ;
```

6.3.1 模块路径的两种形态：点分标识符（`std.core`）或字符串字面量（`"./util"`）。

6.3.2 `as` 形式给整个模块起别名；括号形式点名导入若干标识符。

6.3.3 `export` **必须**出现在被导出定义之前（见 11.6.2）。

## 6.4 类型定义

```ebnf
type-def    = "type" TypeName [ "(" type-param { "," type-param } ")" ]
              "=" type-body ;
type-param  = typevar ;
type-body   = variant { "|" variant } | record-type ;
variant     = TypeName [ "(" type { "," type } ")" ] ;
record-type = "(" field-type { "," field-type } ")" ;
field-type  = ident ":" type ;
```

6.4.1 类型定义一律带 `=`。record 体写在 `=` 之后的 `( 字段: T, … )` 里，例如
`type Point('T) = ( x: 'T, y: 'T )`；类型参数在头部和体内都写成 `'T`。

## 6.5 续行

```console
vela> a = 1
a = 1
vela> x = a
x = 1
vela>   |> f
  File "<repl>", line 3
    |> f
SyntaxError: expected an expression
```

6.5.1 以 `|>` 或 `?>` 开头的那一行不构成续行，是语法错误。**应当**写在一行，或
拆成中间变量。

## 6.6 后缀表达式

6.6.1 后缀链由调用、字段访问、下标和 `?` 串联而成；`a.b(c)[i]?` 这样的写法合法。

6.6.2 后缀链 `postfix` 中，调用、字段访问、下标、`?` 可以任意混合，左结合。

6.6.3 `call` 的实参**必须**用逗号分隔；空括号表示零实参调用。

## 6.7 基本表达式

```ebnf
primary     = literal
            | ident
            | "(" expr ")"
            | "(" expr "," expr { "," expr ")" }
            | record-lit
            | record-upd
            | "[" "]" | "[" expr { "," expr } "]"
            | "[" expr ".." expr "]"
            | map-lit
            | lambda | match-expr | for-expr | while-expr | if-expr | "yield" | "break" | "continue" | "syncwall" | block ;

record-lit  = "(" field-init { "," field-init } ")" ;
record-upd  = "(" expr "with" field-init { "," field-init } ")" ;
map-lit     = "{" [ expr ":" expr { "," expr ":" expr } ] "}" ;
field-init  = ident ":" expr ;

literal     = int-lit | float-lit | str-lit | "true" | "false" | "nil" ;
```

6.7.1 `(` 后只有一个表达式且无逗号时是分组，不是元组。

6.7.2 `[a..b]` 是闭区间，两端都含。`a > b` 时结果是空表（见 8.8b.3），
不构成错误。

6.7.3 `{ k: v }` 是 **Map 字面量**；`{}` 是空 Map。空 Set 字面量是 `{/}`
（没有元素的 `Set` 字面量 `{ e1, e2, … }`）；`Set()` 仍可作为类型的零值。键是
任意表达式，在运行时求值：

```console
vela> f(x: Int, x: Int) -> Int = x
  File "<repl>", line 1
    f(x: Int, x: Int) -> Int = x
TypeError: duplicate parameter `x` in f (parameter 1 and 2)
```

6.8.5 缺少 `else` 时**等价于** `else nil`：

```console
vela> print("a")
a
vela> x = 1
x = 1
vela> print(Str(x))
1
```

6.12.3 一个程序**可以**定义 `main`。有 `main` 时，顶层按顺序跑完之后调用它；
没有 `main` 也不报错，只要顶层有裸表达式 —— 那本身就是入口，和 Python 的
模块一样。两样都没有才诊断：

```
RuntimeError: no `main` defined
```

6.12.4 `main` **必须**是零参数定义。带参数的 `main` 在跑文件时会被零实参
调用，因而在运行时失败：

```
RuntimeError: expected 1 arguments, got 0
```

6.12.5 两个定义**不得**同名同签名。重名是诊断：

```
TypeError: duplicate definition: f with the same signature (first defined on line 1)
```

## 6.13 语法错误的恢复

6.13.1 遇到语法错误时，实现**必须**报告并终止编译，**不得**继续到求值阶段。

6.13.2 诊断**必须**包含行号。列号**可以**省略。
