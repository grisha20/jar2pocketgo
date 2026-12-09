#!/usr/bin/env python3
"""
Package a self-contained, zero-dependency portable release bundle for jar2pocketgo
(bundled self-contained CLI binary + PyInstaller GUI + Runtime + MidpShims + TeaVM).
End users only unzip and run jar2pocketgo-gui[.exe] — no Python, tkinter, git, or .NET SDK needed.

Usage:
  py scripts/build_portable_release.py
  python3 scripts/build_portable_release.py --tag v0.2.8
"""

import argparse
import os
import platform
import shutil
import subprocess
import sys
import tarfile
import zipfile
from pathlib import Path

SCRIPT_DIR = Path(__file__).resolve().parent
if str(SCRIPT_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPT_DIR))

import setup_sdk  # noqa: E402


def _target_rid_and_tag() -> tuple:
    os_key, arch_key = setup_sdk.host_platform()
    if os_key == "windows":
        rid = "win-arm64" if arch_key == "aarch64" else "win-x64"
        plat_tag = "windows-arm64" if arch_key == "aarch64" else "windows-x64"
    elif os_key == "linux":
        rid = "linux-arm64" if arch_key == "aarch64" else "linux-x64"
        plat_tag = "linux-arm64" if arch_key == "aarch64" else "linux-x64"
    else:
        raise RuntimeError(f"Unsupported portable release OS: {os_key}/{arch_key}")
    return os_key, rid, plat_tag


def _ignore_build_artifacts(_dir: str, names):
    ignored = []
    for n in names:
        if n in ("__pycache__", ".vs", "bin", "obj") or n.endswith((".o", ".a", ".class", ".pdb")):
            ignored.append(n)
    return ignored


def main() -> int:
    parser = argparse.ArgumentParser(description="Build standalone portable jar2pocketgo bundle.")
    parser.add_argument("--tag", default="", help="Optional release tag included in output archive filename.")
    parser.add_argument("--skip-gui", action="store_true", help="Skip running PyInstaller GUI build.")
    parser.add_argument("--skip-cli", action="store_true", help="Skip running dotnet publish self-contained CLI.")
    args = parser.parse_args()

    root = setup_sdk.repo_root()
    os_key, rid, plat_tag = _target_rid_and_tag()
    ext = ".exe" if os_key == "windows" else ""

    dist_dir = root / "dist"
    stage_dir = root / "build" / "portable_stage"
    if stage_dir.exists():
        shutil.rmtree(stage_dir)
    stage_dir.mkdir(parents=True, exist_ok=True)
    bin_dir = stage_dir / "bin"
    bin_dir.mkdir(parents=True, exist_ok=True)

    if not args.skip_cli:
        dotnet_exe, ver, _ = setup_sdk.find_dotnet(root)
        if not dotnet_exe:
            print("[ERROR] .NET 9 SDK is required to publish self-contained CLI.", file=sys.stderr)
            return 1
        print(f"[portable] Publishing self-contained single-file CLI for {rid} (.NET {ver})...", flush=True)
        pub_cmd = [
            dotnet_exe,
            "publish",
            str(root / "src" / "Cli" / "jar2pocketgo.csproj"),
            "-c",
            "Release",
            "-r",
            rid,
            "--self-contained",
            "true",
            "-p:PublishSingleFile=true",
            "-p:PublishTrimmed=false",
            "-p:IncludeNativeLibrariesForSelfExtract=true",
            "-p:DebugType=None",
            "-p:DebugSymbols=false",
            "-o",
            str(bin_dir),
        ]
        res = subprocess.run(pub_cmd, cwd=str(root))
        if res.returncode != 0:
            return res.returncode
        for pdb in bin_dir.glob("*.pdb"):
            pdb.unlink()
        cli_bin = bin_dir / f"jar2pocketgo{ext}"
        if not cli_bin.is_file():
            print(f"[ERROR] Published CLI binary not found: {cli_bin}", file=sys.stderr)
            return 1
        print(f"[portable] CLI binary ready: {cli_bin} ({cli_bin.stat().st_size / 1048576:.1f} MB)", flush=True)

    if not args.skip_gui:
        res_gui = subprocess.run([sys.executable, str(SCRIPT_DIR / "build_gui_release.py")], cwd=str(root))
        if res_gui.returncode != 0:
            return res_gui.returncode
    gui_src = dist_dir / f"jar2pocketgo-gui{ext}"
    if gui_src.is_file():
        gui_dst = stage_dir / f"jar2pocketgo-gui{ext}"
        shutil.copy2(gui_src, gui_dst)
        if os_key != "windows":
            gui_dst.chmod(0o755)
    elif not args.skip_gui:
        print(f"[ERROR] Standalone GUI binary not found: {gui_src}", file=sys.stderr)
        return 1

    # Stage runtime, MIDP shims, toolchains (TeaVM + configs), and docs
    shutil.copytree(root / "src" / "Runtime", stage_dir / "src" / "Runtime", ignore=_ignore_build_artifacts)
    shutil.copytree(root / "src" / "MidpShims", stage_dir / "src" / "MidpShims", ignore=_ignore_build_artifacts)
    shutil.copytree(root / "toolchains", stage_dir / "toolchains", ignore=_ignore_build_artifacts)
    for doc_name in ("README.md", "README.ru.md", "CHANGELOG.md"):
        doc_path = root / doc_name
        if doc_path.is_file():
            shutil.copy2(doc_path, stage_dir / doc_name)

    dist_dir.mkdir(parents=True, exist_ok=True)
    name_prefix = f"jar2pocketgo-{args.tag}-{plat_tag}" if args.tag else f"jar2pocketgo-{plat_tag}"

    if os_key == "windows":
        archive_path = dist_dir / f"{name_prefix}.zip"
        if archive_path.exists():
            archive_path.unlink()
        with zipfile.ZipFile(archive_path, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=6) as zf:
            for p in sorted(stage_dir.rglob("*")):
                if p.is_file():
                    rel = p.relative_to(stage_dir).as_posix()
                    zf.write(p, f"jar2pocketgo/{rel}")
    else:
        archive_path = dist_dir / f"{name_prefix}.tar.gz"
        if archive_path.exists():
            archive_path.unlink()

        def _tar_filter(tarinfo: tarfile.TarInfo) -> tarfile.TarInfo:
            if tarinfo.name == "jar2pocketgo/jar2pocketgo-gui" or tarinfo.name.startswith("jar2pocketgo/bin/"):
                tarinfo.mode = 0o755
            return tarinfo

        with tarfile.open(archive_path, "w:gz") as tf:
            for p in sorted(stage_dir.rglob("*")):
                rel = p.relative_to(stage_dir).as_posix()
                tf.add(p, arcname=f"jar2pocketgo/{rel}", recursive=False, filter=_tar_filter)

    print(f"[OK] Portable release bundle created: {archive_path} ({archive_path.stat().st_size / 1048576:.1f} MB)", flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
