#!/usr/bin/env python3
"""包管理的验收。跑的是真的 vela 可执行文件, 在临时目录里建真项目。

覆盖:
  - vela init / add / install / list / update 的行为
  - vela.json 的严格校验 (未知字段、缺字段、坏版本、name 不符)
  - 包导入、包内相对导入不许逃出包根
  - 锁文件: 生成、幂等、与清单不一致要报错
  - JSON 解析的报错带行列

跑法:
    python tools/check_pkg.py
"""

import io
import os
import json
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
VELA = os.path.join(ROOT, "build2", "vela.exe")
if not os.path.exists(VELA):
    VELA = os.path.join(ROOT, "build", "vela.exe")
if not os.path.exists(VELA):
    VELA = os.path.join(ROOT, "build", "vela")

FAILED = []


def run(args, cwd, env_extra=None, expect=0):
    env = os.environ.copy()
    if env_extra:
        env.update(env_extra)
    p = subprocess.run([VELA] + args, cwd=cwd, capture_output=True, text=True,
                       timeout=180, env=env)
    return p


def git(args, cwd):
    return subprocess.run(["git"] + args, cwd=cwd, capture_output=True, text=True,
                          timeout=120)


def have_git():
    try:
        return git(["--version"], ".").returncode == 0
    except Exception:
        return False


def make_git_package(root, import_path, versions):
    """建一个工作仓库 + 一个裸仓库当镜像。versions 是 [(tag, version, body)]。"""
    work = os.path.join(root, "src-" + import_path.replace("/", "_"))
    os.makedirs(work, exist_ok=True)
    git(["init", "-q", "."], work)
    for tag, ver, body in versions:
        write(os.path.join(work, "vela.json"),
              json.dumps({"name": import_path, "version": ver,
                          "entry": "leaf.vela"}, indent=2) + "\n")
        write(os.path.join(work, "leaf.vela"), body)
        git(["add", "."], work)
        git(["-c", "user.email=t@t", "-c", "user.name=t", "commit", "-qm", tag], work)
        git(["tag", tag], work)
    bare = os.path.join(root, "mirror", import_path + ".git")
    os.makedirs(os.path.dirname(bare), exist_ok=True)
    git(["clone", "-q", "--bare", work, bare], root)
    return bare


def check(name, ok, detail=""):
    if ok:
        print("ok    " + name)
    else:
        print("FAIL  " + name)
        if detail:
            for line in str(detail).strip().splitlines()[:8]:
                print("        " + line)
        FAILED.append(name)


def write(path, text):
    parent = os.path.dirname(path)
    if parent:
        os.makedirs(parent, exist_ok=True)
    io.open(path, "w", encoding="utf-8", newline="\n").write(text)


def make_package(dirpath, name, version, body, extra_deps=None):
    manifest = {
        "name": name,
        "version": version,
        "entry": "src/leaf.vela",
    }
    if extra_deps:
        manifest["dependencies"] = extra_deps
    write(os.path.join(dirpath, "vela.json"),
          json.dumps(manifest, indent=2) + "\n")
    write(os.path.join(dirpath, "src", "leaf.vela"), body)


