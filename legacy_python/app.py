"""FF Guest Reset — Windows GUI (Free Fire / Free Fire MAX guest account reset).

Selective reset: removes only the Garena/MSDK guest-login data (prefs, external
backup and the Android AccountManager account) plus rotates device identifiers,
so installed game files and downloaded resources survive.
"""
from __future__ import annotations

import ctypes
import os
import queue
import threading
from datetime import datetime
from pathlib import Path

import tkinter as tk
from tkinter import messagebox

import ffcore

APP_TITLE = "FF Guest Reset — Free Fire / Free Fire MAX"
BACKUP_DIR = Path.home() / "FF_Guest_Reset_Backups"
WATCH_SECONDS = 240
BTN_TEXT = "⚡  INJECT / RESET GUEST"
REFRESH_TEXT = "⟳  Refresh"

# ----------------------------- palette / fonts ----------------------------- #
BG = "#0b1220"
PANEL = "#111a2b"
CARD = "#16213a"
CARD_BORDER = "#293a5c"
LOG_BG = "#070c16"
TEXT = "#e9effa"
MUTED = "#8fa1c0"
OK = "#35d07f"
WARN = "#ffc857"
ERR = "#ff6b6b"
UIDC = "#4db8ff"
GOLD = "#ffb020"
RED = "#ff5c4d"
BTN_DIS = "#2a3752"
BTN_DIS_FG = "#8194b5"
FONT = "Segoe UI"


def _enable_dpi_awareness() -> None:
    try:
        ctypes.windll.shcore.SetProcessDpiAwareness(1)
    except Exception:
        try:
            ctypes.windll.user32.SetProcessDPIAware()
        except Exception:
            pass


def _is_admin() -> bool:
    if os.name != "nt":
        return False
    try:
        return bool(ctypes.windll.shell32.IsUserAnAdmin())
    except Exception:
        return False


