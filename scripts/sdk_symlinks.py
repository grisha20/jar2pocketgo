#!/usr/bin/env python3
"""
Windows symlink repair and archive extraction helpers for MiyooCFW sysroots.
Handles 7-Zip symlink extraction failures (0-byte files, plain-text stubs, or
missing symlinks on non-Admin / non-Developer-Mode Windows filesystems).
"""

import os
import shutil
import subprocess
from pathlib import Path
from typing import Dict, List, Optional, Tuple


def is_elf_file(path: Path, follow_symlinks: bool = True) -> bool:
    try:
        if not follow_symlinks and path.is_symlink():
            return False
        if not path.is_file():
            return False
        if path.stat().st_size <= 240:
            return False
        with open(path, "rb") as f:
            return f.read(4) == b"\x7fELF"
    except OSError:
        return False


def is_gnu_ld_script_bytes(raw: bytes) -> bool:
    try:
        txt = raw.decode("ascii", errors="ignore")
    except Exception:
        return False
    return any(tok in txt for tok in ("GROUP", "INPUT", "OUTPUT_FORMAT", "/*"))


def list_7z_symlinks(tool: str, archive: Path) -> List[Tuple[str, str]]:
    """Parse `7z l -slt` output and return (archive_rel_path, link_target) pairs."""
    cflags = 0x08000000 if os.name == "nt" else 0
    res = subprocess.run([tool, "l", "-slt", str(archive)], capture_output=True, text=True, errors="replace", creationflags=cflags)
    if res.returncode != 0:
        return []
    pairs: List[Tuple[str, str]] = []
    cur_path: Optional[str] = None
    cur_link: Optional[str] = None
    for line in res.stdout.splitlines():
        s = line.strip()
        if not s:
            if cur_path and cur_link:
                pairs.append((cur_path.replace("\\", "/"), cur_link.replace("\\", "/")))
            cur_path = None
            cur_link = None
            continue
        if s.startswith("Path = "):
            cur_path = s[7:].strip()
        elif s.startswith("Symbolic Link = "):
            cur_link = s[16:].strip()
    if cur_path and cur_link:
        pairs.append((cur_path.replace("\\", "/"), cur_link.replace("\\", "/")))
    return pairs


def _is_broken_or_replaceable(fp: Path) -> bool:
    if not os.path.lexists(fp):
        return True
    try:
        if fp.is_symlink():
            return not fp.exists()
        sz = fp.stat().st_size
        if sz == 0:
            return True
        if sz <= 240:
            raw = fp.read_bytes()
            if raw.startswith(b"\x7fELF") or raw.startswith(b"!<arch>\n") or is_gnu_ld_script_bytes(raw):
                return False
            return True
    except OSError:
        return True
    return False


def _unlink_if_exists(fp: Path) -> None:
    try:
        if fp.is_symlink() or os.path.lexists(fp):
            fp.unlink()
    except OSError:
        pass


def materialize_7z_symlinks(target_dir: Path, pairs: List[Tuple[str, str]]) -> int:
    """Copy real targets over Windows symlink stubs using parsed 7-Zip metadata."""
    if os.name != "nt" or not pairs:
        return 0
    relevant: List[Tuple[Path, str]] = []
    for rel, link_tgt in pairs:
        parts = Path(rel).parts
        fn = Path(rel).name
        if not (any(p in ("lib", "lib32", "gcc") for p in parts) or ".so" in fn or fn.endswith((".a", ".o"))):
            continue
        relevant.append((target_dir / rel, link_tgt))

    repaired = 0
    for _pass in range(4):
        pass_count = 0
        for dst, link_tgt in relevant:
            if not _is_broken_or_replaceable(dst):
                continue
            cand = Path(link_tgt) if Path(link_tgt).is_absolute() else (dst.parent / link_tgt)
            try:
                resolved = cand.resolve()
                if not resolved.is_file() or resolved.stat().st_size == 0:
                    continue
                if dst.parent.is_dir():
                    _unlink_if_exists(dst)
                    shutil.copy2(resolved, dst)
                    pass_count += 1
            except OSError:
                continue
        repaired += pass_count
        if pass_count == 0:
            break
    return repaired


def _find_versioned_elf_sibling(directory: Path, name: str) -> Optional[Path]:
    special_prefixes: Dict[str, Tuple[str, ...]] = {
        "libc.so.1": ("libuClibc-",),
        "libc.so.0": ("libuClibc-",),
        "ld-uClibc.so.1": ("ld-uClibc-",),
        "ld-uClibc.so.0": ("ld-uClibc-",),
    }
    prefixes = special_prefixes.get(name)
    if prefixes:
        cands = [
            p for p in sorted(directory.iterdir())
            if any(p.name.startswith(pref) for pref in prefixes) and ".so" in p.name and is_elf_file(p, follow_symlinks=False)
        ]
        return cands[-1] if cands else None

    if ".so" not in name:
        return None
    stem = name.split(".so", 1)[0]
    exact_cands: List[Path] = []
    hyphen_cands: List[Path] = []
    try:
        for p in sorted(directory.iterdir()):
            if p.name == name or not is_elf_file(p, follow_symlinks=False):
                continue
            if p.name.startswith(stem + ".so."):
                exact_cands.append(p)
            elif p.name.startswith(stem + "-") and ".so" in p.name:
                hyphen_cands.append(p)
    except OSError:
        return None
    if exact_cands:
        return exact_cands[-1]
    if hyphen_cands:
        return hyphen_cands[-1]
    return None