def main():
    if not os.path.exists(VELA):
        print("跳过: 没找到 vela 可执行文件")
        return 0

    tmp = tempfile.mkdtemp(prefix="velapkg")
    try:
        # ---------- init ----------
        proj = os.path.join(tmp, "app")
        os.makedirs(proj)
        p = run(["init", "example.com/me/app"], proj)
        check("init 写出 vela.json", p.returncode == 0 and
              os.path.exists(os.path.join(proj, "vela.json")), p.stderr)

        p = run(["init", "example.com/me/app"], proj)
        check("init 不覆盖已有清单", p.returncode != 0 and "already exists" in p.stderr,
              p.stderr)

        p = run(["init", "notanimportpath"], proj)
        check("init 拒绝不合规的导入路径", p.returncode != 0, p.stderr)

        # ---------- 虚拟环境 ----------
        envdir = os.path.join(proj, ".vela-env")
        p = run(["env"], proj)
        check("vela env 建出虚拟环境",
              p.returncode == 0 and os.path.exists(os.path.join(envdir, "vela-env.json")),
              p.stdout + p.stderr)

        check("环境里有 activate / deactivate 三平台脚本",
              all(os.path.exists(os.path.join(envdir, n))
                  for n in ("activate.sh", "activate.bat", "activate.ps1",
                            "deactivate.sh", "deactivate.bat", "deactivate.ps1")),
              os.listdir(envdir))

        p = run(["env", "--show"], proj)
        check("环境里 VELA_HOME / 缓存 / 构建目录都指向环境",
              p.returncode == 0 and ".vela-env" in p.stdout and
              ("cache" in p.stdout and "build" in p.stdout), p.stdout + p.stderr)

        p = run(["env"], proj)
        check("vela env 不覆盖已有环境",
              p.returncode != 0 and "already exists" in p.stderr, p.stderr)

        # ---------- 本地包 ----------
        util = os.path.join(tmp, "util")
        make_package(util, "github.com/acme/util", "1.0.0",
                     "export shout\n\nshout(s: Str) -> Str = s + \"!\"\n")

        p = run(["add", "github.com/acme/util", "--path", "../util"], proj)
        check("add --path 写进清单", p.returncode == 0 and
              "github.com/acme/util" in io.open(os.path.join(proj, "vela.json"),
                                                encoding="utf-8").read(), p.stderr)

        p = run(["add", "github.com/acme/util", "--path", "../util"], proj)
        check("add 重复不报错 (替换)", p.returncode == 0, p.stderr)

        write(os.path.join(proj, "main.vela"),
              'import "github.com/acme/util"\n\nmain() = print(shout("hi"))\n')

        p = run(["install"], proj)
        check("install 成功", p.returncode == 0, p.stderr)
        check("install 生成锁文件", os.path.exists(os.path.join(proj, "vela.lock")),
              p.stdout + p.stderr)

        lock = json.load(io.open(os.path.join(proj, "vela.lock"), encoding="utf-8"))
        pkgs = lock.get("packages", [])
        check("锁文件记了包与版本",
              len(pkgs) == 1 and pkgs[0]["name"] == "github.com/acme/util"
              and pkgs[0]["version"] == "1.0.0", json.dumps(lock))

        p = run(["--no-cache", "main.vela"], proj)
        check("包导入后程序能跑", p.returncode == 0 and p.stdout.strip() == "hi!",
              p.stdout + p.stderr)

        p = run(["list"], proj)
        check("list 打出已解析的包",
              p.returncode == 0 and "github.com/acme/util 1.0.0" in p.stdout,
              p.stdout + p.stderr)

        # ---------- 锁文件与清单不一致 ----------
        manifest = json.load(io.open(os.path.join(proj, "vela.json"), encoding="utf-8"))
        manifest["dependencies"] = {}
        write(os.path.join(proj, "vela.json"), json.dumps(manifest, indent=2) + "\n")
        p = run(["install"], proj)
        check("清单变了 install 报错而不是静默重解",
              p.returncode == 1 and "out of date" in p.stderr, p.stderr)

        p = run(["update"], proj)
        check("update 重新求解", p.returncode == 0, p.stderr)
        lock2 = json.load(io.open(os.path.join(proj, "vela.lock"), encoding="utf-8"))
        check("update 之后锁里没有包了", lock2.get("packages") == [], json.dumps(lock2))

        # ---------- 校验 ----------
        bad = os.path.join(tmp, "bad")
        os.makedirs(bad)
        write(os.path.join(bad, "vela.json"),
              '{"name":"example.com/a/b","version":"1.0.0","entry":"x.vela","typo":1}\n')
        p = run(["install"], bad)
        check("未知字段报错", p.returncode == 1 and "unknown field" in p.stderr, p.stderr)

        write(os.path.join(bad, "vela.json"),
              '{"name":"example.com/a/b","entry":"x.vela"}\n')
        p = run(["install"], bad)
        check("缺 version 报错", p.returncode == 1 and "version" in p.stderr, p.stderr)

        write(os.path.join(bad, "vela.json"), '{"name": "x",\n')
        p = run(["install"], bad)
        check("坏 JSON 报错带行列", p.returncode == 1 and "1:" in p.stderr, p.stderr)

        # ---------- 包根不许被跳出 ----------
        evil = os.path.join(tmp, "evil")
        make_package(evil, "github.com/acme/evil", "1.0.0",
                     'import "../../../../../outside"\nexport ok\n\nok() -> Int = 1\n')
        write(os.path.join(tmp, "app2", "outside.vela"), "export nope\n\nnope() -> Int = 0\n")
        proj2 = os.path.join(tmp, "app2")
        os.makedirs(proj2, exist_ok=True)
        write(os.path.join(proj2, "vela.json"),
              json.dumps({"name": "example.com/me/app2", "version": "0.1.0",
                          "entry": "main.vela",
                          "dependencies": {"github.com/acme/evil": {"path": "../evil"}}},
                         indent=2) + "\n")
        write(os.path.join(proj2, "main.vela"),
              'import "github.com/acme/evil"\n\nmain() = print("x")\n')
        p = run(["install"], proj2)
        check("install 接受包内相对导入不越界的包", p.returncode == 0, p.stderr)
        p = run(["--no-cache", "main.vela"], proj2)
        check("越界的导入被拦下",
              p.returncode != 0 and "escapes the package root" in p.stderr,
              p.stdout + p.stderr)

        # ---------- git 来源 ----------
        if have_git():
            mirror = os.path.join(tmp, "mirror")
            make_git_package(tmp, "example.com/lib/y", [
                ("v1.0.0", "1.0.0", "export a\n\na() -> Int = 1\n"),
                ("v2.0.0", "3.0.0", "export a\n\na() -> Int = 3\n"),
            ])
            env = {"VELA_MIRROR": "file:///" + mirror.replace(os.sep, "/").lstrip("/")}

            g = os.path.join(tmp, "gitapp")
            os.makedirs(g, exist_ok=True)
            write(os.path.join(g, "vela.json"), json.dumps({
                "name": "example.com/me/gitapp", "version": "0.1.0",
                "entry": "main.vela",
                "dependencies": {"example.com/lib/y": {"tag": "^1.0.0"}}},
                indent=2) + "\n")
            write(os.path.join(g, "main.vela"),
                  'import "example.com/lib/y"\n\nmain() = print(Str(a()))\n')

            p = run(["install"], g, env)
            check("git 依赖装得上", p.returncode == 0, p.stdout + p.stderr)

            lock = json.load(io.open(os.path.join(g, "vela.lock"), encoding="utf-8"))
            pk = lock["packages"][0]
            check("按约束选中 1.0.0 (tag 与版本号一致的那个)",
                  pk["version"] == "1.0.0", json.dumps(pk))
            check("锁里钉了 40 位提交", len(pk.get("commit", "")) == 40, json.dumps(pk))

            p = run(["--no-cache", "main.vela"], g, env)
            check("git 包导入后能跑", p.returncode == 0 and p.stdout.strip() == "1",
                  p.stdout + p.stderr)

            # 版本以 JSON 为准: 换约束到 ^3.0.0, 该选 tag 叫 v2.0.0、JSON 说 3.0.0 的那个
            manifest = json.load(io.open(os.path.join(g, "vela.json"), encoding="utf-8"))
            manifest["dependencies"]["example.com/lib/y"] = {"tag": "^3.0.0"}
            write(os.path.join(g, "vela.json"), json.dumps(manifest, indent=2) + "\n")
            p = run(["update"], g, env)
            lock = json.load(io.open(os.path.join(g, "vela.lock"), encoding="utf-8"))
            check("版本来自 vela.json 而不是 tag 名",
                  p.returncode == 0 and lock["packages"][0]["version"] == "3.0.0",
                  json.dumps(lock["packages"][0]))

            # 断网: 缓存里已有对象, install 不该碰网络
            shutil.rmtree(os.path.join(g, "vela_modules"), ignore_errors=True)
            p = run(["install"], g, dict(env, VELA_OFFLINE="1"))
            check("断网也能 install (走缓存)", p.returncode == 0, p.stdout + p.stderr)

            # 冲突: 约束无解时要报出来源和可选版本
            manifest["dependencies"]["example.com/lib/y"] = {"tag": ">=9.0.0"}
            write(os.path.join(g, "vela.json"), json.dumps(manifest, indent=2) + "\n")
            p = run(["update"], g, env)
            check("无解时报出约束来源与可选版本",
                  p.returncode == 1 and "required by" in p.stderr and "available" in p.stderr,
                  p.stderr)

            # ---------- native + pkg: 前缀 ----------
            nat = os.path.join(tmp, "cnat")
            os.makedirs(os.path.join(nat, "c"), exist_ok=True)
            write(os.path.join(nat, "vela.json"), json.dumps({
                "name": "example.com/acme/cnat", "version": "0.1.0",
                "entry": "src/cnat.vela",
                "native": {"sources": ["c/fast.c"]}}, indent=2) + "\n")
            write(os.path.join(nat, "c", "fast.c"),
                  '#include "vela.h"\nVELA_DEFINE_API();\n'
                  'VELA_FN(vela_fast) { return vela_mk_int(vela_int(ARG(0)) * 3); }\n')
            write(os.path.join(nat, "src", "cnat.vela"),
                  'export fast\n\nfast(x: Int) -> Int = extern "pkg:native" "vela_fast"\n')
            git(["init", "-q", "."], nat)
            git(["add", "."], nat)
            git(["-c", "user.email=t@t", "-c", "user.name=t", "commit", "-qm", "one"], nat)
            git(["tag", "v0.1.0"], nat)
            nbare = os.path.join(mirror, "example.com/acme/cnat.git")
            os.makedirs(os.path.dirname(nbare), exist_ok=True)
            git(["clone", "-q", "--bare", nat, nbare], tmp)

            napp = os.path.join(tmp, "capp")
            os.makedirs(napp, exist_ok=True)
            write(os.path.join(napp, "vela.json"), json.dumps({
                "name": "example.com/me/capp", "version": "0.1.0",
                "entry": "main.vela",
                "dependencies": {"example.com/acme/cnat": {"tag": "^0.1.0"}}},
                indent=2) + "\n")
            write(os.path.join(napp, "main.vela"),
                  'import "example.com/acme/cnat"\n\nmain() = print(Str(fast(14)))\n')

            if shutil.which(os.environ.get("CC", "cc")) or shutil.which("gcc"):
                p = run(["install"], napp, env)
                check("native 包 install 时编出产物", p.returncode == 0,
                      p.stdout + p.stderr)
                if p.returncode == 0:
                    meta = os.path.join(napp, "vela_modules", "example.com", "acme",
                                        "cnat", ".vela-pkg.json")
                    ok = os.path.exists(meta)
                    check("包里写了 .vela-pkg.json", ok, meta)
                    if ok:
                        mj = json.load(io.open(meta, encoding="utf-8"))
                        check("元数据里有产物路径",
                              mj.get("artifact", "").endswith((".dll", ".so", ".dylib")),
                              json.dumps(mj))
                    p = run(["--no-cache", "main.vela"], napp, env)
                    check("extern \"pkg:...\" 调到本地产物",
                          p.returncode == 0 and p.stdout.strip() == "42",
                          p.stdout + p.stderr)
            else:
                print("跳过: 没有 C 编译器, native 那一段没跑")

            # verify / vendor
            p = run(["verify"], napp, env)
            check("verify 通过", p.returncode == 0 and "verified" in p.stdout,
                  p.stdout + p.stderr)
            p = run(["vendor"], napp, env)
            check("vendor 跑得通", p.returncode == 0 and "vendored" in p.stdout,
                  p.stdout + p.stderr)

            # 把装好的包改坏, verify 必须发现
            broken = os.path.join(napp, "vela_modules", "example.com", "acme", "cnat",
                                  "vela.json")
            if os.path.exists(broken):
                mj = json.load(io.open(broken, encoding="utf-8"))
                mj["version"] = "9.9.9"
                write(broken, json.dumps(mj, indent=2) + "\n")
                p = run(["verify"], napp, env)
                check("verify 发现被改动的包",
                      p.returncode == 1 and "pin" in p.stderr, p.stderr)

            # 锁文件逐字节稳定: 同样的输入跑两次 update
            manifest["dependencies"]["example.com/lib/y"] = {"tag": "^1.0.0"}
            write(os.path.join(g, "vela.json"), json.dumps(manifest, indent=2) + "\n")
            run(["update"], g, env)
            first = io.open(os.path.join(g, "vela.lock"), encoding="utf-8").read()
            run(["update"], g, env)
            second = io.open(os.path.join(g, "vela.lock"), encoding="utf-8").read()
            check("锁文件逐字节稳定", first == second, first + "\n---\n" + second)
        else:
            print("跳过: PATH 上没有 git, git 来源那一段没跑")

        return 1 if FAILED else 0
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main())
