#!/usr/bin/env python3
"""
Cross-platform tkinter GUI for jar2pocketgo (Windows / Linux / macOS).
Pure Python 3.8+ standard library (zero external pip dependencies).
"""

import argparse
import os
import platform
import queue
import re
import shutil
import subprocess
import sys
import threading
import time
import tkinter as tk
from pathlib import Path
from tkinter import filedialog, messagebox, ttk
from typing import Dict, List, Optional

DOWNLOAD_PCT_RE = re.compile(r"\.\.\.\s+(\d{1,3})%\s*\(([^)]+)\)")
DOWNLOAD_MB_RE = re.compile(r"\.\.\.\s+([\d.]+\s+MB\s+downloaded)", re.IGNORECASE)
STAGE_RE = re.compile(r"\[(\d+)/(\d+)\]\s*(.+)")
AMR_PROG_RE = re.compile(r"\.\.\.\s+AMR\s+(\d+)/(\d+)")

SCRIPT_DIR = Path(__file__).resolve().parent
if str(SCRIPT_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPT_DIR))

import setup_sdk  # noqa: E402
import build_game  # noqa: E402


def _cli_python_executable() -> str:
    """
    On Windows, launching via pyw.exe/pythonw.exe breaks stdout inheritance for
    nested console processes (dotnet/zig/ld.lld). Always prefer console python.exe
    for child CLI invocations.
    """
    exe = Path(sys.executable)
    if os.name == "nt" and not getattr(sys, "frozen", False):
        if exe.name.lower() in ("pythonw.exe", "pyw.exe"):
            sib = exe.with_name("python.exe")
            if sib.is_file():
                return str(sib)
            found = shutil.which("python")
            if found:
                return found
    return str(exe)


def _worker_cmd(worker_flag: str, script_name: str, args: List[str]) -> List[str]:
    if getattr(sys, "frozen", False):
        return [sys.executable, worker_flag, *args]
    return [_cli_python_executable(), "-u", str(SCRIPT_DIR / script_name), *args]


