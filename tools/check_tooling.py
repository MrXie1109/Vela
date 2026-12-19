#!/usr/bin/env python3
"""维护类子命令的验收: `vela why`、`vela outdated`、`vela doctor`、
`vela cache list|prune|verify`。

全部在临时目录里做, 用独立的 VELA_HOME (缓存/构建目录都落在里面), git 包用
本地裸仓库当镜像 (file:// 的 VELA_MIRROR), 不碰网络也不需要注册表。
编译缓存跟着可执行文件走 (build/cache), 只有"源文件已经删掉的条目 / 损坏条目"
会被 prune/verify 碰到。

用法: python tools/check_tooling.py
退出码: 0 全过, 1 有问题。
"""
import io
import json
import os
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def find_vela():
    for sub in ("build", "build2"):
        for exe in ("vela.exe", "vela"):
            p = os.path.join(ROOT, sub, exe)
            if os.path.exists(p):
                return p
    return os.path.join(ROOT, "build", "vela.exe")


VELA = find_vela()
FAILS = []
TOTAL = [0]


def check(name, ok, detail=""):
    TOTAL[0] += 1
    if ok:
        print("ok   " + name)
    else:
        print("FAIL " + name + (("  -- " + detail) if detail else ""))
        FAILS.append(name)


def run(args, cwd, env_extra=None):
    env = os.environ.copy()
    if env_extra:
        env.update(env_extra)
    return subprocess.run([VELA] + args, capture_output=True, text=True, timeout=180,
                          cwd=cwd, env=env)


def git(args, cwd):
    return subprocess.run(["git"] + args, cwd=cwd, capture_output=True, text=True,
                          timeout=120)


def have_git():
    try:
        return git(["--version"], ".").returncode == 0
    except Exception:
        return False


def write(path, text):
    parent = os.path.dirname(path)
    if parent:
        os.makedirs(parent, exist_ok=True)
    io.open(path, "w", encoding="utf-8", newline="\n").write(text)


def make_git_package(root, import_path, versions, deps=None):
    """工作仓库 + 裸仓库镜像。versions: [(tag, version, body)]; deps: 可选依赖表。"""
    work = os.path.join(root, "src-" + import_path.replace("/", "_"))
    os.makedirs(work, exist_ok=True)
    git(["init", "-q", "."], work)
    for tag, ver, body in versions:
        man = {"name": import_path, "version": ver, "entry": "leaf.vela"}
        if deps:
            man["dependencies"] = deps
        write(os.path.join(work, "vela.json"), json.dumps(man, indent=2) + "\n")
        write(os.path.join(work, "leaf.vela"), body)
        git(["add", "."], work)
        git(["-c", "user.email=t@t", "-c", "user.name=t", "commit", "-qm", tag], work)
        git(["tag", tag], work)
    bare = os.path.join(root, "mirror", import_path + ".git")
    os.makedirs(os.path.dirname(bare), exist_ok=True)
    git(["clone", "-q", "--bare", work, bare], root)
    return bare


