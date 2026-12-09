#!/usr/bin/env python3
"""
Build standalone PyInstaller GUI executable (no Python/tkinter install required by end users).

Usage:
  py scripts/build_gui_release.py
  python3 scripts/build_gui_release.py
"""

import os
import shutil
import subprocess
import sys
from pathlib import Path


def main() -> int:
    root = Path(__file__).resolve().parent.parent
    scripts_dir = root / "scripts"
    dist_dir = root / "dist"
    build_dir = root / "build" / "pyinstaller"

    check = subprocess.run(
        [sys.executable, "-m", "PyInstaller", "--version"],
        capture_output=True,
        text=True,
    )
    if check.returncode != 0:
        print(
            "[ERROR] PyInstaller is not installed for this Python interpreter.\n"
            f"Install it first:\n  {sys.executable} -m pip install pyinstaller",
            file=sys.stderr,
        )
        return 1

    name = "jar2pocketgo-gui"
    cmd = [
        sys.executable,
        "-m",
        "PyInstaller",
        "--noconfirm",
        "--clean",
        "--onefile",
        "--windowed",
        "--name",
        name,
        "--paths",
        str(scripts_dir),
        "--hidden-import",
        "setup_sdk",
        "--hidden-import",
        "sdk_symlinks",
        "--hidden-import",
        "build_game",
        "--distpath",
        str(dist_dir),
        "--workpath",
        str(build_dir),
        "--specpath",
        str(build_dir),
        str(scripts_dir / "jar2pocketgo_gui.py"),
    ]
    print(f"[build_gui_release] Running PyInstaller ({check.stdout.strip()})...", flush=True)
    res = subprocess.run(cmd, cwd=str(root))
    if res.returncode != 0:
        return res.returncode

    ext = ".exe" if os.name == "nt" else ""
    out_bin = dist_dir / f"{name}{ext}"
    if not out_bin.is_file():
        print(f"[ERROR] Expected output binary not found: {out_bin}", file=sys.stderr)
        return 1

    plat_tag = "windows-x64.exe" if os.name == "nt" else "linux-x64"
    tagged_out = dist_dir / f"{name}-{plat_tag}"
    shutil.copy2(out_bin, tagged_out)
    print(f"[OK] Built standalone GUI: {out_bin} ({out_bin.stat().st_size / 1048576:.1f} MB)")
    print(f"[OK] Release asset copy: {tagged_out}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