class Jar2PocketGoApp(tk.Tk):
    def __init__(self, initial_jar: Optional[str] = None):
        super().__init__()
        self.repo_root = setup_sdk.repo_root()
        self.log_queue: "queue.Queue[tuple]" = queue.Queue()
        self.worker_proc: Optional[subprocess.Popen] = None
        self.busy = False
        self.busy_start_ts: float = 0.0
        self.busy_base_status: str = ""
        self.progress_mode: str = "idle"
        self.progress_detail: str = ""
        self._last_elapsed_sec: int = -1
        self._last_progress_detail: str = ""
        self.sdk_status: Dict[str, object] = {}

        self.title("jar2pocketgo — J2ME to PocketGo / MiyooCFW Builder")
        self.geometry("860x680")
        self.minsize(780, 580)

        self._setup_style()
        self._build_ui()

        if initial_jar:
            self.jar_var.set(str(Path(initial_jar).expanduser().resolve()))
            self._autofill_output()

        self.refresh_sdk_status()
        if not self.sdk_status.get("workspace_ok", True):
            self.append_log(
                f"[ERROR] jar2pocketgo workspace files (src/, toolchains/) were not found in:\n  {self.repo_root}\n"
                "Please extract the full portable release archive instead of running a standalone GUI binary alone.\n"
            )
        else:
            self.append_log("jar2pocketgo ready. Select a .jar file and click 'Inspect' or 'Build Game'.\n")
        self.after(60, self._poll_queue)

    def _setup_style(self) -> None:
        style = ttk.Style(self)
        try:
            style.theme_use("clam")
        except tk.TclError:
            pass

        bg = "#f4f6f9"
        card = "#ffffff"
        fg = "#1b2430"
        muted = "#5a6677"
        accent = "#2563eb"
        accent_hover = "#1d4ed8"

        self.configure(bg=bg)
        style.configure(".", background=bg, foreground=fg, font=("Segoe UI", 9) if os.name == "nt" else ("TkDefaultFont", 10))
        style.configure("TFrame", background=bg)
        style.configure("Card.TLabelframe", background=card, relief="solid", borderwidth=1)
        style.configure("Card.TLabelframe.Label", background=bg, foreground="#1e293b", font=("Segoe UI", 9, "bold") if os.name == "nt" else ("TkDefaultFont", 10, "bold"))
        style.configure("CardInner.TFrame", background=card)
        style.configure("Card.TLabel", background=card, foreground=fg)
        style.configure("Muted.TLabel", background=card, foreground=muted)
        style.configure("Header.TLabel", background=bg, foreground="#0f172a", font=("Segoe UI", 13, "bold") if os.name == "nt" else ("TkDefaultFont", 13, "bold"))
        style.configure("SubHeader.TLabel", background=bg, foreground=muted)
        style.configure("Card.TCheckbutton", background=card, foreground=fg)
        style.configure("Primary.TButton", background=accent, foreground="#ffffff", padding=(14, 6), font=("Segoe UI", 9, "bold") if os.name == "nt" else ("TkDefaultFont", 10, "bold"))
        style.map("Primary.TButton", background=[("active", accent_hover), ("disabled", "#94a3b8")])
        style.configure("TButton", padding=(10, 5))

    def _build_ui(self) -> None:
        root_frame = ttk.Frame(self, padding=12)
        root_frame.pack(fill="both", expand=True)

        # Header
        hdr = ttk.Frame(root_frame)
        hdr.pack(fill="x", pady=(0, 8))
        ttk.Label(hdr, text="jar2pocketgo", style="Header.TLabel").pack(side="left")
        plat_txt = f"AOT J2ME → Native ARMv5TE ELF Builder  ({platform.system()} / {platform.machine()})"
        ttk.Label(hdr, text=plat_txt, style="SubHeader.TLabel").pack(side="left", padx=(10, 0), pady=(4, 0))

        # 1. SDK Status card
        sdk_card = ttk.LabelFrame(root_frame, text=" SDK Environment ", style="Card.TLabelframe", padding=10)
        sdk_card.pack(fill="x", pady=(0, 8))
        sdk_row = ttk.Frame(sdk_card, style="CardInner.TFrame")
        sdk_row.pack(fill="x")

        self.badge_labels: Dict[str, tk.Label] = {}
        for key, title in (("dotnet", ".NET 9"), ("jdk", "Java JDK"), ("zig", "Zig 0.13"), ("miyoo", "Miyoo SDK")):
            lbl = tk.Label(
                sdk_row,
                text=f" {title}: ... ",
                bg="#e2e8f0",
                fg="#334155",
                padx=8,
                pady=3,
                relief="flat",
                font=("Segoe UI", 9, "bold") if os.name == "nt" else ("TkDefaultFont", 9, "bold"),
            )
            lbl.pack(side="left", padx=(0, 6))
            self.badge_labels[key] = lbl

        self.btn_setup = ttk.Button(sdk_row, text="Setup / Download SDK", command=self.on_setup_sdk)
        self.btn_setup.pack(side="right")
        self.btn_refresh = ttk.Button(sdk_row, text="Refresh", command=self.refresh_sdk_status)
        self.btn_refresh.pack(side="right", padx=(0, 6))

        self.sdk_detail_var = tk.StringVar(value="Checking SDK paths...")
        ttk.Label(sdk_card, textvariable=self.sdk_detail_var, style="Muted.TLabel").pack(anchor="w", pady=(6, 0))

        # 2. Input Game card
        in_card = ttk.LabelFrame(root_frame, text=" Game Input ", style="Card.TLabelframe", padding=10)
        in_card.pack(fill="x", pady=(0, 8))

        in_grid = ttk.Frame(in_card, style="CardInner.TFrame")
        in_grid.pack(fill="x")
        in_grid.columnconfigure(1, weight=1)

        self.jar_var = tk.StringVar()
        self.jad_var = tk.StringVar()

        ttk.Label(in_grid, text="JAR file:", style="Card.TLabel").grid(row=0, column=0, sticky="w", padx=(0, 8), pady=3)
        ttk.Entry(in_grid, textvariable=self.jar_var).grid(row=0, column=1, sticky="ew", pady=3)
        self.btn_browse_jar = ttk.Button(in_grid, text="Browse...", command=self.on_browse_jar)
        self.btn_browse_jar.grid(row=0, column=2, padx=(6, 0), pady=3)
        self.btn_inspect = ttk.Button(in_grid, text="Inspect", command=self.on_inspect)
        self.btn_inspect.grid(row=0, column=3, padx=(6, 0), pady=3)

        ttk.Label(in_grid, text="JAD (optional):", style="Card.TLabel").grid(row=1, column=0, sticky="w", padx=(0, 8), pady=3)
        ttk.Entry(in_grid, textvariable=self.jad_var).grid(row=1, column=1, sticky="ew", pady=3)
        self.btn_browse_jad = ttk.Button(in_grid, text="Browse...", command=self.on_browse_jad)
        self.btn_browse_jad.grid(row=1, column=2, padx=(6, 0), pady=3)

        self.inspect_var = tk.StringVar(value="Select a J2ME .jar file and click Inspect or Build Game.")
        ttk.Label(in_card, textvariable=self.inspect_var, style="Muted.TLabel").pack(anchor="w", pady=(6, 0))

        # 3. Build Options card
        opt_card = ttk.LabelFrame(root_frame, text=" Build Settings ", style="Card.TLabelframe", padding=10)
        opt_card.pack(fill="x", pady=(0, 8))

        r1 = ttk.Frame(opt_card, style="CardInner.TFrame")
        r1.pack(fill="x", pady=(0, 6))
        r1.columnconfigure(3, weight=1)

        self.target_var = tk.StringVar(value="miyoo")
        self.out_var = tk.StringVar(value=str(self.repo_root / "out" / "my_game"))

        ttk.Label(r1, text="Target:", style="Card.TLabel").grid(row=0, column=0, sticky="w", padx=(0, 6))
        target_vals = ("miyoo", "host") if (os.name == "nt" or sys.platform.startswith("linux")) else ("miyoo",)
        self.target_combo = ttk.Combobox(r1, textvariable=self.target_var, values=target_vals, state="readonly", width=10)
        self.target_combo.grid(row=0, column=1, padx=(0, 14))
        self.target_combo.bind("<<ComboboxSelected>>", self._on_target_changed)

        ttk.Label(r1, text="Output folder:", style="Card.TLabel").grid(row=0, column=2, sticky="w", padx=(0, 6))
        ttk.Entry(r1, textvariable=self.out_var).grid(row=0, column=3, sticky="ew")
        self.btn_browse_out = ttk.Button(r1, text="Browse...", command=self.on_browse_out)
        self.btn_browse_out.grid(row=0, column=4, padx=(6, 0))

        r2 = ttk.Frame(opt_card, style="CardInner.TFrame")
        r2.pack(fill="x", pady=(0, 6))

        self.screen_var = tk.StringVar(value="")
        self.scale_var = tk.StringVar(value="fit")
        self.heap_var = tk.StringVar(value="6")
        self.softkeys_var = tk.StringVar(value="nokia")

        ttk.Label(r2, text="Screen (blank=auto):", style="Card.TLabel").pack(side="left", padx=(0, 6))
        ttk.Entry(r2, textvariable=self.screen_var, width=10).pack(side="left", padx=(0, 14))

        ttk.Label(r2, text="Scale:", style="Card.TLabel").pack(side="left", padx=(0, 6))
        ttk.Combobox(r2, textvariable=self.scale_var, values=("fit", "center", "rotate90", "stretch"), state="readonly", width=9).pack(side="left", padx=(0, 14))

        ttk.Label(r2, text="Heap MB:", style="Card.TLabel").pack(side="left", padx=(0, 6))
        ttk.Spinbox(r2, from_=2, to=12, textvariable=self.heap_var, width=5).pack(side="left", padx=(0, 14))

        ttk.Label(r2, text="Softkeys:", style="Card.TLabel").pack(side="left", padx=(0, 6))
        ttk.Combobox(r2, textvariable=self.softkeys_var, values=("nokia", "siemens", "motorola"), state="readonly", width=9).pack(side="left")

        r3 = ttk.Frame(opt_card, style="CardInner.TFrame")
        r3.pack(fill="x")

        self.audio_var = tk.BooleanVar(value=True)
        self.midi_var = tk.BooleanVar(value=True)
        self.hud_var = tk.BooleanVar(value=False)
        self.autosetup_var = tk.BooleanVar(value=True)

        ttk.Checkbutton(r3, text="Audio", variable=self.audio_var, style="Card.TCheckbutton").pack(side="left", padx=(0, 14))
        ttk.Checkbutton(r3, text="MIDI Synth", variable=self.midi_var, style="Card.TCheckbutton").pack(side="left", padx=(0, 14))
        ttk.Checkbutton(r3, text="Debug HUD (FPS / RAM)", variable=self.hud_var, style="Card.TCheckbutton").pack(side="left", padx=(0, 14))
        ttk.Checkbutton(r3, text="Auto-download missing SDKs", variable=self.autosetup_var, style="Card.TCheckbutton").pack(side="left")

        # 4. Action bar
        act = ttk.Frame(root_frame)
        act.pack(fill="x", pady=(0, 8))

        self.btn_build = ttk.Button(act, text="Build Game", style="Primary.TButton", command=self.on_build)
        self.btn_build.pack(side="left")
        self.btn_cancel = ttk.Button(act, text="Cancel", command=self.on_cancel, state="disabled")
        self.btn_cancel.pack(side="left", padx=(8, 0))
        self.btn_open_out = ttk.Button(act, text="Open Output Folder", command=self.on_open_output)
        self.btn_open_out.pack(side="left", padx=(8, 0))

        ttk.Button(act, text="Clear Log", command=self.on_clear_log).pack(side="right")

        self.status_var = tk.StringVar(value="Idle")
        ttk.Label(act, textvariable=self.status_var, style="SubHeader.TLabel").pack(side="right", padx=(0, 12))

        # Progress bar row
        prog = ttk.Frame(root_frame)
        prog.pack(fill="x", pady=(0, 8))
        self.progress_bar = ttk.Progressbar(prog, orient="horizontal", mode="determinate", maximum=100, value=0)
        self.progress_bar.pack(side="left", fill="x", expand=True)
        self.progress_var = tk.StringVar(value="")
        ttk.Label(prog, textvariable=self.progress_var, style="SubHeader.TLabel").pack(side="right", padx=(10, 0))

        # 5. Live Log console
        log_frame = ttk.LabelFrame(root_frame, text=" Build & Setup Log ", style="Card.TLabelframe", padding=6)
        log_frame.pack(fill="both", expand=True)

        log_inner = ttk.Frame(log_frame, style="CardInner.TFrame")
        log_inner.pack(fill="both", expand=True)

        mono = ("Consolas", 9) if os.name == "nt" else ("TkFixedFont", 9)
        self.log_text = tk.Text(
            log_inner,
            wrap="word",
            bg="#0f172a",
            fg="#e2e8f0",
            insertbackground="#e2e8f0",
            relief="flat",
            font=mono,
            state="disabled",
            height=12,
        )
        sb = ttk.Scrollbar(log_inner, orient="vertical", command=self.log_text.yview)
        self.log_text.configure(yscrollcommand=sb.set)
        self.log_text.pack(side="left", fill="both", expand=True)
        sb.pack(side="right", fill="y")

    def append_log(self, text: str) -> None:
        self.log_text.configure(state="normal")
        self.log_text.insert("end", text)
        self.log_text.see("end")
        self.log_text.configure(state="disabled")

    def on_clear_log(self) -> None:
        self.log_text.configure(state="normal")
        self.log_text.delete("1.0", "end")
        self.log_text.configure(state="disabled")

    @staticmethod
    def _format_elapsed(seconds: float) -> str:
        total = max(0, int(seconds))
        mins, secs = divmod(total, 60)
        if mins >= 60:
            hrs, mins = divmod(mins, 60)
            return f"{hrs}:{mins:02d}:{secs:02d}"
        return f"{mins}:{secs:02d}"

    def _set_progress_determinate(self, value: int, detail: str) -> None:
        val = min(100, max(0, value))
        if self.progress_mode != "determinate":
            self.progress_bar.stop()
            self.progress_bar.configure(mode="determinate")
            self.progress_mode = "determinate"
        self.progress_bar["value"] = val
        self.progress_detail = detail

    def _set_progress_indeterminate(self, detail: str) -> None:
        if self.progress_mode != "indeterminate":
            self.progress_bar.stop()
            self.progress_bar.configure(mode="indeterminate")
            self.progress_bar.start(12)
            self.progress_mode = "indeterminate"
        self.progress_detail = detail

    def _update_progress_from_line(self, line: str) -> None:
        m = DOWNLOAD_PCT_RE.search(line)
        if m:
            pct = int(m.group(1))
            self._set_progress_determinate(pct, f"{pct}% ({m.group(2)})")
            return

        m_mb = DOWNLOAD_MB_RE.search(line)
        if m_mb:
            self._set_progress_indeterminate(m_mb.group(1))
            return

        m_stage = STAGE_RE.search(line)
        if m_stage:
            k = int(m_stage.group(1))
            n = max(1, int(m_stage.group(2)))
            pct = min(95, int(k * 100 / (n + 1)))
            self._set_progress_determinate(pct, f"[{k}/{n}] {m_stage.group(3).strip()}")
            return

        m_amr = AMR_PROG_RE.search(line)
        if m_amr:
            done = int(m_amr.group(1))
            total = max(1, int(m_amr.group(2)))
            self._set_progress_determinate(28 + int(done * 12 / total), f"[2/6] AMR codec ({done}/{total})")
            return

        stripped = line.strip()
        low = stripped.lower()
        if not low:
            return
        if low.startswith("compiling libmidp_") or low.startswith("compiling midp"):
            self.progress_detail = f"[2/6] {stripped}" if self.progress_mode == "determinate" else stripped
        elif "[setup] downloading" in low:
            self._set_progress_indeterminate("Downloading SDK...")
        elif "[setup] extracting" in low:
            self._set_progress_indeterminate("Extracting SDK...")
        elif "[setup] repairing" in low or "[setup] materialized" in low:
            self._set_progress_indeterminate("Repairing symlinks...")
        elif "[build_game]" in low:
            self._set_progress_indeterminate("Building...")
        elif "synthesized" in low:
            self.progress_detail = "[3/6] Patching stubs..." if self.progress_mode == "determinate" else "Patching stubs..."
        elif "[jar2pocketgo] built" in low:
            self._set_progress_determinate(98, "Finalizing...")

    def _set_busy(self, busy: bool, status: str) -> None:
        self.busy = busy
        self.status_var.set(status)
        if busy:
            self.busy_start_ts = time.monotonic()
            self.busy_base_status = status
            self.progress_detail = ""
            self._last_elapsed_sec = -1
            self._last_progress_detail = ""
            self._set_progress_indeterminate("")
            self.progress_var.set("0:00")
        else:
            elapsed = time.monotonic() - self.busy_start_ts if self.busy_start_ts > 0 else 0.0
            self.progress_bar.stop()
            self.progress_bar.configure(mode="determinate")
            self.progress_bar["value"] = 100 if status == "Done" else 0
            self.progress_mode = "idle"
            self.progress_var.set(f"{status} ({self._format_elapsed(elapsed)})" if self.busy_start_ts > 0 else "")
            self.busy_start_ts = 0.0
        st = "disabled" if busy else "normal"
        for btn in (self.btn_build, self.btn_inspect, self.btn_setup, self.btn_refresh, self.btn_browse_jar, self.btn_browse_jad, self.btn_browse_out):
            btn.configure(state=st)
        self.btn_cancel.configure(state="normal" if busy else "disabled")

    def refresh_sdk_status(self) -> None:
        st = setup_sdk.detect_status(self.repo_root)
        self.sdk_status = st
        names = {"dotnet": ".NET 9", "jdk": "JDK", "zig": "Zig 0.13", "miyoo": "Miyoo SDK"}
        has_cli = bool(st.get("cli", {}).get("ok"))
        for key, title in names.items():
            lbl = self.badge_labels[key]
            if key == "dotnet" and has_cli:
                lbl.configure(text=" CLI: BUNDLED ", bg="#dcfce7", fg="#166534")
                continue
            ok = bool(st[key]["ok"])
            if ok:
                lbl.configure(text=f" {title}: OK ", bg="#dcfce7", fg="#166534")
            else:
                lbl.configure(text=f" {title}: MISSING ", bg="#ffedd5", fg="#9a3412")

        if not st.get("workspace_ok", True):
            self.sdk_detail_var.set(f"Workspace files (src/, toolchains/) not found in {self.repo_root}. Extract the full portable archive!")
        elif st["ready_miyoo"]:
            mi = st["miyoo"]
            self.sdk_detail_var.set(f"Ready for MiyooCFW ({mi['triple']}, {mi['dynamic_linker']})  |  Zig: {Path(st['zig']['path']).name}")
        elif st["miyoo"].get("issue"):
            self.sdk_detail_var.set(f"Miyoo SDK issue: {st['miyoo']['issue']}")
        else:
            missing = [
                names[k] for k in ("dotnet", "jdk", "zig", "miyoo")
                if not st[k]["ok"] and not (k == "dotnet" and has_cli)
            ]
            if not st.get("teavm", {}).get("ok"):
                missing.append("TeaVM")
            self.sdk_detail_var.set(f"Missing: {', '.join(missing)}. Click 'Setup / Download SDK' to install automatically.")

    def _autofill_output(self) -> None:
        jar = self.jar_var.get().strip()
        if not jar:
            return
        p = Path(jar)
        slug = "".join(c.lower() if c.isalnum() else "_" for c in p.stem).strip("_") or "j2me_game"
        self.out_var.set(str(self.repo_root / "out" / f"{slug}_{self.target_var.get()}"))

    def _on_target_changed(self, _event=None) -> None:
        target = self.target_var.get()
        cur = self.out_var.get().strip()
        default_out = str(self.repo_root / "out" / "my_game")
        if self.jar_var.get().strip() and (
            not cur or cur == default_out or cur.endswith("_miyoo") or cur.endswith("_host")
        ):
            self._autofill_output()
        elif cur.endswith("_miyoo"):
            self.out_var.set(cur[: -len("_miyoo")] + f"_{target}")
        elif cur.endswith("_host"):
            self.out_var.set(cur[: -len("_host")] + f"_{target}")

    def on_browse_jar(self) -> None:
        p = filedialog.askopenfilename(
            title="Select J2ME Game JAR",
            filetypes=[("J2ME MIDlet JAR", "*.jar"), ("All files", "*.*")],
        )
        if p:
            self.jar_var.set(p)
            cand_jad = Path(p).with_suffix(".jad")
            if cand_jad.is_file() and not self.jad_var.get().strip():
                self.jad_var.set(str(cand_jad))
            self._autofill_output()

    def on_browse_jad(self) -> None:
        p = filedialog.askopenfilename(
            title="Select Optional JAD Descriptor",
            filetypes=[("J2ME JAD", "*.jad"), ("All files", "*.*")],
        )
        if p:
            self.jad_var.set(p)

    def on_browse_out(self) -> None:
        p = filedialog.askdirectory(title="Select Output Folder")
        if p:
            self.out_var.set(p)

    def on_open_output(self) -> None:
        out = Path(self.out_var.get().strip())
        if not out.exists():
            messagebox.showinfo("Output Folder", f"Folder does not exist yet:\n{out}")
            return
        if os.name == "nt":
            os.startfile(str(out))  # type: ignore[attr-defined]
        elif sys.platform == "darwin":
            subprocess.Popen(["open", str(out)])
        else:
            subprocess.Popen(["xdg-open", str(out)])

    def _run_subprocess_async(self, cmd: List[str], status_label: str, env: Optional[Dict[str, str]] = None, on_done=None) -> None:
        if self.busy:
            return
        self._set_busy(True, status_label)
        self.append_log(f"\n$ {' '.join(cmd)}\n")

        def worker() -> None:
            collected: List[str] = []
            rc = -1
            try:
                proc_env = dict(env or setup_sdk.build_env(self.repo_root))
                proc_env["PYTHONUNBUFFERED"] = "1"
                creationflags = 0x08000000 if os.name == "nt" else 0  # CREATE_NO_WINDOW
                proc = subprocess.Popen(
                    cmd,
                    cwd=str(self.repo_root),
                    env=proc_env,
                    stdout=subprocess.PIPE,
                    stderr=subprocess.STDOUT,
                    text=True,
                    encoding="utf-8",
                    errors="replace",
                    bufsize=1,
                    creationflags=creationflags,
                )
                self.worker_proc = proc
                assert proc.stdout is not None
                for line in proc.stdout:
                    collected.append(line)
                    self.log_queue.put(("log", line))
                rc = proc.wait()
            except Exception as ex:
                self.log_queue.put(("log", f"[ERROR] {ex}\n"))
            finally:
                self.worker_proc = None
                self.log_queue.put(("done", rc, "".join(collected), on_done))

        threading.Thread(target=worker, daemon=True).start()

    def _poll_queue(self) -> None:
        try:
            while True:
                msg = self.log_queue.get_nowait()
                kind = msg[0]
                if kind == "log":
                    self.append_log(msg[1])
                    self._update_progress_from_line(msg[1])
                elif kind == "done":
                    _, rc, output, callback = msg
                    self._set_busy(False, "Done" if rc == 0 else f"Failed (exit {rc})")
                    self.refresh_sdk_status()
                    if callback:
                        callback(rc, output)
        except queue.Empty:
            pass
        if self.busy and self.busy_start_ts > 0:
            elapsed_sec = int(time.monotonic() - self.busy_start_ts)
            if elapsed_sec != self._last_elapsed_sec or self.progress_detail != self._last_progress_detail:
                self._last_elapsed_sec = elapsed_sec
                self._last_progress_detail = self.progress_detail
                timer_txt = self._format_elapsed(elapsed_sec)
                self.progress_var.set(f"{self.progress_detail} · {timer_txt}" if self.progress_detail else timer_txt)
        self.after(60, self._poll_queue)

    def on_cancel(self) -> None:
        proc = self.worker_proc
        if proc and proc.poll() is None:
            self.append_log("\n[Cancelling active process...]\n")
            try:
                proc.terminate()
            except Exception:
                pass

    def _check_workspace_ready(self) -> bool:
        if self.sdk_status.get("workspace_ok", True):
            return True
        messagebox.showerror(
            "Incomplete Folder",
            f"jar2pocketgo workspace files (src/, toolchains/) were not found in:\n{self.repo_root}\n\n"
            "Please extract the full portable release archive instead of running a standalone GUI binary from Downloads.",
        )
        return False

    def on_setup_sdk(self) -> None:
        if not self._check_workspace_ready():
            return
        cmd = _worker_cmd("--worker-setup", "setup_sdk.py", [])
        self._run_subprocess_async(
            cmd,
            "Downloading SDKs...",
            on_done=lambda rc, _out: self.append_log(
                "\n[OK] SDK setup complete!\n" if rc == 0 else f"\n[ERROR] SDK setup exited with {rc}\n"
            ),
        )

    def on_inspect(self) -> None:
        if not self._check_workspace_ready():
            return
        jar = self.jar_var.get().strip()
        if not jar or not Path(jar).is_file():
            messagebox.showwarning("Missing JAR", "Please select a valid .jar file first.")
            return
        has_cli = bool(self.sdk_status.get("cli", {}).get("ok"))
        has_dn = bool(self.sdk_status.get("dotnet", {}).get("ok"))
        if not has_cli and not has_dn:
            messagebox.showwarning("Missing .NET 9 SDK", "Please click 'Setup / Download SDK' first to install .NET 9.")
            return
        cli_args = ["inspect", jar]
        jad = self.jad_var.get().strip()
        if jad and Path(jad).is_file():
            cli_args.extend(["--jad", jad])
        cmd = setup_sdk.build_cli_command(self.repo_root, self.sdk_status, cli_args)

        def after_inspect(rc: int, out: str) -> None:
            if rc != 0:
                self.inspect_var.set("Inspect failed — see log below.")
                return
            kv = {}
            for line in out.splitlines():
                if ":" in line:
                    k, v = line.split(":", 1)
                    kv[k.strip()] = v.strip()
            name = kv.get("MIDlet-Name", Path(jar).stem)
            scr = kv.get("Screen guess", "auto")
            apis = kv.get("Detected APIs", "")
            is3d = kv.get("Requires 3D", "")
            self.inspect_var.set(f"{name}  |  Screen: {scr}  |  3D: {is3d}  |  APIs: {apis}")

        self._run_subprocess_async(cmd, "Inspecting JAR...", on_done=after_inspect)

    def on_build(self) -> None:
        if not self._check_workspace_ready():
            return
        jar = self.jar_var.get().strip()
        if not jar or not Path(jar).is_file():
            messagebox.showwarning("Missing JAR", "Please select a valid .jar file first.")
            return

        out_dir = self.out_var.get().strip()
        if not out_dir:
            self._autofill_output()
            out_dir = self.out_var.get().strip()

        target = self.target_var.get()
        cmd_args = [
            jar,
            "--target",
            target,
            "-o",
            out_dir,
            "--scale",
            self.scale_var.get(),
            "--heap-mb",
            self.heap_var.get().strip() or "6",
            "--softkeys",
            self.softkeys_var.get(),
        ]
        jad = self.jad_var.get().strip()
        if jad and Path(jad).is_file():
            cmd_args.extend(["--jad", jad])
        scr = self.screen_var.get().strip()
        if scr:
            cmd_args.extend(["--screen", scr])
        if not self.audio_var.get():
            cmd_args.append("--no-audio")
        if not self.midi_var.get():
            cmd_args.append("--no-midi")
        if self.hud_var.get():
            cmd_args.append("--debug-hud")
        if not self.autosetup_var.get():
            cmd_args.append("--no-setup")

        cmd = _worker_cmd("--worker-build", "build_game.py", cmd_args)

        def after_build(rc: int, _out: str) -> None:
            if rc == 0:
                if target == "host":
                    self.append_log(f"\n[SUCCESS] Build finished! Run your binary directly from:\n  {out_dir}\n")
                else:
                    self.append_log(f"\n[SUCCESS] Build finished! Copy contents of:\n  {out_dir}\nonto your MiyooCFW SD card (main partition root).\n")
            else:
                self.append_log(f"\n[FAILED] Build failed with exit code {rc}.\n")

        self._run_subprocess_async(cmd, f"Building ({target})...", on_done=after_build)


def main() -> int:
    if sys.argv[1:2] == ["--worker-setup"]:
        sys.argv = [sys.argv[0], *sys.argv[2:]]
        try:
            return setup_sdk.main()
        except Exception as ex:
            print(f"[ERROR] {ex}", file=sys.stderr, flush=True)
            return 1
    if sys.argv[1:2] == ["--worker-build"]:
        sys.argv = [sys.argv[0], *sys.argv[2:]]
        try:
            return build_game.main()
        except Exception as ex:
            print(f"[ERROR] {ex}", file=sys.stderr, flush=True)
            return 1

    parser = argparse.ArgumentParser(description="jar2pocketgo tkinter GUI")
    parser.add_argument("jar", nargs="?", default=None, help="Optional initial .jar path")
    args = parser.parse_args()

    app = Jar2PocketGoApp(initial_jar=args.jar)
    app.mainloop()
    return 0


if __name__ == "__main__":
    sys.exit(main())
