"""Core logic for FF Guest Reset (Free Fire / Free Fire MAX on PC emulator).

Works with BlueStacks / MSI App Player (and any emulator whose adb exposes a
root-capable shell).  The reset is selective: it only removes the Garena/MSDK
guest-login data (prefs, shared-storage backup and the Android AccountManager
account) plus rotates device identifiers, so installed game files and the
downloaded game resources stay untouched.
"""
from __future__ import annotations

import html
import json
import os
import re
import subprocess
import threading
import time
from pathlib import Path
from typing import Callable, Optional

NO_WINDOW = 0x08000000 if os.name == "nt" else 0

APPS = {
    "ffmax": {
        "pkg": "com.dts.freefiremax",
        "name": "Free Fire MAX",
        "short": "FF MAX",
    },
    "ff": {
        "pkg": "com.dts.freefireth",
        "name": "Free Fire",
        "short": "FF",
    },
}

# Files that hold the Garena / MSDK guest account (inside /data/data/<pkg>/shared_prefs).
MSDK_PREFS = [
    "com.garena.msdk.persist.fallback.xml",
    "com.garena.msdk.token_cache.xml",
    "com.garena.msdk.SERVICE_PREF_crypto_v2.xml",
    "com.garena.msdk_crypto_v2.xml",
]

# Garena writes a copy of the guest credentials to the shared storage folder.
EXT_GUEST_DIR = "/sdcard/com.garena.msdk"

# AccountManager databases (credential-encrypted + device-encrypted, plus
# the pre-Android-8 location).  Garena stores the guest UID and password hash
# as an Android account of type "com.garena.msdk<appId><variant>".
ACCOUNT_DBS = [
    "/data/system_ce/0/accounts_ce.db",
    "/data/system_de/0/accounts_de.db",
    "/data/system/users/0/accounts.db",
]

SU_CANDIDATES = [
    "/system/xbin/bstk/su",  # BlueStacks / MSI App Player
    "su",                    # LDPlayer, MEmu, rooted emulators
    "/system/xbin/su",
    "/su/bin/su",
    "/system/bin/su",
]


class FFError(Exception):
    pass


# --------------------------------------------------------------------------- #
# ADB discovery
# --------------------------------------------------------------------------- #
def _running_emulator_dirs() -> list[Path]:
    """Return install folders of running emulator processes (Windows only)."""
    if os.name != "nt":
        return []
    ps = (
        "Get-Process -Name HD-Player,dnplayer,HD-Adb,Nox,MEmuPlayer,adb -ErrorAction SilentlyContinue "
        "| Select-Object -ExpandProperty Path -Unique"
    )
    try:
        p = subprocess.run(
            ["powershell", "-NoProfile", "-Command", ps],
            capture_output=True, text=True, timeout=10, creationflags=NO_WINDOW,
        )
        out = []
        for line in p.stdout.splitlines():
            line = line.strip()
            if line and Path(line).exists():
                out.append(Path(line).parent)
        return out
    except Exception:
        return []


def _which(name: str) -> Optional[str]:
    """Find an executable on PATH (small replacement for shutil.which)."""
    exts = [""]
    if os.name == "nt":
        pathext = os.environ.get("PATHEXT", ".EXE;.BAT;.CMD")
        exts = [""] + [e.strip().lower() for e in pathext.split(";") if e.strip()]
    for folder in os.environ.get("PATH", "").split(os.pathsep):
        folder = folder.strip().strip('"')
        if not folder:
            continue
        for ext in exts:
            for cand_name in {name, name + ext}:
                try:
                    cand = Path(folder) / cand_name
                    if cand.is_file():
                        return str(cand)
                except OSError:
                    pass
    return None


def _uuid4() -> str:
    """Return a random RFC-4122 version-4 UUID string (no uuid module needed)."""
    b = bytearray(os.urandom(16))
    b[6] = (b[6] & 0x0F) | 0x40
    b[8] = (b[8] & 0x3F) | 0x80
    h = bytes(b).hex()
    return f"{h[:8]}-{h[8:12]}-{h[12:16]}-{h[16:20]}-{h[20:]}"


