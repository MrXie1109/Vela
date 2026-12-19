#!/usr/bin/env python3
"""Build a relocatable Vela release archive for the current platform."""

import argparse
import os
import platform
import shutil
import stat
import sys
import tarfile
import zipfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def platform_info():
    if sys.platform.startswith("win"):
        return "windows-x64", ["build/vela.exe", "build/libvela.dll"], "zip"
    if sys.platform == "darwin":
        mach = platform.machine().lower()
        arch = "arm64" if mach in ("arm64", "aarch64") else "x86_64"
        return f"macos-{arch}", ["build/vela", "build/libvela.dylib"], "tar.gz"
    return "linux-x64", ["build/vela", "build/libvela.so"], "tar.gz"


def add_to_zip(zf, src, arcname):
    if os.path.isdir(src):
        for root, dirs, files in os.walk(src):
            dirs.sort()
            files.sort()
            for d in dirs:
                p = os.path.join(root, d)
                rel = os.path.join(arcname, os.path.relpath(p, src)).replace(os.sep, "/")
                info = zipfile.ZipInfo(rel + "/")
                info.external_attr = 0o40755 << 16 | 0x10
                zf.writestr(info, b"")
            for f in files:
                p = os.path.join(root, f)
                rel = os.path.join(arcname, os.path.relpath(p, src)).replace(os.sep, "/")
                add_to_zip(zf, p, rel)
        return
    info = zipfile.ZipInfo.from_file(src, arcname)
    info.external_attr = (stat.S_IMODE(os.stat(src).st_mode) & 0xFFFF) << 16
    with open(src, "rb") as fh:
        zf.writestr(info, fh.read())


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--version", default=os.environ.get("GITHUB_REF_NAME", "dev"))
    ap.add_argument("--output-dir", default=os.path.join(ROOT, "dist"))
    args = ap.parse_args()

    platform, binaries, kind = platform_info()
    version = args.version[1:] if args.version.startswith("v") else args.version
    stage = os.path.join(args.output_dir, "stage")
    if os.path.isdir(stage):
        shutil.rmtree(stage)
    pkg = os.path.join(stage, "vela")
    os.makedirs(pkg)

    for rel in binaries:
        src = os.path.join(ROOT, rel)
        if not os.path.exists(src):
            raise SystemExit("missing build artifact: " + rel)
        shutil.copy2(src, os.path.join(pkg, os.path.basename(rel)))

    for rel in ("lib", "include"):
        src = os.path.join(ROOT, rel)
        if os.path.isdir(src):
            shutil.copytree(
                src,
                os.path.join(pkg, rel),
                ignore=shutil.ignore_patterns("__pycache__", "*.pyc"),
            )

    for rel in ("README.md", "README.zh.md", "CHANGELOG.md", "LICENSE"):
        src = os.path.join(ROOT, rel)
        if os.path.isfile(src):
            shutil.copy2(src, os.path.join(pkg, rel))

    os.makedirs(args.output_dir, exist_ok=True)
    archive = os.path.join(args.output_dir, f"vela-{version}-{platform}.{kind}")
    if kind == "zip":
        with zipfile.ZipFile(archive, "w", zipfile.ZIP_DEFLATED) as zf:
            add_to_zip(zf, pkg, "vela")
    else:
        with tarfile.open(archive, "w:gz") as tf:
            tf.add(pkg, arcname="vela")
    print("packaged:", archive)
    shutil.rmtree(stage)


if __name__ == "__main__":
    main()
