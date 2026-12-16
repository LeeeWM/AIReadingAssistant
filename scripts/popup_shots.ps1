param(
  [string]$OutDir = (Join-Path $PSScriptRoot '..\docs\design-brief\images\round2'),
  [string]$Sandbox = (Join-Path $PSScriptRoot '..\build\popup-shots-appdata'),
  [string]$Exe = (Join-Path $PSScriptRoot '..\build\Release\ReadingAssistant.exe'),
  [string]$Scenarios = '',
  [string]$ShotPrefix = 'popup-state',
  [int]$Command = -1,
  [string]$CommandShot = 'popup-after-command',
  [switch]$KeepRunning
)
# Captures the popup Result screen in the word / sentence / generating / error / saved states.
# Uses the READING_ASSISTANT_TEST_HOOK hook only: WM_APP+31 injects a representative state,
# no selection, no model and no network are involved. Runs against a throwaway APPDATA sandbox
# with lifecycle=manual, so no inference runtime is started.
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
Add-Type @"
using System;
using System.Text;
using System.Runtime.InteropServices;
public class Shots {
  public delegate bool EnumProc(IntPtr h, IntPtr l);
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc p, IntPtr l);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetClassName(IntPtr h, StringBuilder sb, int n);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint msg, UIntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
  [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
  public static IntPtr FindByClass(string cls) {
    IntPtr found = IntPtr.Zero;
    EnumWindows((h, l) => {
      var sb = new StringBuilder(256);
      GetClassName(h, sb, 256);
      if (sb.ToString() == cls) { found = h; return false; }
      return true;
    }, IntPtr.Zero);
    return found;
  }
}
"@
[void][Shots]::SetProcessDPIAware()

New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$sandboxAppData = Join-Path $Sandbox 'ReadingAssistant'
New-Item -ItemType Directory -Force -Path $sandboxAppData | Out-Null
$source = Join-Path $env:APPDATA 'ReadingAssistant\config.json'
if (-not (Test-Path $source)) { throw "missing $source" }
$config = Get-Content $source -Raw | ConvertFrom-Json
$config.lifecycle = 'manual'      # never start the inference runtime for screenshots
$utf8 = New-Object System.Text.UTF8Encoding($false)
[IO.File]::WriteAllText((Join-Path $sandboxAppData 'config.json'), ($config | ConvertTo-Json -Depth 6), $utf8)