def find_adb() -> Optional[str]:
    """Locate an adb executable (prefers the one shipped with the running emulator)."""
    env = os.environ.get("FFG_ADB")
    if env and Path(env).exists():
        return env

    for d in _running_emulator_dirs():
        for n in ("HD-Adb.exe", "adb.exe", "nox_adb.exe"):
            c = d / n
            if c.exists():
                return str(c)

    candidates = [
        r"C:\Program Files\BlueStacks_msi5\HD-Adb.exe",
        r"C:\Program Files\BlueStacks_nxt\HD-Adb.exe",
        r"C:\Program Files\BlueStacks\HD-Adb.exe",
        r"C:\Program Files (x86)\BlueStacks_nxt\HD-Adb.exe",
        r"C:\Program Files (x86)\BlueStacks\HD-Adb.exe",
        r"C:\LDPlayer\LDPlayer9\adb.exe",
        r"C:\LDPlayer\LDPlayer64\adb.exe",
        r"C:\LDPlayer\LDPlayer4.0\adb.exe",
        r"C:\Program Files\Microvirt\MEmu\adb.exe",
        r"C:\Program Files (x86)\Nox\bin\nox_adb.exe",
        r"C:\Program Files\Nox\bin\nox_adb.exe",
    ]
    for c in candidates:
        if Path(c).exists():
            return c
    for name in ("adb", "HD-Adb", "adb.exe"):
        w = _which(name)
        if w:
            return w
    return None


# --------------------------------------------------------------------------- #
# ADB wrapper
# --------------------------------------------------------------------------- #
class Adb:
    def __init__(self, exe: str):
        self.exe = exe

    def _run(self, args: list[str], timeout: float = 30, text: bool = True):
        try:
            p = subprocess.run(
                [self.exe, *args],
                capture_output=True, timeout=timeout,
                creationflags=NO_WINDOW,
            )
        except FileNotFoundError:
            raise FFError(f"adb not found: {self.exe}")
        except subprocess.TimeoutExpired:
            raise FFError("adb command timed out")
        if text:
            return p.returncode, p.stdout.decode("utf-8", "replace"), p.stderr.decode("utf-8", "replace")
        return p.returncode, p.stdout, p.stderr

    @staticmethod
    def parse_devices(out: str) -> list[tuple[str, str]]:
        res = []
        for line in out.splitlines()[1:]:
            parts = line.split()
            if len(parts) >= 2:
                res.append((parts[0], parts[1]))
        return res

    def devices(self) -> list[tuple[str, str]]:
        rc, out, err = self._run(["devices"])
        return self.parse_devices(out)

    def shell(self, serial: str, cmd: str, timeout: float = 60):
        return self._run(["-s", serial, "shell", cmd], timeout=timeout)

    def exec_out(self, serial: str, cmd: str, timeout: float = 120):
        return self._run(["-s", serial, "exec-out", cmd], timeout=timeout, text=False)

    def pull(self, serial: str, remote: str, local: str, timeout: float = 120):
        return self._run(["-s", serial, "pull", remote, local], timeout=timeout)


# --------------------------------------------------------------------------- #
# Device helpers
# --------------------------------------------------------------------------- #
class GuestInfo:
    """Guest credentials stored by MSDK in the app's own preferences."""
    __slots__ = ("uid", "password", "openid")

    def __init__(self, uid: Optional[str] = None, password: Optional[str] = None,
                 openid: Optional[str] = None):
        self.uid = uid
        self.password = password
        self.openid = openid

    @property
    def found(self) -> bool:
        return bool(self.uid)

    def as_dict(self) -> dict:
        return {"guest_uid": self.uid, "guest_password": self.password, "openid": self.openid}


def _sql_text(s: str) -> str:
    """Encode a Python string as a SQLite char(...) expression (no quotes needed)."""
    return "char(" + ",".join(str(b) for b in s.encode("utf-8")) + ")"


