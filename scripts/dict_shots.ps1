param(
  [string]$OutDir = (Join-Path $PSScriptRoot '..\build\shots-eudic'),
  [string]$Sandbox = (Join-Path $PSScriptRoot '..\build\popup-shots-appdata'),
  [string]$Exe = (Join-Path $PSScriptRoot '..\build\Release\ReadingAssistant.exe'),
  [switch]$ToDesignBrief
)
# Extra screenshots for the 词典 area: same test hook as scripts/popup_shots.ps1, but the
# result window is first dragged taller (WM_APP+32 = the same clamp a mouse drag uses) so the
# 词源 + 综合 area below the answer is inside the viewport. -ToDesignBrief writes them into
# docs/design-brief/images/round2 (the checked-in evidence) instead of the build folder.
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
Add-Type @"
using System;
using System.Text;
using System.Runtime.InteropServices;
public class DictShots {
  public delegate bool EnumProc(IntPtr h, IntPtr l);
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc p, IntPtr l);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetClassName(IntPtr h, StringBuilder sb, int n);
  [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint msg, UIntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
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
[void][DictShots]::SetProcessDPIAware()
if ($ToDesignBrief) { $OutDir = Join-Path $PSScriptRoot '..\docs\design-brief\images\round2' }
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$sandboxAppData = Join-Path $Sandbox 'ReadingAssistant'
New-Item -ItemType Directory -Force -Path $sandboxAppData | Out-Null
# Always take the index the app is really using: a rebuilt index (schema 2) must not be hidden
# by a stale copy left in the sandbox by an earlier run.
Copy-Item (Join-Path $env:APPDATA 'ReadingAssistant\eudic-dicts.db') (Join-Path $sandboxAppData 'eudic-dicts.db') -Force
if (-not (Test-Path (Join-Path $sandboxAppData 'config.json'))) {
  # Same throwaway config scripts/popup_shots.ps1 writes: lifecycle=manual, so no inference
  # runtime is started for a screenshot.
  $utf8 = New-Object System.Text.UTF8Encoding($false)
  [IO.File]::WriteAllText((Join-Path $sandboxAppData 'config.json'),
    '{"hotkey":"ctrl+alt+q","temperature":0.2,"lifecycle":"manual","idle_unload_minutes":10,"popupWidth":420,"popupHeight":304,"readAloud":"click","voice":""}', $utf8)
}
$app = Start-Process -FilePath $Exe -PassThru -Environment @{
  APPDATA = $Sandbox
  READING_ASSISTANT_TEST_HOOK = '1'
}
try {
  $popup = [IntPtr]::Zero
  $deadline = (Get-Date).AddSeconds(20)
  do {
    Start-Sleep -Milliseconds 400
    $popup = [DictShots]::FindByClass('ReadingAssistantPopup')
  } while ($popup -eq [IntPtr]::Zero -and (Get-Date) -lt $deadline)
  if ($popup -eq [IntPtr]::Zero) { throw 'popup window not found' }
  Start-Sleep -Milliseconds 1200
  [void][DictShots]::SetCursorPos(4, 4)

  function Shot([int]$scenario, [int]$w, [int]$h, [string]$name, [int]$Pages = 0) {
    [void][DictShots]::PostMessage($popup, 0x8000 + 32, [UIntPtr]$w, [IntPtr]$h)
    Start-Sleep -Milliseconds 500
    [void][DictShots]::PostMessage($popup, 0x8000 + 31, [UIntPtr]$scenario, [IntPtr]::Zero)
    Start-Sleep -Milliseconds 1200
    for ($p = 0; $p -lt $Pages; $p++) {
      # WM_KEYDOWN / VK_NEXT scrolls the body viewport by one page, like the keyboard does.
      [void][DictShots]::PostMessage($popup, 0x0100, [UIntPtr]0x22, [IntPtr]::Zero)
      Start-Sleep -Milliseconds 350
    }
    $rect = New-Object DictShots+RECT
    [void][DictShots]::GetWindowRect($popup, [ref]$rect)
    $rw = $rect.Right - $rect.Left; $rh = $rect.Bottom - $rect.Top
    $bmp = New-Object System.Drawing.Bitmap $rw, $rh
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.CopyFromScreen($rect.Left, $rect.Top, 0, 0, $bmp.Size)
    $g.Dispose()
    $bmp.Save((Join-Path $OutDir "$name.png"), [System.Drawing.Imaging.ImageFormat]::Png)
    $bmp.Dispose()
    Write-Output "shot -> $name.png ($rw x $rh)"
  }

  # word answer with the 词典 area visible: 词源 + 综合 under the AI explanation
  Shot 1 420 580 'popup-dict-rich-word'
  # sentence: the dictionary area and the speaker button are gone (nothing to look up / read)
  Shot 2 420 304 'popup-dict-sentence'
  # word with the context preview open and a cache hit
  Shot 8 420 440 'popup-dict-word-context'
  # the entry the user reported: 优词 posthumous with its numbered senses and 词根词缀 blocks,
  # then the same word in 英汉大词典. VK_NEXT scrolls the body viewport by one page.
  Shot 12 420 600 'popup-dict-rich-posthumous'
  Shot 12 420 600 'popup-dict-rich-etymology' 1
  Shot 12 420 600 'popup-dict-rich-comprehensive' 2
  # contribution: a 综合 entry with phrases and derivatives
  Shot 11 420 600 'popup-dict-rich-contribution'
  Shot 11 420 600 'popup-dict-rich-contribution-2' 1
} finally {
  if ($app -and -not $app.HasExited) { Stop-Process -Id $app.Id -Force }
}