def main():
    if not os.path.exists(VELA):
        print("跳过: 没找到 vela 可执行文件")
        return 0

    tmp = tempfile.mkdtemp(prefix="velatool-")
    try:
        home = os.path.join(tmp, "home")
        os.makedirs(home)
        base_env = {"VELA_HOME": home}
        mirror = os.path.join(tmp, "mirror")
        env = dict(base_env, VELA_MIRROR=(mirror.replace(os.sep, "/") if os.name == "nt" else "file://" + mirror.replace(os.sep, "/")))

        # ---------------- doctor: 包外 ----------------
        p = run(["doctor"], tmp, base_env)
        check("doctor 包外: 退出 0, 全是 ok/warn 行",
              p.returncode == 0 and "ok   platform:" in p.stdout and " fail" in p.stdout.splitlines()[-1],
              p.stdout + p.stderr)
        check("doctor 包外: 说明不在包里", "not inside a package" in p.stdout, p.stdout)
        check("doctor 在隔离的 VELA_HOME 下建了目录",
              os.path.isdir(os.path.join(home, "cache")) and os.path.isdir(os.path.join(home, "build")),
              p.stdout)
        check("doctor 不留 probe 文件",
              not any(f.startswith(".vela-doctor-probe") for f in os.listdir(home)), "")
        p = run(["doctor", "--json"], tmp, base_env)
        doc = json.loads(p.stdout)
        names = [c["name"] for c in doc["checks"]]
        check("doctor --json: ok=true, checks 带 name/status/detail",
              p.returncode == 0 and doc["ok"] is True and "platform" in names and "package" in names and
              all(set(("name", "status", "detail")) <= set(c) for c in doc["checks"]), p.stdout[:300])
        p = run(["doctor", "--bogus"], tmp, base_env)
        check("doctor 未知选项: 退出 2", p.returncode == 2 and "usage:" in p.stderr, p.stderr)

        # ---------------- cache 空环境 ----------------
        p = run(["cache", "list", "--json"], tmp, base_env)
        doc = json.loads(p.stdout)
        check("cache list --json 空环境: 三项都是 0",
              p.returncode == 0 and doc["git_cache"]["packages"] == 0 and
              doc["native_build"]["entries"] == 0 and "compile_cache" in doc and
              doc["compile_cache"]["path"], p.stdout)
        compile_dir = doc["compile_cache"]["path"]
        p = run(["cache", "list"], tmp, base_env)
        check("cache list 人读三行", p.returncode == 0 and p.stdout.count("\n") == 3 and
              "git packages" in p.stdout and "native builds" in p.stdout and "compile cache" in p.stdout,
              p.stdout)
        p = run(["cache"], tmp, base_env)
        check("cache 缺子命令: 退出 2", p.returncode == 2 and "usage:" in p.stderr, p.stderr)
        p = run(["cache", "bogus"], tmp, base_env)
        check("cache 未知子命令: 退出 2", p.returncode == 2 and "unknown `cache` subcommand" in p.stderr,
              p.stderr)
        p = run(["cache", "list", "--repair"], tmp, base_env)
        check("cache 不认识的参数组合: 退出 2", p.returncode == 2, p.stderr)

        # 损坏的编译缓存条目: 0 组成的名字不会和真实条目撞
        bogus = os.path.join(compile_dir, "0" * 32 + ".vbc")
        os.makedirs(compile_dir, exist_ok=True)
        io.open(bogus, "wb").write(b"not a vela cache record")
        p = run(["cache", "verify", "--json"], tmp, base_env)
        doc = json.loads(p.stdout)
        bad_paths = [b["path"].replace("\\", "/") for b in doc["broken"]]
        check("cache verify 报出损坏条目, 退出 1",
              p.returncode == 1 and doc["ok"] is False and
              any(x.endswith("0" * 32 + ".vbc") for x in bad_paths), p.stdout[:400])
        p = run(["cache", "verify", "--repair", "--json"], tmp, base_env)
        doc = json.loads(p.stdout)
        check("cache verify --repair 删掉损坏条目并退出 0",
              p.returncode == 0 and doc["ok"] is True and doc["repaired"] >= 1 and
              not os.path.exists(bogus), p.stdout[:400])
        p = run(["cache", "verify"], tmp, base_env)
        check("cache verify 修好后干净", p.returncode == 0 and "ok:" in p.stdout, p.stdout)

        # 死掉的编译缓存条目: 跑一个临时文件生成条目, 删掉源文件后 prune 应当清掉它
        dead_src = os.path.join(tmp, "dead_cache_probe.vela")
        write(dead_src, 'print("cache me")\n')
        p = run([dead_src], tmp, base_env)
        check("(准备) 临时文件跑通, 生成编译缓存条目", p.returncode == 0 and p.stdout.strip() == "cache me",
              p.stderr)
        os.remove(dead_src)
        p = run(["cache", "prune", "--dry-run", "--json"], tmp, base_env)
        doc = json.loads(p.stdout)
        dead_items = [it for it in doc["items"] if it["kind"] == "compile" and it["path"].endswith(".vbc")]
        check("cache prune --dry-run 找出源文件已删的编译缓存条目, 不真删",
              p.returncode == 0 and doc["dry_run"] is True and len(dead_items) >= 1 and
              all(os.path.exists(it["path"]) for it in doc["items"]), p.stdout[:400])
        p = run(["cache", "prune", "--json"], tmp, base_env)
        doc = json.loads(p.stdout)
        check("cache prune 删掉死条目并报告释放字节",
              p.returncode == 0 and doc["dry_run"] is False and doc["pruned"] >= 1 and
              doc["freed_bytes"] >= 0 and
              all(not os.path.exists(it["path"]) for it in doc["items"]), p.stdout[:400])

        # ---------------- 没装 git 就跳过 git 依赖相关部分 ----------------
        if not have_git():
            print("跳过: 没有 git, why/outdated/git 缓存相关用例不跑")
        else:
            # 包图: <root> -> example.com/lib/mid 1.0.0 -> example.com/lib/y ^1.0.0
            #       <root> 也直接依赖 y ^1.0.0
            make_git_package(tmp, "example.com/lib/y", [
                ("v1.0.0", "1.0.0", "export v\n\nv() -> Int = 1\n"),
                ("v1.2.0", "1.2.0", "export v\n\nv() -> Int = 12\n"),
            ])
            make_git_package(tmp, "example.com/lib/mid", [
                ("v1.0.0", "1.0.0", 'import "example.com/lib/y"\n\nexport m\n\nm() -> Int = v()\n'),
            ], deps={"example.com/lib/y": {"tag": "^1.0.0"}})

            app = os.path.join(tmp, "app")
            write(os.path.join(app, "vela.json"), json.dumps({
                "name": "example.com/me/app", "version": "0.1.0", "entry": "main.vela",
                "dependencies": {
                    "example.com/lib/mid": {"tag": "^1.0.0"},
                    "example.com/lib/y": {"tag": "=1.0.0"},
                }}, indent=2) + "\n")
            write(os.path.join(app, "main.vela"), 'import "example.com/lib/mid"\n\nmain() = print(Str(m()))\n')
            p = run(["install"], app, env)
            check("(准备) git 依赖装得上", p.returncode == 0, p.stdout + p.stderr)

            # why: 两条约束 + 来源链
            p = run(["why", "example.com/lib/y"], app, env)
            out = p.stdout + p.stderr
            check("why 退出 0, 首行是包名与选中版本",
                  p.returncode == 0 and p.stdout.splitlines()[0].startswith(
                      "example.com/lib/y 1.0.0"), out)
            check("why 列出两个来源的约束",
                  "=1.0.0  (required by <root>)" in p.stdout and
                  "^1.0.0  (required by example.com/lib/mid)" in p.stdout, out)
            check("why 给出从根出发的来源链",
                  "chain: " in p.stdout and "example.com/lib/mid" in p.stdout and
                  p.stdout.count("chain:") == 1, out)
            p = run(["why", "example.com/lib/mid"], app, env)
            check("why 对直接依赖给 <root> 链",
                  p.returncode == 0 and "chain: <root> -> example.com/lib/mid" in p.stdout, p.stdout)
            p = run(["why", "example.com/lib/nope"], app, env)
            check("why 不在图里的包: 退出 1 + 提示",
                  p.returncode == 1 and "is not in the dependency graph" in p.stderr, p.stderr)
            p = run(["why"], app, env)
            check("why 缺参数: 退出 2", p.returncode == 2, p.stderr)
            p = run(["why", "example.com/lib/y"], tmp, env)
            check("why 在包外: 退出 1 (不在包里)", p.returncode == 1, p.stderr)

            # outdated: 远端有 1.2.0, 锁钉 1.0.0
            p = run(["outdated"], app, env)
            check("outdated 列出可升级的包",
                  p.returncode == 0 and "example.com/lib/y 1.0.0 -> 1.2.0" in p.stdout and
                  "example.com/lib/mid" not in p.stdout, p.stdout + p.stderr)
            p = run(["outdated", "--json"], app, env)
            doc = json.loads(p.stdout)
            outdated = {o["name"]: o for o in doc["outdated"]}
            check("outdated --json: 字段齐全",
                  p.returncode == 0 and doc["checked"] == 2 and
                  outdated["example.com/lib/y"]["current"] == "1.0.0" and
                  outdated["example.com/lib/y"]["latest"] == "1.2.0" and
                  outdated["example.com/lib/y"]["source"].startswith("git+") and
                  "example.com/lib/mid" not in outdated, p.stdout)
            check("outdated 不改锁", json.load(io.open(os.path.join(app, "vela.lock"), encoding="utf-8"))
                  ["packages"][0]["version"] == "1.0.0", "")
            p = run(["outdated", "--bogus"], app, env)
            check("outdated 未知参数: 退出 2", p.returncode == 2, p.stderr)
            # 升级后全部最新
            man = json.load(io.open(os.path.join(app, "vela.json"), encoding="utf-8"))
            man["dependencies"]["example.com/lib/y"] = {"tag": "^1.2.0"}
            write(os.path.join(app, "vela.json"), json.dumps(man, indent=2) + "\n")
            p = run(["update"], app, env)
            check("(准备) update 到 y 1.2.0", p.returncode == 0, p.stdout + p.stderr)
            p = run(["outdated"], app, env)
            check("outdated 全部最新时给出一行说明",
                  p.returncode == 0 and "all up to date (2 git package(s) checked)" in p.stdout, p.stdout)

            # doctor 在包内
            p = run(["doctor"], app, env)
            check("doctor 包内: 包名、锁文件都是 ok",
                  p.returncode == 0 and "ok   package: example.com/me/app 0.1.0" in p.stdout and
                  "ok   lock file:" in p.stdout, p.stdout + p.stderr)
            man["dependencies"]["example.com/lib/extra"] = {"tag": "^1.0.0"}
            write(os.path.join(app, "vela.json"), json.dumps(man, indent=2) + "\n")
            p = run(["doctor"], app, env)
            check("doctor 锁与清单不一致: warn, 退出 0",
                  p.returncode == 0 and "warn lock file:" in p.stdout and
                  "example.com/lib/extra" in p.stdout and "warn" in p.stdout.splitlines()[-1],
                  p.stdout)
            p = run(["doctor", "--strict"], app, env)
            check("doctor --strict: warn 也算不通过, 退出 1",
                  p.returncode == 1, p.stdout + p.stderr)
            p = run(["doctor", "--json", "--strict"], app, env)
            doc = json.loads(p.stdout)
            check("doctor --json --strict: ok=false, 有一条 warn",
                  p.returncode == 1 and doc["ok"] is False and
                  any(c["status"] == "warn" for c in doc["checks"]), p.stdout[:300])
            # 恢复一致
            del man["dependencies"]["example.com/lib/extra"]
            write(os.path.join(app, "vela.json"), json.dumps(man, indent=2) + "\n")

            # cache: install 之后 git 缓存里有条目; 嵌套目录结构 (host/owner/repo.git)
            p = run(["cache", "list", "--json"], app, env)
            doc = json.loads(p.stdout)
            check("cache list 看到 git 缓存条目 (file:// 镜像的 local-* 条目)",
                  doc["git_cache"]["packages"] >= 2 and doc["git_cache"]["bytes"] > 0, p.stdout)
            p = run(["cache", "verify", "--json"], app, env)
            doc = json.loads(p.stdout)
            check("cache verify 对 git 仓库缓存不误报", p.returncode == 0, p.stdout[:400])

            # prune --git: 清掉 git 包缓存; 之后 list 里为 0
            p = run(["cache", "prune", "--git", "--json"], app, env)
            doc = json.loads(p.stdout)
            kinds = [it["kind"] for it in doc["items"]]
            check("cache prune --git 删 git 缓存条目",
                  p.returncode == 0 and "git" in kinds and doc["pruned"] >= 2, p.stdout[:400])
            p = run(["cache", "list", "--json"], app, env)
            doc = json.loads(p.stdout)
            check("prune --git 之后 git 缓存为空", doc["git_cache"]["packages"] == 0, p.stdout)
            # 缓存没了, 断网装不上 (证明确实删的是缓存)
            shutil.rmtree(os.path.join(app, "vela_modules"), ignore_errors=True)
            p = run(["install"], app, dict(env, VELA_OFFLINE="1"))
            check("prune --git 之后断网 install 失败 (缓存确实被删)",
                  p.returncode != 0, p.stdout + p.stderr)
    finally:
        shutil.rmtree(tmp, ignore_errors=True)

    print()
    print("%d checks, %d failed" % (TOTAL[0], len(FAILS)))
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
