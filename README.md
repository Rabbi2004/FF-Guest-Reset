# FF Guest Reset

A native Windows desktop tool that resets the **guest account** of **Free Fire MAX**
(`com.dts.freefiremax`) and **Free Fire** (`com.dts.freefireth`) running in
MSI App Player / BlueStacks, so the game creates a **fresh guest ID**.

It is a selective reset: installed game files, maps and downloaded resources are
**not** deleted — only the guest login data and cached account keys are removed.

The application is written in **C++20** (Win32 + Direct2D + DirectWrite, no runtime
dependencies) and ships as a single signed-release EXE with a modern dark interface,
a verified pre-reset backup system and signed online auto-updates.

---

## Features

- **Free Fire MAX and Free Fire side by side** — each has its own Reset button,
  current guest ID, install status and version. A game that is not installed is
  shown as *Not installed* and cannot be reset.
- **Verified backup before every reset** — guest data is exported, hashed and
  re-verified before anything on the device is touched. If the backup cannot be
  written or verified, the reset is cancelled and nothing is changed.
- **Unique, self-describing backup folders** — named after package, guest ID and
  timestamp. Existing backups are never overwritten.
- **Complete selective reset** — stops the game, clears MSDK guest prefs, removes the
  Garena account from Android's AccountManager, restarts the framework and (optionally)
  reopens the game and detects the new guest ID.
- **Android ID is never changed** — every reset keeps the emulator's Android ID
  untouched (shown in the header as *Android ID kept*). Some emulators regenerate the
  Android ID when the framework restarts; the reset compares it afterwards and writes
  the original value back, so only the guest identity is replaced.
- **Options** — *Auto-open game after reset* and *Rotate advertising ID (GAID)*
  (off by default).
- **Activity log** — timestamped, colour-coded, smoothly scrollable, with Copy and
  Clear.
- **Signed online updates** — checks an embedded default feed URL (e.g. GitHub
  Releases) for a newer *ECDSA P-256 signed* manifest, shows release notes, downloads
  over HTTPS and installs after verifying size, SHA-256 and signature. Settings, logs
  and guest backups are kept.
- **Update popup + blinking red light** — when a newer update is detected, a
  *“New update coming!”* popup slides in at the top of the window, closes itself after
  a few seconds (and every launch or every 5 minutes it appears again while the update
  is still available). The **Check for updates** button in the footer shows a blinking
  red light and periodic silent checks run every 5 minutes.
- **Old Guest ID Login (Settings)** — every reset keeps the old guest ID in the Backup
  folder. Open **Settings → Old Guest ID** (sidebar), pick a saved guest ID or type its
  UID and password, and the EXE restores that guest profile on the emulator and opens
  the game logged in as that old guest ID. The current guest is backed up first, so
  switching back is always possible.
- **Guest Farm** — automatically create new guest IDs one after another: each cycle
  backs up the current guest, resets it, opens the game, auto-taps the Guest login
  spot until the new guest ID appears, types the next name of an optional series
  (`Rajshahi-041`, `Rajshahi-042`, …), taps through the intro screens (a fresh guest
  already owns and has equipped the default character **Dimitri**) and saves the ID,
  its configuration file and a proof screenshot to a folder
  (`%USERPROFILE%\FF_Guest_Reset_Guest_IDs\guest_ids.csv` +
  `<name> Configuration.txt` / `guest_<uid>.txt` + `<name> proof.png`).
