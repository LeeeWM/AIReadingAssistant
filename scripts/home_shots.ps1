param(
  [string]$OutDir = (Join-Path $PSScriptRoot '..\docs\design-brief\images\round2'),
  [string]$Sandbox = (Join-Path $PSScriptRoot '..\build\hub-shots-appdata'),
  [string]$Exe = (Join-Path $PSScriptRoot '..\build\Release\ReadingAssistant.exe'),
  [switch]$KeepRunning
)
# Captures the hub window (概览 / 历史 / 设置) in its first-run and returning states.
# Uses the READING_ASSISTANT_TEST_HOOK hook only: RegisterWindowMessage("ReadingAssistant.Home")
# with wParam = section number opens the window, then PrintWindow renders it off-screen.
# Two throwaway APPDATA sandboxes are used, both with lifecycle=manual so no inference
# runtime is started:
#   first-run   no learning.db  -> 概览 shows the 怎么用 card with the shortcut headline
#   returning   seeded learning.db (lookedUp=1 + sample history/vocabulary) -> 怎么用 is folded
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
Add-Type @"
using System;
using System.Text;
using System.Runtime.InteropServices;
public class Hub {
  public delegate bool EnumProc(IntPtr h, IntPtr l);
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc p, IntPtr l);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetClassName(IntPtr h, StringBuilder sb, int n);
  [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint msg, UIntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr dc, uint flags);
  [DllImport("user32.dll")] public static extern uint GetDpiForWindow(IntPtr h);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern uint RegisterWindowMessage(string name);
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

New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$utf8 = New-Object System.Text.UTF8Encoding($false)
$homeMessage = [Hub]::RegisterWindowMessage('ReadingAssistant.Home')

$seedPy = @'
import sqlite3, sys
db = sqlite3.connect(sys.argv[1])
db.executescript("""
CREATE TABLE IF NOT EXISTS meta(key TEXT PRIMARY KEY, value TEXT NOT NULL);
CREATE TABLE IF NOT EXISTS history(id TEXT PRIMARY KEY, created TEXT, mode TEXT,
    selected TEXT, context TEXT, answer TEXT);
CREATE TABLE IF NOT EXISTS vocabulary(id TEXT PRIMARY KEY, created TEXT, mode TEXT,
    selected TEXT, ipa TEXT, partOfSpeech TEXT, definition TEXT,
    sentence TEXT, answer TEXT, note TEXT, source TEXT);
CREATE TABLE IF NOT EXISTS cache(key TEXT PRIMARY KEY, created TEXT, answer TEXT);
""")
meta = {"lookedUp": "1", "historyEnabled": "1", "saveSentence": "1",
        "cacheEnabled": "0", "historyLimit": "200", "cacheLimit": "100"}
db.executemany("INSERT OR REPLACE INTO meta(key, value) VALUES(?, ?)", meta.items())
history = [
    ("h1", "2026-12-16 13:44:05", "word", "trying",
     "The plan looked simple. She found his attitude rather trying. Nobody argued.",
     "词性：adj.\n本句义：令人心烦的，难相处的\n用法：find sth trying（觉得某事令人心烦）\n整句：她觉得他的态度相当令人心烦。"),
    ("h2", "2026-12-16 13:41:22", "sentence", "She turned the handle slowly.",
     "She turned the handle slowly.",
     "译文：她慢慢地转动了门把手。\n主干：She turned the handle\n修饰：- slowly 修饰 turned\n难点：turned 在这里是及物动词"),
    ("h3", "2026-12-16 13:38:10", "phrase", "for granted",
     "He took her silence for granted.",
     "想当然地认为，把……视为理所当然。这里指他把她的沉默当成默许，语气带责备。"),
]
db.executemany("INSERT OR REPLACE INTO history(id, created, mode, selected, context, answer)"
               " VALUES(?, ?, ?, ?, ?, ?)", history)
vocab = [
    ("v1", "2026-12-16 13:44:10", "word", "trying", "/ˈtraɪɪŋ/", "adj.", "令人心烦的，难相处的",
     "She found his attitude rather trying.", "词性：adj.\n本句义：令人心烦的，难相处的", "注意和 try 区分", ""),
    ("v2", "2026-12-16 13:38:20", "phrase", "for granted", "", "", "",
     "He took her silence for granted.", "想当然地认为，把……视为理所当然。", "", ""),
]
db.executemany("INSERT OR REPLACE INTO vocabulary(id, created, mode, selected, ipa, partOfSpeech,"
               " definition, sentence, answer, note, source) VALUES(?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)", vocab)