$app = Start-Process -FilePath $Exe -PassThru -Environment @{
  APPDATA = $Sandbox
  READING_ASSISTANT_TEST_HOOK = '1'
}
try {
  $popup = [IntPtr]::Zero
  $deadline = (Get-Date).AddSeconds(20)
  do {
    Start-Sleep -Milliseconds 400
    $popup = [Shots]::FindByClass('ReadingAssistantPopup')
  } while ($popup -eq [IntPtr]::Zero -and (Get-Date) -lt $deadline)
  if ($popup -eq [IntPtr]::Zero) { throw 'popup window not found' }
  Start-Sleep -Milliseconds 1200

  $shots = @(
    @(1, 'popup-word'),
    @(2, 'popup-sentence'),
    @(3, 'popup-generating'),
    @(4, 'popup-error'),
    @(5, 'popup-saved'),
    @(10, 'popup-manual')
  )
  if ($Scenarios -ne '') {
    $shots = @()
    foreach ($n in ($Scenarios -split ',')) {
      $id = [int]$n
      $shots += ,@($id, "$ShotPrefix$id")
    }
  }
  $report = @()
  foreach ($shot in $shots) {
    $scenario = $shot[0]; $name = $shot[1]
    $file = Join-Path $OutDir "$name.png"
    # The first frame after a fresh start can race with the desktop compositor: retry until the
    # captured pixels really are the popup (its footer rule is visible).
    for ($attempt = 1; $attempt -le 4; $attempt++) {
      [void][Shots]::PostMessage($popup, 0x8000 + 31, [UIntPtr]$scenario, [IntPtr]::Zero)
      Start-Sleep -Milliseconds (700 * $attempt)
      $rect = New-Object Shots+RECT
      $client = New-Object Shots+RECT
      [void][Shots]::GetWindowRect($popup, [ref]$rect)
      [void][Shots]::GetClientRect($popup, [ref]$client)
      $w = $rect.Right - $rect.Left; $h = $rect.Bottom - $rect.Top
      $bmp = New-Object System.Drawing.Bitmap $w, $h
      $g = [System.Drawing.Graphics]::FromImage($bmp)
      $g.CopyFromScreen($rect.Left, $rect.Top, 0, 0, $bmp.Size)
      $g.Dispose()
      $bmp.Save($file, [System.Drawing.Imaging.ImageFormat]::Png)
      $midX = [int]($w / 2)
      if ($scenario -eq 10) {
        # Manual form: the fields are painted #0F1614 (not white) and 查询 is the accent
        # primary button (#7FD9BD in the dark theme).
        $field = 0; $accent = 0
        for ($y = 0; $y -lt $h; $y += 2) {
          for ($x = 0; $x -lt $w; $x += 2) {
            $c = $bmp.GetPixel($x, $y)
            if ($c.R -eq 0x0F -and $c.G -eq 0x16 -and $c.B -eq 0x14) { $field++ }
            elseif ($c.R -eq 0x7F -and $c.G -eq 0xD9 -and $c.B -eq 0xBD) { $accent++ }
          }
        }
        $ruleY = -1
        if ($field -gt 200 -and $accent -gt 20) { break }
        $bmp.Dispose()
        if ($attempt -eq 4) { throw "manual form not painted in $name (field=$field accent=$accent)" }
        continue
      }
      # Footer rule: the lowest full-width 1px line below the body (theme line #3A4B46).
      $ruleY = -1
      for ($y = $h - 2; $y -gt 0; $y--) {
        $c = $bmp.GetPixel($midX, $y)
        if ($c.R -eq 0x3A -and $c.G -eq 0x4B -and $c.B -eq 0x46) { $ruleY = $y; break }
      }
      if ($ruleY -ge 0) { break }
      $bmp.Dispose()
      if ($attempt -eq 4) { throw "popup not visible in $name (rule not found after 4 attempts)" }
      continue
    }
    # Primary/accent pixel column: confirms the footer row actually carries a filled button.
    $accentTop = -1; $accentBottom = -1
    for ($y = $h - 1; $y -gt 0; $y--) {
      for ($x = [int]($w * 0.6); $x -lt $w - 4; $x++) {
        $c = $bmp.GetPixel($x, $y)
        if ($c.R -eq 0x7F -and $c.G -eq 0xD9 -and $c.B -eq 0xBD) {
          if ($accentBottom -lt 0) { $accentBottom = $y }
          $accentTop = $y
          break
        }
      }
      if ($accentBottom -ge 0 -and $accentTop -ge 0 -and ($accentBottom - $y) -gt 60) { break }
    }
    $bmp.Dispose()
    $report += [pscustomobject]@{
      shot = $name; scenario = $scenario; width = $w; height = $h
      clientWidth = $client.Right; clientHeight = $client.Bottom
      footerRuleY = $ruleY; accentTop = $accentTop; accentBottom = $accentBottom
    }
  }
  $report | Format-Table -AutoSize | Out-String | Write-Output
  $report | ConvertTo-Json | Set-Content -Path (Join-Path $OutDir 'footer-measurements.json') -Encoding utf8

  # Extra evidence (not part of the five required states): the "…" menu and the chip hover hint,
  # driven with real popup messages instead of a state injection.
  [void][Shots]::PostMessage($popup, 0x8000 + 31, [UIntPtr]1, [IntPtr]::Zero)
  Start-Sleep -Milliseconds 500
  function Save-Shot([string]$name) {
    $rect = New-Object Shots+RECT
    [void][Shots]::GetWindowRect($popup, [ref]$rect)
    $w = $rect.Right - $rect.Left; $h = $rect.Bottom - $rect.Top
    $bmp = New-Object System.Drawing.Bitmap $w, $h
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.CopyFromScreen($rect.Left, $rect.Top, 0, 0, $bmp.Size)
    $g.Dispose()
    $bmp.Save((Join-Path $OutDir "$name.png"), [System.Drawing.Imaging.ImageFormat]::Png)
    $bmp.Dispose()
    Write-Output "shot -> $name.png ($w x $h)"
  }
  # "…" button: left click toggles the menu (WM_LBUTTONDOWN = 0x0201, WM_LBUTTONUP = 0x0202).
  $more = [IntPtr](274 -shl 16 -bor 104)
  [void][Shots]::PostMessage($popup, 0x0201, [UIntPtr]1, $more)
  [void][Shots]::PostMessage($popup, 0x0202, [UIntPtr]0, $more)
  Start-Sleep -Milliseconds 600
  Save-Shot 'popup-menu'
  [void][Shots]::PostMessage($popup, 0x0201, [UIntPtr]1, $more)
  [void][Shots]::PostMessage($popup, 0x0202, [UIntPtr]0, $more)
  Start-Sleep -Milliseconds 400
  # 细读 chip: park the real cursor on it so the hover survives, the explanation appears after 300ms.
  $rect = New-Object Shots+RECT
  [void][Shots]::GetWindowRect($popup, [ref]$rect)
  [void][Shots]::SetCursorPos($rect.Left + 180, $rect.Top + 70)
  Start-Sleep -Milliseconds 900
  Save-Shot 'popup-hint'
  if ($Command -ge 0) {
    # Same message the e2e script uses: WM_APP+30 runs one popup command (see popup.h Cmd).
    [void][Shots]::PostMessage($popup, 0x8000 + 30, [UIntPtr]$Command, [IntPtr]::Zero)
    Start-Sleep -Milliseconds 900
    Save-Shot $CommandShot
  }
} finally {
  if (-not $KeepRunning -and $app -and -not $app.HasExited) { Stop-Process -Id $app.Id -Force }
}