- **Custom logos** — drop PNG files into `resources\` to brand the EXE icon, title bar,
  both game cards and the update banner / update dialog (drawn artwork is used as a
  fallback when a file is absent).
- **Settings** — two-pane dialog with a sidebar: **General** (backup folder, update
  feed URL, update and reset behaviour) and **Old Guest ID** (restore and log back in
  to any guest ID saved in the Backup folder); stored in
  `%APPDATA%\FFGuestReset\config.json`.
- **Compact fixed-size desktop UI** — custom borderless window locked to one compact
  size (660×500 logical, DPI-scaled; cannot be resized or maximised), continuous
  ambient animations (drifting background glows, accent sweeps, breathing status
  indicators, button sheen and hover/press feedback, premium hover FX (magic
  stardust sparks, electric arcs, crystal shimmer) on every button, staggered
  entrance) and a
  DPI-aware (Per-Monitor V2) graphite/amber theme.
- **Cinematic Rajshahi startup** — a time- and weather-aware welcome screen: the sky
  follows the real Asia/Dhaka clock and a NOAA solar model for Rajshahi (dawn,
  morning, midday, afternoon, sunset, evening, night, midnight), while live
  Open-Meteo observations (fog, dew, cloud, rain, thunderstorm, temperature,
  visibility, humidity) drive fog banks, rain, stars, moonlight and Padma river
  reflections.  Observations are cached for offline launches (with a monthly
  climate fallback) and fetching never delays startup.
- **Voice confirmation** — when a guest reset completes, the Windows speech engine
  says *“Guest reset done”* out loud.

---

## Requirements

- Windows 10 or 11, 64-bit.
- MSI App Player / BlueStacks 5 (other emulators may work if `adb` is found).
- **Root access enabled** in the emulator: *Settings → Advanced → Root access*.
- Free Fire MAX and/or Free Fire installed in the emulator.
- Administrator rights — the release EXE requests elevation via UAC
  (`requireAdministrator` manifest).
- Internet access only for online update checks.

---

## How to use

1. Start MSI App Player / BlueStacks and let it finish booting. Launching the game
   once is recommended.
2. Run **`FF Guest Reset.exe`** and accept the UAC prompt.
3. The app connects automatically. The status pill at the top left shows
   `Emulator connected · emulator-5554 · rooted`; the chip next to it shows the
   emulator's locked `Android ID kept · <id>`, and the cards show each game's
   install state, version and current guest ID. Press **Refresh** (or **F5**) to
   reconnect at any time.
4. Optionally adjust the two options:
   - **Auto-open game after reset** — launches the game afterwards and watches for
     the new guest ID (up to 150 seconds).
   - **Rotate advertising ID (GAID)** — optional (off by default). Generates a new
     Google Advertising ID on every reset. The Android ID is never changed by a reset.
5. Click **Reset Guest ID** on the Free Fire MAX or Free Fire card.
   A confirmation dialog lists exactly what will happen, including the current
   guest ID.
6. Press **Back up & Reset**. The app then automatically:
   1. **Backs up and verifies** the guest data into the Backup folder (see
      [Backups](#backups)). If this fails the reset stops here — nothing is changed.
   2. Force-stops the game (game files and downloaded data stay intact).
   3. Removes the Garena MSDK guest preferences (`com.garena.msdk.*` prefs) and the
      shared-storage guest copy (`/sdcard/com.garena.msdk/guest*.dat`).
   4. Removes the cached account keys from the game's player prefs
      (`OpenID`, `RNM_FIREBASE_USER_ID`, `AND_DEV_ID_0`).
   5. Removes the saved Garena account for that game from Android's **AccountManager**
      and restarts the Android framework (~20–40 s). The Garena account of the other
      game and any Google accounts are left untouched.
   6. **Protects the Android ID:** right after the framework restart it is read again;
      if the emulator regenerated it, the original value is written back and verified
      (log: `Android ID restored: <id>`).
   7. Rotates the Google Advertising ID (GAID) only if enabled; otherwise the step is
      skipped. The log confirms with `Android ID kept unchanged: <id>`.
   8. Reopens the game and waits for the new guest ID (if enabled).
7. On the game's login screen tap **Guest** (if the game has not logged in by
   itself). The card and the log then show the new ID, e.g.
   `Free Fire MAX: new guest ID created → 8625834874`.

### Notes and limitations

- **Game files are kept.** Only guest login data and cached account keys are removed.
- **Android ID is kept; only the GAID can change** — the emulator's Android ID stays
  identical across resets. The advertising ID is emulator-wide, so other apps in
  the same emulator see the new GAID too.
- **The same guest ID can come back** if Garena's server still maps the device to the
  old guest. Tap **Reset Guest ID** again (or use a fresh emulator instance). The
  server makes the final decision; a new ID is not guaranteed on every attempt.
- If the new-guest watcher times out, log in as Guest in the game manually; the app
  keeps working normally and Refresh picks up the new ID.
- Use this tool only on your own emulator/device. You are responsible for complying
  with Garena's Terms of Service.

---

## Guest Farm

Click **Guest Farm** in the options strip (the full-width row under the two toggles) to
open the Guest Farm dialog. It creates new guest IDs automatically, one after another,
and saves every new ID to a folder.

Dialog options:

| Field | Meaning |
| --- | --- |
| Game to farm | Free Fire MAX or Free Fire. |
| Guest IDs to create | How many new guest IDs to create (`0` = keep going until you press Stop). |
| Auto-tap the Guest login button | While waiting for the new guest ID, tap the login screen at the marked spot (using `adb shell input tap`) so the game creates the guest account. |
| Tap X (% width) / Tap Y (% height) | Position of the **Guest** button on the game's login screen as a percentage of the emulator screen (defaults 43 % × 89 %, measured on 1600×900). |
| Name series | Prefix for the in-game nickname typed for every new guest, for example `Rajshahi-`. Leave it empty to keep guests unnamed. |
| First number | First number of the series (`41` with the prefix `Rajshahi-` gives `Rajshahi-041`, then `Rajshahi-042`, …). |
| Open folder | Opens the folder where farmed IDs are saved. |

Each cycle:

1. Takes a verified backup of the current guest (same as a normal reset).
2. Resets the guest identity (Android ID is never changed; GAID only if enabled).
3. Opens the game and polls for the new guest ID for up to 150 s.
4. With auto-tap on, taps the configured spot every 5 s (starting 22 s after launch).
5. With a name series set, taps the nickname field, clears the suggested name, types
   the next name, confirms with **LET'S GO!** (twice — the first tap only closes the
   keyboard), picks the experience card, presses **START** and confirms the welcome
   dialog, then takes a screenshot as proof. A fresh guest already owns and has
   equipped the default character **Dimitri**, so nothing has to be claimed.
6. Writes the new guest ID to the folder and starts the next cycle.

Farmed IDs are validated as digits-only and de-duplicated against the CSV.

### Guest ID folder layout

Default folder: `%USERPROFILE%\FF_Guest_Reset_Guest_IDs` (override with
`FFGR_GUEST_IDS_DIR` or the `guest_ids_dir` config key).

```
<Guest IDs folder>\
  guest_ids.csv                 one row per guest: uid,password,openid,package,app_name,created_at,nickname,level
  Rajshahi-041 Configuration.txt   readable copy: guest_name, guest_uid, guest_password, openid, package, game, created_at, level
  Rajshahi-041 proof.png       screenshot taken right after the name was typed and claimed
  guest_<uid>.txt              same readable copy for guests that were left unnamed