db.commit()
db.close()
'@

function New-Sandbox([string]$name, [bool]$returning) {
  $root = Join-Path $Sandbox $name
  $appData = Join-Path $root 'ReadingAssistant'
  if (Test-Path $root) { Remove-Item -Recurse -Force $root }
  New-Item -ItemType Directory -Force -Path $appData | Out-Null
  $config = @{ hotkey = 'ctrl+alt+q'; temperature = 0.2; lifecycle = 'manual';
               idle_unload_minutes = 10 } | ConvertTo-Json
  [IO.File]::WriteAllText((Join-Path $appData 'config.json'), $config, $utf8)
  if ($returning) {
    $script = Join-Path $root 'seed.py'
    [IO.File]::WriteAllText($script, $seedPy, $utf8)
    & python $script (Join-Path $appData 'learning.db')
    if ($LASTEXITCODE) { throw 'seeding learning.db failed' }
  }
  return $root
}

function Start-App([string]$appDataRoot) {
  $app = Start-Process -FilePath $Exe -PassThru -Environment @{
    APPDATA = $appDataRoot
    READING_ASSISTANT_TEST_HOOK = '1'
  }
  $deadline = (Get-Date).AddSeconds(20)
  $host_ = [IntPtr]::Zero
  do {
    Start-Sleep -Milliseconds 300
    $host_ = [Hub]::FindByClass('ReadingAssistantHost')
  } while ($host_ -eq [IntPtr]::Zero -and (Get-Date) -lt $deadline)
  if ($host_ -eq [IntPtr]::Zero) { throw 'host window not found' }
  Start-Sleep -Milliseconds 800
  return @{ Process = $app; Host = $host_ }
}

function Open-Section([IntPtr]$hostWindow, [int]$section) {
  [void][Hub]::PostMessage($hostWindow, $homeMessage, [UIntPtr]$section, [IntPtr]::Zero)
  $deadline = (Get-Date).AddSeconds(15)
  $win = [IntPtr]::Zero
  do {
    Start-Sleep -Milliseconds 300
    $win = [Hub]::FindByClass('ReadingAssistantHome')
  } while ($win -eq [IntPtr]::Zero -and (Get-Date) -lt $deadline)
  if ($win -eq [IntPtr]::Zero) { throw 'hub window not found' }
  Start-Sleep -Milliseconds 700
  return $win
}

function Save-Shot([IntPtr]$window, [string]$name) {
  $rect = New-Object Hub+RECT
  [void][Hub]::GetWindowRect($window, [ref]$rect)
  $w = $rect.Right - $rect.Left; $h = $rect.Bottom - $rect.Top
  $bmp = New-Object System.Drawing.Bitmap $w, $h
  $g = [System.Drawing.Graphics]::FromImage($bmp)
  $hdc = $g.GetHdc()
  [void][Hub]::PrintWindow($window, $hdc, 2)
  $g.ReleaseHdc($hdc)
  $g.Dispose()
  $bmp.Save((Join-Path $OutDir "$name.png"), [System.Drawing.Imaging.ImageFormat]::Png)
  $bmp.Dispose()
  Write-Output "shot -> $name.png ($w x $h)"
}

function Click-At([IntPtr]$window, [int]$x, [int]$y) {
  $lp = [IntPtr](($y -shl 16) -bor ($x -band 0xFFFF))
  [void][Hub]::PostMessage($window, 0x0201, [UIntPtr]1, $lp)
  Start-Sleep -Milliseconds 120
  [void][Hub]::PostMessage($window, 0x0202, [UIntPtr]0, $lp)
  Start-Sleep -Milliseconds 500
}

