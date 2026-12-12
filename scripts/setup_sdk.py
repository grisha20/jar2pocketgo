#!/usr/bin/env python3
"""
Cross-platform SDK auto-installer and environment detector for jar2pocketgo.
Pure Python 3.8+ standard library (zero external pip dependencies, no Docker needed).

Usage:
  py scripts/setup_sdk.py --check
  py scripts/setup_sdk.py                    # install only missing SDKs into .sdk/
  py scripts/setup_sdk.py --dry-run          # show what would be downloaded
  py scripts/setup_sdk.py --miyoo-libc musl  # optionally use MiyooCFW 2.0 musl toolchain
"""

import argparse
import json
import os
import platform
import re
import shutil
import stat
import subprocess
import sys
import tarfile
import time
import urllib.request
import zipfile
from pathlib import Path
from typing import Dict, List, Optional, Tuple

SCRIPT_DIR = Path(__file__).resolve().parent
if str(SCRIPT_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPT_DIR))

from sdk_symlinks import (  # noqa: E402
    diagnose_miyoo_sysroot,
    fix_windows_symlinks,
    is_elf_file,
    list_7z_symlinks,
    materialize_7z_symlinks,
)

ZIG_VERSION = "0.13.0"
MIYOO_UCLIBC_URL = "https://github.com/NxHope/miyoo_dev/releases/download/v1.3.3/toolchain.7z"
MIYOO_MUSL_URL = (
    "https://github.com/MiyooCFW/toolchain/releases/download/v2.0.0/"
    "miyoo-toolchain-v2.0.0-arm-buildroot-linux-musleabi_sdk-buildroot.tar.gz"
)
SEVENZR_WIN_URL = "https://www.7-zip.org/a/7zr.exe"
DOTNET_INSTALL_PS1 = "https://dot.net/v1/dotnet-install.ps1"
DOTNET_INSTALL_SH = "https://dot.net/v1/dotnet-install.sh"
USER_AGENT = "jar2pocketgo-setup/0.2"


def repo_root() -> Path:
    frozen = bool(getattr(sys, "frozen", False))
    starts = (
        [Path(sys.executable).resolve().parent, Path.cwd().resolve()]
        if frozen
        else [Path(__file__).resolve().parent, Path.cwd().resolve()]
    )
    for base in starts:
        cur = base
        while True:
            if (cur / "toolchains" / "profiles.json").is_file():
                return cur
            sub = cur / "jar2pocketgo"
            if (sub / "toolchains" / "profiles.json").is_file():
                return sub
            if cur.parent == cur:
                break
            cur = cur.parent
    return Path(sys.executable).resolve().parent if frozen else Path(__file__).resolve().parent.parent


def sdk_dir(root: Path) -> Path:
    return root / ".sdk"


def exe_name(base: str) -> str:
    return f"{base}.exe" if os.name == "nt" else base


def host_platform() -> Tuple[str, str]:
    sys_name = platform.system().lower()
    if sys_name.startswith("win"):
        os_key = "windows"
    elif sys_name == "darwin":
        os_key = "macos"
    else:
        os_key = "linux"

    mach = platform.machine().lower()
    if mach in ("x86_64", "amd64", "x64"):
        arch_key = "x86_64"
    elif mach in ("aarch64", "arm64"):
        arch_key = "aarch64"
    else:
        arch_key = mach
    return os_key, arch_key


def zig_download_url(os_key: str, arch_key: str) -> str:
    ext = "zip" if os_key == "windows" else "tar.xz"
    return f"https://ziglang.org/download/{ZIG_VERSION}/zig-{os_key}-{arch_key}-{ZIG_VERSION}.{ext}"


def adoptium_jdk_url(os_key: str, arch_key: str) -> str:
    ad_os = {"windows": "windows", "linux": "linux", "macos": "mac"}.get(os_key, os_key)
    ad_arch = {"x86_64": "x64", "aarch64": "aarch64"}.get(arch_key, arch_key)
    return (
        f"https://api.adoptium.net/v3/binary/latest/21/ga/"
        f"{ad_os}/{ad_arch}/jdk/hotspot/normal/eclipse"
    )


def _no_window_flags() -> int:
    return 0x08000000 if os.name == "nt" else 0


