# Launch a .3dsx/.cia/.app in Azahar, wait, capture the Azahar window, optionally send keys, close.
# Usage: pwsh tools/azahar_shot.ps1 -Rom hm3ds.3dsx -Out docs/evidence/x.png [-Seconds 8] [-Keys "m"] [-Keep]
#
# Capture uses PrintWindow, so it records Azahar even if another window is in front.
# Keys are sent ONLY after verifying Azahar is the foreground window; otherwise they are
# skipped (never typed into some other app). Azahar default map: START = M, A = A, B = S.
param(
    [Parameter(Mandatory)] [string] $Rom,
    [Parameter(Mandatory)] [string] $Out,
    [int] $Seconds = 8,
    [switch] $Keep,
    [string] $Keys,
    [string] $OutAfter,
    [string] $Azahar = "$env:LOCALAPPDATA\Programs\azahar\azahar-windows-msvc-2127.0.1\azahar.exe"
)
Add-Type -AssemblyName System.Drawing
Add-Type @"
using System; using System.Runtime.InteropServices;
public class AzWin {
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out R r);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int cmd);
  [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr hdc, uint flags);
  [DllImport("user32.dll")] public static extern void keybd_event(byte vk, byte scan, uint flags, UIntPtr extra);
  [StructLayout(LayoutKind.Sequential)] public struct R { public int L, T, Ri, B; }
}
"@ -ErrorAction SilentlyContinue
[AzWin]::SetProcessDPIAware() | Out-Null

function Get-Shot($hwnd, $path) {
    $r = New-Object AzWin+R
    [AzWin]::GetWindowRect($hwnd, [ref]$r) | Out-Null
    $bmp = New-Object System.Drawing.Bitmap ($r.Ri - $r.L), ($r.B - $r.T)
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $hdc = $g.GetHdc()
    $ok = [AzWin]::PrintWindow($hwnd, $hdc, 2)   # PW_RENDERFULLCONTENT
    $g.ReleaseHdc($hdc)
    New-Item -ItemType Directory -Force (Split-Path $path) | Out-Null
    $bmp.Save($path)
    return $ok
}

function Focus-Window($hwnd) {
    # Try a plain SetForegroundWindow first; fall back to minimise + restore. (No ALT trick:
    # ALT would open Azahar's menu bar and swallow the next keypress.)
    [AzWin]::SetForegroundWindow($hwnd) | Out-Null
    Start-Sleep -Milliseconds 300
    if ([AzWin]::GetForegroundWindow() -ne $hwnd) {
        [AzWin]::ShowWindow($hwnd, 6) | Out-Null       # SW_MINIMIZE
        Start-Sleep -Milliseconds 300
        [AzWin]::ShowWindow($hwnd, 9) | Out-Null       # SW_RESTORE
        [AzWin]::SetForegroundWindow($hwnd) | Out-Null
    }
    Start-Sleep -Milliseconds 500
    return ([AzWin]::GetForegroundWindow() -eq $hwnd)
}

Get-Process azahar -ErrorAction SilentlyContinue | Stop-Process
$romPath = (Resolve-Path $Rom).Path
$p = Start-Process $Azahar -ArgumentList "`"$romPath`"" -PassThru
Start-Sleep -Seconds $Seconds
$p.Refresh()
if ($p.HasExited) { Write-Error "Azahar exited early (code $($p.ExitCode))"; exit 1 }
$hwnd = $p.MainWindowHandle
$ok = Get-Shot $hwnd $Out
"title: $($p.MainWindowTitle)  saved: $Out  (PrintWindow ok: $ok)"

if ($Keys) {
    if (Focus-Window $hwnd) {
        # Hold each key ~200 ms: the emulated HID samples once per frame, so a SendKeys tap can be missed.
        foreach ($ch in $Keys.ToUpper().ToCharArray()) {
            $vk = [byte][char]$ch
            [AzWin]::keybd_event($vk, 0, 0, [UIntPtr]::Zero)
            Start-Sleep -Milliseconds 200
            [AzWin]::keybd_event($vk, 0, 2, [UIntPtr]::Zero)
            Start-Sleep -Milliseconds 200
        }
        Start-Sleep -Seconds 3
        $p.Refresh()
        "title after keys '$Keys': $($p.MainWindowTitle)"
        if ($OutAfter) { $ok2 = Get-Shot $hwnd $OutAfter; "after-keys shot: $OutAfter (ok: $ok2)" }
    } else {
        "keys NOT sent: could not bring Azahar to the foreground"
    }
}
if (-not $Keep) { Stop-Process -Id $p.Id -ErrorAction SilentlyContinue }
