#!/usr/bin/env python3
"""Generate docs/stdlib/*.md and *.zh.md from formal comments in lib/std.

The formal comment block above every exported definition looks like:

    # 判断 Result 是否为 Ok。
    # ====================
    # 'T -- Result 中 Ok 携带的值的类型。
    # r: Result('T) -- 要判断的结果。
    # return: Bool -- r 为 Ok 时为 true，否则为 false。
    is_ok(r: Result('T)) -> Bool = ...

The C++ `vela doc --json` parser exposes these fields (`summary`,
`type_params`, `params[].doc`, `returns_doc`, `overloads`); this script is
the single source-to-Markdown renderer for the standard library reference.
Run from anywhere:

    python tools/gen_stdlib_docs.py
"""
import io
import json
import os
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
VELA = os.path.join(ROOT, "build", "vela.exe")
if not os.path.exists(VELA):
    VELA = os.path.join(ROOT, "build2", "vela.exe")
OUT = os.path.join(ROOT, "docs", "stdlib")

# Same order as docs/stdlib/README*.md.
ORDER = [
    "core", "string", "iter", "set", "math", "random", "fs", "path",
    "io", "json", "csv", "time", "date", "os", "hash", "crypto", "net",
    "url", "regex", "encoding", "memory", "serialize", "stats", "cli",
    "log", "process", "test", "bench",
]


def run_doc():
    p = subprocess.run([VELA, "doc", "--json", "lib/std"], cwd=ROOT,
                       capture_output=True, text=True, encoding="utf-8")
    if p.returncode != 0:
        sys.stderr.write(p.stderr or p.stdout)
        raise SystemExit(p.returncode)
    data = json.loads(p.stdout)
    if data.get("errors"):
        sys.stderr.write("vela doc errors: %r\n" % data["errors"])
        raise SystemExit(1)
    return data["modules"]


def fmt_sig(name, d):
    parts = []
    for p in d.get("params", []):
        s = p["name"]
        if p.get("type"):
            s += ": " + p["type"]
        if p.get("default"):
            s += " = ..."
        parts.append(s)
    if d.get("vararg"):
        parts.append("*" + d["vararg"])
    if d.get("kwarg"):
        parts.append("..." + d["kwarg"])
    sig = name + "(" + ", ".join(parts) + ")"
    if d.get("returns"):
        sig += " -> " + d["returns"]
    return sig


def render_body(d, heading_level, title=None):
    out = []
    out.append("#" * heading_level + " " + fmt_sig(title, d))
    summary = (d.get("summary") or "").strip()
    if summary:
        out.append("")
        out.append(summary)
    tps = d.get("type_params") or []
    if tps:
        out.append("")
        out.append("**类型参数**")
        out.append("")
        for tp in tps:
            nm = tp.get("name", "")
            desc = (tp.get("doc") or "").strip()
            out.append("- `'%s`：%s" % (nm, desc))
    ps = [p for p in d.get("params", []) if p.get("doc")]
    if ps:
        out.append("")
        out.append("**参数**")
        out.append("")
        for p in d.get("params", []):
            desc = (p.get("doc") or "").strip()
            if not desc:
                continue
            ty = p.get("type") or ""
            out.append("- `%s`%s：%s" % (p["name"], (" `" + ty + "`") if ty else "", desc))
    ret = (d.get("returns") or "").strip()
    rdoc = (d.get("returns_doc") or "").strip()
    if rdoc or ret:
        out.append("")
        out.append("**返回值**")
        out.append("")
        out.append(("`%s`：" % ret if ret else "") + rdoc)
    out.append("")
    return out


def render_type(name, d):
    tps = d.get("type_params") or []
    # Type signature uses the type-parameter names from its formal docs or
    # from the first line's metadata (vela doc supplies type_params docs).
    params = []
    for tp in tps:
        nm = tp.get("name", "")
        if nm:
            params.append("'" + nm)
    sig = name + ("(" + ", ".join(params) + ")" if params else "")
    out = ["### " + sig]
    summary = (d.get("summary") or "").strip()
    if summary:
        out += ["", summary]
    if tps:
        out += ["", "**类型参数**", ""]
        for tp in tps:
            out.append("- `'%s`：%s" % (tp.get("name", ""), (tp.get("doc") or "").strip()))
    out.append("")
    return out


def render_module(mod):
    name = mod.get("module", "")
    out = ["## " + name, ""]
    out += ["<!-- 由 tools/gen_stdlib_docs.py 从 lib/std/%s.vela 的形式化注释自动生成，请勿手改。 -->" % name, ""]
    seen = set()
    exports = []
    for e in mod.get("exports", []):
        n = e.get("name")
        if n in seen:
            continue
        seen.add(n)
        exports.append(e)
    types = [e for e in exports if e.get("kind") == "type"]
    funcs = [e for e in exports if e.get("kind") == "fn"]
    values = [e for e in exports if e.get("kind") == "value" and e.get("line")]
    if types:
        out += ["## 类型", ""]
        for e in types:
            out += render_type(e["name"], e)
    if funcs:
        out += ["## 函数", ""]
        for e in funcs:
            ov = e.get("overloads") or []
            if len(ov) > 1:
                out += ["### " + e["name"], ""]
                for d in ov:
                    out += render_body(d, 4, e["name"])
            else:
                out += render_body(e.get("overloads", [e])[0] if ov else e, 3, e["name"])
    if values:
        out += ["## 值", ""]
        for e in values:
            out += ["### " + e["name"], ""]
            s = (e.get("summary") or "").strip()
            if s:
                out += [s, ""]
    text = "\n".join(out).rstrip() + "\n"
    return text


def main():
    mods = {m.get("module"): m for m in run_doc()}
    os.makedirs(OUT, exist_ok=True)
    written = []
    names = [n for n in ORDER if n in mods] + [n for n in sorted(mods) if n not in ORDER]
    for name in names:
        text = render_module(mods[name])
        for fn in (name + ".md", name + ".zh.md"):
            path = os.path.join(OUT, fn)
            io.open(path, "w", encoding="utf-8", newline="\n").write(text)
            written.append(fn)
    print("generated %d files from %d modules" % (len(written), len(mods)))


if __name__ == "__main__":
    main()