```

Every saved ID therefore has a configuration file whose name starts with the Guest ID
name it belongs to, so ID and configuration can always be matched.

### Notes

- The tap spot depends on the emulator resolution, game version and login screen
  layout. If a cycle times out, adjust **Tap X / Tap Y** (for example take a
  screenshot with `adb exec-out screencap -p > screen.png` and measure the Guest
  button position) and try again.
- Stop the farm with **Stop farm** in the dialog; the current step finishes first.
  Other actions (Reset, Refresh, Old Guest login, updates) are blocked while the farm
  runs.
- The game never tells the app which screen it is on, so naming is a run of timed taps
  at measured screen positions. The proof screenshot next to each ID is how you confirm
  a name really landed; adjust the positions if it does not. It is captured while the
  welcome dialog is still open — that dialog sits in the middle, so the name badge in the
  top-left corner is readable, whereas the Newbie Corner and Awesome Rewards popups that
  follow it cover the badge within a second or two.
- **Settings → Old Guest ID** lists every saved UID together with the nickname and the
  account level recorded for that exact UID in `guest_ids.csv` (captions UID / NICKNAME /
  LEVEL / SAVED ON / GAME keep the columns aligned). Backups that predate naming show a
  dash instead of a guessed value.
- The level is **read off the proof screenshot**, not requested from anywhere. Garena
  publishes no authorized API for it and the number exists neither in the game's local
  data nor in the backup snapshots, so the only honest source is the lobby avatar badge
  itself. When a named guest is saved, the app crops that badge out of the PNG, binarises
  it, splits it into one column per digit and matches each against built-in digit
  templates; the number it reads is stored in the CSV and shown as `Lv N`. Anything
  ambiguous — a popup over the badge, an unreadable glyph — is stored as unknown and shows
  a dash rather than a guess, and guests farmed before this existed stay a dash until they
  are farmed again.
- The character card in **Newbie Preset** is a toggle, not a claim button: tapping a
  character that is already equipped unequips it. That is why the farm does not tap
  there — every fresh guest ships with Maxim, **Dimitri**, Thiva and Sonia granted and
  equipped.
- Verified end to end on MSI App Player (1600×900): backup → reset → launch → auto-tap
  → new guest ID → typed name (checked in the proof screenshot) → saved record. Allow
  roughly 4–6 minutes per named guest ID; most of it is the Android framework restart
  after the account cleanup.
- The dialog UI is screenshot-tested offline with `tools\qa_farm.ps1`, which runs the
  test build with `FFGR_OFFLINE=1` so the emulator is never contacted.

---

## Backups

Backups are written **before** any change on the device, into the configured Backup
folder (default: `%USERPROFILE%\FF_Guest_Reset_Backups`, click the **Backups** chip in
the footer to open it).

### Folder layout

```
<Backup folder>\
  com.dts.freefiremax_8621570961_20261227-223214\
    info.json               guest UID, password, OpenID (also readable by the old Python build)
    shared_prefs.tar.gz     all shared_prefs XML files captured before the reset
    garena_ext\             /data/data/<pkg>/files/garena_ext\guest*.dat (if present)
    garena_accounts.txt     dump of the AccountManager rows removed for this game
    backup_manifest.json    schema 2 manifest: package, IDs, file list with sizes + SHA-256
    manifest.sha256         SHA-256 of backup_manifest.json