def _repair_missing_critical_links(miyoo_root: Path) -> int:
    repaired = 0
    for sysroot in miyoo_root.rglob("sysroot"):
        if not sysroot.is_dir():
            continue
        checks = [
            (sysroot / "lib", ("libc.so.1", "libc.so.0", "ld-uClibc.so.1", "ld-uClibc.so.0")),
            (sysroot / "usr" / "lib", ("libSDL.so", "libSDL-1.2.so.0", "libstdc++.so", "libstdc++.so.6")),
        ]
        for lib_dir, names in checks:
            if not lib_dir.is_dir():
                continue
            for name in names:
                fp = lib_dir / name
                if os.path.lexists(fp) and not _is_broken_or_replaceable(fp):
                    continue
                target = _find_versioned_elf_sibling(lib_dir, name)
                if target:
                    _unlink_if_exists(fp)
                    shutil.copy2(target, fp)
                    repaired += 1
    return repaired


def fix_windows_symlinks(miyoo_root: Path) -> int:
    """
    On Windows without Developer Mode / admin privileges, extracting Linux tar/7z
    archives turns ELF library symlinks (e.g. libc.so.1 -> libuClibc-1.0.28.so,
    libSDL.so -> libSDL-1.2.so.0.11.4) into tiny plain-text stubs, 0-byte files,
    or omits them altogether. Replace/restore them with real file copies.
    """
    if os.name != "nt" or not miyoo_root.is_dir():
        return 0
    replaced_total = 0
    for _pass in range(4):
        replaced_this_pass = 0
        for dirpath, _, filenames in os.walk(miyoo_root):
            d = Path(dirpath)
            if d.name not in ("lib", "lib32") and "gcc" not in d.parts:
                continue
            for fn in filenames:
                if ".so" not in fn and not fn.endswith(".a") and not fn.endswith(".o"):
                    continue
                fp = d / fn
                target: Optional[Path] = None
                try:
                    is_sym = fp.is_symlink()
                except OSError:
                    continue
                if is_sym:
                    if fp.exists():
                        continue
                    target = _find_versioned_elf_sibling(d, fn)
                else:
                    try:
                        sz = fp.stat().st_size
                    except OSError:
                        continue
                    if sz > 240:
                        continue
                    if sz == 0:
                        target = _find_versioned_elf_sibling(d, fn)
                    else:
                        try:
                            raw = fp.read_bytes()
                        except OSError:
                            continue
                        if raw.startswith(b"\x7fELF") or raw.startswith(b"!<arch>\n") or is_gnu_ld_script_bytes(raw):
                            continue
                        try:
                            txt = raw.decode("ascii").strip()
                        except UnicodeDecodeError:
                            continue
                        if txt and "\n" not in txt:
                            cand = (d / txt).resolve()
                            if cand.is_file() and cand != fp.resolve() and cand.stat().st_size > 240:
                                target = cand
                        if target is None:
                            target = _find_versioned_elf_sibling(d, fn)

                if target and target.is_file():
                    _unlink_if_exists(fp)
                    shutil.copy2(target, fp)
                    replaced_this_pass += 1
        replaced_total += replaced_this_pass
        if replaced_this_pass == 0:
            break

    replaced_total += _repair_missing_critical_links(miyoo_root)
    if replaced_total > 0:
        print(f"[setup] Repaired {replaced_total} Windows library symlink stub(s)/0-byte file(s) in {miyoo_root}", flush=True)
    return replaced_total


def diagnose_miyoo_sysroot(sysroot: Path, triple: str) -> Tuple[bool, str, bool]:
    """
    Validate extracted Miyoo sysroot beyond crt1.o: detect static-only musl
    archives and broken/0-byte Windows symlinks.
    Returns (is_ok, detail_message, is_static_only).
    """
    lib_dir = sysroot / "lib"
    usr_lib = sysroot / "usr" / "lib"

    is_musl = "musl" in triple.lower()
    has_musl_so = lib_dir.is_dir() and (
        any(is_elf_file(p) for p in lib_dir.glob("ld-musl-arm*.so*"))
        or (is_musl and is_elf_file(lib_dir / "libc.so"))
    )
    has_uclibc_so = is_elf_file(lib_dir / "libc.so.1") or is_elf_file(lib_dir / "libc.so.0")
    has_versioned_uclibc = lib_dir.is_dir() and any(is_elf_file(p) for p in lib_dir.glob("libuClibc-*.so*"))
    has_sdl_so = is_elf_file(usr_lib / "libSDL.so")
    has_versioned_sdl = usr_lib.is_dir() and any(is_elf_file(p) for p in usr_lib.glob("libSDL-1.2.so.*"))
    has_sdl_a = (usr_lib / "libSDL.a").is_file()

    if is_musl and not has_musl_so and not has_sdl_so and (has_sdl_a or (usr_lib / "libc.a").is_file()):
        return (
            False,
            "Static-only musl toolchain detected (missing shared ld-musl-arm.so.1 / libSDL.so). "
            "Use default `--miyoo-libc uclibc` or provide a dynamic buildroot musl sysroot.",
            True,
        )

    broken: List[str] = []
    if not is_musl and not has_musl_so and has_versioned_uclibc and not has_uclibc_so:
        broken.append("lib/libc.so.1")
    if has_versioned_sdl and not has_sdl_so:
        broken.append("usr/lib/libSDL.so")
    if broken:
        return (
            False,
            f"Broken Windows symlinks ({', '.join(broken)} 0-byte or missing). Run `py scripts/setup_sdk.py --repair`.",
            False,
        )

    return True, "", False
