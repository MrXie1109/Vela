#!/usr/bin/env python3
"""Vela 编辑器本地服务（只用 Python 标准库）。

  GET  /        编辑器页面
  GET  /info    当前 vela、标准库、超时设置
  POST /run     {"code": "..."}：写临时 .vela 文件，用 vela 执行，返回 JSON

vela 查找顺序：--vela 参数 → 环境变量 VELA_BIN → <仓库>/build/vela.exe。
仓库根按本文件位置定（editor/ 的上一级），不扫描 PATH。
找不到时提示：未找到 build/vela.exe，请先在仓库根运行 make。

用法：
    python editor/server.py
    python editor/server.py --port 9000 --open
    python editor/server.py --vela build/vela.exe --timeout 15
"""

from __future__ import annotations

import argparse
import json
import mimetypes
import os
import shutil
import signal
import subprocess
import sys
import tempfile
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import unquote, urlparse

EDITOR_DIR = Path(__file__).resolve().parent
REPO_ROOT = EDITOR_DIR.parent
REPO_STDLIB_DIR = REPO_ROOT / "lib"
# 默认只认仓库里的构建产物（Windows 是 build/vela.exe）
VELA_BUILD_BIN = REPO_ROOT / "build" / ("vela.exe" if os.name == "nt" else "vela")
VELA_BUILD_REL = "build/" + VELA_BUILD_BIN.name
VELA_MISSING_MSG = f"未找到 {VELA_BUILD_REL}，请先在仓库根运行 make"

MAX_BODY_BYTES = 512 * 1024
MAX_CODE_BYTES = 256 * 1024
MAX_ARGS = 32
MIN_TIMEOUT_MS = 100
MAX_TIMEOUT_MS = 60_000
DEFAULT_TIMEOUT_MS = 10_000


# ---------- 标准库（VELA_STDLIB 优先，其次仓库 lib/） ----------

class StdlibResolution:
    """标准库解析结果：dir 为最终目录（可能为 None），error 为配置错误。"""

    __slots__ = ("dir", "source", "error")

    def __init__(self, dir: str | None, source: str, error: str | None = None):
        self.dir = dir
        self.source = source
        self.error = error


def resolve_stdlib() -> StdlibResolution:
    env_std = os.environ.get("VELA_STDLIB", "").strip()
    if env_std:
        p = Path(env_std)
        if not p.is_dir():
            return StdlibResolution(None, "VELA_STDLIB", f"环境变量 VELA_STDLIB 指向的目录不存在: {env_std}")
        return StdlibResolution(str(p.resolve()), "VELA_STDLIB")
    if REPO_STDLIB_DIR.is_dir():
        return StdlibResolution(str(REPO_STDLIB_DIR.resolve()), "repo")
    return StdlibResolution(None, "missing", "找不到标准库：既未设置 VELA_STDLIB，仓库里也没有 lib/ 目录")


def _stdlib_env(env: dict[str, str], std: StdlibResolution) -> None:
    if std.dir:
        env["VELA_STDLIB"] = std.dir


class VelaLocator:
    """vela 只有三个来源：--vela、VELA_BIN、仓库里的 build/vela.exe。结果缓存。"""

    def __init__(self, explicit: str | None = None):
        self.explicit = explicit
        self._lock = threading.Lock()
        self._cache: tuple[str | None, str | None, str] | None = None  # (binary, error, source)

    @staticmethod
    def _usable(path: str | os.PathLike) -> bool:
        p = Path(path)
        if not p.is_file():
            return False
        if os.name != "nt" and not os.access(str(p), os.X_OK):
            return False
        return True

    def _locate(self) -> tuple[str | None, str | None, str]:
        if self.explicit:
            if self._usable(self.explicit):
                return str(Path(self.explicit).resolve()), None, "--vela"
            return None, f"--vela 指定的文件不存在或不可执行: {self.explicit}", "--vela"
        env_bin = os.environ.get("VELA_BIN", "").strip()
        if env_bin:
            if self._usable(env_bin):
                return str(Path(env_bin).resolve()), None, "VELA_BIN"
            return None, f"环境变量 VELA_BIN 指向的文件不存在或不可执行: {env_bin}", "VELA_BIN"
        if self._usable(VELA_BUILD_BIN):
            return str(VELA_BUILD_BIN.resolve()), None, "build"
        return None, VELA_MISSING_MSG, "missing"

    def locate(self) -> tuple[str | None, str | None, str]:
        with self._lock:
            if self._cache is None:
                std = resolve_stdlib()
                if std.error:
                    self._cache = (None, std.error, "stdlib")
                else:
                    self._cache = self._locate()
            return self._cache