def _check_dotnet_has_sdk9(dotnet_exe: str) -> Optional[str]:
    try:
        res = subprocess.run(
            [dotnet_exe, "--list-sdks"],
            capture_output=True,
            text=True,
            timeout=10,
            creationflags=_no_window_flags(),
        )
        if res.returncode != 0:
            return None
        best = None
        for line in res.stdout.splitlines():
            m = re.match(r"^\s*(\d+)\.(\d+)\.(\S+)", line)
            if m and int(m.group(1)) >= 9:
                best = f"{m.group(1)}.{m.group(2)}.{m.group(3)}"
        return best
    except Exception:
        return None


def find_dotnet(root: Path) -> Tuple[Optional[str], Optional[str], str]:
    exe = exe_name("dotnet")
    candidates = [
        (os.environ.get("JAR2POCKETGO_DOTNET"), "env"),
        (str(sdk_dir(root) / "dotnet" / exe), "local-sdk"),
        (shutil.which("dotnet"), "system"),
    ]
    for cand, src in candidates:
        if not cand or not Path(cand).is_file():
            continue
        ver = _check_dotnet_has_sdk9(cand)
        if ver:
            return str(Path(cand).resolve()), ver, src
    return None, None, "missing"


def find_jdk(root: Path) -> Tuple[Optional[str], str]:
    javac_exe = exe_name("javac")
    java_exe = exe_name("java")
    jar_exe = exe_name("jar")

    def valid_home(p: Path) -> bool:
        b = p / "bin"
        return (b / java_exe).is_file() and (b / javac_exe).is_file() and (b / jar_exe).is_file()

    candidates: List[Tuple[Optional[Path], str]] = []
    for env_key in ("JAR2POCKETGO_JAVA_HOME", "JAVA_HOME"):
        v = os.environ.get(env_key)
        if v:
            candidates.append((Path(v), "env"))

    local_jdk = sdk_dir(root) / "jdk"
    candidates.append((local_jdk, "local-sdk"))
    if local_jdk.is_dir():
        for sub in sorted(local_jdk.iterdir()):
            if sub.is_dir():
                candidates.append((sub, "local-sdk"))
                candidates.append((sub / "Contents" / "Home", "local-sdk"))

    for cand, src in candidates:
        if cand and valid_home(cand):
            return str(cand.resolve()), src

    sys_javac = shutil.which("javac")
    sys_java = shutil.which("java")
    sys_jar = shutil.which("jar")
    if sys_javac and sys_java and sys_jar:
        home = Path(sys_javac).resolve().parent.parent
        return str(home), "system"

    return None, "missing"


def find_zig(root: Path) -> Tuple[Optional[str], str]:
    exe = exe_name("zig")
    parent = root.parent
    candidates: List[Tuple[Optional[Path], str]] = []
    for env_key in ("JAR2POCKETGO_ZIG", "ZIG_EXE"):
        v = os.environ.get(env_key)
        if v:
            candidates.append((Path(v), "env"))

    local_zig = sdk_dir(root) / "zig"
    candidates.append((local_zig / exe, "local-sdk"))
    if local_zig.is_dir():
        for sub in sorted(local_zig.iterdir()):
            if sub.is_dir():
                candidates.append((sub / exe, "local-sdk"))

    tools_dir = parent / "tools"
    candidates.append((tools_dir / f"zig-windows-x86_64-{ZIG_VERSION}" / "zig.exe", "workspace"))
    candidates.append((tools_dir / "zig" / exe, "workspace"))
    if tools_dir.is_dir():
        for sub in sorted(tools_dir.glob("zig*")):
            if sub.is_dir():
                candidates.append((sub / exe, "workspace"))

    sys_zig = shutil.which("zig")
    if sys_zig:
        candidates.append((Path(sys_zig), "system"))

    for cand, src in candidates:
        if cand and cand.is_file():
            return str(cand.resolve()), src
    return None, "missing"


