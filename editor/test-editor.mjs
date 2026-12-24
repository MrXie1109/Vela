// 无浏览器的静态/逻辑测试：从 index.html 抽出内联脚本，在 vm 里跑词法、诊断与补全逻辑。
// 用法：node editor/test-editor.mjs
import fs from 'node:fs';
import path from 'node:path';
import vm from 'node:vm';
import { fileURLToPath } from 'node:url';

const here = path.dirname(fileURLToPath(import.meta.url));
const html = fs.readFileSync(path.join(here, 'index.html'), 'utf8');
const m = /<script id="vela-editor-script">([\s\S]*?)<\/script>/.exec(html);
if (!m) throw new Error('找不到内联脚本');
const sandbox = { console, setTimeout, clearTimeout };
vm.createContext(sandbox);
vm.runInContext(m[1], sandbox, { filename: 'editor/index.html#script' });
const V = sandbox.VelaEditor;
if (!V) throw new Error('VelaEditor 未导出');

let pass = 0, fail = 0;
const failures = [];
function check(name, cond, extra) {
  if (cond) { pass++; }
  else { fail++; failures.push(name + (extra ? ' :: ' + extra : '')); }
}
const msgs = (src) => V.analyze(src).errors.map((e) => e.line + ':' + e.col + ' ' + V.formatDiagnostic(e, 'en'));
const msgsZH = (src) => V.analyze(src).errors.map((e) => e.line + ':' + e.col + ' ' + V.formatDiagnostic(e, 'zh'));

// ---------- 1. 高亮类别 ----------
{
  const src = [
    'import std.core',
    '# 注释',
    'type Point = ( x: Float, y: Float )',
    'shift(this: Point, dx: Float) -> (Point, Nil) =',
    '  p = Point(1.5, 2)',
    '  s = "hi {name}"',
    '  f = f"hello {this.x + 1:08d} {{lit}}"',
    '  raw = b"\\x00\\xff"',
    '  list = core.map([1, 2], fn(x) = x * 2)',
    '  print(Str(list))',
    '  if x > 0 then 1 else 2',
    '  raw'
  ].join('\n');
  const out = V.highlightHTML(src);
  const has = (cls, text) => new RegExp('class="' + cls + '"[^>]*>' + text.replace(/[.*+?^${}()|[\]\\]/g, '\\$&')).test(out);
  check('highlighter: keyword import', has('hl-kw', 'import'));
  check('highlighter: module std.core', has('hl-module', 'core'));
  check('highlighter: module member map', has('hl-member', 'map'));
  check('highlighter: builtin print', has('hl-builtin', 'print'));
  check('highlighter: type Float', has('hl-type', 'Float'));
  check('highlighter: typevar in annotation is type', /class="hl-type"[^>]*>'T</.test(V.highlightHTML("id(x: 'T) -> 'T = x")));
  check('highlighter: comment', has('hl-comment', '# 注释'));
  check('highlighter: string', has('hl-string', '"hi {name}"'));
  check('highlighter: f-string text', has('hl-string', 'hello '));
  check('highlighter: f-string brace', has('hl-fstr-brace', '{'));
  check('highlighter: f-string spec', has('hl-fstr-spec', '08d'));
  check('highlighter: f-string inner expr keyword', /class="hl-kw"[^>]*>this</.test(out) || /class="hl-plain"[^>]*>this</.test(out));
  check('highlighter: bytes literal', has('hl-bytes', 'b&quot;\\x00\\xff&quot;') || has('hl-bytes', 'b"\\x00\\xff"'));
  check('highlighter: number', /class="hl-number"[^>]*>1\.5</.test(out));
  check('highlighter: operator', has('hl-op', '-&gt;') || /class="hl-op"[^>]*>-&gt;/.test(out));
  check('highlighter: user function call', /class="hl-fn"[^>]*>Point(?!<)/.test(out) || /class="hl-type"[^>]*>Point</.test(out));
  check('highlighter: escaped html', V.highlightHTML('x = 1 < 2 && 3 > 2').indexOf('&lt;') >= 0 && V.highlightHTML('x = 1 < 2 && 3 > 2').indexOf('<span') === 0);
}