class RunResult(dict):
    pass


def _decode(data: bytes | None) -> str:
    if not data:
        return ""
    # Windows 上 vela 的 stdout/stderr 是文本模式，会带 CRLF；统一成 LF 方便网页控制台显示
    return data.decode("utf-8", errors="replace").replace("\r\n", "\n").replace("\r", "\n")


def _kill_tree(proc: subprocess.Popen) -> None:
    """超时后终止整个进程树（Windows 用 taskkill /T，POSIX 杀进程组）。"""
    try:
        if os.name == "nt":
            subprocess.run(
                ["taskkill", "/F", "/T", "/PID", str(proc.pid)],
                stdout=subprocess.DEVNULL,
                stderr=subprocess.DEVNULL,
                timeout=5,
                check=False,
            )
        else:
            try:
                os.killpg(os.getpgid(proc.pid), signal.SIGKILL)
            except (ProcessLookupError, PermissionError):
                proc.kill()
    except Exception:
        try:
            proc.kill()
        except Exception:
            pass


def run_vela(code: str, binary: str, timeout_ms: int, script_args: list[str] | None = None) -> RunResult:
    """把 code 写进临时 .vela 文件并用真实 vela 运行，返回结构化结果。"""
    script_args = script_args or []
    started = time.perf_counter()
    tmpdir = tempfile.mkdtemp(prefix="vela-editor-")
    script_path = Path(tmpdir) / "main.vela"
    env = os.environ.copy()
    # 标准库目录：VELA_STDLIB 优先，其次仓库 lib/（与 VelaLocator 探测时保持一致）
    _stdlib_env(env, resolve_stdlib())
    env.setdefault("NO_COLOR", "1")

    result = RunResult(
        ok=False,
        exit_code=None,
        stdout="",
        stderr="",
        duration_ms=0,
        timed_out=False,
        binary=binary,
        command=[binary, "--no-cache", "main.vela"] + script_args,
        cwd=str(REPO_ROOT),
        error=None,
        error_code=None,
    )
    popen_kwargs: dict = dict(
        cwd=str(REPO_ROOT),
        env=env,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        stdin=subprocess.DEVNULL,
    )
    if os.name == "nt":
        popen_kwargs["creationflags"] = getattr(subprocess, "CREATE_NO_WINDOW", 0)
    else:
        popen_kwargs["start_new_session"] = True

    proc: subprocess.Popen | None = None
    try:
        script_path.write_text(code, encoding="utf-8", newline="\n")
        proc = subprocess.Popen([binary, "--no-cache", str(script_path)] + script_args, **popen_kwargs)
        try:
            out, err = proc.communicate(timeout=max(0.05, timeout_ms / 1000.0))
        except subprocess.TimeoutExpired:
            result["timed_out"] = True
            _kill_tree(proc)
            try:
                out, err = proc.communicate(timeout=2)
            except Exception:
                out, err = b"", b""
            result["stdout"] = _decode(out)
            result["stderr"] = _decode(err)
            result["exit_code"] = proc.returncode
            result["ok"] = False
            result["error"] = f"运行超时（超过 {timeout_ms} ms），进程已终止"
            result["error_code"] = "timeout"
        else:
            result["stdout"] = _decode(out)
            result["stderr"] = _decode(err)
            result["exit_code"] = proc.returncode
            result["ok"] = proc.returncode == 0
            if proc.returncode is not None and proc.returncode < 0:
                result["error"] = f"vela 被信号 {-proc.returncode} 终止"
                result["error_code"] = "signal"
    except FileNotFoundError:
        result["error"] = f"无法启动 vela（文件不存在）: {binary}"
        result["error_code"] = "spawn_failed"
    except PermissionError:
        result["error"] = f"无法启动 vela（没有执行权限）: {binary}"
        result["error_code"] = "spawn_failed"
    except OSError as exc:
        result["error"] = f"无法启动 vela: {exc}"
        result["error_code"] = "spawn_failed"
    finally:
        result["duration_ms"] = int(round((time.perf_counter() - started) * 1000))
        shutil.rmtree(tmpdir, ignore_errors=True)
    return result