class App:
    def __init__(self, root: tk.Tk):
        self.root = root
        self.manager = ffcore.FFManager(BACKUP_DIR)
        self.q: queue.Queue = queue.Queue()
        self.busy: dict[str, bool] = {k: False for k in ffcore.APPS}
        self.installed: dict[str, bool] = {k: False for k in ffcore.APPS}
        self.guest_uids: dict[str, str | None] = {k: None for k in ffcore.APPS}
        self.cancel_events: dict[str, threading.Event] = {k: threading.Event() for k in ffcore.APPS}
        self._conn_lock = threading.Lock()
        self.refreshing = False
        self.admin = _is_admin()

        self._setup_window()
        self._build_ui()
        self.root.after(100, self._drain)
        self.refresh_status()

    # ------------------------------------------------------------------ window
    def _setup_window(self) -> None:
        r = self.root
        r.title(APP_TITLE)
        r.configure(bg=BG)
        w, h = 720, 540
        r.update_idletasks()
        sw, sh = r.winfo_screenwidth(), r.winfo_screenheight()
        x = max(0, (sw - w) // 2)
        y = max(0, (sh - h) // 3)
        r.geometry(f"{w}x{h}+{x}+{y}")
        r.minsize(680, 500)
        r.protocol("WM_DELETE_WINDOW", self._on_close)

    # -------------------------------------------------------------------- ui
    def _build_ui(self) -> None:
        r = self.root
        outer = tk.Frame(r, bg=BG)
        outer.pack(fill="both", expand=True, padx=14, pady=10)

        # header
        head = tk.Frame(outer, bg=BG)
        head.pack(fill="x")
        tk.Label(head, text="⚡ FF GUEST RESET", bg=BG, fg=TEXT,
                 font=("Segoe UI", 17, "bold")).pack(side="left")
        sub = ("Administrator ✓  •  MSI App Player / BlueStacks" if self.admin
               else "MSI App Player / BlueStacks")
        tk.Label(
            head,
            text=sub,
            bg=BG, fg=OK if self.admin else MUTED, font=(FONT, 9),
        ).pack(side="right", pady=(6, 0))

        # status chips
        chips = tk.Frame(outer, bg=BG)
        chips.pack(fill="x", pady=(8, 8))
        self.lbl_adb = self._chip(chips, "ADB: —")
        self.lbl_dev = self._chip(chips, "Device: —")
        self.lbl_root = self._chip(chips, "Root: —")
        self.lbl_aid = self._chip(chips, "Android ID: —")
        self.btn_refresh = tk.Button(
            chips, text=REFRESH_TEXT, command=self.refresh_status,
            bg=PANEL, fg=TEXT, activebackground=CARD, activeforeground=TEXT,
            font=(FONT, 9, "bold"), relief="flat", bd=0, padx=12, pady=5, cursor="hand2",
        )
        self.btn_refresh.pack(side="right")

        # cards
        cards = tk.Frame(outer, bg=BG)
        cards.pack(fill="x", pady=(2, 10))
        cards.columnconfigure(0, weight=1, uniform="card")
        cards.columnconfigure(1, weight=1, uniform="card")
        self.cards: dict[str, dict] = {}
        for idx, (key, meta) in enumerate(ffcore.APPS.items()):
            self.cards[key] = self._build_card(
                cards, key, meta,
                accent=GOLD if key == "ffmax" else RED,
            )
            self.cards[key]["frame"].grid(row=0, column=idx, sticky="nsew", padx=(0, 6) if idx == 0 else (6, 0))

        # options row
        opt = tk.Frame(outer, bg=BG)
        opt.pack(fill="x", pady=(2, 8))
        self.var_auto = tk.BooleanVar(value=True)
        self.var_rotate = tk.BooleanVar(value=True)
        tk.Checkbutton(
            opt, text="Auto-open the game after reset", variable=self.var_auto,
            bg=BG, fg=TEXT, selectcolor=PANEL, activebackground=BG, activeforeground=TEXT,
            font=(FONT, 10), highlightthickness=0, bd=0,
        ).pack(side="left")
        tk.Checkbutton(
            opt, text="Change Android ID + GAID (needed for a new guest)", variable=self.var_rotate,
            bg=BG, fg=TEXT, selectcolor=PANEL, activebackground=BG, activeforeground=TEXT,
            font=(FONT, 10), highlightthickness=0, bd=0,
        ).pack(side="left", padx=(18, 0))

        # log
        logf = tk.Frame(outer, bg=CARD_BORDER, highlightthickness=0, bd=0)
        logf.pack(fill="both", expand=True, pady=(0, 8))
        inner = tk.Frame(logf, bg=LOG_BG)
        inner.pack(fill="both", expand=True, padx=1, pady=1)
        self.txt = tk.Text(
            inner, bg=LOG_BG, fg="#c9d6ea", insertbackground=TEXT, relief="flat",
            font=("Consolas", 9), wrap="word", padx=10, pady=8, height=10,
            state="disabled", cursor="arrow",
        )
        sb = tk.Scrollbar(inner, command=self.txt.yview, bg=LOG_BG, troughcolor=LOG_BG,
                          activebackground=MUTED, relief="flat", bd=0, width=12)
        self.txt.configure(yscrollcommand=sb.set)
        sb.pack(side="right", fill="y")
        self.txt.pack(side="left", fill="both", expand=True)
        self.txt.tag_configure("info", foreground="#c9d6ea")
        self.txt.tag_configure("ok", foreground=OK)
        self.txt.tag_configure("warn", foreground=WARN)
        self.txt.tag_configure("err", foreground=ERR)
        self.txt.tag_configure("uid", foreground=UIDC, font=("Consolas", 11, "bold"))
        self.txt.tag_configure("dim", foreground=MUTED)
        self.txt.tag_configure("head", foreground=GOLD, font=("Consolas", 9, "bold"))

        # footer
        foot = tk.Frame(outer, bg=BG)
        foot.pack(fill="x")
        self.btn_backup = tk.Button(
            foot, text="📂  Open backup folder", command=self.open_backups,
            bg=PANEL, fg=TEXT, activebackground=CARD, activeforeground=TEXT,
            font=(FONT, 9, "bold"), relief="flat", bd=0, padx=12, pady=6, cursor="hand2",
        )
        self.btn_backup.pack(side="left")
        tk.Label(
            foot,
            text="Game files, maps and downloaded data are NOT deleted — only the guest login is reset.",
            bg=BG, fg=MUTED, font=(FONT, 9),
        ).pack(side="right", pady=6)

        # first log lines
        self.log("head", "FF Guest Reset is ready. Keep the emulator (MSI App Player / BlueStacks) running.")
        if self.admin:
            self.log("ok", "Running as Administrator ✓")
        else:
            self.log("warn", "Not running as Administrator — right-click the EXE and choose 'Run as administrator'.")

    def _chip(self, parent: tk.Frame, text: str) -> tk.Label:
        lbl = tk.Label(parent, text=text, bg=PANEL, fg=MUTED, font=(FONT, 9, "bold"),
                       padx=10, pady=5)
        lbl.pack(side="left", padx=(0, 6))
        return lbl

    def _build_card(self, parent: tk.Frame, key: str, meta: dict, accent: str) -> dict:
        f = tk.Frame(parent, bg=CARD, highlightbackground=CARD_BORDER, highlightthickness=1,
                     padx=12, pady=10)
        top = tk.Frame(f, bg=CARD)
        top.pack(fill="x")
        tk.Label(top, text=meta["name"].upper(), bg=CARD, fg=accent,
                 font=("Segoe UI", 12, "bold")).pack(side="left")
        badge = tk.Label(top, text="—", bg=CARD, fg=MUTED, font=(FONT, 8))
        badge.pack(side="right", pady=(3, 0))
        tk.Label(f, text=meta["pkg"], bg=CARD, fg=MUTED, font=("Consolas", 8)).pack(anchor="w")
        status = tk.Label(f, text="⏳ Scanning…", bg=CARD, fg=MUTED, font=(FONT, 9))
        status.pack(anchor="w", pady=(5, 0))
        guest = tk.Label(f, text="Guest ID: —", bg=CARD, fg=UIDC,
                         font=(FONT, 10, "bold"))
        guest.pack(anchor="w", pady=(2, 8))
        btn = tk.Button(
            f, text=BTN_TEXT,
            command=lambda k=key: self.on_reset(k),
            bg=accent, fg="#0b1220", activebackground="#ffd27a", activeforeground="#0b1220",
            disabledforeground=BTN_DIS_FG, font=("Segoe UI", 10, "bold"),
            relief="flat", bd=0, pady=7, cursor="hand2", state="disabled",
        )
        btn.pack(fill="x")
        return {"frame": f, "badge": badge, "status": status, "guest": guest, "button": btn, "accent": accent}

    # ----------------------------------------------------------------- logging
    def log(self, level: str, msg: str) -> None:
        ts = datetime.now().strftime("%H:%M:%S")
        self.txt.configure(state="normal")
        self.txt.insert("end", f"[{ts}] ", "dim")
        self.txt.insert("end", msg + "\n", level if level in ("info", "ok", "warn", "err", "uid", "dim", "head") else "info")
        self.txt.see("end")
        self.txt.configure(state="disabled")

    # ----------------------------------------------------------------- refresh
    def refresh_status(self) -> None:
        if self.refreshing:
            return
        self.refreshing = True
        self.btn_refresh.configure(state="disabled", text="⟳  Scanning…")
        for key in ffcore.APPS:
            self.cards[key]["status"].configure(text="⏳ Scanning…", fg=MUTED)
            self.cards[key]["badge"].configure(text="—", fg=MUTED)
        threading.Thread(target=self._refresh_worker, daemon=True).start()

    def _refresh_worker(self) -> None:
        with self._conn_lock:
            dev = self.manager.connect()
        payload: dict = {
            "ok": dev is not None,
            "error": self.manager.error,
            "adb": self.manager.adb_path,
            "serial": None,
            "android_id": None,
            "apps": {},
        }
        if dev is not None:
            payload["serial"] = dev.serial
            try:
                payload["android_id"] = dev.android_id()
            except Exception:
                pass
            for key, meta in ffcore.APPS.items():
                pkg = meta["pkg"]
                try:
                    if dev.package_installed(pkg):
                        g = dev.get_guest(pkg)
                        payload["apps"][key] = {
                            "installed": True,
                            "version": dev.package_version(pkg),
                            "uid": g.uid,
                        }
                    else:
                        payload["apps"][key] = {"installed": False}
                except Exception as e:  # pragma: no cover - defensive
                    payload["apps"][key] = {"installed": False, "error": str(e)}
        self.q.put(("refresh_done", payload))

    def _apply_refresh(self, p: dict) -> None:
        self.refreshing = False
        self.btn_refresh.configure(state="normal", text=REFRESH_TEXT)

        adb_name = Path(p["adb"]).name if p.get("adb") else "—"
        if p["ok"]:
            self.lbl_adb.configure(text=f"ADB: {adb_name} ✓", fg=OK)
            self.lbl_dev.configure(text=f"Device: {p['serial']} ✓", fg=OK)
            self.lbl_root.configure(text="Root: ✓", fg=OK)
        else:
            self.lbl_adb.configure(text=f"ADB: {adb_name}", fg=MUTED if not p.get("adb") else OK)
            self.lbl_dev.configure(text="Device: ✗", fg=ERR)
            self.lbl_root.configure(text="Root: ✗", fg=ERR)
        aid = p.get("android_id")
        self.lbl_aid.configure(text=f"Android ID: {aid}" if aid else "Android ID: —",
                               fg=TEXT if aid else MUTED)

        if p["ok"]:
            self.log("ok", f"Emulator connected: {p['serial']} (root ✓, Android ID: {aid})")
        elif p.get("error"):
            self.log("warn", p["error"])

        for key, meta in ffcore.APPS.items():
            info = p["apps"].get(key, {"installed": False})
            card = self.cards[key]
            installed = bool(info.get("installed"))
            self.installed[key] = installed
            if installed:
                ver = info.get("version") or ""
                card["badge"].configure(text="✅ Installed", fg=OK)
                card["status"].configure(
                    text="✅ Installed" + (f" • v{ver}" if ver else ""), fg=OK)
                self.guest_uids[key] = info.get("uid")
                if info.get("uid"):
                    card["guest"].configure(text=f"Guest ID: {info['uid']}", fg=UIDC)
                else:
                    card["guest"].configure(text="Guest ID: none", fg=MUTED)
            else:
                card["badge"].configure(text="✗ Missing", fg=MUTED)
                card["status"].configure(text="❌ Not installed on this emulator", fg=MUTED)
                card["guest"].configure(text="Guest ID: —", fg=MUTED)
            self._set_busy(key, self.busy[key])

    # ------------------------------------------------------------------- busy
    def _set_busy(self, key: str, busy: bool) -> None:
        self.busy[key] = busy
        card = self.cards[key]
        if busy:
            card["button"].configure(state="disabled", text="⏳  Resetting…",
                                     bg=BTN_DIS, fg=BTN_DIS_FG)
        elif self.installed[key] and self.manager.device is not None:
            card["button"].configure(state="normal", text=BTN_TEXT,
                                     bg=card["accent"], fg="#0b1220")
        else:
            card["button"].configure(state="disabled", text=BTN_TEXT,
                                     bg=BTN_DIS, fg=BTN_DIS_FG)

    # ------------------------------------------------------------------ reset
    def on_reset(self, key: str) -> None:
        if self.busy.get(key):
            return
        meta = ffcore.APPS[key]
        if self.manager.device is None:
            messagebox.showwarning(
                "Emulator not found",
                "Make sure MSI App Player / BlueStacks is running, then click '⟳ Refresh'.",
                parent=self.root,
            )
            self.refresh_status()
            return

        old_uid = self.guest_uids.get(key)
        msg = (
            f"Reset the guest ID for {meta['name']}?\n\n"
            f"Current guest ID: {old_uid or 'none'}\n\n"
            "• The game will be stopped (if running)\n"
            "• Only the guest login data is removed\n"
            "• The Android framework restarts briefly (~20-40s)\n"
            "• Android ID + GAID will be rotated\n"
            "• Game files / downloaded data stay intact\n"
            "• A backup is saved automatically before the reset\n\n"
            "Afterwards, tap '👤 Guest' in the game to create a new guest ID."
        )
        if not messagebox.askyesno("Confirm Reset", msg, parent=self.root, default=messagebox.YES):
            return

        auto_launch = bool(self.var_auto.get())
        rotate = bool(self.var_rotate.get())
        old_cancel = self.cancel_events[key]
        old_cancel.set()
        cancel = threading.Event()
        self.cancel_events[key] = cancel

        self._set_busy(key, True)
        threading.Thread(
            target=self._reset_worker, args=(key, old_uid, auto_launch, rotate, cancel),
            daemon=True,
        ).start()

    def _reset_worker(self, key: str, old_uid: str | None, auto_launch: bool,
                      rotate: bool, cancel: threading.Event) -> None:
        meta = ffcore.APPS[key]
        pkg = meta["pkg"]

        def post(*ev):
            self.q.put(ev)

        def progress(level: str, msg: str):
            post("log", level, msg)

        try:
            post("log", "head", f"━━━ {meta['name']} — guest reset started ━━━")
            with self._conn_lock:
                dev = self.manager.device or self.manager.connect()
            if dev is None:
                raise ffcore.FFError(self.manager.error or "emulator not connected")

            # 1) fresh backup
            post("log", "info", "🔒 Backing up before reset…")
            dest = dev.backup(pkg, BACKUP_DIR)
            post("log", "ok", f"💾 Backup saved: {dest}")

            # 2) selective reset
            result = dev.reset_guest(
                pkg, rotate_android_id=rotate, rotate_gaid=rotate, progress=progress
            )
            post("card_guest", key, None, "Guest ID: —")

            new_aid = result.get("new_android_id")
            if new_aid:
                post("android_id", new_aid)

            # 3) launch + watch
            if auto_launch:
                post("log", "info", f"🚀 Opening {meta['name']}…")
                if dev.launch(pkg):
                    post("log", "info",
                         "Tap the '👤 Guest' button on the game's login screen — a new guest ID will be created.")
                    post("watch_started", key)
                    old_for_cmp = old_uid or (result.get("old_guest") or {}).get("uid")
                    threading.Thread(
                        target=self._watch_worker, args=(key, dev, old_for_cmp, cancel),
                        daemon=True,
                    ).start()
                else:
                    post("log", "warn",
                         "Could not open the game automatically. Open it on the emulator yourself and tap 'Guest'.")
                    post("log", "ok", "Reset complete ✅")
            else:
                post("log", "ok", "Reset complete ✅ Now open the game and tap 'Guest'.")

        except ffcore.FFError as e:
            post("log", "err", f"❌ {e}")
        except Exception as e:  # pragma: no cover - defensive
            post("log", "err", f"❌ Unexpected error: {e}")
        finally:
            post("busy", key, False)

    def _watch_worker(self, key: str, dev: ffcore.Device, old_uid: str | None,
                      cancel: threading.Event) -> None:
        pkg = ffcore.APPS[key]["pkg"]
        try:
            status, info = dev.wait_guest_result(pkg, old_uid, timeout=WATCH_SECONDS, cancel=cancel)
        except Exception:
            status, info = "timeout", None
        if status == "cancelled" or cancel.is_set():
            return
        self.q.put(("guest_result", key, status, info.uid if info else None))

    # ------------------------------------------------------------------ drain
    def _drain(self) -> None:
        try:
            while True:
                ev = self.q.get_nowait()
                kind = ev[0]
                if kind == "log":
                    self.log(ev[1], ev[2])
                elif kind == "refresh_done":
                    self._apply_refresh(ev[1])
                elif kind == "busy":
                    self._set_busy(ev[1], ev[2])
                elif kind == "card_guest":
                    key, uid, text = ev[1], ev[2], ev[3]
                    self.guest_uids[key] = uid
                    self.cards[key]["guest"].configure(text=text, fg=MUTED if not uid else UIDC)
                elif kind == "android_id":
                    self.lbl_aid.configure(text=f"Android ID: {ev[1]}", fg=TEXT)
                elif kind == "watch_started":
                    key = ev[1]
                    self.cards[key]["guest"].configure(
                        text="⏳ Waiting for a new guest — tap 'Guest' in the game", fg=WARN)
                    self.log("info", f"⏳ Waiting for a new guest ID… (up to {WATCH_SECONDS // 60} minutes)")
                elif kind == "guest_result":
                    key, status, uid = ev[1], ev[2], ev[3]
                    if status == "new" and uid:
                        self.guest_uids[key] = uid
                        self.cards[key]["guest"].configure(text=f"🎉 New guest ID: {uid}", fg=OK)
                        self.log("uid", f"🎉 New guest ID created: {uid}")
                        self.log("ok", "Complete the remaining steps inside the game (name / tutorial).")
                        try:
                            self.root.bell()
                        except Exception:
                            pass
                    elif status == "same" and uid:
                        self.guest_uids[key] = uid
                        self.cards[key]["guest"].configure(
                            text=f"Guest ID: {uid} (the old one came back)", fg=WARN)
                        self.log("warn", f"The same guest ID ({uid}) came back. Garena mapped this device to the "
                                         "previous account — try INJECT / RESET GUEST again.")
                    else:
                        self.cards[key]["guest"].configure(
                            text="Guest ID: not detected yet", fg=MUTED)
                        self.log("warn",
                                 "No new guest ID was detected in time. Tap 'Guest' in the game, then click "
                                 "'⟳ Refresh' to see the current ID.")
        except queue.Empty:
            pass
        self.root.after(100, self._drain)

    # ------------------------------------------------------------------ misc
    def open_backups(self) -> None:
        try:
            BACKUP_DIR.mkdir(parents=True, exist_ok=True)
            os.startfile(str(BACKUP_DIR))  # type: ignore[attr-defined]
        except Exception as e:
            messagebox.showinfo("Backup Folder", f"{BACKUP_DIR}\n\n({e})", parent=self.root)

    def _on_close(self) -> None:
        for ev in self.cancel_events.values():
            ev.set()
        self.root.destroy()


def main() -> None:
    _enable_dpi_awareness()
    root = tk.Tk()
    App(root)
    root.mainloop()


if __name__ == "__main__":
    main()