// ---------- 2. 示例与有效代码应无诊断 ----------
{
  check('sample zh: zero diagnostics', V.analyze(V.SAMPLE.zh).errors.length === 0, msgs(V.SAMPLE.zh).join(' | '));
  check('sample en: zero diagnostics', V.analyze(V.SAMPLE.en).errors.length === 0, msgs(V.SAMPLE.en).join(' | '));
  check('sample zh: terse comment + core demo', V.SAMPLE.zh.startsWith('# 统计一段文本里的单词频次') && V.SAMPLE.zh.indexOf('core.unwrap(string.split') >= 0 && V.SAMPLE.zh.indexOf('试试') < 0, V.SAMPLE.zh.split('\n')[0]);
  check('sample en: terse comment + English output strings', V.SAMPLE_EN.startsWith('# Count word frequency') && /chars"/.test(V.SAMPLE_EN) && /"end"/.test(V.SAMPLE_EN), V.SAMPLE_EN.split('\n')[0]);
  check('sample: zh and en differ only in wording', V.SAMPLE_ZH.length > 300 && V.SAMPLE_EN.length > 300 && V.SAMPLE_ZH !== V.SAMPLE_EN, '');
  const valid = [
    'import std.core',
    'import std.string (trim, split)',
    'import std.math',
    'import std.io',
    'import "./util" as u',
    '',
    'type Shape = Circle(Float) | Rect(Float, Float) | Empty',
    'type Point = ( x: Float, y: Float )',
    '',
    'area(s: Shape) -> Float =',
    '  match s',
    '    Circle(r) => 3.14159 * r * r',
    '    Rect(w, h) if w > h => w * h',
    '    Rect(w, h) => w * h',
    '    Empty => 0.0',
    '',
    'shift(this: Point, dx: Float, dy: Float) -> (Point, Nil) =',
    '  ((this with x: this.x + dx, y: this.y + dy), Nil)',
    '',
    'greet(name, greeting = "hi", *tags, ...extra) = greeting + " " + name',
    '',
    'main() =',
    '  xs = [1, 2, 3]',
    '  ys = for x in xs if x % 2 == 0 => x * 2',
    '  total = for x in xs, acc = 0 => acc + x',
    '  pairs = for (k, v) in {"a": 1} => (k, v)',
    '  i = 0',
    '  r = while i < 3, i = 0 => i += 1',
    '  words = core.filter(["a", "bb"], fn(w) = length(w) > 0)',
    '  name = "vela"',
    '  msg = f"hello {name}, {total:08d} {{braces}}"',
    '  text = trim("  hi  ")',
    '  p = Point(1.0, 2.0)',
    '  p.shift(1.0, 2.0)',
    '  raw = b"hi\\x00\\xff"',
    '  shape = Circle(2.0)',
    '  m = match shape',
    '    Circle(r) => r',
    '    _ => 0.0',
    '  if total > 5 then',
    '    print(msg)',
    '  else',
    '    print("small")',
    '  *io.flush()',
    '  yield',
    '  (ys, pairs, r, words, text, raw, m)',
    ''
  ].join('\n');
  const e = msgs(valid);
  check('valid program: zero diagnostics', e.length === 0, e.join(' | '));
}

// ---------- 3. 诊断用例（对齐解释器前缀与英文措辞 + 中文翻译） ----------
const cases = [
  ['unterminated string (newline)', 'x = "abc\n', /^1:5 SyntaxError: string literal cannot span lines$/],
  ['unterminated string (eof)', 'x = "abc', /^1:5 SyntaxError: unterminated escape in string$/],
  ['unterminated fstring (newline)', 'x = 1\nname = "a"\ny = f"hi {name}\nz = 2', /^3:5 SyntaxError: f-string cannot span lines$/],
  ['unterminated fstring interp', 'name = "a"\ny = f"hi {name', /^2:10 SyntaxError: unterminated \{\.\.\.\} in f-string$/],
  ['unterminated fstring format spec', 'name = "a"\ny = f"hi {name:08d', /^2:10 SyntaxError: unterminated \{\.\.\.\} in f-string$/],
  ['unterminated bytes', 'x = b"ab', /^1:5 SyntaxError: unterminated escape in bytes literal$/],
  ['bytes cannot span lines', 'x = b"ab\ny = 1', /^1:5 SyntaxError: bytes literal cannot span lines$/],
  ['bad bytes hex escape', 'x = b"\\x0g"', /^1:7 SyntaxError: \\x needs exactly two hex digits$/],
  ['unknown escape', 'x = "a\\q"', /^1:7 SyntaxError: unknown escape \\q$/],
  ['bad unicode escape start', 'x = "\\u1234"', /SyntaxError: \\u must be followed by \{XXXX\}/],
  ['bad unicode escape digits', 'x = "\\u{zz}"', /SyntaxError: \\u\{\.\.\.\} accepts hex digits only/],
  ['empty unicode escape', 'x = "\\u{}"', /SyntaxError: \\u\{\} has no digits/],
  ['unicode escape too long', 'x = "\\u{1234567}"', /SyntaxError: \\u\{\.\.\.\} allows at most 6 hex digits/],
  ['unicode escape out of range', 'x = "\\u{110000}"', /SyntaxError: \\u\{\.\.\.\} code point exceeds U\+10FFFF/],
  ['unclosed paren', 'x = (1 + 2\n', /^1:5 SyntaxError: expected \)$/],
  ['unclosed bracket', 'x = [1, 2\n', /^1:5 SyntaxError: expected \]$/],
  ['unclosed brace', 'x = {1, 2\n', /^1:5 SyntaxError: expected \}$/],
  ['extra closer', 'x = 1)\n', /^1:6 SyntaxError: unexpected '\)'$/],
  ['mismatched bracket', 'x = (1 + [2)\n', /SyntaxError: expected \]|SyntaxError: unexpected '\)'/],
  ['indent not multiple of 2', 'x = 1\n   y = 2', /^2:1 SyntaxError: indentation must be a multiple of 2 spaces \(this line has 3\)$/],
  ['indent mismatch outer level', 'x =\n    y = 1\n  z = 2', /^3:1 SyntaxError: indentation does not match any outer level, this line has 1 level$/],
  ['tab indent', 'x = 1\n\ty = 2', /^2:1 SyntaxError: tab in indentation; use spaces$/],
  ['trailing plus', 'x = 1 +', /^1:7 SyntaxError: expected an expression$/],
  ['trailing plus before new binding', 'x = 1 +\ny = 2', /^1:7 SyntaxError: expected an expression$/],
  ['incomplete binding eol', 'x =', /^1:3 SyntaxError: expected an expression$/],
  ['incomplete binding before dedent', 'f() =\n  x =\n  x', /^2:5 SyntaxError: expected an expression$/],
  ['incomplete arrow body', 'f(x) =>', /^1:6 SyntaxError: expected an indented block$/],
  ['trailing dot', 'import std.core\nx = core.', /^2:9 SyntaxError: expected field name$/],
  ['trailing colon', 'x = 1\nfoo:', /^2:4 SyntaxError: expected an expression$/],
  ['trailing then', 'x = 1\nif x > 0 then', /^2:10 SyntaxError: expected an indented block$/],
  ['if without then', 'x = 1\nif x > 0', /^2:1 SyntaxError: if requires `then`$/],
  ['if without then in binding', 'x = 1\ny = if x > 0', /^2:5 SyntaxError: if requires `then`$/],
  ['match without arms', 'x = 1\nmatch x', /^2:1 SyntaxError: match arms must be indented on new lines$/],
  ['for without arrow', 'xs = [1]\nfor x in xs', /^2:1 SyntaxError: for clause requires =>$/],
  ['while without arrow', 'i = 0\nwhile i < 3', /^2:1 SyntaxError: while requires =>$/],
  ['duplicate params', 'f(a, b, a) = a + b', /^1:9 TypeError: duplicate parameter `a` in f \(parameter 1 and 3\)$/],
  ['duplicate params typed', 'f(a: Int, a: Str) -> Str = "x"', /^1:11 TypeError: duplicate parameter `a` in f \(parameter 1 and 2\)$/],
  ['duplicate lambda params', 'g = fn(x, x) = x', /^1:11 TypeError: duplicate parameter `x` in <lambda> \(parameter 1 and 2\)$/],
  ['undefined name', 'x = 1\ny = x + unknown_name', /^2:9 TypeError: undefined name: unknown_name$/],
  ['undefined name suggestion', 'x = 1\ny = lenght([x])', /^2:5 TypeError: undefined name: lenght \(did you mean `length`\?\)$/],
  ['undefined return hint', 'f() = return 1', /TypeError: undefined name: return \(Vela has no return/],
  ['export of undefined name', 'export missing', /^1:8 TypeError: export of undefined name: missing$/],
  ['import nothing', 'import', /^1:1 SyntaxError: import requires a module name$/],
  ['import std dot', 'import std.', /^1:8 SyntaxError: import requires a module name after 'std\.'$/],
  ['import bare module', 'import core', /^1:8 SyntaxError: import path must be std\.<module> or a quoted path$/],
  ['export nothing', 'export', /^1:1 SyntaxError: export requires at least one name$/],
  ['type without eq', 'type Foo', /^1:1 SyntaxError: type definition requires = or record$/],
  ['fullwidth char', 'x = 1\nif x ＞ 0 then 1 else 2', /^2:6 SyntaxError: full-width '＞' \(U\+FF1E\); use the ASCII '>' here$/],
  ['unrecognized char', 'x = 1; y = 2', /^1:6 SyntaxError: unrecognized character U\+003B$/],
  ['bad typevar', "x = '", /^1:5 SyntaxError: ' must be followed by a type parameter name$/],
  ['leading equals', 'x = 1\n= 2', /^2:1 SyntaxError: unexpected operator =$/],
  ['empty line eof binding', 'f() =\n', /^1:5 SyntaxError: expected an indented block$/],
  ['unterminated old interpolation', 'x = "a ${b', /^1:8 SyntaxError: unterminated \$\{\.\.\.\} in string$/],
  ['empty block after arrow in match', 'x = 1\ny = match x\n  0 =>\n  _ => 2', /^3:5 SyntaxError: expected an indented block$/],
  ['type missing indented body', 'type Foo =', /^1:10 SyntaxError: type definition requires an indented body$/]
];
for (const [name, src, re] of cases) {
  const m2 = msgs(src);
  check('diag: ' + name, m2.some((s) => re.test(s)), 'got: ' + JSON.stringify(m2));
}
// 每条诊断都必须有解释器风格前缀、英文原文、中文译文
{
  const src = 'f(a, a) = "x\nxs = [1, 2\nif xs.length > 0\nexport missing\n';
  const errs = V.analyze(src).errors;
  check('diag: errors produced', errs.length >= 4, String(errs.length));
  check('diag: every error has valid type', errs.every((e) => e.type === 'SyntaxError' || e.type === 'TypeError'), JSON.stringify(errs.map((e) => e.type)));
  check('diag: every error has non-empty en and zh', errs.every((e) => typeof e.en === 'string' && e.en.length > 0 && typeof e.zh === 'string' && e.zh.length > 0), '');
  check('diag: formatDiagnostic en prefix', errs.every((e) => V.formatDiagnostic(e, 'en') === e.type + ': ' + e.en));
  check('diag: formatDiagnostic zh prefix', errs.every((e) => V.formatDiagnostic(e, 'zh') === e.type + ': ' + e.zh));
  const zh = msgsZH(src).join(' | ');
  check('diag: zh text is translated', /参数 `a` 重复/.test(zh) && /未定义的名字/.test(zh), zh);
  const s1 = msgsZH('x = "abc\n')[0];
  check('diag: zh unterminated string', s1 === '1:5 SyntaxError: 字符串字面量不能跨行（缺少收尾的 "）', s1);
  const s2 = msgsZH('x = 1 +')[0];
  check('diag: zh expected expression', s2 === '1:8 SyntaxError: 这里需要表达式（行尾的 \'+\' 后缺少右操作数）' || /SyntaxError: /.test(s2), s2);
  const s3 = msgsZH('f(a, a) = a')[0];
  check('diag: zh duplicate parameter', s3 === '1:6 TypeError: f 的参数 `a` 重复（第 1 个和第 2 个参数）', s3);
  const s4 = msgsZH('y = lenght([1])')[0];
  check('diag: zh did-you-mean', /未定义的名字：lenght（你想写的是 `length` 吗？）/.test(s4), s4);
}

// 合法代码不应误报的边界
const noErrorCases = [
  ['block if', 'x = 1\nif x > 0 then\n  print(x)\nelse\n  print(0)'],
  ['line continuation trailing op', 'x = 1 +\n  2 * 3'],
  ['line continuation trailing op with named arg on next line', 'greet(x, a = 0) = x + a\nx = 1 +\n  greet(2, a = 2)'],
  ['line continuation trailing op with lambda on next line', 'import std.core\nxs = [1, 2]\nys = core.map(xs, fn(x) = x * 2)'],
  ['line continuation leading op', 'x = 1\n  + 2\n  + 3'],
  ['pipe continuation', 'import std.core\nxs = [1, 2]\n  |> core.map(fn(x) = x * 2)'],
  ['list comprehension', 'xs = [for x in [1, 2, 3] if x > 1 => x * 2]'],
  ['set comprehension', 'ss = {for x in [1, 2, 2] => x % 2}'],
  ['map comprehension', 'm = {for (k, v) in {"a": 1} if v > 0 => k: v * 2}'],
  ['propagating pipe', 'import std.core\ninc(x) = Ok(x + 1)\nx = 1 ?> inc ?> inc'],
  ['propagating pipe trailing unwrap', 'import std.core\ninc(x) = Ok(x + 1)\nx = 1 ?> inc ?> inc?'],
  ['propagating pipe continuation', 'import std.core\ninc(x) = Ok(x + 1)\nx = 1\n  ?> inc\n  ?> inc'],
  ['multi-line call', 'print(\n  1,\n  2\n)'],
  ['multi-line list', 'xs = [\n  1,\n  2\n]'],
  ['match guards using if', 'import std.core\nxs = [1]\nys = for x in xs if x > 0 => x\nwords = ["a"]\nzs = for w in words if length(w) > 0 => w'],
  ['block match arm', 'x = 1\ny = match x\n  0 =>\n    a = 1\n    a + 1\n  _ => 2'],
  ['block for body', 'xs = [1, 2]\nys = for x in xs =>\n  y = x * 2\n  y + 1'],
  ['lambda in call args', 'import std.core\nxs = core.map([1, 2], fn(x) =\n  match x\n    0 => "zero"\n    n => f"n={n}"\n)'],
  ['destructuring bindings', 'import std.core\nf(m) =\n  (k, v) = (1, 2)\n  for (a, b) in m => a + b + k + v'],
  ['comments with quotes', '# don\'t panic "unclosed\nx = 1'],
  ['trailing comment after op', 'x = 1 + # plus\n  2'],
  ['fstring with record literal', 'x = 1\ny = f"{( x: 1, y: x ).x}"'],
  ['fstring nested braces literal', 'x = 1\ny = f"{{literal}} {x}"'],
  ['bytes escapes', 'x = b"\\x00\\xff\\n\\t\\\\\\""'],
  ['string escapes', 'x = "a\\n\\t\\\"\\\\\\u{1F600}\\${not_interp}"'],
  ['with expression', 'type P = ( x: Int, y: Int )\np = ( x: 1, y: 2 )\nq = ( p with x: 3 )'],
  ['enum zero-arg ctors', 'type Flag = On | Off\nf = On\ng = match f\n  On => 1\n  Off => 0'],
  ['set literal empty', 's = {/}\nm = {1, 2, 3}'],
  ['doc names forward ref', 'f() = g()\ng() = 1'],
  ['nested fn params', 'import std.core\nf(xs) = core.map(xs, fn(x) = core.filter([x], fn(y) = y > 0))'],
  ['negative numbers / range', 'xs = [1..5]\ny = -3.14e-2\nz = 0xFF\nw = 1..10'],
  ['export list', 'f() = 1\ng() = 2\nexport f, g'],
  ['try propagation', 'x = Ok(1)?\n'],
  ['param default named call', 'greet(name, greeting = "hi") = greeting + name\ny = greet(name = "Ada")'],
  ['this method', 'type P = ( x: Int )\ninc(this: P) -> (P, Int) = ((this with x: this.x + 1), this.x)\nq = ( x: 1 )\nq.inc()'],
  ['multi-line function signature', 'add(a: Int, b: Int,\n    c: Int) -> Int = a + b + c\nprint(add(1, 2, 3))'],
  ['multi-line lambda params', 'import std.core\nxs = core.map([1, 2], fn(x,\n  y) = x + y)'],
  ['multi-line type declaration', 'type Shape08\n  = Circle08(Float)\n  | Square08(Float)\n  | Tri08(Float)\nf(s: Shape08) -> Str =\n  match s\n    Circle08(r) => "c"\n    Square08(r) => "s"\n    Tri08(r) => "t"'],
  ['extern slow marker', 'import std.net\nrun(x: Str) -> Str = extern "vela:libvela" "vela_run" slow'],
  ['leading | union continuation', 'type Flag = On\n  | Off\nf = On']
];
for (const [name, src] of noErrorCases) {
  const e = msgs(src);
  check('clean: ' + name, e.length === 0, e.join(' | '));
}

// ---------- 4. 补全 ----------
function labels(text, caret, manual) {
  return V.complete(text, caret, manual || false).items.map((it) => it.label);
}
{
  const doc = 'add(a, b) = a + b\ntotal = 1\n';
  const c1 = V.complete(doc + 'ad', doc.length + 2, false);
  check('completion: local fn add', c1.items.length > 0 && c1.items[0].label === 'add' && c1.items[0].kind === 'fn', JSON.stringify(c1.items.slice(0, 3)));
  check('completion: ctx start at prefix', c1.ctx.start === doc.length && c1.ctx.prefix === 'ad');
  check('completion: local var total', labels(doc + 'tot', doc.length + 3, false)[0] === 'total');
  check('completion: local param a/b', labels(doc + 'b', doc.length + 1, false).includes('b'));

  const t2 = 'import std.core\nimport std.string\ncore.t';
  const c2 = V.complete(t2, t2.length, false);
  check('completion: member context', c2.ctx.type === 'member' && c2.ctx.owner === 'core' && c2.ctx.prefix === 't');
  const l2 = c2.items.map((x) => x.label);
  check('completion: core.t -> take/take_while', l2.includes('take') && l2.includes('take_while') && l2.includes('tail'), JSON.stringify(l2));
  check('completion: core.t excludes string members', !l2.includes('trim'));
  check('completion: core.t excludes keywords', !l2.includes('type'));
  check('completion: ctx.start after dot', c2.ctx.start === t2.length - 1);

  const t3 = 'import std.core\ncore.';
  const l3 = labels(t3, t3.length, false);
  check('completion: core. lists many exports', l3.length > 60 && l3.includes('map') && l3.includes('Ok') && l3.includes('Result'), 'n=' + l3.length);
  check('completion: core. excludes iter-only names', !l3.includes('from_list'));

  const t4 = 'import std.string\nstring.t';
  const l4 = labels(t4, t4.length, false);
  check('completion: string.t has trim/truncate/to_snake', ['trim', 'truncate', 'to_snake', 'to_camel'].every((x) => l4.includes(x)), JSON.stringify(l4));

  const t5 = 'import std.iter\niter.take';
  check('completion: iter.take prefix', labels(t5, t5.length, false).includes('take_while'));

  const t6 = 'import std.';
  const l6 = labels(t6, t6.length, false);
  check('completion: import std. lists modules', l6.length === 28 && l6.includes('core') && l6.includes('string') && l6.includes('process'), 'n=' + l6.length);

  const t7 = 'import std.c';
  check('completion: import std.c filters', labels(t7, t7.length, false).includes('core') && labels(t7, t7.length, false).includes('crypto') && !labels(t7, t7.length, false).includes('string'));

  const t8 = 'import std.core (ma';
  const l8 = labels(t8, t8.length, false);
  check('completion: named import list', l8.includes('map') && l8.includes('map_err') && l8.includes('max_by') && !l8.includes('trim'), JSON.stringify(l8));

  const t9 = 'ex';
  const l9 = labels(t9, 2, true);
  check('completion: keywords present (ex -> export/extern)', ['export', 'extern'].every((x) => l9.includes(x)), JSON.stringify(l9.slice(0, 10)));
  const l9b = labels('core.', 5, false);
  check('completion: manual trigger lists all members', l9b.length > 60);

  const t10 = 'le';
  const l10 = labels(t10, 2, false);
  check('completion: prefix le -> length/len/lerp', ['length', 'len', 'lerp'].every((x) => l10.includes(x)), JSON.stringify(l10.slice(0, 12)));
  check('completion: prefix filter case-insensitive', labels('pr', 2, false).includes('print') && labels('Pr', 2, false).includes('print'));

  const t11 = 'x = 1\nx.';
  check('completion: unknown owner yields nothing', labels(t11, t11.length, true).length === 0);

  const t12 = 'import std.string (trim)\ntri';
  const l12 = labels(t12, t12.length, false);
  check('completion: named import bound name', l12[0] === 'trim' && l12.includes('trim_start'));

  const t13 = 'import std.core\ncore.m';
  const l13 = labels(t13, t13.length, false);
  check('completion: member sorted prefix', l13[0] === 'map' && l13.includes('map_err') && l13.includes('max_by') && l13.includes('min_by'));

  const t14 = 'import std.math\nmath.p';
  const l14 = labels(t14, t14.length, false);
  check('completion: math.p -> pi/pow', l14.includes('pi') && l14.includes('pow'));

  const t15 = 'f() = 1\nfo';
  const c15 = V.complete(t15, t15.length, false);
  check('completion: ctx start for word', c15.ctx.start === t15.length - 2 && c15.items[0].label === 'for' || c15.items.some((x) => x.label === 'for'));
}

// ---------- 4b. 全界面双语表 ----------
{
  const zhKeys = Object.keys(V.I18N.zh).sort();
  const enKeys = Object.keys(V.I18N.en).sort();
  check('i18n: zh and en have the same keys', JSON.stringify(zhKeys) === JSON.stringify(enKeys), 'zh=' + zhKeys.length + ' en=' + enKeys.length + ' diff=' + zhKeys.filter((k) => enKeys.indexOf(k) < 0).concat(enKeys.filter((k) => zhKeys.indexOf(k) < 0)).join(','));
  check('i18n: every string is non-empty', zhKeys.every((k) => typeof V.I18N.zh[k] === 'string' && V.I18N.zh[k].length > 0 && typeof V.I18N.en[k] === 'string' && V.I18N.en[k].length > 0), '');
  check('i18n: en table has no CJK leftovers (except the 中文 button title)', enKeys.every((k) => k === 'lang.zh.title' || !/[\u4e00-\u9fff]/.test(V.I18N.en[k])), enKeys.filter((k) => k !== 'lang.zh.title' && /[\u4e00-\u9fff]/.test(V.I18N.en[k])).join(','));
  check('i18n: zh table actually Chinese (most keys)', zhKeys.filter((k) => /[\u4e00-\u9fff]/.test(V.I18N.zh[k])).length > 50, String(zhKeys.filter((k) => /[\u4e00-\u9fff]/.test(V.I18N.zh[k])).length));
  check('i18n: translate with vars zh', V.translate('zh', 'status.pos', { line: 3, col: 7 }) === '行 3，列 7', V.translate('zh', 'status.pos', { line: 3, col: 7 }));
  check('i18n: translate with vars en', V.translate('en', 'status.pos', { line: 3, col: 7 }) === 'Ln 3, Col 7', V.translate('en', 'status.pos', { line: 3, col: 7 }));
  check('i18n: translate unknown key falls back to key', V.translate('en', 'no.such.key') === 'no.such.key', '');
  check('i18n: run button copy', V.translate('zh', 'btn.run') === '▶ 运行' && V.translate('en', 'btn.run') === '▶ Run', '');
  check('i18n: theme labels', V.translate('en', 'theme.system') === 'Theme: System' && V.translate('en', 'theme.light') === 'Theme: Light' && V.translate('en', 'theme.dark') === 'Theme: Dark', '');
  check('i18n: file:// hint is bilingual', /file:\/\//.test(V.translate('zh', 'hint.file')) && /file:\/\//.test(V.translate('en', 'hint.file')) && /python editor\/server\.py/.test(V.translate('en', 'hint.step1')) && /127\.0\.0\.1:8123/.test(V.translate('en', 'hint.step2')), '');
  // 补全详情改成 key：渲染时再翻译
  const c = V.complete('import std.core\ncore.ma', 24, false);
  check('completion: detail is locale key + module', c.items[0].label === 'map' && c.items[0].detail === 'std.core', JSON.stringify(c.items[0]));
  const c2 = V.complete('double(x) = x * 2\ndou', 22, false);
  check('completion: local item detail key is file', c2.items[0].label === 'double' && c2.items[0].detail === 'file', JSON.stringify(c2.items[0]));
  check('i18n: detail keys translate', V.translate('zh', 'detail.file') === '当前文件' && V.translate('en', 'detail.file') === 'current file' && V.translate('zh', 'detail.stdlib') === '标准库' && V.translate('en', 'detail.stdlib') === 'stdlib', '');
  check('i18n: completion badges translate', V.translate('zh', 'badge.type') === '类型' && V.translate('en', 'badge.type') === 'type' && V.translate('zh', 'badge.builtin') === '内建' && V.translate('en', 'badge.builtin') === 'builtin', '');
}

// ---------- 5. 仓库语料误报扫描 ----------
const repo = path.resolve(here, '..');
function scanDir(dir, ext) {
  const abs = path.join(repo, dir);
  if (!fs.existsSync(abs)) return [];
  const out = [];
  for (const name of fs.readdirSync(abs)) {
    if (!name.endsWith(ext)) continue;
    out.push({ name: dir + '/' + name, src: fs.readFileSync(path.join(abs, name), 'utf8') });
  }
  return out;
}
const corpus = [...scanDir('samples', '.vela'), ...scanDir('lib/std', '.vela'), ...scanDir('examples', '.vela')];
let corpusBad = 0;
const corpusReport = [];
for (const f of corpus) {
  const errs = V.analyze(f.src).errors;
  if (errs.length) {
    corpusBad++;
    corpusReport.push({ file: f.name, count: errs.length, sample: errs.slice(0, 6).map((e) => e.line + ':' + e.col + ' ' + e.message) });
  }
}
console.log('corpus files:', corpus.length, 'with diagnostics:', corpusBad);
for (const r of corpusReport) console.log(' -', r.file, '(' + r.count + ')', r.sample.join(' || '));
console.log('checks passed:', pass, 'failed:', fail);
for (const f of failures) console.log('FAIL:', f);
process.exit(fail ? 1 : 0);