def _probe_miyoo_root(cand_root: Path) -> Optional[Dict[str, str]]:
    if not cand_root.is_dir():
        return None
    preferred = [
        "arm-miyoo-linux-uclibcgnueabi",
        "arm-miyoo-linux-musleabi",
        "arm-buildroot-linux-uclibcgnueabi",
        "arm-buildroot-linux-musleabi",
    ]
    triples = list(preferred)
    try:
        for sub in sorted(cand_root.iterdir()):
            if sub.is_dir() and sub.name.startswith("arm-") and sub.name not in triples:
                triples.append(sub.name)
    except OSError:
        pass

    for triple in triples:
        sysroot = cand_root / triple / "sysroot"
        has_crt1 = (sysroot / "usr" / "lib" / "crt1.o").is_file() or (sysroot / "lib" / "crt1.o").is_file()
        if not (sysroot / "usr" / "include").is_dir() or not has_crt1:
            continue
        gcc_base = cand_root / "lib" / "gcc" / triple
        if not gcc_base.is_dir():
            continue
        gcc_lib = None
        for ver_dir in sorted(gcc_base.iterdir(), reverse=True):
            if (ver_dir / "crtbegin.o").is_file() and (ver_dir / "libgcc.a").is_file():
                gcc_lib = ver_dir
                break
        if not gcc_lib:
            continue

        dyn_ok, issue_msg, static_only = diagnose_miyoo_sysroot(sysroot, triple)

        lib_dir = sysroot / "lib"
        dyn_linker = "/lib/ld-musl-arm.so.1" if "musl" in triple.lower() else "/lib/ld-uClibc.so.1"
        if lib_dir.is_dir():
            musl_lds = sorted(p for p in lib_dir.glob("ld-musl-arm*.so*") if is_elf_file(p))
            uclibc_lds = sorted(p for p in lib_dir.glob("ld-uClibc*.so*") if is_elf_file(p))
            if musl_lds:
                dyn_linker = "/lib/ld-musl-arm.so.1" if (lib_dir / "ld-musl-arm.so.1").exists() else f"/lib/{musl_lds[0].name}"
            elif uclibc_lds:
                if (lib_dir / "ld-uClibc.so.1").exists():
                    dyn_linker = "/lib/ld-uClibc.so.1"
                elif (lib_dir / "ld-uClibc.so.0").exists():
                    dyn_linker = "/lib/ld-uClibc.so.0"
                else:
                    dyn_linker = f"/lib/{uclibc_lds[0].name}"

        return {
            "root": str(cand_root.resolve()),
            "triple": triple,
            "sysroot": str(sysroot.resolve()),
            "gcc_lib": str(gcc_lib.resolve()),
            "dynamic_linker": dyn_linker,
            "ok": dyn_ok,
            "issue": issue_msg,
            "static_only": static_only,
        }
    return None


def find_miyoo_toolchain(root: Path) -> Tuple[Optional[Dict[str, str]], str]:
    parent = root.parent
    raw_candidates: List[Tuple[Optional[Path], str]] = []
    for env_key in ("JAR2POCKETGO_MIYOO_TOOLCHAIN", "MIYOO_TOOLCHAIN"):
        v = os.environ.get(env_key)
        if v:
            raw_candidates.append((Path(v), "env"))

    raw_candidates.extend(
        [
            (sdk_dir(root) / "miyoo", "local-sdk"),
            (parent / "toolchain" / "miyoo", "workspace"),
            (Path("/opt/miyoo"), "system"),
        ]
    )

    for raw, src in raw_candidates:
        if not raw or not raw.is_dir():
            continue
        probe_list = [raw, raw / "usr"]
        try:
            for sub in sorted(raw.iterdir()):
                if sub.is_dir() and any(k in sub.name.lower() for k in ("miyoo", "sdk", "toolchain")):
                    probe_list.extend([sub, sub / "usr"])
        except OSError:
            pass
        for pr in probe_list:
            hit = _probe_miyoo_root(pr)
            if hit:
                return hit, src
    return None, "missing"


def find_prebuilt_cli(root: Path) -> Tuple[Optional[str], str]:
    exe = exe_name("jar2pocketgo")
    candidates = [
        (os.environ.get("JAR2POCKETGO_CLI"), "env"),
        (str(root / "bin" / exe), "bundled"),
        (str(root / exe), "bundled"),
    ]
    for cand, src in candidates:
        if cand and Path(cand).is_file():
            return str(Path(cand).resolve()), src
    return None, "missing"