$report = @()
try {
  # ---- run A: a profile that has never completed a lookup ----
  $firstRun = New-Sandbox 'first-run' $false
  $a = Start-App $firstRun
  try {
    $hubWin = Open-Section $a.Host 0
    Save-Shot $hubWin 'home-overview'
    # The 怎么用 card is the only place the shortcut headline appears.
    $bmp = [System.Drawing.Bitmap]::FromFile((Join-Path $OutDir 'home-overview.png'))
    $ink = 0
    for ($y = 0; $y -lt $bmp.Height; $y += 2) {
      for ($x = 212; $x -lt $bmp.Width; $x += 2) {
        $c = $bmp.GetPixel($x, $y)
        if ($c.R -eq 0x1C -and $c.G -eq 0x26 -and $c.B -eq 0x24) { $ink++ }
      }
    }
    $bmp.Dispose()
    $report += [pscustomobject]@{ shot = 'home-overview'; cards = $ink }
  } finally {
    if (-not $KeepRunning -and $a.Process -and -not $a.Process.HasExited) { Stop-Process -Id $a.Process.Id -Force }
  }
  Start-Sleep -Milliseconds 600

  # ---- run B: a profile with one finished lookup and a little history ----
  $returning = New-Sandbox 'returning' $true
  $b = Start-App $returning
  try {
    $hubWin = Open-Section $b.Host 0
    Save-Shot $hubWin 'home-overview-returning'

    # 历史: second list row is a whole sentence, so the subtitle must be the answer's first
    # line; its 语境 equals the title, so the detail hides that block.
    [void][Hub]::PostMessage($b.Host, $homeMessage, [UIntPtr]2, [IntPtr]::Zero)
    Start-Sleep -Milliseconds 700
    $rc = New-Object Hub+RECT
    [void][Hub]::GetClientRect($hubWin, [ref]$rc)
    $dpi = [Hub]::GetDpiForWindow($hubWin)
    if ($dpi -eq 0) { $dpi = 96 }
    $sc = { param($v) [int]($v * $dpi / 96) }
    # Second row of the history list (list card starts at y=238 logical, rows are 64 px).
    Click-At $hubWin ([int](& $sc 420)) ([int](& $sc 342))
    Save-Shot $hubWin 'home-history'

    # 设置: collapsed 高级 group first, then opened plus the idle-minutes mode.
    [void][Hub]::PostMessage($b.Host, $homeMessage, [UIntPtr]3, [IntPtr]::Zero)
    Start-Sleep -Milliseconds 700
    Save-Shot $hubWin 'home-settings'

    $right = $rc.Right - (& $sc 26)
    # 设置 card stack (logical px, no scroll): header 84 · 全局快捷键 210 · gap 12 · 高级 60
    # (132 opened) · gap 12 · 运行模式 116. 展开 button = 高级 top + 12..44; the 空闲时释放显存
    # segment = 运行模式 top + 70..106, second third of the 420 px wide control.
    $advancedBtnY = 84 + 210 + 12 + 28
    Click-At $hubWin ([int]($right - (& $sc 64))) ([int](& $sc $advancedBtnY))
    $modeY = 84 + 210 + 12 + 132 + 12 + 88
    $cx = (& $sc 238) + (& $sc 22) + (& $sc 3) + (& $sc 138) + (& $sc 69)
    Click-At $hubWin ([int]$cx) ([int](& $sc $modeY))
    Save-Shot $hubWin 'home-settings-advanced'
    # Evidence: the 空闲时释放显存 segment is filled with the accent colour (#7FD9BD) and the
    # 采样温度 presets are on screen, i.e. both clicks landed.
    $bmp = [System.Drawing.Bitmap]::FromFile((Join-Path $OutDir 'home-settings-advanced.png'))
    $seg = $bmp.GetPixel([int]($cx - (& $sc 62)), [int](& $sc $modeY))
    # 采样温度 row of the opened 高级 card: 高级 top + 62 + 17, the selected 0.2 preset.
    $tempY = 84 + 210 + 12 + 62 + 17
    $temp = $bmp.GetPixel([int]($right - (& $sc 234)), [int](& $sc $tempY))
    $bmp.Dispose()
    Write-Output ("settings-advanced evidence: eco segment #{0:X2}{1:X2}{2:X2}, temp preset #{3:X2}{4:X2}{5:X2}" -f `
      $seg.R, $seg.G, $seg.B, $temp.R, $temp.G, $temp.B)
  } finally {
    if (-not $KeepRunning -and $b.Process -and -not $b.Process.HasExited) { Stop-Process -Id $b.Process.Id -Force }
  }
  $report | Format-Table -AutoSize | Out-String | Write-Output
} finally {
  if (-not $KeepRunning) {
    Remove-Item -Recurse -Force $Sandbox -ErrorAction SilentlyContinue
  }
}