class EditorHandler(BaseHTTPRequestHandler):
    server_version = "VelaEditorServer/1.0"
    protocol_version = "HTTP/1.1"

    # ---- 由 make_server 注入 ----
    locator: VelaLocator
    timeout_ms: int
    quiet: bool = False
    info_cache: dict | None = None

    # ---------- 基础工具 ----------
    def log_message(self, fmt: str, *args) -> None:  # noqa: A003 - 覆盖基类
        if not self.quiet:
            sys.stderr.write("[server] %s - %s\n" % (self.address_string(), fmt % args))

    def _send(self, status: int, body: bytes, content_type: str, extra_headers: dict | None = None) -> None:
        self.send_response(status)
        self.send_header("Content-Type", content_type)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.send_header("X-Content-Type-Options", "nosniff")
        if extra_headers:
            for k, v in extra_headers.items():
                self.send_header(k, v)
        self.end_headers()
        if self.command != "HEAD":
            try:
                self.wfile.write(body)
            except (BrokenPipeError, ConnectionResetError):
                pass

    def _send_json(self, status: int, obj: dict) -> None:
        data = json.dumps(obj, ensure_ascii=False).encode("utf-8")
        self._send(status, data, "application/json; charset=utf-8")

    def _read_json_body(self) -> tuple[dict | None, tuple[int, str] | None]:
        try:
            length = int(self.headers.get("Content-Length", "0"))
        except ValueError:
            return None, (400, "Content-Length 不是数字")
        if length <= 0:
            return None, (400, "请求体为空")
        if length > MAX_BODY_BYTES:
            # 把请求体读掉，避免客户端在发送阶段被重置
            remaining = min(length, MAX_BODY_BYTES * 4)
            try:
                self.rfile.read(remaining)
            except Exception:
                pass
            return None, (413, f"请求体过大（上限 {MAX_BODY_BYTES} 字节）")
        raw = self.rfile.read(length)
        try:
            payload = json.loads(raw.decode("utf-8"))
        except (UnicodeDecodeError, json.JSONDecodeError) as exc:
            return None, (400, f"请求体不是合法的 JSON: {exc}")
        if not isinstance(payload, dict):
            return None, (400, "请求体必须是 JSON 对象")
        return payload, None

    # ---------- GET ----------
    def do_HEAD(self) -> None:  # noqa: N802
        self.do_GET()

    def do_GET(self) -> None:  # noqa: N802
        parsed = urlparse(self.path)
        path = unquote(parsed.path)
        if path == "/info":
            self._send_json(200, self._info())
            return
        if path == "/run":
            self._send_json(405, {"ok": False, "error": "请用 POST /run 运行代码"})
            return
        if path in ("/", ""):
            rel = "index.html"
        else:
            rel = path.lstrip("/")
        target = (EDITOR_DIR / rel).resolve()
        try:
            target.relative_to(EDITOR_DIR)
        except ValueError:
            self._send(404, b"not found\n", "text/plain; charset=utf-8")
            return
        if not target.is_file():
            self._send(404, b"not found\n", "text/plain; charset=utf-8")
            return
        ctype = mimetypes.guess_type(str(target))[0] or "application/octet-stream"
        if ctype.startswith("text/") or ctype in ("application/javascript", "application/json"):
            ctype += "; charset=utf-8"
        try:
            body = target.read_bytes()
        except OSError:
            self._send(404, b"not found\n", "text/plain; charset=utf-8")
            return
        self._send(200, body, ctype)

    # ---------- POST ----------
    def do_OPTIONS(self) -> None:  # noqa: N802
        self._send(204, b"", "text/plain", {"Allow": "GET, POST, HEAD, OPTIONS"})

    def do_POST(self) -> None:  # noqa: N802
        parsed = urlparse(self.path)
        if parsed.path != "/run":
            self._send_json(404, {"ok": False, "error": f"未知接口: {parsed.path}"})
            return
        payload, bad = self._read_json_body()
        if bad is not None:
            status, message = bad
            self._send_json(status, {"ok": False, "error": message, "error_code": "bad_request", "exit_code": None, "stdout": "", "stderr": "", "duration_ms": 0, "timed_out": False, "binary": None})
            return
        code = payload.get("code")
        if not isinstance(code, str):
            self._send_json(400, {"ok": False, "error": "缺少字符串字段 code", "error_code": "bad_request", "exit_code": None, "stdout": "", "stderr": "", "duration_ms": 0, "timed_out": False, "binary": None})
            return
        if len(code.encode("utf-8")) > MAX_CODE_BYTES:
            self._send_json(413, {"ok": False, "error": f"代码过长（上限 {MAX_CODE_BYTES} 字节）", "error_code": "too_large", "exit_code": None, "stdout": "", "stderr": "", "duration_ms": 0, "timed_out": False, "binary": None})
            return
        args = payload.get("args", [])
        if args is None:
            args = []
        if not isinstance(args, list) or not all(isinstance(a, str) for a in args) or len(args) > MAX_ARGS:
            self._send_json(400, {"ok": False, "error": "args 必须是最多 32 个字符串的列表", "error_code": "bad_request", "exit_code": None, "stdout": "", "stderr": "", "duration_ms": 0, "timed_out": False, "binary": None})
            return
        timeout_ms = payload.get("timeout_ms", self.timeout_ms)
        if not isinstance(timeout_ms, (int, float)) or isinstance(timeout_ms, bool):
            timeout_ms = self.timeout_ms
        timeout_ms = int(max(MIN_TIMEOUT_MS, min(MAX_TIMEOUT_MS, timeout_ms)))

        binary, vela_error, _source = self.locator.locate()
        if not binary:
            self._send_json(200, {
                "ok": False, "exit_code": None, "stdout": "", "stderr": "", "duration_ms": 0,
                "timed_out": False, "binary": None, "error_code": "no_vela",
                "error": vela_error or VELA_MISSING_MSG,
            })
            return
        result = run_vela(code, binary, timeout_ms, args)
        result["timeout_ms"] = timeout_ms
        self._send_json(200, dict(result))

    # ---------- 辅助 ----------
    def _info(self) -> dict:
        binary, vela_error, source = self.locator.locate()
        std = resolve_stdlib()
        info = {
            "ok": True,
            "vela": binary,
            "vela_found": bool(binary),
            "vela_error": vela_error,
            "vela_source": source,
            "repo_root": str(REPO_ROOT),
            "stdlib": std.dir,
            "stdlib_source": std.source,
            "stdlib_error": std.error,
            "timeout_ms": self.timeout_ms,
            "pid": os.getpid(),
            "version": None,
        }
        if binary:
            cache = EditorHandler.info_cache
            key = (binary, self.timeout_ms)
            if not cache or cache.get("key") != key:
                version = None
                try:
                    proc = subprocess.run(
                        [binary, "--version"], cwd=str(REPO_ROOT), input=b"",
                        stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=5, check=False,
                        creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0) if os.name == "nt" else 0,
                    )
                    text = (_decode(proc.stdout) + _decode(proc.stderr)).strip().splitlines()
                    version = text[0] if text else None
                except Exception:
                    version = None
                cache = {"key": key, "version": version}
                EditorHandler.info_cache = cache
            info["version"] = cache.get("version")
        return info