def build_cli_command(root: Path, st: Dict[str, object], cli_args: List[str]) -> List[str]:
    cli_info = st.get("cli", {})
    if isinstance(cli_info, dict) and cli_info.get("ok") and cli_info.get("path"):
        return [str(cli_info["path"]), *cli_args]
    dotnet_exe = str(st["dotnet"]["path"])
    cli_proj = str(root / "src" / "Cli" / "jar2pocketgo.csproj")
    return [dotnet_exe, "run", "--project", cli_proj, "--", *cli_args]


def detect_status(root: Optional[Path] = None) -> Dict[str, object]:
    root = root or repo_root()
    os_key, arch_key = host_platform()
    workspace_ok = (
        (root / "toolchains" / "profiles.json").is_file()
        and (root / "src" / "Runtime").is_dir()
        and (root / "src" / "MidpShims").is_dir()
    )
    cli_exe, cli_src = find_prebuilt_cli(root)
    dotnet_exe, dotnet_ver, dotnet_src = find_dotnet(root)
    jdk_home, jdk_src = find_jdk(root)
    zig_exe, zig_src = find_zig(root)
    miyoo_info, miyoo_src = find_miyoo_toolchain(root)
    teavm_ok = (root / "toolchains" / "teavm" / "teavm-cli.jar").is_file() and (
        root / "toolchains" / "teavm" / "teavm-spi-fix.jar"
    ).is_file()

    status = {
        "repo_root": str(root),
        "sdk_dir": str(sdk_dir(root)),
        "workspace_ok": workspace_ok,
        "platform": {"os": os_key, "arch": arch_key},
        "cli": {"ok": cli_exe is not None, "path": cli_exe or "", "source": cli_src},
        "dotnet": {"ok": dotnet_exe is not None, "path": dotnet_exe or "", "version": dotnet_ver or "", "source": dotnet_src},
        "jdk": {"ok": jdk_home is not None, "path": jdk_home or "", "source": jdk_src},
        "zig": {"ok": zig_exe is not None, "path": zig_exe or "", "source": zig_src},
        "miyoo": {
            "ok": bool(miyoo_info and miyoo_info.get("ok", True)),
            "path": miyoo_info["root"] if miyoo_info else "",
            "sysroot": miyoo_info["sysroot"] if miyoo_info else "",
            "gcc_lib": miyoo_info["gcc_lib"] if miyoo_info else "",
            "triple": miyoo_info["triple"] if miyoo_info else "",
            "dynamic_linker": miyoo_info["dynamic_linker"] if miyoo_info else "",
            "issue": miyoo_info.get("issue", "") if miyoo_info else "",
            "static_only": bool(miyoo_info.get("static_only", False)) if miyoo_info else False,
            "source": miyoo_src,
        },
        "teavm": {"ok": teavm_ok, "path": str(root / "toolchains" / "teavm")},
    }
    has_cli = bool(status["cli"]["ok"] or status["dotnet"]["ok"])
    status["ready_miyoo"] = bool(
        workspace_ok
        and has_cli
        and status["jdk"]["ok"]
        and status["zig"]["ok"]
        and status["miyoo"]["ok"]
        and status["teavm"]["ok"]
    )
    status["ready_host"] = bool(
        workspace_ok
        and os_key in ("windows", "linux")
        and has_cli
        and status["jdk"]["ok"]
        and status["zig"]["ok"]
        and status["teavm"]["ok"]
    )
    return status


def build_env(root: Optional[Path] = None) -> Dict[str, str]:
    root = root or repo_root()
    st = detect_status(root)
    env = os.environ.copy()
    path_parts = [env.get("PATH", "")]

    if st["dotnet"]["ok"]:
        dn_dir = str(Path(st["dotnet"]["path"]).parent)
        env["DOTNET_ROOT"] = dn_dir
        path_parts.insert(0, dn_dir)
    if st["jdk"]["ok"]:
        jh = st["jdk"]["path"]
        env["JAVA_HOME"] = jh
        env["JAR2POCKETGO_JAVA_HOME"] = jh
        path_parts.insert(0, str(Path(jh) / "bin"))
    if st["zig"]["ok"]:
        env["JAR2POCKETGO_ZIG"] = st["zig"]["path"]
    if st["miyoo"]["ok"]:
        env["JAR2POCKETGO_MIYOO_TOOLCHAIN"] = st["miyoo"]["path"]
        if st["miyoo"].get("sysroot"):
            env["JAR2POCKETGO_SYSROOT"] = st["miyoo"]["sysroot"]
        if st["miyoo"].get("gcc_lib"):
            env["JAR2POCKETGO_GCC_LIB"] = st["miyoo"]["gcc_lib"]
        if st["miyoo"].get("dynamic_linker"):
            env["JAR2POCKETGO_DYNAMIC_LINKER"] = st["miyoo"]["dynamic_linker"]

    env["PATH"] = os.pathsep.join(p for p in path_parts if p)
    return env


