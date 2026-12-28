# Screenshot QA for the Rajshahi splash using the FFGR_FORCE_* debug overrides.
# Launches the asInvoker test build once per scenario, captures the splash during
# its 3-second hold, then terminates the process.  Isolated config/data dirs and
# an empty update URL keep the run from touching real settings or the network.
Add-Type -AssemblyName System.Drawing
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class Win {
    [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr a, int x, int y, int w, int hh, uint f);
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
    public struct RECT { public int Left, Top, Right, Bottom; }
}
"@

$root = Split-Path -Parent $PSScriptRoot
$exe = Join-Path $root 'build\FF Guest Reset Test.exe'
$tmp = Join-Path $root 'build\qa'
New-Item -ItemType Directory -Force -Path $tmp | Out-Null

$scenarios = @(
    @{ Name = 'winter_fog_dawn';      Hour = '6.0';  Month = '1'; Wmo = '45'; Seasonal = '' },
    @{ Name = 'monsoon_storm_midday'; Hour = '13.0'; Month = '7'; Wmo = '95'; Seasonal = '' },
    @{ Name = 'clear_summer_night';   Hour = '23.0'; Month = '6'; Wmo = '0';  Seasonal = '' },
    @{ Name = 'seasonal_fallback';    Hour = '6.0';  Month = '1'; Wmo = '';   Seasonal = '1' }
)

foreach ($s in $scenarios) {
    $env:FFGR_CONFIG_DIR = $tmp
    $env:FFGR_DATA_DIR = $tmp
    $env:FFGR_UPDATE_URL = ''
    $env:FFGR_FORCE_HOUR = $s.Hour
    $env:FFGR_FORCE_MONTH = $s.Month
    $env:FFGR_FORCE_DAY = '15'
    if ($s.Wmo) { $env:FFGR_FORCE_WMO_CODE = $s.Wmo } else { $env:FFGR_FORCE_WMO_CODE = '' }
    if ($s.Seasonal) { $env:FFGR_FORCE_SEASONAL = $s.Seasonal } else { $env:FFGR_FORCE_SEASONAL = '' }

    $p = Start-Process -FilePath $exe -PassThru
    Start-Sleep -Milliseconds 1600
    $p.Refresh()
    $h = $p.MainWindowHandle
    if ($h -ne [IntPtr]::Zero) {
        [Win]::SetWindowPos($h, [IntPtr](-1), 0, 0, 0, 0, 0x0003) | Out-Null  # TOPMOST, NOSIZE|NOMOVE
        Start-Sleep -Milliseconds 200
        $r = New-Object Win+RECT
        [Win]::GetWindowRect($h, [ref]$r) | Out-Null
        $w = $r.Right - $r.Left; $ht = $r.Bottom - $r.Top
        $bmp = New-Object System.Drawing.Bitmap($w, $ht)
        $g = [System.Drawing.Graphics]::FromImage($bmp)
        $g.CopyFromScreen($r.Left, $r.Top, 0, 0, $bmp.Size)
        $out = Join-Path $tmp ("splash_" + $s.Name + ".png")
        $bmp.Save($out, [System.Drawing.Imaging.ImageFormat]::Png)
        $g.Dispose(); $bmp.Dispose()
        Write-Host "captured $out ($w x $ht)"
    } else {
        Write-Host "no window handle for $($s.Name)"
    }
    if (-not $p.HasExited) { $p.Kill() }
    Start-Sleep -Milliseconds 300
}

# Clear overrides.
$env:FFGR_FORCE_HOUR = ''; $env:FFGR_FORCE_MONTH = ''; $env:FFGR_FORCE_DAY = ''
$env:FFGR_FORCE_WMO_CODE = ''; $env:FFGR_FORCE_SEASONAL = ''
Write-Host 'QA capture complete'
