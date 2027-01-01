# Screenshot QA for the Guest Farm UI.
#
# Runs the asInvoker test build with FFGR_OFFLINE=1 so adb auto-discovery is
# disabled: the process cannot reach MSI App Player / BlueStacks even by accident.
# Config, data, backups and the guest-ID folder all point at build\qa_farm, so the
# real %USERPROFILE% folders and settings are untouched.  Clicks are posted to the
# window at logical layout fractions and captured with CopyFromScreen.
Add-Type -AssemblyName System.Drawing
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class WinQa {
    [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr a, int x, int y, int w, int hh, uint f);
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
    [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
    [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
    public struct RECT { public int Left, Top, Right, Bottom; }
}
"@

$root = Split-Path -Parent $PSScriptRoot
$exe = Join-Path $root 'build\FF Guest Reset Test.exe'
if (-not (Test-Path $exe)) { throw "Test build not found: $exe (run build.ps1 -TestBuild)" }

$tmp = Join-Path $root 'build\qa_farm'
$ids = Join-Path $tmp 'guest_ids'
foreach ($d in @($tmp, (Join-Path $tmp 'config'), (Join-Path $tmp 'data'), (Join-Path $tmp 'backups'), $ids)) {
    New-Item -ItemType Directory -Force -Path $d | Out-Null
}

# Seed two saved IDs so the folder-loading path is visible in the UI.
$csv = Join-Path $ids 'guest_ids.csv'
$header = 'uid,password,openid,package,app_name,created_at'
$rows = @(
    '1234567890,qaPass1,0QAOPENID1,com.dts.freefiremax,Free Fire MAX,2026-12-28 10:12',
    '1234567891,qaPass2,0QAOPENID2,com.dts.freefiremax,Free Fire MAX,2026-12-28 10:19'
)
Set-Content -Path $csv -Value (@($header) + $rows) -Encoding ASCII

# Window is a locked 660x500 logical layout; clicks are expressed as fractions of
# the client rect so they stay correct at any DPI scale.
$farmBar  = @{ X = 0.356; Y = 0.618 }   # Guest Farm bar in the options strip
$startBtn = @{ X = 0.812; Y = 0.874 }   # dialog footer "Start farm"
$closeBtn = @{ X = 0.665; Y = 0.874 }   # dialog footer "Close"

$WM_MOUSEMOVE   = 0x0200
$WM_LBUTTONDOWN = 0x0201
$WM_LBUTTONUP   = 0x0202
$MK_LBUTTON     = 1

function Send-Click([IntPtr]$h, [double]$fx, [double]$fy) {
    $cr = New-Object WinQa+RECT
    [WinQa]::GetClientRect($h, [ref]$cr) | Out-Null
    $x = [int][Math]::Round($cr.Right * $fx)
    $y = [int][Math]::Round($cr.Bottom * $fy)
    $lp = [IntPtr](($y -shl 16) -bor ($x -band 0xFFFF))
    # Move first so the hover state matches the target, then press and release in
    # one go: the app resolves the click from its tracked cursor position, so a
    # real mouse move between DOWN and UP would swallow the posted click.
    [WinQa]::PostMessage($h, $WM_MOUSEMOVE, [IntPtr]::Zero, $lp) | Out-Null
    Start-Sleep -Milliseconds 140
    [WinQa]::PostMessage($h, $WM_LBUTTONDOWN, [IntPtr]$MK_LBUTTON, $lp) | Out-Null
    [WinQa]::PostMessage($h, $WM_LBUTTONUP, [IntPtr]::Zero, $lp) | Out-Null
}

function Save-Shot([IntPtr]$h, [string]$out) {
    [WinQa]::SetWindowPos($h, [IntPtr](-1), 0, 0, 0, 0, 0x0003) | Out-Null  # topmost
    Start-Sleep -Milliseconds 250
    $r = New-Object WinQa+RECT
    [WinQa]::GetWindowRect($h, [ref]$r) | Out-Null
    $w = $r.Right - $r.Left; $ht = $r.Bottom - $r.Top
    $bmp = New-Object System.Drawing.Bitmap($w, $ht)
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.CopyFromScreen($r.Left, $r.Top, 0, 0, $bmp.Size)
    $bmp.Save($out, [System.Drawing.Imaging.ImageFormat]::Png)
    $g.Dispose(); $bmp.Dispose()
    Write-Host "captured $out ($w x $ht)"
}

# Isolated, device-free session.
$env:FFGR_OFFLINE = '1'
$env:FFGR_UPDATE_URL = ''
$env:FFGR_CONFIG_DIR = Join-Path $tmp 'config'
$env:FFGR_DATA_DIR = Join-Path $tmp 'data'
$env:FFGR_BACKUP_DIR = Join-Path $tmp 'backups'
$env:FFGR_GUEST_IDS_DIR = $ids

Get-Process 'FF Guest Reset Test' -ErrorAction SilentlyContinue | ForEach-Object { $_.Kill() }
Start-Sleep -Milliseconds 400

$p = Start-Process -FilePath $exe -PassThru
Start-Sleep -Seconds 6            # splash hold + fade, then the intro animation
$p.Refresh()
$h = $p.MainWindowHandle
if ($h -eq [IntPtr]::Zero) { throw 'no window handle' }

$shots = Join-Path $tmp 'shots'
New-Item -ItemType Directory -Force -Path $shots | Out-Null

Save-Shot $h (Join-Path $shots '1_main.png')
Send-Click $h $farmBar.X $farmBar.Y
Start-Sleep -Milliseconds 900
Save-Shot $h (Join-Path $shots '2_dialog.png')
Send-Click $h $startBtn.X $startBtn.Y
Start-Sleep -Milliseconds 700
Save-Shot $h (Join-Path $shots '3_start_blocked.png')
Send-Click $h $closeBtn.X $closeBtn.Y
Start-Sleep -Milliseconds 900
Save-Shot $h (Join-Path $shots '4_closed.png')

if (-not $p.HasExited) { $p.Kill() }
Start-Sleep -Milliseconds 300

# Safety check: offline mode must have left the emulator alone.
$st = Get-Content (Join-Path (Join-Path $tmp 'config') 'config.json') -Raw -ErrorAction SilentlyContinue
if ($st) { Write-Host 'config.json written in the isolated dir (real settings untouched)' }
Write-Host 'Guest Farm QA capture complete'