def download_file(url: str, dst: Path, label: str) -> Path:
    dst.parent.mkdir(parents=True, exist_ok=True)
    tmp = dst.with_suffix(dst.suffix + ".part")
    print(f"[setup] Downloading {label}: {url}", flush=True)
    req = urllib.request.Request(url, headers={"User-Agent": USER_AGENT})
    with urllib.request.urlopen(req, timeout=60) as resp, open(tmp, "wb") as f:
        total = int(resp.headers.get("Content-Length") or 0)
        done = 0
        last_pct = -10
        last_ts = time.time()
        while True:
            chunk = resp.read(256 * 1024)
            if not chunk:
                break
            f.write(chunk)
            done += len(chunk)
            now = time.time()
            if total > 0:
                pct = int(done * 100 // total)
                if pct >= last_pct + 10 or (now - last_ts) >= 2.0:
                    print(
                        f"  ... {pct:3d}% ({done / 1048576:.1f} / {total / 1048576:.1f} MB)",
                        flush=True,
                    )
                    last_pct = pct
                    last_ts = now
            elif (now - last_ts) >= 2.0:
                print(f"  ... {done / 1048576:.1f} MB downloaded", flush=True)
                last_ts = now
    if dst.exists():
        dst.unlink()
    tmp.replace(dst)
    print(f"[setup] Saved {dst.name} ({dst.stat().st_size / 1048576:.1f} MB)", flush=True)
    return dst


def extract_archive(archive: Path, target_dir: Path) -> None:
    if target_dir.exists():
        shutil.rmtree(target_dir)
    target_dir.mkdir(parents=True, exist_ok=True)
    name = archive.name.lower()
    print(f"[setup] Extracting {archive.name} -> {target_dir}", flush=True)
    if name.endswith(".zip"):
        with zipfile.ZipFile(archive, "r") as zf:
            zf.extractall(target_dir)
    elif name.endswith((".tar.gz", ".tgz", ".tar.xz", ".txz", ".tar")):
        with tarfile.open(archive, "r:*") as tf:
            try:
                tf.extractall(target_dir, filter="tar")
            except TypeError:
                tf.extractall(target_dir)
            except Exception as ex:
                if type(ex).__name__ != "FilterError":
                    raise
                tf.extractall(target_dir, filter="fully_trusted")
    else:
        raise RuntimeError(f"Unsupported archive format: {archive}")


def _find_7z_extractor(root: Path) -> Optional[str]:
    for cand in ("7z", "7za", "7zz"):
        p = shutil.which(cand)
        if p:
            return p
    if os.name == "nt":
        for win_cand in (
            Path(os.environ.get("ProgramFiles", r"C:\Program Files")) / "7-Zip" / "7z.exe",
            Path(os.environ.get("ProgramFiles(x86)", r"C:\Program Files (x86)")) / "7-Zip" / "7z.exe",
            sdk_dir(root) / "cache" / "7zr.exe",
        ):
            if win_cand.is_file():
                return str(win_cand)
    return None


def extract_7z(archive: Path, target_dir: Path, root: Path) -> None:
    tool = _find_7z_extractor(root)
    if not tool and os.name == "nt":
        sevenzr = sdk_dir(root) / "cache" / "7zr.exe"
        download_file(SEVENZR_WIN_URL, sevenzr, "7zr.exe (standalone 7-Zip extractor)")
        tool = str(sevenzr)

    if target_dir.exists():
        shutil.rmtree(target_dir)
    target_dir.mkdir(parents=True, exist_ok=True)

    if tool:
        print(f"[setup] Extracting {archive.name} with {Path(tool).name} -> {target_dir}", flush=True)
        res = subprocess.run(
            [tool, "x", "-y", f"-o{target_dir}", str(archive)],
            capture_output=True,
            text=True,
            errors="replace",
            creationflags=_no_window_flags(),
        )
        combined = f"{res.stdout}\n{res.stderr}"
        if res.returncode != 0:
            error_lines = [ln.strip() for ln in combined.splitlines() if ln.strip().upper().startswith("ERROR:")]
            def _is_harmless_7z_link_error(line: str) -> bool:
                low = line.lower()
                return any(k in low for k in ("dangerous link path", "symbolic link", "privilege is not held"))
            has_sysroot_files = any(target_dir.rglob("crt1.o"))
            harmless = (
                has_sysroot_files
                and (
                    (len(error_lines) > 0 and all(_is_harmless_7z_link_error(ln) for ln in error_lines))
                    or (len(error_lines) == 0 and any(k in combined.lower() for k in ("dangerous link path", "symbolic link", "privilege is not held")))
                )
            )
            if not harmless:
                raise RuntimeError(f"7z extraction failed ({res.returncode}):\n{res.stdout}\n{res.stderr}")
            print(
                f"[setup] Note: 7-Zip skipped {len(error_lines)} unsupported/absolute symlink(s) (harmless, e.g. /etc/fonts); continuing with library repair...",
                flush=True,
            )
        repaired_meta = materialize_7z_symlinks(target_dir, list_7z_symlinks(tool, archive))
        if repaired_meta > 0:
            print(f"[setup] Materialized {repaired_meta} symlink(s) from archive metadata.", flush=True)
        return

    # Fallback: try bsdtar on Linux/macOS if libarchive supports 7z
    tar_exe = shutil.which("bsdtar") or shutil.which("tar")
    if tar_exe:
        res = subprocess.run([tar_exe, "-xf", str(archive), "-C", str(target_dir)], capture_output=True, text=True)
        if res.returncode == 0:
            return

    raise RuntimeError(
        "7-Zip extractor not found for toolchain.7z. Install p7zip "
        "(Ubuntu/Debian: `sudo apt install p7zip-full`, macOS: `brew install p7zip`), "
        "or re-run with `--miyoo-libc musl` (standard .tar.gz)."
    )


def install_zig(root: Path, dry_run: bool = False) -> None:
    os_key, arch_key = host_platform()
    url = zig_download_url(os_key, arch_key)
    ext = "zip" if os_key == "windows" else "tar.xz"
    cache = sdk_dir(root) / "cache" / f"zig-{os_key}-{arch_key}-{ZIG_VERSION}.{ext}"
    dst = sdk_dir(root) / "zig"
    if dry_run:
        print(f"[dry-run] Would download Zig {ZIG_VERSION} from {url} -> {dst}", flush=True)
        return
    if not cache.is_file():
        download_file(url, cache, f"Zig {ZIG_VERSION} ({os_key}/{arch_key})")
    extract_archive(cache, dst)


def install_miyoo(root: Path, libc: str = "uclibc", dry_run: bool = False) -> None:
    dst = sdk_dir(root) / "miyoo"
    if libc == "musl":
        url = MIYOO_MUSL_URL
        cache = sdk_dir(root) / "cache" / "miyoo-toolchain-v2.0.0-musl.tar.gz"
        print(
            "[setup] WARNING: MiyooCFW/toolchain v2.0.0 musl archive ships static-only libs (.a without shared .so), "
            "which is incompatible with dynamic linking. Default `uclibc` or a dynamic buildroot/Docker musl sysroot is recommended.",
            flush=True,
        )
        if dry_run:
            print(f"[dry-run] Would download MiyooCFW musl toolchain from {url} -> {dst}", flush=True)
            return
        if not cache.is_file():
            download_file(url, cache, "MiyooCFW 2.0 musl toolchain")
        extract_archive(cache, dst)
    else:
        url = MIYOO_UCLIBC_URL
        cache = sdk_dir(root) / "cache" / "miyoo-toolchain-v1.3.3-uclibc.7z"
        if dry_run:
            print(f"[dry-run] Would download MiyooCFW uClibc toolchain from {url} -> {dst}", flush=True)
            return
        if not cache.is_file():
            download_file(url, cache, "MiyooCFW uClibc toolchain (CFW 1.3.3 / 2.0-beta)")
        extract_7z(cache, dst, root)
    fix_windows_symlinks(dst)


def install_jdk(root: Path, dry_run: bool = False) -> None:
    os_key, arch_key = host_platform()
    url = adoptium_jdk_url(os_key, arch_key)
    ext = "zip" if os_key == "windows" else "tar.gz"
    cache = sdk_dir(root) / "cache" / f"temurin-jdk21-{os_key}-{arch_key}.{ext}"
    dst = sdk_dir(root) / "jdk"
    if dry_run:
        print(f"[dry-run] Would download Adoptium Temurin 21 JDK from {url} -> {dst}", flush=True)
        return
    if not cache.is_file():
        download_file(url, cache, f"Adoptium Temurin 21 JDK ({os_key}/{arch_key})")
    extract_archive(cache, dst)


def install_dotnet(root: Path, dry_run: bool = False) -> None:
    os_key, _ = host_platform()
    dst = sdk_dir(root) / "dotnet"
    if os_key == "windows":
        url = DOTNET_INSTALL_PS1
        script = sdk_dir(root) / "cache" / "dotnet-install.ps1"
        if dry_run:
            print(f"[dry-run] Would install .NET 9 SDK via {url} -> {dst}", flush=True)
            return
        download_file(url, script, ".NET 9 installer script")
        dst.mkdir(parents=True, exist_ok=True)
        res = subprocess.run(
            [
                "powershell",
                "-NoProfile",
                "-ExecutionPolicy",
                "Bypass",
                "-File",
                str(script),
                "-Channel",
                "9.0",
                "-InstallDir",
                str(dst),
            ],
            creationflags=_no_window_flags(),
        )
        if res.returncode != 0:
            raise RuntimeError(f"dotnet-install.ps1 exited with {res.returncode}")
    else:
        url = DOTNET_INSTALL_SH
        script = sdk_dir(root) / "cache" / "dotnet-install.sh"
        if dry_run:
            print(f"[dry-run] Would install .NET 9 SDK via {url} -> {dst}", flush=True)
            return
        download_file(url, script, ".NET 9 installer script")
        script.chmod(script.stat().st_mode | stat.S_IXUSR)
        dst.mkdir(parents=True, exist_ok=True)
        res = subprocess.run(["bash", str(script), "--channel", "9.0", "--install-dir", str(dst)])
        if res.returncode != 0:
            raise RuntimeError(f"dotnet-install.sh exited with {res.returncode}")


def print_status(st: Dict[str, object]) -> None:
    plat = st["platform"]
    print(f"jar2pocketgo SDK status ({plat['os']}/{plat['arch']}):")
    print(f"  Repo root: {st['repo_root']}")
    print(f"  Local SDK: {st['sdk_dir']}")
    if not st.get("workspace_ok", True):
        print("  [ERROR] jar2pocketgo workspace files (src/, toolchains/) not found! Extract the full portable archive.")
    print()

    def row(label: str, info: Dict[str, object], extra: str = "", ok_override: Optional[str] = None) -> None:
        tag = ok_override or ("[OK]     " if info["ok"] else "[MISSING]")
        src = f"({info.get('source', '')})" if info.get("source") else ""
        path = info.get("path") or "(not found)"
        print(f"  {tag} {label:<12} {src:<12} {path}{extra}")

    cli = st.get("cli", {})
    if isinstance(cli, dict) and cli.get("ok"):
        row("CLI Binary", cli)
    dn = st["dotnet"]
    if isinstance(cli, dict) and cli.get("ok") and not dn["ok"]:
        print("  [SKIP]   .NET 9 SDK   (not needed) using bundled CLI")
    else:
        row(".NET 9 SDK", dn, f" [v{dn['version']}]" if dn.get("version") else "")
    row("Java JDK", st["jdk"])
    row(f"Zig {ZIG_VERSION}", st["zig"])
    mi = st["miyoo"]
    mi_extra = f" [{mi['triple']}, {mi['dynamic_linker']}]" if mi["triple"] else ""
    row("Miyoo SDK", mi, mi_extra)
    if mi.get("issue"):
        print(f"    [!] {mi['issue']}")
    row("TeaVM 0.14", st["teavm"])
    print()
    print(f"  Ready for --target miyoo: {'YES' if st['ready_miyoo'] else 'NO'}")
    print(f"  Ready for --target host:  {'YES' if st['ready_host'] else 'NO'}")


def ensure_sdk(
    root: Optional[Path] = None,
    need_miyoo: bool = True,
    miyoo_libc: str = "uclibc",
    force_local: bool = False,
    dry_run: bool = False,
    components: Optional[List[str]] = None,
) -> Dict[str, object]:
    root = root or repo_root()
    local_miyoo = sdk_dir(root) / "miyoo"
    if os.name == "nt" and not dry_run and local_miyoo.is_dir():
        fix_windows_symlinks(local_miyoo)

    st = detect_status(root)
    if not st.get("workspace_ok", True):
        raise RuntimeError(
            f"jar2pocketgo workspace files (src/, toolchains/) not found in {root}. "
            "Extract the full portable release archive before running."
        )

    want = set(components) if components else {"dotnet", "jdk", "zig", "miyoo"}
    if not need_miyoo and not components:
        want.discard("miyoo")
    if not components and st.get("cli", {}).get("ok") and not force_local:
        want.discard("dotnet")

    if "dotnet" in want and (force_local or not st["dotnet"]["ok"]):
        install_dotnet(root, dry_run=dry_run)
    if "jdk" in want and (force_local or not st["jdk"]["ok"]):
        install_jdk(root, dry_run=dry_run)
    if "zig" in want and (force_local or not st["zig"]["ok"]):
        install_zig(root, dry_run=dry_run)
    if "miyoo" in want and (force_local or not st["miyoo"]["ok"]):
        if not force_local and st["miyoo"].get("static_only") and miyoo_libc == "musl":
            print(f"[ERROR] {st['miyoo']['issue']}", file=sys.stderr)
        else:
            install_miyoo(root, libc=miyoo_libc, dry_run=dry_run)

    return detect_status(root)


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Auto-detect and download SDK dependencies for jar2pocketgo (.NET 9, JDK 21, Zig 0.13, MiyooCFW)."
    )
    parser.add_argument("--check", action="store_true", help="Only check current SDK status and exit.")
    parser.add_argument("--repair", action="store_true", help="Repair Windows symlink stubs/0-byte files in local Miyoo SDK.")
    parser.add_argument("--json", action="store_true", help="Print status as JSON (implies --check when used alone).")
    parser.add_argument("--dry-run", action="store_true", help="Show what would be downloaded without downloading.")
    parser.add_argument("--force-local", action="store_true", help="Download into .sdk/ even if system/workspace tools exist.")
    parser.add_argument("--miyoo-libc", choices=("uclibc", "musl"), default="uclibc", help="MiyooCFW C library variant (default: uclibc).")
    parser.add_argument("--dotnet", action="store_true", help="Install/check .NET 9 SDK.")
    parser.add_argument("--jdk", action="store_true", help="Install/check Adoptium Temurin 21 JDK.")
    parser.add_argument("--zig", action="store_true", help="Install/check Zig 0.13.0.")
    parser.add_argument("--miyoo", action="store_true", help="Install/check MiyooCFW toolchain.")
    args = parser.parse_args()

    root = repo_root()
    selected = [k for k in ("dotnet", "jdk", "zig", "miyoo") if getattr(args, k)]

    try:
        if args.repair:
            for cand in (sdk_dir(root) / "miyoo", root.parent / "toolchain" / "miyoo"):
                if cand.is_dir():
                    fix_windows_symlinks(cand)
            st = detect_status(root)
            print_status(st)
            return 0 if st["ready_miyoo"] else 1

        if args.check or (args.json and not selected and not args.force_local and not args.dry_run):
            st = detect_status(root)
            if args.json:
                print(json.dumps(st, indent=2))
            else:
                print_status(st)
            return 0 if st["ready_miyoo"] else 1

        st = ensure_sdk(
            root=root,
            need_miyoo=True,
            miyoo_libc=args.miyoo_libc,
            force_local=args.force_local,
            dry_run=args.dry_run,
            components=selected if selected else None,
        )
        if args.json:
            print(json.dumps(st, indent=2))
        else:
            print()
            print_status(st)
        return 0 if (args.dry_run or st["ready_miyoo"]) else 1
    except Exception as ex:
        print(f"[ERROR] {ex}", file=sys.stderr, flush=True)
        return 1


if __name__ == "__main__":
    sys.exit(main())
