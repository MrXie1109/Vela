#!/usr/bin/env python3
"""editor/server.py 的集成测试（只用标准库）。

用法：python editor/test_server.py
会临时启动本地服务（端口由系统分配），用仓库里的真实 vela 可执行文件跑几段代码，
覆盖：静态托管、/info、/run 正常输出、语法错误、运行时错误、std 导入、超时终止、
坏请求、路径穿越，以及找不到 vela 时的清晰报错。
"""

from __future__ import annotations

import json
import os
import subprocess
import sys
sys.dont_write_bytecode = True  # 不在 editor/ 里留下 __pycache__
import threading
import time
import urllib.error
import urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent
SERVER = HERE / "server.py"
REPO_ROOT = HERE.parent


class ServerProc:
    def __init__(self, env_extra: dict | None = None, timeout: float = 10.0):
        env = os.environ.copy()
        if env_extra:
            env.update(env_extra)
        self.proc = subprocess.Popen(
            [sys.executable, str(SERVER), "--port", "0", "--quiet"],
            cwd=str(REPO_ROOT), env=env, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, encoding="utf-8", errors="replace",
        )
        self.url = None
        self.lines: list[str] = []
        deadline = time.time() + timeout
        while time.time() < deadline:
            line = self.proc.stdout.readline()
            if not line:
                break
            self.lines.append(line.rstrip("\n"))
            if line.startswith("Vela 编辑器已启动:"):
                self.url = line.split(":", 1)[1].strip()
                break
        if not self.url:
            self.stop()
            raise RuntimeError("server 没有打印启动地址: " + " | ".join(self.lines))
        # 后台把剩余 stdout 读掉，避免管道阻塞
        threading.Thread(target=self._drain, daemon=True).start()

    def _drain(self) -> None:
        try:
            for line in self.proc.stdout:
                self.lines.append(line.rstrip("\n"))
        except Exception:
            pass

    def stop(self) -> None:
        if self.proc.poll() is None:
            self.proc.terminate()
            try:
                self.proc.wait(timeout=3)
            except subprocess.TimeoutExpired:
                self.proc.kill()

    def request(self, path: str, payload: dict | bytes | None = None, method: str | None = None, timeout: float = 20.0):
        url = self.url.rstrip("/") + path
        data = None
        headers = {}
        if payload is not None:
            if isinstance(payload, (bytes, bytearray)):
                data = bytes(payload)
            else:
                data = json.dumps(payload).encode("utf-8")
            headers["Content-Type"] = "application/json"
        req = urllib.request.Request(url, data=data, headers=headers, method=method or ("POST" if data is not None else "GET"))
        try:
            with urllib.request.urlopen(req, timeout=timeout) as resp:
                body = resp.read()
                return resp.status, resp.headers.get("Content-Type", ""), body
        except urllib.error.HTTPError as exc:
            return exc.code, exc.headers.get("Content-Type", ""), exc.read()


PASS = 0
FAIL = 0
FAILURES: list[str] = []


def check(name: str, cond: bool, extra: object = "") -> None:
    global PASS, FAIL
    if cond:
        PASS += 1
    else:
        FAIL += 1
        FAILURES.append(f"{name} :: {extra}")


def post_code(srv: ServerProc, code: str, **extra):
    payload = {"code": code}
    payload.update(extra)
    status, _ctype, body = srv.request("/run", payload)
    try:
        return status, json.loads(body.decode("utf-8"))
    except Exception:
        return status, {"_raw": body.decode("utf-8", errors="replace")}