class Device:
    """A connected emulator / android device that we can access as root."""

    def __init__(self, adb: Adb, serial: str, su: str):
        self.adb = adb
        self.serial = serial
        self.su = su

    # -- low level ---------------------------------------------------------- #
    def sh(self, cmd: str, timeout: float = 60):
        return self.adb.shell(self.serial, cmd, timeout=timeout)

    def root_sh(self, cmd: str, timeout: float = 60):
        """Run a shell command as root.  `cmd` must not contain single quotes."""
        if "'" in cmd:
            raise ValueError("root_sh command must not contain single quotes")
        return self.adb.shell(self.serial, f"{self.su} -c '{cmd}'", timeout=timeout)

    def root_cat(self, path: str) -> Optional[str]:
        rc, out, err = self.root_sh(f"cat {path}")
        if rc == 0 and out and "No such file" not in err:
            return out
        return None

    def _reconnect_adb(self) -> None:
        """Best-effort ADB reconnect (used after an Android framework restart)."""
        try:
            self.adb._run(["disconnect"], timeout=10)
        except Exception:
            pass
        deadline = time.time() + 25.0
        while time.time() < deadline:
            try:
                self.adb._run(["wait-for-device"], timeout=25)
                rc, out, err = self.adb._run(["devices"], timeout=8)
                if any(s == self.serial and st == "device"
                       for s, st in Adb.parse_devices(out)):
                    return
            except Exception:
                pass
            time.sleep(1.0)

    # -- info --------------------------------------------------------------- #
    def package_installed(self, pkg: str) -> bool:
        rc, out, err = self.sh(f"pm path {pkg}")
        return rc == 0 and "package:" in out

    def package_version(self, pkg: str) -> str:
        rc, out, err = self.sh(f"dumpsys package {pkg} | grep -m1 versionName")
        m = re.search(r"versionName=(\S+)", out)
        return m.group(1) if m else ""

    def android_id(self) -> str:
        rc, out, err = self.sh("settings get secure android_id")
        return out.strip()

    def get_guest(self, pkg: str) -> GuestInfo:
        info = GuestInfo()
        data = self.root_cat(f"/data/data/{pkg}/shared_prefs/com.garena.msdk.persist.fallback.xml")
        if data:
            m = re.search(r'name="com\.garena\.msdk\.guest_uid">([^<]+)<', data)
            if m:
                info.uid = m.group(1)
            m = re.search(r'name="com\.garena\.msdk\.guest_password">([^<]+)<', data)
            if m:
                info.password = m.group(1)
        tok = self.root_cat(f"/data/data/{pkg}/shared_prefs/com.garena.msdk.token_cache.xml")
        if tok:
            txt = html.unescape(tok)
            m = re.search(r'"openId"\s*:\s*"([0-9a-fA-F]+)"', txt)
            if m:
                info.openid = m.group(1)
        return info

    # -- external garena folder --------------------------------------------- #
    def _ext_guest_files(self) -> list[tuple[str, str]]:
        """Return [(filename, content)] of guest*.dat files in /sdcard/com.garena.msdk."""
        rc, out, err = self.root_sh(f"ls -1 {EXT_GUEST_DIR} 2>/dev/null")
        files = []
        for name in out.splitlines():
            name = name.strip()
            if re.fullmatch(r"guest\d+\.dat", name):
                rc2, data, err2 = self.root_sh(f"cat {EXT_GUEST_DIR}/{name}")
                files.append((name, data))
        return files

    @staticmethod
    def _ext_uid(content: str) -> Optional[str]:
        try:
            j = json.loads(content)
            return j.get("guest_account_info", {}).get("com.garena.msdk.guest_uid")
        except Exception:
            m = re.search(r'"com\.garena\.msdk\.guest_uid"\s*:\s*"(\d+)"', content)
            return m.group(1) if m else None

    # -- AccountManager (the real persistent guest store) --------------------- #
    def _account_types_for_pkg(self, pkg: str) -> set[str]:
        """Account types registered by the game's authenticator (from dumpsys account)."""
        types: set[str] = set()
        try:
            rc, out, err = self.sh("dumpsys account", timeout=30)
        except Exception:
            out = ""
        for m in re.finditer(
            r"AuthenticatorDescription \{type=([^}]+)\}, ComponentInfo\{([^/]+)/", out
        ):
            atype, comp = m.group(1), m.group(2)
            if comp == pkg and atype.startswith("com.garena.msdk"):
                types.add(atype)
        if not types:
            # Fallback for BlueStacks Free Fire packages.
            if pkg.endswith("freefiremax"):
                types.add("com.garena.msdk100067max")
            else:
                types.add("com.garena.msdk100067")
        return types

    def _account_rows(self) -> list[tuple[str, str, str, str]]:
        """Return [(db_path, id, name, type)] for all rows in the account DBs."""
        rows: list[tuple[str, str, str, str]] = []
        rc, out, err = self.root_sh(
            "for db in " + " ".join(ACCOUNT_DBS) + "; do "
            "if [ -f \"$db\" ]; then "
            "echo DB:$db; sqlite3 \"$db\" \"select _id||char(124)||name||char(124)||type from accounts\" 2>/dev/null; "
            "fi; done",
            timeout=30,
        )
        if rc != 0:
            return rows
        db = ""
        for line in out.splitlines():
            line = line.strip()
            if line.startswith("DB:"):
                db = line[3:]
                continue
            parts = line.split("|")
            if db and len(parts) == 3 and parts[0].isdigit():
                rows.append((db, parts[0], parts[1], parts[2]))
        return rows

    def _garena_rows_for_pkg(self, pkg: str) -> list[tuple[str, str, str, str]]:
        types = self._account_types_for_pkg(pkg)
        rows = []
        for row in self._account_rows():
            atype = row[3]
            if not atype.startswith("com.garena.msdk"):
                continue
            is_max_type = "max" in atype
            is_max_pkg = pkg.endswith("freefiremax")
            if atype in types or is_max_type == is_max_pkg:
                rows.append(row)
        return rows

    def _delete_garena_accounts(self, pkg: str) -> list[str]:
        """Delete this package's Garena account rows from every account DB.

        Must be called while the Android framework is stopped (see
        _restart_framework).  Returns the account names that were removed.
        """
        types = self._account_types_for_pkg(pkg)
        rows = self._garena_rows_for_pkg(pkg)
        all_types = sorted(types | {r[3] for r in rows})
        if not all_types:
            return []
        removed_names = sorted({r[2] for r in rows})
        in_clause = ",".join(_sql_text(t) for t in all_types)
        for db in ACCOUNT_DBS:
            try:
                self.root_sh(
                    f"if [ -f {db} ]; then sqlite3 {db} "
                    f"\"delete from accounts where type in ({in_clause});\"; fi",
                    timeout=30,
                )
            except Exception:
                continue
        return removed_names

    def _stop_framework(self) -> None:
        """Stop the Android framework (zygote/system_server)."""
        try:
            self.root_sh("stop", timeout=15)
        except Exception:
            pass
        # Wait until zygote is stopped (adb may briefly drop; reconnect).
        for _ in range(15):
            time.sleep(0.7)
            try:
                rc, out, err = self.sh("getprop init.svc.zygote", timeout=8)
                if "stopped" in out:
                    return
            except Exception:
                self._reconnect_adb()

    def _start_framework(self) -> None:
        """Start the Android framework again and wait until it is fully up."""
        for _ in range(3):
            try:
                rc, out, err = self.root_sh("start", timeout=15)
                if rc == 0 or "closed" in (err or ""):
                    break
            except Exception:
                pass
            self._reconnect_adb()
            time.sleep(1.0)
        deadline = time.time() + 110.0
        while time.time() < deadline:
            time.sleep(2.0)
            try:
                rc, out, err = self.sh(
                    "getprop init.svc.zygote; service check activity; pm path android",
                    timeout=12,
                )
            except Exception:
                self._reconnect_adb()
                continue
            if rc != 0 or "error: closed" in err or "device offline" in err:
                self._reconnect_adb()
                continue
            if ("running" in out and "Service activity: found" in out
                    and "package:" in out):
                time.sleep(2.0)
                return
        raise FFError("Android framework did not come back after the account cleanup")

    def _restart_framework(self, between: Optional[Callable[[], None]] = None) -> None:
        """Restart the Android framework, optionally running `between` while stopped."""
        self._stop_framework()
        if between is not None:
            between()
        self._start_framework()

    # -- backup -------------------------------------------------------------- #
    def backup(self, pkg: str, backups_root: Path) -> Path:
        """Backup guest prefs + external guest file + account row info locally."""
        ts = time.strftime("%Y%m%d_%H%M%S")
        dest = backups_root / f"{pkg}_{ts}"
        dest.mkdir(parents=True, exist_ok=True)
        tmp_tar = f"/data/local/tmp/ffg_backup_{ts}.tgz"

        rc, out, err = self.root_sh(
            f"tar -czf {tmp_tar} -C /data/data/{pkg} shared_prefs && chmod 644 {tmp_tar}"
        )
        ok = False
        if rc == 0:
            r2, o2, e2 = self.adb.pull(self.serial, tmp_tar, str(dest / "shared_prefs.tar.gz"))
            ok = r2 == 0 and (dest / "shared_prefs.tar.gz").exists()
        self.root_sh(f"rm -f {tmp_tar}")
        if not ok:
            raise FFError("Could not back up shared_prefs (tar/pull failed)")

        # external guest*.dat
        ext = self._ext_guest_files()
        if ext:
            ext_dir = dest / "garena_ext"
            ext_dir.mkdir(exist_ok=True)
            for name, content in ext:
                (ext_dir / name).write_text(content, encoding="utf-8")

        # account rows info (no secrets beyond what's already in prefs backup)
        try:
            acct_rows = self._garena_rows_for_pkg(pkg)
        except Exception:
            acct_rows = []
        if acct_rows:
            (dest / "garena_accounts.txt").write_text(
                "\n".join(f"{db}\t{name}\t{atype}" for db, _id, name, atype in acct_rows),
                encoding="utf-8",
            )

        info = {
            "package": pkg,
            "backed_up_at": ts,
            "guest": self.get_guest(pkg).as_dict(),
        }
        (dest / "info.json").write_text(json.dumps(info, indent=2), encoding="utf-8")
        return dest

    # -- reset ---------------------------------------------------------------- #
    def new_android_id(self) -> str:
        old = self.android_id().lower()
        while True:
            new = os.urandom(8).hex()
            if new != old:
                break
        self.sh(f"settings put secure android_id {new}")
        cur = self.android_id().lower()
        if cur != new:
            raise FFError("Could not change Android ID")
        return new

    def _clean_playerprefs(self, pkg: str) -> bool:
        """Remove cached account / device keys from the game's own playerprefs.

        Only three keys are removed (OpenID, RNM_FIREBASE_USER_ID, AND_DEV_ID_0);
        the rest of the player settings (sensitivity, HUD, etc.) stay intact.
        """
        path = f"/data/data/{pkg}/shared_prefs/{pkg}.v2.playerprefs.xml"
        rc, out, err = self.root_sh(f"stat -c %u:%g {path} 2>/dev/null")
        owner = out.strip()
        if rc != 0 or ":" not in owner:
            return False
        cmd = (
            f'sed -i "/name=.*OpenID/d; /name=.*RNM_FIREBASE_USER_ID/d; /name=.*AND_DEV_ID_0/d" {path} '
            f'&& chown {owner} {path} && chmod 660 {path}'
        )
        rc, out, err = self.root_sh(cmd)
        return rc == 0

    def _rotate_gaid(self) -> Optional[str]:
        """Give Google Play services a fresh Advertising ID (best effort)."""
        adid_path = "/data/data/com.google.android.gms/shared_prefs/adid_settings.xml"
        rc, out, err = self.root_sh(f"stat -c %u:%g {adid_path} 2>/dev/null")
        owner = out.strip()
        if rc != 0 or ":" not in owner:
            return None
        rc, out, err = self.root_sh(f"cat {adid_path}")
        m = re.search(r'<string name="adid_key">([^<]+)</string>', out)
        if not m:
            return None
        old = m.group(1)
        new = _uuid4()
        try:
            self.sh("am force-stop com.google.android.gms")
        except Exception:
            pass
        time.sleep(0.5)
        rc, out, err = self.root_sh(
            f'sed -i "s/{old}/{new}/" {adid_path} && chown {owner} {adid_path} && chmod 660 {adid_path}'
        )
        if rc != 0:
            return None
        return new

    def reset_guest(
        self,
        pkg: str,
        rotate_android_id: bool = True,
        rotate_gaid: bool = True,
        progress: Optional[Callable[[str, str], None]] = None,
    ) -> dict:
        """Selectively reset the guest login for `pkg` (game files untouched).

        Removes all three places where MSDK keeps the guest credentials:
          1) shared_prefs (com.garena.msdk.persist.fallback, token cache, crypto)
          2) /sdcard/com.garena.msdk/guest<id>.dat
          3) the Android AccountManager account (accounts_ce.db / accounts_de.db)

        The AccountManager account is the one that used to bring the old guest
        UID back; removing it requires a short Android framework restart.
        """
        def say(msg: str, level: str = "info"):
            if progress:
                progress(level, msg)

        if not self.package_installed(pkg):
            raise FFError(f"{pkg} is not installed on this emulator")

        old = self.get_guest(pkg)
        if old.found:
            say(f"Current guest UID: {old.uid}")
        else:
            say("No stored guest UID in app prefs yet")

        # 1) stop the game
        say("Stopping the game (game files and downloaded data stay intact)...")
        self.sh(f"am force-stop {pkg}")
        time.sleep(1.0)

        # 2) remove the internal MSDK account prefs
        pref_paths = " ".join(f"/data/data/{pkg}/shared_prefs/{n}" for n in MSDK_PREFS)
        rc, out, err = self.root_sh(f"rm -f {pref_paths}")
        if rc not in (0, 1):
            raise FFError("Failed to remove guest preferences")
        say("Removed MSDK guest prefs (fallback / token cache / crypto)", "ok")

        # 3) remove the external guest<id>.dat fallback *for this account*
        removed_ext = []
        for name, content in self._ext_guest_files():
            uid = self._ext_uid(content)
            if old.uid is None or uid == old.uid:
                self.root_sh(f"rm -f {EXT_GUEST_DIR}/{name}")
                removed_ext.append(name)
        if removed_ext:
            say("Removed shared-storage guest backup: " + ", ".join(removed_ext), "ok")

        # 4) drop cached account / device keys from the game's playerprefs
        cleaned = self._clean_playerprefs(pkg)
        if cleaned:
            say("Removed cached account keys (OpenID / Firebase UID / device ID) from playerprefs", "ok")
        else:
            say("playerprefs not found - skipped that step", "warn")

        # 5) remove the Garena account from Android AccountManager
        accounts_removed: list[str] = []
        try:
            acct_rows = self._garena_rows_for_pkg(pkg)
        except Exception:
            acct_rows = []
        if acct_rows:
            names = ", ".join(sorted({r[2] for r in acct_rows}))
            say(f"Found saved Garena account in Android AccountManager ({names})")
            say("Clearing it and restarting the Android framework (~20-40s)...")

            def _drop_accounts() -> None:
                accounts_removed.extend(self._delete_garena_accounts(pkg))

            self._restart_framework(between=_drop_accounts)
            left = self._garena_rows_for_pkg(pkg)
            if left:
                raise FFError("Could not remove the Garena account from Android AccountManager")
            say(
                "Removed Garena account from Android AccountManager: "
                + ", ".join(accounts_removed),
                "ok",
            )
        else:
            say("No Garena account stored in Android AccountManager")

        # 6) fresh Google Advertising ID (so Garena sees a new device)
        new_gaid = None
        if rotate_gaid:
            try:
                new_gaid = self._rotate_gaid()
            except Exception:
                new_gaid = None
            if new_gaid:
                say(f"Google Advertising ID rotated -> {new_gaid}", "ok")
            else:
                say("Could not rotate Google Advertising ID (step skipped)", "warn")

        # 7) rotate Android ID so Garena treats this as a new device
        new_aid = None
        if rotate_android_id:
            new_aid = self.new_android_id()
            say(f"Android ID rotated -> {new_aid}", "ok")

        say("Guest reset complete", "ok")
        return {
            "old_guest": old.as_dict(),
            "new_android_id": new_aid,
            "new_gaid": new_gaid,
            "removed_ext": removed_ext,
            "playerprefs_cleaned": cleaned,
            "accounts_removed": accounts_removed,
        }

    # -- launch / watch ------------------------------------------------------- #
    def launch(self, pkg: str) -> bool:
        for attempt in range(2):
            try:
                rc, out, err = self.sh(
                    f"monkey -p {pkg} -c android.intent.category.LAUNCHER 1", timeout=40
                )
            except Exception:
                time.sleep(2.0)
                continue
            if "Events injected" in out:
                return True
            time.sleep(2.0)
        return False

    def wait_guest_result(
        self,
        pkg: str,
        old_uid: Optional[str],
        timeout: float = 240.0,
        cancel: Optional[threading.Event] = None,
        poll: float = 2.0,
    ) -> tuple[str, Optional[GuestInfo]]:
        """Watch for the result after the reset / Guest tap.

        Returns (status, guest):
          "new"       - a new guest UID appeared
          "same"      - the old guest UID came back
          "timeout"   - nothing appeared in time
          "cancelled" - watcher was cancelled
        """
        end = time.time() + timeout
        same_since: Optional[float] = None
        while time.time() < end:
            if cancel is not None and cancel.is_set():
                return "cancelled", None
            try:
                info = self.get_guest(pkg)
            except Exception:
                info = GuestInfo()
            if info.found:
                if old_uid is None or info.uid != old_uid:
                    return "new", info
                if same_since is None:
                    same_since = time.time()
                elif time.time() - same_since >= 6.0:
                    return "same", info
            else:
                same_since = None
            time.sleep(poll)
        return "timeout", None


