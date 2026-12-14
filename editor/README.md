# Vela 编辑器 / Vela Editor

浏览器里的 Vela 编辑器。高亮、补全、诊断在本地完成；「运行」调本地服务，用仓库里真实的 vela 执行代码。

A browser editor for Vela. Highlighting, completion and diagnostics run locally; Run sends the code to a small local server that executes it with the real vela binary.

---

## 中文

### 打开

```bash
make                     # 仓库根目录，生成 build/vela.exe
python editor/server.py  # http://127.0.0.1:8123
```

Windows 也可以双击 `editor/start.bat`，它会调 `python editor/server.py --open` 并打开浏览器。
直接双击 `index.html` 也能编辑、补全、看诊断，但 `file://` 下点「运行」只会提示你先启动服务。

### 运行怎么找 vela

顺序只有三个：

1. `--vela PATH`；
2. 环境变量 `VELA_BIN`；
3. 仓库里的 `build/vela.exe`（按 `server.py` 所在目录定位，不扫 PATH）。

都没有时报：`未找到 build/vela.exe，请先在仓库根运行 make`。
标准库默认用仓库的 `lib/`，设了 `VELA_STDLIB` 就用它。

### 界面

- 「▶ 运行」或 `Ctrl+Enter`。输出显示在右下 Output 面板：stdout 正常色，stderr 红色，末尾一行是退出码、耗时和实际二进制路径。默认 10 秒超时，超时会终止进程。
- 改过代码后右上角提示 `代码已修改`，再点运行即可。
- 右上角 `中文 / EN` 切换整页语言：按钮、面板标题、状态栏、占位文字、输出提示、错误提示、file:// 提示、主题按钮、补全说明和徽标都会跟着变。诊断的 `SyntaxError:` / `TypeError:` 前缀两种语言都保留。语言、主题、草稿都存在 localStorage。
- 「主题」按钮循环：跟随系统 → 浅色 → 深色。
- 补全：输入自动弹出，或 `Ctrl+Space`；`↑/↓` 选择，`Enter`/`Tab` 接受，`Esc` 关闭。
- 诊断：停止输入 300ms 后刷新。点条目跳到对应行列，错误行在行号和编辑区同时标红。
- `Tab` 插 2 个空格；`Enter` 在 `=`、`=>`、`then`、`else` 后自动缩进；`Ctrl+S` 下载 `main.vela`。

### 服务接口

- `GET /`：编辑器页面；`editor/` 下的静态文件也可访问。
- `GET /info`：vela 路径与来源、版本、标准库、超时。
- `POST /run`：`{"code": "...", "args": [], "timeout_ms": 10000}`（后两项可省）→ `{ok, exit_code, stdout, stderr, duration_ms, timed_out, binary, command, cwd, error, error_code, timeout_ms}`。

只用 Python 标准库。默认只监听 `127.0.0.1`，没有鉴权。请求体上限 512 KB，代码上限 256 KB，超时 0.1–60 秒。

### 测试

```bash
python editor/test_server.py    # 服务 + 真实 vela
node editor/test-editor.mjs     # 高亮 / 诊断 / 补全 / 文案表
```

截图在 `screenshots/`：

| 文件 | 内容 |
|---|---|
| `editor-light.png` | 中文界面，浅色 |
| `editor-dark.png` | 中文界面，深色 |
| `editor-en-light.png` | English UI, light |
| `run-output.png` | 运行默认示例后的输出 |
| `errors.png` | 英文诊断，深色 |
| `completion.png` | 英文补全弹层，浅色 |
| `probe_top.png` / `probe_file.png` | headless 浏览器探测结果 |

### 已知限制

- 诊断是轻量静态检查，不做类型检查、不做穷尽性检查。未闭合括号后面的几行会当作仍在括号内，跳过行尾检查。
- 默认示例用 `core.unwrap(string.split(...))`，因为 `std.string.split` 返回 `Result`。

---

## English

### Open

```bash
make
python editor/server.py    # http://127.0.0.1:8123
```

On Windows, double-click `editor/start.bat` instead; it runs `python editor/server.py --open` and opens the browser. Opening `index.html` directly still gives you editing, completion and diagnostics, but Run only explains how to start the server (`file://` pages cannot call it).

### Which vela is used

Three places, in order: `--vela PATH`, then the `VELA_BIN` environment variable, then `build/vela.exe` inside the repo (resolved from `server.py`'s location). `PATH` is not searched. If none exists the error is `未找到 build/vela.exe，请先在仓库根运行 make`. The stdlib defaults to the repo's `lib/`; `VELA_STDLIB` overrides it.

### UI

- **Run** (`▶ Run` / `Ctrl+Enter`) executes the buffer with `vela --no-cache` and prints stdout, stderr, exit code, elapsed time and the binary path in the Output panel. Default timeout is 10 s; the process is killed on timeout.
- **Language**: the `中文 / EN` switch changes the whole page — buttons, panel titles, status bar, placeholders, console hints, file:// hints, theme button, completion hints and badges. Diagnostics keep the `SyntaxError:` / `TypeError:` prefix in both languages. Language, theme and draft are kept in localStorage.
- **Theme** cycles system → light → dark.
- **Completion** opens as you type or on `Ctrl+Space`; `↑/↓` select, `Enter`/`Tab` accept, `Esc` closes.
- **Diagnostics** refresh 300 ms after typing stops. Click an entry to jump to its line/column; error lines are marked in both gutter and editor.
- `Tab` inserts two spaces, `Enter` auto-indents after `=`, `=>`, `then`, `else`, and `Ctrl+S` downloads `main.vela`.

### Endpoints

`GET /` serves the page. `GET /info` reports the vela binary, its source, version, stdlib and timeout. `POST /run` takes `{"code": "...", "args": [], "timeout_ms": 10000}` and returns `{ok, exit_code, stdout, stderr, duration_ms, timed_out, binary, command, cwd, error, error_code, timeout_ms}`. Standard library only; binds `127.0.0.1` with no authentication. Limits: 512 KB body, 256 KB code, 0.1–60 s timeout.

### Tests

`python editor/test_server.py` covers the server against the real vela. `node editor/test-editor.mjs` covers the lexer, diagnostics, completion and both message tables. Screenshots live in `screenshots/` (list above).

### Limits

Diagnostics are intentionally shallow: no type checking, no exhaustiveness checking, and lines after an unclosed bracket are treated as still inside it. The default sample calls `core.unwrap(string.split(...))` because `std.string.split` returns a `Result`.
