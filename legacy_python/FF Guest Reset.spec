# -*- mode: python ; coding: utf-8 -*-
"""PyInstaller spec for FF Guest Reset.

Build from this folder (UPX directory is passed on the command line):

    python -m PyInstaller --noconfirm --clean ^
        --upx-dir C:\\Users\\User\\ff_research\\upx\\upx-4.2.4-win64 ^
        "FF Guest Reset.spec"

The spec keeps only the Python modules this tool really needs and strips
Tcl/Tk data files (time zones, translations, legacy CJK encodings, test
packages) that the GUI never uses.  This keeps the single-file EXE small and
fast to start.
"""

import os

# Modules that the app never imports (also drops the 5 MB OpenSSL DLL chain
# that the uuid/hashlib modules would otherwise pull in).
EXCLUDES = [
    "ssl", "_ssl", "hashlib", "_hashlib", "hmac", "uuid", "socket", "email",
    "http", "xml", "xmlrpc", "decimal", "_decimal", "_pydecimal",
    "statistics", "fractions", "random", "logging", "pickle",
    "_pickle", "unittest", "doctest", "pydoc", "pydoc_data", "asyncio",
    "multiprocessing", "concurrent", "ftplib", "imaplib", "poplib", "smtplib",
    "telnetlib", "socketserver", "wsgiref", "dbm", "shelve", "mailbox",
    "zipapp", "ensurepip", "venv", "lib2to3", "distutils", "setuptools",
    "pip", "wheel", "test", "tkinter.test", "turtle", "turtledemo", "idlelib",
    "bz2", "lzma", "gzip", "tarfile", "csv", "platform", "select", "selectors",
]

# Tcl/Tk data that the GUI does not need.
DROP_DATA_PREFIXES = (
    "_tcl_data\\tzdata\\",     # clock time-zone database (609 files)
    "_tcl_data\\msgs\\",       # Tcl message translations
    "_tcl_data\\opt0.4\\",     # optional Tcl packages
    "_tcl_data\\http1.0\\",
    "_tk_data\\msgs\\",        # Tk message translations
    "tcl8\\8.5\\",             # Tcl 8.5 compatibility packages
    "tcl8\\8.4\\",
    "tcl8\\8.6\\http-2.9.8.tm",
)
DROP_ENCODINGS = {
    # legacy CJK encodings that are not Windows ANSI code pages
    # (cp932/cp936/cp949/cp950 and every cp*/iso8859* encoding are kept)
    "cns11643.enc", "euc-kr.enc", "ksc5601.enc", "big5.enc", "gb12345.enc",
    "gb2312.enc", "euc-cn.enc", "gb2312-raw.enc", "euc-jp.enc", "jis0208.enc",
    "jis0212.enc", "macJapan.enc", "shiftjis.enc", "gb1988.enc",
    "iso2022.enc", "iso2022-jp.enc", "iso2022-kr.enc",
}


def _keep_data(dest: str) -> bool:
    d = dest.replace("/", "\\")
    if d.startswith(DROP_DATA_PREFIXES):
        return False
    if d.startswith("_tcl_data\\encoding\\") and d.rsplit("\\", 1)[-1] in DROP_ENCODINGS:
        return False
    return True


a = Analysis(
    ["app.py"],
    pathex=[],
    binaries=[],
    datas=[],
    hiddenimports=[],
    hookspath=[],
    hooksconfig={},
    runtime_hooks=[],
    excludes=EXCLUDES,
    noarchive=False,
    optimize=2,
)

a.datas = [entry for entry in a.datas if entry[2] != "DATA" or _keep_data(entry[0])]

pyz = PYZ(a.pure)

exe = EXE(
    pyz,
    a.scripts,
    a.binaries,
    a.datas,
    [("O", None, "OPTION"), ("O", None, "OPTION")],
    name="FF Guest Reset",
    debug=False,
    bootloader_ignore_signals=False,
    strip=False,
    upx=True,
    upx_exclude=[],
    runtime_tmpdir=None,
    console=False,
    disable_windowed_traceback=False,
    argv_emulation=False,
    target_arch=None,
    codesign_identity=None,
    entitlements_file=None,
    uac_admin=True,
)