# --------------------------------------------------------------------------- #
# High level manager
# --------------------------------------------------------------------------- #
class FFManager:
    def __init__(self, backups_root: Path):
        self.backups_root = Path(backups_root)
        self.adb_path: Optional[str] = None
        self.adb: Optional[Adb] = None
        self.device: Optional[Device] = None
        self.error: Optional[str] = None

    def connect(self) -> Optional[Device]:
        """(Re)connect: find adb, pick a device, detect root."""
        self.error = None
        self.adb_path = find_adb()
        if not self.adb_path:
            self.error = "adb not found - is MSI App Player / BlueStacks running?"
            self.adb = None
            self.device = None
            return None
        self.adb = Adb(self.adb_path)
        try:
            devs = self.adb.devices()
        except FFError as e:
            self.error = str(e)
            return None
        online = [s for s, st in devs if st == "device"]
        if not online:
            self.error = "No emulator connected - start MSI App Player / BlueStacks"
            self.device = None
            return None
        for serial in online:
            su = self._detect_su(serial)
            if su:
                self.device = Device(self.adb, serial, su)
                return self.device
        self.error = "Root (su) not found - enable Root access in the emulator settings"
        self.device = None
        return None

    def _detect_su(self, serial: str) -> Optional[str]:
        assert self.adb is not None
        for su in SU_CANDIDATES:
            try:
                rc, out, err = self.adb.shell(serial, f"{su} -c id", timeout=20)
            except FFError:
                continue
            if "uid=0" in out:
                return su
        return None