def make_server(host: str, port: int, locator: VelaLocator, timeout_ms: int, quiet: bool = False) -> ThreadingHTTPServer:
    handler = type(
        "BoundEditorHandler",
        (EditorHandler,),
        {"locator": locator, "timeout_ms": timeout_ms, "quiet": quiet, "info_cache": None},
    )
    httpd = ThreadingHTTPServer((host, port), handler)
    httpd.daemon_threads = True
    return httpd


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(
        description="Vela 编辑器本地服务：静态托管 editor/ 并通过本机 vela 运行代码。",
        formatter_class=argparse.RawDescriptionHelpFormatter,
        epilog="示例:\n  python editor/server.py\n  python editor/server.py --port 9000 --open\n  python editor/server.py --vela ./build/vela.exe --timeout 15\n",
    )
    parser.add_argument("--host", default="127.0.0.1", help="监听地址（默认 127.0.0.1，只允许本机访问）")
    parser.add_argument("--port", type=int, default=8123, help="监听端口（默认 8123；0 表示由系统挑一个空闲端口）")
    parser.add_argument("--vela", default=None, help="显式指定 vela 可执行文件（优先级最高）")
    parser.add_argument("--timeout", type=float, default=DEFAULT_TIMEOUT_MS / 1000.0, help="单次运行超时秒数（默认 10，上限 60）")
    parser.add_argument("--open", action="store_true", help="启动后在默认浏览器里打开编辑器")
    parser.add_argument("--quiet", action="store_true", help="不打印访问日志")
    args = parser.parse_args(argv)

    timeout_ms = int(max(MIN_TIMEOUT_MS, min(MAX_TIMEOUT_MS, args.timeout * 1000)))
    locator = VelaLocator(args.vela)
    binary, vela_error, source = locator.locate()
    std = resolve_stdlib()

    httpd = None
    last_error: OSError | None = None
    if args.port == 0:
        httpd = make_server(args.host, 0, locator, timeout_ms, args.quiet)
    else:
        for port in range(args.port, args.port + 20):
            try:
                httpd = make_server(args.host, port, locator, timeout_ms, args.quiet)
                break
            except OSError as exc:
                last_error = exc
                continue
        if httpd is None:
            print(f"无法监听端口 {args.port}..{args.port + 19}: {last_error}", file=sys.stderr)
            return 2

    host, port = httpd.server_address[0], httpd.server_address[1]
    url = f"http://{host}:{port}/"
    print(f"Vela 编辑器已启动: {url}", flush=True)
    if binary:
        print(f"vela: {binary}（来源: {source}）", flush=True)
    else:
        print(f"警告: {vela_error}", flush=True)
    if std.dir:
        print(f"stdlib: {std.dir}（来源: {std.source}）", flush=True)
    else:
        print(f"警告: 标准库不可用 —— {std.error}", flush=True)
    print("按 Ctrl+C 停止服务。", flush=True)

    if args.open:
        try:
            import webbrowser
            threading.Timer(0.3, lambda: webbrowser.open(url)).start()
        except Exception:
            pass
    try:
        httpd.serve_forever(poll_interval=0.2)
    except KeyboardInterrupt:
        print("\n正在停止服务…", flush=True)
    finally:
        httpd.server_close()
    return 0


if __name__ == "__main__":
    sys.exit(main())