def main() -> int:
    srv = ServerProc()
    try:
        # 1) 静态托管
        status, ctype, body = srv.request("/")
        html = body.decode("utf-8", errors="replace")
        check("GET / -> 200 html", status == 200 and "text/html" in ctype and 'id="code"' in html and "Vela" in html, (status, ctype))
        status, _, body = srv.request("/index.html")
        check("GET /index.html -> 200", status == 200 and b"<textarea" in body, status)
        status, _, _ = srv.request("/does-not-exist.txt")
        check("GET missing -> 404", status == 404, status)
        status, _, _ = srv.request("/../README.md")
        check("GET path traversal -> 404", status == 404, status)
        status, _, _ = srv.request("/%2e%2e/README.md")
        check("GET encoded path traversal -> 404", status == 404, status)
        status, _, _ = srv.request("/run")
        check("GET /run -> 405", status == 405, status)

        # 2) /info
        status, _, body = srv.request("/info")
        info = json.loads(body.decode("utf-8"))
        check("GET /info -> ok", status == 200 and info.get("ok") is True, info)
        check("/info finds vela binary", bool(info.get("vela")) and Path(info["vela"]).is_file(), info.get("vela"))
        build_bin = REPO_ROOT / "build" / ("vela.exe" if os.name == "nt" else "vela")
        check("/info default binary is repo build (no PATH scan)", Path(info["vela"]).resolve() == build_bin.resolve() and info.get("vela_source") == "build", (info.get("vela"), info.get("vela_source")))
        check("/info reports stdlib", info.get("stdlib") and Path(info["stdlib"]).is_dir(), info.get("stdlib"))
        check("/info has version", isinstance(info.get("version"), str) and len(info["version"]) > 0, info.get("version"))
        binary = info.get("vela")

        # 3) /run 正常输出
        status, res = post_code(srv, 'print("hello from vela")\nname = "Vela"\nprint(f"hi {name}, {1 + 2:08d}")\n')
        check("run hello: http 200", status == 200, status)
        check("run hello: ok true exit 0", res.get("ok") is True and res.get("exit_code") == 0, res)
        check("run hello: stdout", res.get("stdout") == "hello from vela\nhi Vela, 00000003\n", repr(res.get("stdout")))
        check("run hello: stderr empty", res.get("stderr") == "", repr(res.get("stderr")))
        check("run hello: duration_ms int >= 0", isinstance(res.get("duration_ms"), int) and res["duration_ms"] >= 0, res.get("duration_ms"))
        check("run hello: actual binary path returned", res.get("binary") == binary and Path(res["binary"]).is_file(), res.get("binary"))
        check("run hello: timed_out false", res.get("timed_out") is False, res)
        check("run hello: command uses --no-cache", "--no-cache" in res.get("command", []), res.get("command"))

        # 4) std 导入（编辑器默认示例的同类代码）
        std_code = '\n'.join([
            "import std.core",
            "import std.string",
            "words = core.filter(core.unwrap(string.split(string.trim(\"  vela makes writing vela pleasant  \"), \" \")), fn(w) = length(w) > 0)",
            "counts = for w in words, acc = {} => core.set(acc, w, core.get_or(acc, w, 0) + 1)",
            "for row in core.keys(counts) => print(f\"{row}: {core.get_or(counts, row, 0)}\")",
            "",
        ])
        status, res = post_code(srv, std_code)
        check("run std.core/std.string: ok", res.get("ok") is True and res.get("exit_code") == 0, res.get("stderr"))
        check("run std.core/std.string: stdout has counts", "vela: 2" in res.get("stdout", "") and "writing: 1" in res.get("stdout", ""), repr(res.get("stdout")))

        # 5) 运行脚本参数
        status, res = post_code(srv, "print(length(os.args))\n", args=["a", "b"])
        check("run with args (no import os) -> TypeError at runtime", res.get("ok") is False and res.get("exit_code") == 1, res)

        # 6) 语法错误（真实解释器输出 SyntaxError）
        status, res = post_code(srv, "x = 1 +\ny = 2\n")
        check("run syntax error: ok false exit 1", res.get("ok") is False and res.get("exit_code") == 1, res)
        check("run syntax error: stderr has SyntaxError", "SyntaxError:" in res.get("stderr", ""), repr(res.get("stderr")))
        check("run syntax error: stdout empty", res.get("stdout") == "", repr(res.get("stdout")))

        # 7) 运行时错误（print 已输出的内容仍应返回）
        status, res = post_code(srv, 'print("before")\nx = 1 / 0\n')
        check("run runtime error: stdout captured", res.get("stdout") == "before\n", repr(res.get("stdout")))
        check("run runtime error: stderr has RuntimeError", "RuntimeError: division by zero" in res.get("stderr", ""), repr(res.get("stderr")))
        check("run runtime error: exit code 1", res.get("ok") is False and res.get("exit_code") == 1, res.get("exit_code"))

        # 8) 空代码：vela 自己会报 no `main` defined，服务原样返回退出码与 stderr
        status, res = post_code(srv, "")
        check("run empty code: vela reports no main", res.get("ok") is False and res.get("exit_code") == 1 and "main" in res.get("stderr", ""), res)

        # 9) 超时：死循环应被终止并返回 timed_out
        t0 = time.time()
        status, res = post_code(srv, "f(n) = f(n + 1)\nf(0)\n", timeout_ms=500)
        elapsed = time.time() - t0
        check("run timeout: timed_out true + error_code timeout", res.get("timed_out") is True and res.get("error_code") == "timeout", res)
        check("run timeout: ok false + error message", res.get("ok") is False and "超时" in (res.get("error") or ""), res.get("error"))
        check("run timeout: returns promptly", elapsed < 8.0, f"{elapsed:.2f}s")

        # 10) 坏请求
        status, _, body = srv.request("/run", b"{not json", method="POST")
        check("run bad JSON -> 400", status == 400 and b"JSON" in body, status)
        status, _, body = srv.request("/run", {"code": 123}, method="POST")
        check("run non-string code -> 400", status == 400, status)
        status, _, _ = srv.request("/run", b"x" * (600 * 1024), method="POST")
        check("run oversized body -> 413", status == 413, status)
        status, res = post_code(srv, "print(1)\n", timeout_ms=999999)
        check("run clamps huge timeout", res.get("ok") is True and res.get("timeout_ms", 0) <= 60000, res.get("timeout_ms"))
    finally:
        srv.stop()

    # 11) 环境变量 VELA_BIN 优先：Python 通过 os.environ 读取，指向的二进制被实际使用
    env_bin = REPO_ROOT / "build" / ("vela.exe" if os.name == "nt" else "vela")
    if env_bin.is_file():
        envsrv = ServerProc(env_extra={"VELA_BIN": str(env_bin)})
        try:
            status, _, body = envsrv.request("/info")
            einfo = json.loads(body.decode("utf-8"))
            check("VELA_BIN: /info uses env binary", status == 200 and Path(einfo.get("vela") or "").resolve() == env_bin.resolve() and einfo.get("vela_source") == "VELA_BIN", einfo)
            status, res = post_code(envsrv, 'print("via VELA_BIN")\n')
            check("VELA_BIN: /run executes env binary", res.get("ok") is True and res.get("stdout") == "via VELA_BIN\n" and Path(res.get("binary") or "").resolve() == env_bin.resolve(), res)
        finally:
            envsrv.stop()

    # 12) 找不到 vela：VELA_BIN 指向不存在的文件
    bad = ServerProc(env_extra={"VELA_BIN": str(HERE / "__no_such_vela__")})
    try:
        status, _, body = bad.request("/info")
        info = json.loads(body.decode("utf-8"))
        check("missing vela: /info vela null + error", info.get("vela") is None and "VELA_BIN" in (info.get("vela_error") or ""), info)
        status, res = post_code(bad, "print(1)\n")
        check("missing vela: /run ok false with clear error", status == 200 and res.get("ok") is False and res.get("error_code") == "no_vela" and "VELA_BIN" in (res.get("error") or "") and res.get("exit_code") is None, res)
    finally:
        bad.stop()

    # 13) 直接测 VelaLocator：默认只找仓库 build/vela(.exe)，不看 PATH；找不到时给明确提示
    import importlib.util
    spec = importlib.util.spec_from_file_location("vela_editor_server_under_test", str(SERVER))
    srvmod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(srvmod)
    saved_env = os.environ.pop("VELA_BIN", None)
    saved_build = srvmod.VELA_BUILD_BIN
    saved_path = os.environ.get("PATH", "")
    fake_dir = HERE / "__fake_path_dir__"
    try:
        fake_dir.mkdir(exist_ok=True)
        fake_name = "vela.exe" if os.name == "nt" else "vela"
        fake_bin = fake_dir / fake_name
        fake_bin.write_text("not a real binary", encoding="utf-8")
        if os.name != "nt":
            os.chmod(fake_bin, 0o755)
        os.environ["PATH"] = str(fake_dir) + os.pathsep + saved_path
        srvmod.VELA_BUILD_BIN = HERE / "__missing_build__" / fake_name
        got = srvmod.VelaLocator().locate()
        want_msg = "未找到 build/" + fake_name + "，请先在仓库根运行 make"
        check("locator: missing build -> clear make hint", got[0] is None and got[1] == want_msg and got[2] == "missing", got)
        check("locator: PATH is not consulted", "PATH" not in (got[2] or "") and not (got[0] or "").startswith(str(fake_dir)), got)
        srvmod.VELA_BUILD_BIN = saved_build
        ok = srvmod.VelaLocator().locate()
        check("locator: repo build resolved relative to server.py", ok[0] is not None and Path(ok[0]).resolve() == saved_build.resolve() and ok[2] == "build", ok)
        os.environ["VELA_BIN"] = str(fake_bin)
        vb = srvmod.VelaLocator().locate()
        check("locator: VELA_BIN beats build", vb[0] is not None and Path(vb[0]).resolve() == fake_bin.resolve() and vb[2] == "VELA_BIN", vb)
        os.environ.pop("VELA_BIN", None)
        ex = srvmod.VelaLocator(str(saved_build)).locate()
        check("locator: --vela beats everything", ex[0] is not None and Path(ex[0]).resolve() == saved_build.resolve() and ex[2] == "--vela", ex)
    finally:
        srvmod.VELA_BUILD_BIN = saved_build
        os.environ["PATH"] = saved_path
        if saved_env is not None:
            os.environ["VELA_BIN"] = saved_env
        else:
            os.environ.pop("VELA_BIN", None)
        try:
            fake_bin.unlink()
            fake_dir.rmdir()
        except OSError:
            pass

    # 14) Windows 双击启动脚本
    bat = HERE / "start.bat"
    if bat.is_file():
        txt = bat.read_text(encoding="utf-8", errors="replace")
        check("start.bat: exists, runs server.py with --open, falls back py/python", "server.py" in txt.lower() and "--open" in txt and "%~dp0" in txt and ("py" in txt.lower() and "python" in txt.lower()), txt[:200])
    else:
        check("start.bat: exists", False, "editor/start.bat missing")

    print(f"server checks passed: {PASS} failed: {FAIL}")
    for f in FAILURES:
        print("FAIL:", f)
    return 1 if FAIL else 0


if __name__ == "__main__":
    sys.exit(main())