```

- Folder name: `<package>_<guest_uid|noguest>_<YYYYMMDD>-<HHMMSS>` with a numeric
  suffix if a folder with that second already exists — nothing is ever overwritten.
- **Verification:** right after writing, every listed file is re-hashed and checked
  for size; `shared_prefs.tar.gz` must be a gzip archive and `info.json` must parse
  and match the manifest. Only then does the reset proceed.
- **Failure handling:** if the folder cannot be created, a file is missing, a hash or
  size differs, the manifest cannot be written, or the archive is invalid, the
  partially written folder is deleted and the reset is cancelled with an error in the
  log and a red toast — the device is not touched.
- The footer chip shows `N verified` (plus `· M legacy` when old backups exist). The
  folder is scanned at startup and rescanned after every reset; corrupted/incomplete
  backup folders are not counted.
- Backups written by the earlier Python version (folders with `info.json` only) are
  detected as *legacy* and kept.

### Restoring an old guest ID from inside the app

Open **Settings** (gear in the footer) and choose **Old Guest ID** in the left sidebar:

1. **Saved guest IDs** lists every verified backup that contains a guest ID (newest
   first), with the game name and backup date.
2. Click a row to fill **Guest UID** and **Guest password**, or type the UID (digits
   only) and password yourself. The password is optional when the backup already stores
   it — it is checked against the backup when both are present.
3. Press **Login to this Guest ID** (or **Enter**). The app then automatically:
   - verifies the backup (manifest checksum, file sizes, SHA-256, archive),
   - creates a **safety backup** of the guest that is currently logged in,
   - stops the game, clears the stale Garena AccountManager row (Android ID is kept),
   - pushes the backup to the emulator and atomically swaps `shared_prefs` (with
     rollback if anything fails), restores `garena_ext\guest*.dat`, fixes ownership,
     permissions and SELinux labels,
   - verifies the restored guest ID, then opens the game and waits for that guest ID
     to log in.

The status box in the dialog shows every step. Legacy backups (`info.json` only) and
corrupted backups are not listed; create a new backup with this version of the app to
use them.

### Restoring a backup manually (if ever needed)

1. Force-stop the game and close it.
2. As root, extract `shared_prefs.tar.gz` and copy the XML files back to
   `/data/data/<package>/shared_prefs/`, then fix ownership
   (`chown <uid>:<uid> *`; the original owner is `u0_a58` for Free Fire MAX).
3. If `garena_ext\guest*.dat` was backed up, copy it back to
   `/sdcard/com.garena.msdk/` (that is where the shared copy removed during reset came
   from; the backup keeps it under `garena_ext\`).
4. The Garena AccountManager row is not restored automatically; keep the guest UID
   and password from `info.json` for manual login or account transfer.

---

## Settings

Open with the gear button in the footer. The dialog has a left sidebar with **General**
and **Old Guest ID**. On the General page **Save changes** validates and writes the
configuration; **Cancel** / **Esc** discards edits.

| Setting | Meaning |
| --- | --- |
| Backup folder | Where verified backups are stored. Use **Browse…** to pick another folder or **Open folder** to open it in Explorer. |
| Update feed URL | `https://…` address of the signed `latest.json` manifest. Defaults to the URL embedded at build time (e.g. GitHub Releases). Uncheck *Check for updates at startup* to stop automatic checks, or set `FFGR_UPDATE_URL` empty to disable checks entirely. Plain `http://` is accepted only for `127.0.0.1` / `localhost` test servers. |
| Check for updates at startup | Automatic check when the app starts (also drives the 5-minute background check and the update popup). |
| Open the game and wait for the new guest ID after reset | Same as the *Auto-open* toggle on the main screen. |
| Rotate advertising ID (GAID) — Android ID stays unchanged | Same as the *Rotate advertising ID (GAID)* toggle on the main screen. The Android ID is never changed. |
| Old Guest ID | Sidebar page — lists verified backups and logs back in to a saved guest ID (see [Restoring an old guest ID](#restoring-an-old-guest-id-from-inside-the-app)). |

The text fields (URL, Guest UID, Guest password) support typing, Home/End/arrows,
Backspace/Delete, and **Ctrl+A / Ctrl+C / Ctrl+X / Ctrl+V**. Press **Enter** to save the
General page or to start the Old Guest login, **Esc** to close.

Configuration file: `%APPDATA%\FFGuestReset\config.json`

| Key | Default | Description |
| --- | --- | --- |
| `backup_dir` | `%USERPROFILE%\FF_Guest_Reset_Backups` | Backup folder path. |
| `update_url` | build default (`FFGR_DEFAULT_UPDATE_URL`) | Signed manifest URL. Empty saved value falls back to the build-time default. |
| `auto_check_updates` | `true` | Check for updates at startup. |
| `auto_open_game` | `true` | Open the game and watch for the new guest ID. |
| `rotate_gaid` | `false` | Optional: rotate the Google Advertising ID (GAID) on reset. The Android ID is never changed. Configs older than v4 are migrated with rotation forced off. |
| `guest_ids_dir` | `%USERPROFILE%\FF_Guest_Reset_Guest_IDs` | Folder for farmed guest IDs. Empty = default. |
| `farm_count` | `3` | Guest IDs to create per farm run (0 = until stopped). |
| `farm_auto_tap` | `true` | Tap the Guest login spot while waiting for the new guest ID. |
| `farm_tap_x` / `farm_tap_y` | `50` / `84` | Tap position as % of the emulator screen width / height. |
| `farm_game` | `0` | Game to farm: `0` = Free Fire MAX, `1` = Free Fire. |
| `config_version` | `5` | Config format version (written on save). Older configs are migrated automatically; v5 dropped the saved window size because the window is now fixed. |
| `dismissed_updates` | `[]` | Legacy list kept for config compatibility — the update popup can no longer be hidden permanently. |

> The window is locked to a single compact size (660×500 logical pixels, scaled by
> the monitor DPI). `window_width` / `window_height` from older config files are
> ignored.

---

## Online updates

### What the app does

1. Checks the configured feed URL (automatically at start when enabled, or via
   **Check for updates** in the footer, **Check again** / **Retry** inside the dialog).
2. Downloads `latest.json` (max 2 MB) over HTTPS (WinHTTP, TLS 1.2/1.3) and verifies
   the **ECDSA P-256 signature** against the public key pinned in
   `src/core/update_pubkey.h`. Anything not signed by the matching release key is
   rejected before any version comparison.
3. Compares versions numerically. If newer, a **“New update coming!”** popup appears at
   the top of the window with the version, size and an **Install update** button (plus
   a close **X**). The popup closes itself after ~7 seconds with a countdown line, and
   re-appears every 5 minutes (and on every launch while the update is still
   available). The footer **Check for updates** button shows a blinking red light and
   turns into *Update available*, and a toast + log entry are shown. A background
   silent check also runs every 5 minutes.
4. The update dialog shows *Installed* vs *Latest*, the release notes, and the
   **Install update** button. On failure the reason stays visible in a red strip.
5. Download: the artifact URL in the manifest must also be `https://` (or loopback
   for tests), the size must match the signed manifest (and HTTP `Content-Length`
   when sent), and the SHA-256 is computed while streaming to `<updates>\<version>\…part`.
   Before installing: size and SHA-256 must match and the file must start with `MZ`.
   On any mismatch the partial file is removed and the app stays on the current version.
6. Install: the running EXE is copied to `%LOCALAPPDATA%\FFGuestReset\updates\updater.exe`
   and started in helper mode
   (`--apply-update <staged> <target> <pid> <sha256> <newversion> <oldversion>`).
   The app closes; the helper waits for it to exit, re-hashes the downloaded file,
   copies it next to the target as `<target>.update-new`, re-hashes that copy, and
   atomically replaces the target EXE (with retries if a scanner briefly locks it).
   It then relaunches the new version with `--updated-from <oldversion>` (the new
   window logs `Updated to vX from vY. Settings and guest backups were kept.` and
   shows a confirmation toast). The staged download is deleted; stale update folders
   and helper copies are cleaned up on the next start.
7. **User data is never touched by updates**: `config.json`, the Backup folder,
   logs and settings live outside the install directory and are only read by the
   new version. If anything fails, the existing EXE and all data are left untouched.

Details are logged to `%LOCALAPPDATA%\FFGuestReset\update.log`.

### Manifest format (`latest.json`)

```json
{
  "schema": 1,
  "version": "1.1.0",
  "published": "2026-12-27T16:37:12Z",
  "notes": "What's new …",
  "url": "https://example.com/ffgr/FF-Guest-Reset-1.1.0.exe",
  "sha256": "<lowercase hex sha256 of the EXE>",
  "size": 4529186,
  "min_version": "",
  "signature": "<base64 ECDSA P-256 / SHA-256 DER signature>"
}
```

The signature covers this UTF-8 payload (fields joined with `\n`, no trailing newline):

```
ffgr-update-v1
<version>
<published>
<sha256>
<size>
<url>
<min_version>
<notes>
```

`min_version` is optional (empty = any version may update).

### Publishing a release

**Recommended: GitHub Releases (free, HTTPS, no server).** The project repository is
[Rabbi2004/FF-Guest-Reset](https://github.com/Rabbi2004/FF-Guest-Reset); builds embed
`https://github.com/Rabbi2004/FF-Guest-Reset/releases/latest/download/latest.json`
as the default update feed, so users install the EXE once and it updates itself from
then on.

1. Install [GitHub CLI](https://cli.github.com) and log in (`gh auth login`) — or
   upload the files manually (the script prints the steps).
2. Run:

   ```powershell
   .\tools\publish_github.ps1 -Repo Rabbi2004/FF-Guest-Reset -Version 1.0.1 `
     -Notes "What's new:\n- Android ID always stays unchanged"
   ```

   It builds with `-UpdateUrl`, creates the signed `feed\v<version>\latest.json` +
   `FF-Guest-Reset-<version>.exe` via `tools\make_release.py --github-repo`, and
   uploads both to a GitHub Release tagged `v<version>`.
3. Later releases: bump `VERSION` (or pass `-Version`) and run the same command.
   Users on the old build see the update banner on next start.

**Any other HTTPS host** works too: pass `--base-url https://example.com/ffgr` to
`make_release.py` and upload the `feed` folder there (and build with
`.\build.ps1 -UpdateUrl https://example.com/ffgr/latest.json`).

Manual feed generation:

```powershell
python tools\make_release.py `
  --exe "dist\FF Guest Reset.exe" `
  --version 1.1.0 `
  --base-url https://example.com/ffgr `
  --notes "What's new in 1.1.0:\n- Faster reset\n- Better errors" `
  --out feed
```

This copies the EXE as `feed\FF-Guest-Reset-<version>.exe` and writes
`feed\latest.json` with SHA-256, size and signature. Useful options:
`--github-repo owner/name`, `--notes-file <file>`, `--min-version 1.0.0`,
`--published <ISO time>`, `--name <artifact file name>`, `--key <pem>`.

Never upload the private key: `.gitignore` excludes `tools/keys/release_private_key.pem`.

For local testing use `--base-url http://127.0.0.1:8765` and serve the folder with:

```powershell
python tools\serve_feed.py feed 8765
```

and point the app at `http://127.0.0.1:8765/latest.json` (Settings → Update feed URL
or the `FFGR_UPDATE_URL` environment variable).

### Signing keys

- `tools/keys/release_private_key.pem` — **secret**. It signs manifests; never ship
  it in the feed, an installer or a repository you share. Keep a safe backup: a lost
  key means already-installed apps cannot accept future updates without a key change.
- `tools/keys/release_public_key.pem` and the constants in
  `src/core/update_pubkey.h` — the pinned public key compiled into the EXE.
- `python tools\generate_keys.py` creates a new pair (it also prints the contents for
  `update_pubkey.h`). After changing keys you must rebuild and redistribute the EXE.
- Without the private key, manifests cannot be forged; changing the manifest
  (version, URL, hash, notes) invalidates the signature and the app rejects it.

---

## Building from source

### Toolchain

- [MSYS2](https://www.msys2.org/) with `mingw-w64-x86_64-gcc` (tested with GCC 16.2.0
  from `C:\Users\User\msys64\mingw64\bin`; `g++`, `windres` are used).
- Windows PowerShell 5.1 (the build script is 5.1 compatible).
- Python 3 with `cryptography` (only for `tools\make_release.py` and
  `tools\generate_keys.py`; `tools\make_icon.py` and the app itself need nothing else).

### Commands

```powershell
cd C:\Users\User\FF_Guest_Reset

.\build.ps1                  # release build: build\FF Guest Reset.exe (admin, -O2, stripped)
.\build.ps1 -TestBuild       # asInvoker test build: build\FF Guest Reset Test.exe
.\build.ps1 -UnitTests       # also build + run the core unit tests (tests\test_core.exe tests\data)
.\build.ps1 -Force           # rebuild every object / resource
.\build.ps1 -Version 1.1.0   # build a specific version (e.g. a 1.1.0 update-test EXE)
.\build.ps1 -UpdateUrl "https://github.com/Rabbi2004/FF-Guest-Reset/releases/latest/download/latest.json"
                             # embed the default update feed URL into the EXE
```

`build.ps1` prepends `C:\Users\User\msys64\mingw64\bin` to `PATH`; edit that line if
MSYS2 is installed elsewhere. Outputs:

| Build | Manifest | Optimisation | Output |
| --- | --- | --- | --- |
| Release (default) | `requireAdministrator` | `-O2 -DNDEBUG -s`, static libgcc/libstdc++ | `build\FF Guest Reset.exe` |
| `-TestBuild` | `asInvoker` | `-O1 -g0`, static, unstripped-ish | `build\FF Guest Reset Test.exe` |

The test build exists so automated GUI/E2E tests can run from a non-elevated shell;
it is otherwise identical. Object files are cached per flavour in `build\obj\release`
and `build\obj\test` and rebuilt when their source or any header changes.
`build.ps1` also generates `src\core\version.h` (version + `FFGR_DEFAULT_UPDATE_URL`,
taken from `-UpdateUrl` or `update_url.txt` in the project root),
`build\res\app.manifest` (dotted `MAJOR.MINOR.PATCH.0` version, UAC level),
`build\res\version.rc` (VERSIONINFO) and `build\res\assets.rc` (optional logo PNGs)
from the `VERSION` file / `-Version`, then compiles `resources\app.rc`
(icon, manifest, version info, logo resources) with `windres`.

If `resources\logo.png` exists it is converted into `resources\app.ico` with
`tools\png_to_ico.py` (pure Python, no Pillow); otherwise `tools\make_icon.py`
generates the default icon.

Link line (inside the script): `-municode -mwindows -static -static-libgcc
-static-libstdc++ -lwinhttp -lbcrypt -lshlwapi -lshell32 -lole32 -luuid -ld2d1
-ldwrite -ldwmapi -lwindowscodecs -lgdi32 -luser32 -ladvapi32`.

### Release checklist

1. Update `VERSION` (e.g. `1.1.0`).
2. `.\build.ps1 -UnitTests` — must end with `0 failed`.
3. Run the GUI/E2E checks (see [Testing](#testing)).
4. `.\build.ps1` — copy `build\FF Guest Reset.exe` to `dist\FF Guest Reset.exe`
   (and wherever you ship it from).
5. Publish the feed with `tools\make_release.py` (above) and upload it.

---

## Testing

- **Unit tests** (`.\build.ps1 -UnitTests` or
  `build\tests\test_core.exe tests\data`) cover: config defaults/migration/round-trip
  and URL validation, JSON, SHA-256/HMAC/base64/DER ECDSA verification, manifest
  parsing + signature rejection, version compare, update URL policy, backup
  manifest building/verification (including tampered files), backup scanning
  (verified + legacy, including saved guest passwords), old-guest validation
  (game/UID/password matching), guest-farm saving (CSV escaping, de-duplication,
  folder override), `wm size` parsing, `FFGR_OFFLINE` device lockout and utility
  helpers. 221 checks.
- **GUI/E2E** (manual or scripted): run the test build with isolated folders via the
  environment variables below, exercise Refresh, toggles, Settings (typing a URL,
  validation error, save), confirm dialog, guest reset against a rooted emulator
  (backup folder, manifest, new guest ID, Android ID unchanged), a forced backup
  failure (unwritable
  backup folder → reset cancelled, device untouched), and the update flow
  (1.0.0 → 1.1.0 through `serve_feed.py`, tampered manifest and tampered artifact
  rejection, `--updated-from` log/toast, data preserved).

### Environment overrides (testing / portable setups)

| Variable | Overrides |
| --- | --- |
| `FFGR_CONFIG_DIR` | Folder for `config.json` (default `%APPDATA%\FFGuestReset`). |
| `FFGR_DATA_DIR` | App data folder for `updates\` and `update.log` (default `%LOCALAPPDATA%\FFGuestReset`). |
| `FFGR_BACKUP_DIR` | Backup folder (overrides the setting). |
| `FFGR_GUEST_IDS_DIR` | Guest IDs folder for the Guest Farm (overrides the setting). |
| `FFGR_UPDATE_URL` | Update feed URL (overrides the setting; set it to empty to disable checks). |
| `FFGR_ADB` | Path to a specific `adb.exe` / `HD-Adb.exe`. |
| `FFGR_OFFLINE` | `1` disables every emulator connection (adb is reported as missing) — use it to inspect the UI without touching a running emulator. |

### Embedding the default feed URL

Pass `-UpdateUrl <https URL>` to `build.ps1` (or put the URL in `update_url.txt` in the
project root) and it is written into `src\core\version.h` as
`FFGR_DEFAULT_UPDATE_URL "…"` and compiled into the EXE. The app then checks that feed
automatically; users do not need to type anything. `tools\publish_github.ps1` does
this for GitHub Releases automatically.

### Custom logos

Optional PNG files in `resources\` are embedded as RCDATA resources (WIC decodes them
at runtime) and replace the drawn placeholder artwork:

| File | Used for | Resource id |
| --- | --- | --- |
| `resources\logo.png` | EXE icon (converted to `app.ico`), title bar | 102 |
| `resources\ffmax_logo.png` | Free Fire MAX card and confirm dialog | 103 |
| `resources\ff_logo.png` | Free Fire card and confirm dialog | 104 |
| `resources\update_logo.png` | Update banner and update dialog | 105 |

Missing files are skipped silently and the UI falls back to the built-in artwork.
Square PNGs (256×256 or larger) give the sharpest results.

---

## Project layout

```
FF_Guest_Reset\
  VERSION                     current version (MAJOR.MINOR.PATCH)
  build.ps1                   build script (release, test, unit tests)
  README.md
  src\
    main.cpp                  wWinMain: DPI awareness, --apply-update helper mode, UI startup
    core\
      adb.*                   adb.exe discovery, emulator/device connect, root shell, app info,
                              package reset steps, GAID rotation (Android ID is never changed), guest ID watching,
                              screen-size detection and tap automation
      backup.*                backup folder naming, manifest/info writing, SHA-256 verification,
                              backup scanning (verified + legacy)
      config.*                AppConfig load/save, paths, env overrides, update URL validation
      crypto.*                SHA-256/HMAC (BCrypt), base64, hex, ECDSA P-256 verify/sign helpers
      farm.*                  guest farm persistence: guest_ids.csv + guest_<uid>.txt, de-duplication
      json.*                  small JSON parser/serializer
      process.*               child process spawning, pipe helpers, module paths
      updater.*               update manifest parsing + signature check, WinHTTP GET/download,
                              verification, updater helper mode, relaunch, cleanup
      update_pubkey.h         pinned release public key (X, Y coordinates)
      util.*                  UTF-8/UTF-16, filesystem, time, clipboard, shell helpers
      version.h               generated by build.ps1 (do not edit)
    ui\
      app_ui.*                window class, message loop, input (mouse/keyboard/clipboard), paint
      app_impl.h              shared UI state + helpers
      app_core.cpp            background workers, event pump, reset/update/scan/farm orchestration
      app_draw.cpp            frame, title bar, banner, hero, footer, buttons, toggles, toast
      app_cards.cpp           game cards, options row (Guest Farm bar), activity log
      app_modal.cpp           confirm, settings, updates and guest farm dialogs
      d2d_util.*              Direct2D/DirectWrite canvas wrapper and helpers
  resources\
    app.rc                    resource script (icon, manifest, VERSIONINFO, logo RCDATA)
    app.manifest.in           manifest template (@VERSION4@, @LEVEL@)
    app.ico                   generated app icon (tools\make_icon.py or tools\png_to_ico.py)
    logo.png, ffmax_logo.png, ff_logo.png, update_logo.png   optional custom logos
  tools\
    generate_keys.py          create a new ECDSA P-256 release key pair
    make_release.py           build signed feed (artifact + latest.json); --github-repo support
    publish_github.ps1        build + sign + publish a GitHub Releases update
    serve_feed.py             tiny loopback HTTP server for feed tests
    make_icon.py              generate resources\app.ico
    png_to_ico.py             convert a PNG logo into a multi-size resources\app.ico
    keys\                     release key pair (private key is secret!)
  tests\
    test_core.cpp             core unit tests
    data\                     fixtures (dummy.exe, notes.txt, signed feed, latest_test.json)
  build\                      objects, resources, logs and built EXEs (generated)
  dist\                       release EXE output
  legacy_python\              the earlier Python/Tkinter version (reference only)
```

Also in the root: `.gitignore` (excludes `build\`, `dist\`, `feed\`, `update_url.txt`
and the private signing key).

---

## Maintenance

- **Runtime layout:** `%APPDATA%\FFGuestReset\config.json` (settings),
  `%LOCALAPPDATA%\FFGuestReset\updates\` (staging + `updater.exe`),
  `%LOCALAPPDATA%\FFGuestReset\update.log` (update audit trail), Backup folder
  (default `%USERPROFILE%\FF_Guest_Reset_Backups`). Deleting the app data folder is
  safe; settings fall back to defaults and temporary update files are recreated.
- **Diagnosing resets:** every step is logged in the Activity Log; use **Copy** to
  paste it into a bug report. Backup problems are shown both in the log and as a
  toast, and never leave partial backups behind.
- **Diagnosing updates:** read `%LOCALAPPDATA%\FFGuestReset\update.log`
  (`launch updater`, `apply-update: waiting …`, `replaced …`). A failed manifest or
  download shows the exact reason in the Updates dialog and the Activity Log.
- **When Windows refuses to replace the EXE** (e.g. locked by a scanner for a long
  time), the helper retries, then restarts the existing version and shows an error
  explaining that nothing was changed; the user can simply retry the update.
- **Signing key rotation:** generate new keys, replace `src/core/update_pubkey.h`
  with the printed values (and `tools/keys/`), rebuild and publish a full release.
  Old builds only trust the old key, so a key change requires a manual reinstall for
  users on builds signed with the previous key.
- **Version numbers** must be `MAJOR.MINOR.PATCH`; update checks compare them
  numerically (so `1.10.0` is newer than `1.9.0`).

---

## Legacy Python version

The previous Python/Tkinter implementation is kept in `legacy_python\` for reference
(`app.py`, `ffcore.py`, `FF Guest Reset.spec`, `__pycache__`). It is not used or
required by the C++ application or its build. Its backup folders (`info.json` only)
are still recognised by the Backups scanner.
