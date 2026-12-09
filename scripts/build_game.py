#!/usr/bin/env python3
"""
One-click J2ME (.jar) builder for jar2pocketgo.
Automatically ensures required SDKs are installed (via scripts/setup_sdk.py)
and builds a ready-to-copy PocketGo / MiyooCFW (or Windows host) folder.

Usage:
  py scripts/build_game.py path/to/game.jar
  py scripts/build_game.py path/to/game.jar -o out/my_game --target miyoo --debug-hud
  py scripts/build_game.py path/to/game.jar --target host
"""

import argparse
import os
import subprocess
import sys
from pathlib import Path

SCRIPT_DIR = Path(__file__).resolve().parent
if str(SCRIPT_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPT_DIR))

import setup_sdk  # noqa: E402


def main() -> int:
    parser = argparse.ArgumentParser(
        description="One-click auto-setup + J2ME build wrapper for jar2pocketgo.",
        add_help=True,
    )
    parser.add_argument("jar", help="Path to input J2ME .jar file")
    parser.add_argument("--target", choices=("miyoo", "host"), default="miyoo", help="Build target (default: miyoo)")
    parser.add_argument("--no-setup", action="store_true", help="Do not auto-download missing SDKs")
    parser.add_argument("--miyoo-libc", choices=("uclibc", "musl"), default="uclibc", help="MiyooCFW C library for auto-setup")
    args, extra = parser.parse_known_args()

    try:
        jar_path = Path(args.jar).expanduser().resolve()
        if not jar_path.is_file():
            print(f"[ERROR] Input JAR not found: {jar_path}", file=sys.stderr, flush=True)
            return 1

        root = setup_sdk.repo_root()
        st = setup_sdk.detect_status(root)
        if not st.get("workspace_ok", True):
            print(
                f"[ERROR] jar2pocketgo workspace files (src/, toolchains/) not found in: {root}\n"
                "Extract the full portable release archive instead of running a standalone GUI binary from Downloads/Temp.",
                file=sys.stderr,
                flush=True,
            )
            return 1

        need_miyoo = args.target == "miyoo"
        ready = st["ready_miyoo"] if need_miyoo else st["ready_host"]

        if not ready:
            if args.no_setup:
                print(f"[ERROR] Missing SDK component(s) for --target {args.target}:", file=sys.stderr, flush=True)
                setup_sdk.print_status(st)
                return 1
            print(f"[build_game] Missing SDKs for --target {args.target}; running auto-setup...", flush=True)
            st = setup_sdk.ensure_sdk(root=root, need_miyoo=need_miyoo, miyoo_libc=args.miyoo_libc)
            ready = st["ready_miyoo"] if need_miyoo else st["ready_host"]
            if not ready:
                print("[ERROR] SDK setup did not complete all required components.", file=sys.stderr, flush=True)
                setup_sdk.print_status(st)
                return 1

        env = setup_sdk.build_env(root)

        # Normalize relative -o / --out / --jad against caller's CWD before running from repo root
        norm_extra = []
        i = 0
        while i < len(extra):
            tok = extra[i]
            if tok in ("-o", "--out", "--jad") and i + 1 < len(extra):
                norm_extra.append(tok)
                norm_extra.append(str(Path(extra[i + 1]).expanduser().resolve()))
                i += 2
            else:
                norm_extra.append(tok)
                i += 1

        # Default output directory next to caller's cwd if user didn't pass -o/--out
        has_out = any(tok in ("-o", "--out") for tok in norm_extra)
        if not has_out:
            slug = "".join(c.lower() if c.isalnum() else "_" for c in jar_path.stem).strip("_") or "j2me_game"
            default_out = (Path.cwd() / "out" / f"{slug}_{args.target}").resolve()
            norm_extra.extend(["-o", str(default_out)])

        cmd = setup_sdk.build_cli_command(
            root,
            st,
            [
                "build",
                str(jar_path),
                "--target",
                args.target,
                *norm_extra,
            ],
        )
        print(f"[build_game] Building {jar_path.name} for --target {args.target}...", flush=True)
        # Explicitly pipe and flush stdout/stderr so logs are preserved even under pythonw / frozen GUI parents.
        creationflags = 0x08000000 if os.name == "nt" and getattr(sys.stdout, "fileno", None) is None else 0
        try:
            has_console = sys.stdout is not None and hasattr(sys.stdout, "isatty") and sys.stdout.isatty()
        except Exception:
            has_console = False
        if os.name == "nt" and not has_console:
            creationflags = 0x08000000  # CREATE_NO_WINDOW

        proc = subprocess.Popen(
            cmd,
            cwd=str(root),
            env=env,
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            text=True,
            encoding="utf-8",
            errors="replace",
            bufsize=1,
            creationflags=creationflags,
        )
        assert proc.stdout is not None
        for line in proc.stdout:
            sys.stdout.write(line)
            sys.stdout.flush()
        return proc.wait()
    except Exception as ex:
        print(f"[ERROR] {ex}", file=sys.stderr, flush=True)
        return 1


if __name__ == "__main__":
    sys.exit(main())
