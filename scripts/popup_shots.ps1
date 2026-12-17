param(
  [string]$OutDir = (Join-Path $PSScriptRoot '..\docs\design-brief\images\round2'),
  [string]$Sandbox = (Join-Path $PSScriptRoot '..\build\popup-shots-appdata'),
  [string]$Exe = (Join-Path $PSScriptRoot '..\build\Release\ReadingAssistant.exe'),
  [string]$Scenarios = '',
  [string]$ShotPrefix = 'popup-state',
  [int]$Command = -1,
  [string]$CommandShot = 'popup-after-command',
  [switch]$ResizeOnly,
  [switch]$KeepRunning
)
# Captures the popup Result screen in the word / sentence / generating / error / saved states.
# Uses the READING_ASSISTANT_TEST_HOOK hook only: WM_APP+31 injects a representative state,
# no selection, no model and no network are involved. Runs against a throwaway APPDATA sandbox
# with lifecycle=manual, so no inference runtime is started.
# -ResizeOnly skips the standard states (and popup-menu / popup-hint) and only produces the
# resize / pin evidence: popup-resized-wide, popup-resized-tall, popup-resized-min, popup-pinned.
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
  [DllImport("user32.dll")] public static extern void mouse_event(uint flags, int dx, int dy, uint data, UIntPtr extra);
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
# Start every run from the default floating window size: the size the user dragged the window
# to last time must not change what these shots show.
$config | Add-Member -Force -NotePropertyName popupWidth -NotePropertyValue 420
$config | Add-Member -Force -NotePropertyName popupHeight -NotePropertyValue 336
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
    @(10, 'popup-mini-input')
  )
  if ($ResizeOnly) { $shots = @() }
  if (-not $ResizeOnly -and $Scenarios -ne '') {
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
        # 迷你查词 input state: the input row is painted #0F1614 (not the white system field)
        # and the head carries five drawn tool glyphs.
        $field = 0
        for ($y = 0; $y -lt $h; $y += 2) {
          for ($x = 0; $x -lt $w; $x += 2) {
            $c = $bmp.GetPixel($x, $y)
            if ($c.R -eq 0x0F -and $c.G -eq 0x16 -and $c.B -eq 0x14) { $field++ }
          }
        }
        $ruleY = -1
        if ($field -gt 200) { break }
        $bmp.Dispose()
        if ($attempt -eq 4) { throw "mini input row not painted in $name (field=$field)" }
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
  if ($report.Count -gt 0) {
    $report | ConvertTo-Json | Set-Content -Path (Join-Path $OutDir 'footer-measurements.json') -Encoding utf8
  }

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
  function Inject-State([int]$scenario) {
    [void][Shots]::PostMessage($popup, 0x8000 + 31, [UIntPtr]$scenario, [IntPtr]::Zero)
    Start-Sleep -Milliseconds 600
  }
  # WM_APP+32 resizes the result window to (wParam, lParam) logical px through the very clamp
  # the mouse drag uses; 0, 0 puts the default 420x336 back.
  function Resize-Popup([int]$w, [int]$h) {
    [void][Shots]::PostMessage($popup, 0x8000 + 32, [UIntPtr]$w, [IntPtr]$h)
    Start-Sleep -Milliseconds 500
  }

  if (-not $ResizeOnly) {
    # Extra evidence (not part of the five required states): the "…" menu and the chip hover
    # hint, driven with real popup messages instead of a state injection.
    Inject-State 1
    # "…" button: left click toggles the menu (WM_LBUTTONDOWN = 0x0201, WM_LBUTTONUP = 0x0202).
    # 420x336 at 96 dpi: the footer rule is at 281 and the button row 32 px tall right under
    # it, so the "…" button (second slot from the left) is centred around (104, 305). The old
    # 274 came from the pre-pronunciation-row layout (footer 32 px higher) and never opened
    # the menu.
    $more = [IntPtr](305 -shl 16 -bor 104)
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
  }

  # ---- resizing and 固定 (round 3): the result window dragged bigger/smaller and pinned ----
  # Move the real cursor out of the way first: the mouse-leave rule must not close a window
  # whose cursor never entered it.
  [void][Shots]::SetCursorPos(4, 4)
  Resize-Popup 0 0
  Inject-State 1
  Resize-Popup 680 336                          # wide: the same 336px tall, 260px wider
  Save-Shot 'popup-resized-wide'
  Resize-Popup 420 560                          # tall: the body viewport grows, footer stays
  Save-Shot 'popup-resized-tall'
  Resize-Popup 200 120                          # below the minimum: clamped to 340x252
  Save-Shot 'popup-resized-min'
  Resize-Popup 0 0                              # back to the default 420x336

  # ---- mouse-leave auto hide, measured on the real window ----
  # 0. a window the cursor never entered stays: this is the state a hotkey lookup starts in,
  #    with the cursor still on the selected text rather than inside the popup.
  [void][Shots]::SetCursorPos(4, 4)
  Inject-State 1
  Start-Sleep -Milliseconds 1600
  $staysUntouched = [Shots]::IsWindowVisible($popup)
  # 1. not pinned: the cursor enters the window and leaves it -> the window closes itself.
  Inject-State 1
  $rect = New-Object Shots+RECT
  [void][Shots]::GetWindowRect($popup, [ref]$rect)
  [void][Shots]::SetCursorPos([int](($rect.Left + $rect.Right) / 2), [int](($rect.Top + $rect.Bottom) / 2))
  Start-Sleep -Milliseconds 400
  [void][Shots]::SetCursorPos([Math]::Max(2, $rect.Left - 120), [Math]::Max(2, $rect.Top - 120))
  Start-Sleep -Milliseconds 1300
  $hiddenOnLeave = -not [Shots]::IsWindowVisible($popup)
  # 2. pinned: the same movement leaves the window on screen, and it is the shot we want.
  Inject-State 1
  [void][Shots]::PostMessage($popup, 0x8000 + 30, [UIntPtr]12, [IntPtr]::Zero)   # CmdPin
  Start-Sleep -Milliseconds 600
  [void][Shots]::GetWindowRect($popup, [ref]$rect)
  [void][Shots]::SetCursorPos([int](($rect.Left + $rect.Right) / 2), [int](($rect.Top + $rect.Bottom) / 2))
  Start-Sleep -Milliseconds 400
  [void][Shots]::SetCursorPos([Math]::Max(2, $rect.Left - 120), [Math]::Max(2, $rect.Top - 120))
  Start-Sleep -Milliseconds 1300
  $visibleWhenPinned = [Shots]::IsWindowVisible($popup)
  Save-Shot 'popup-pinned'
  [void][Shots]::PostMessage($popup, 0x8000 + 30, [UIntPtr]12, [IntPtr]::Zero)   # unpin again
  Start-Sleep -Milliseconds 400
  Write-Output "mouse-leave: staysWhenUntouched=$staysUntouched unpinned hidden=$hiddenOnLeave pinned still visible=$visibleWhenPinned"

  # ---- a real edge drag with the mouse: the bottom-right corner, SetCapture path ----
  # This is the only part the test hooks cannot fake: press, move, release on the grip band.
  Resize-Popup 0 0
  Inject-State 1
  [void][Shots]::GetWindowRect($popup, [ref]$rect)
  $w0 = $rect.Right - $rect.Left; $h0 = $rect.Bottom - $rect.Top
  $sx = $rect.Right - 3; $sy = $rect.Bottom - 3
  [void][Shots]::SetCursorPos($sx, $sy)
  Start-Sleep -Milliseconds 300
  [Shots]::mouse_event(0x0002, 0, 0, 0, [UIntPtr]::Zero)          # LEFTDOWN
  for ($i = 1; $i -le 8; $i++) {
    [void][Shots]::SetCursorPos($sx + 20 * $i, $sy + 10 * $i)
    Start-Sleep -Milliseconds 60
  }
  [Shots]::mouse_event(0x0004, 0, 0, 0, [UIntPtr]::Zero)          # LEFTUP
  Start-Sleep -Milliseconds 500
  $after = New-Object Shots+RECT
  [void][Shots]::GetWindowRect($popup, [ref]$after)
  $w1 = $after.Right - $after.Left; $h1 = $after.Bottom - $after.Top
  $saved = Get-Content (Join-Path $sandboxAppData 'config.json') -Raw | ConvertFrom-Json
  Write-Output ("drag: {0}x{1} -> {2}x{3}; saved popupWidth={4} popupHeight={5}" -f `
    $w0, $h0, $w1, $h1, $saved.popupWidth, $saved.popupHeight)
} finally {
  if (-not $KeepRunning -and $app -and -not $app.HasExited) { Stop-Process -Id $app.Id -Force }
}
