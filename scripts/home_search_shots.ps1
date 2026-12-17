param(
  [string]$OutDir = (Join-Path $PSScriptRoot '..\docs\design-brief\images\round3'),
  [string]$Sandbox = (Join-Path $PSScriptRoot '..\build\home-search-shots-appdata'),
  [string]$Exe = (Join-Path $PSScriptRoot '..\build\Release\ReadingAssistant.exe'),
  [string]$Query = 'trying',
  [string]$Sentence = 'She found his attitude rather trying.',
  [switch]$NoModel,
  [switch]$KeepRunning
)
# 阶段 3 主界面查词 end-to-end evidence: opens the real hub window on 查词, types into the
# header search box (a real EDIT child, control id 309), submits with Enter, waits for the
# streaming AI 详解 and the 词典 card, clicks the 英音 chip and 收藏, then looks a whole sentence
# up. Uses a throwaway APPDATA/LOCALAPPDATA sandbox and READING_ASSISTANT_TEST_HOOK=1, so the
# user's own tray instance, config and learning.db are untouched.
# -NoModel puts lifecycle=manual into the sandbox config: nothing is loaded, the 详解 card only
# shows the 「加载模型」 state (fast, no GPU).
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
Add-Type @"
using System;
using System.Text;
using System.Runtime.InteropServices;
public class HubSearch {
  public delegate bool EnumProc(IntPtr h, IntPtr l);
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc p, IntPtr l);
  [DllImport("user32.dll")] public static extern bool EnumChildWindows(IntPtr parent, EnumProc p, IntPtr l);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetClassName(IntPtr h, StringBuilder sb, int n);
  [DllImport("user32.dll")] public static extern int GetDlgCtrlID(IntPtr h);
  [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint msg, UIntPtr w, IntPtr l);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr SendMessage(IntPtr h, uint msg, IntPtr w, string l);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr SendMessage(IntPtr h, uint msg, IntPtr w, StringBuilder l);
  [DllImport("user32.dll")] public static extern IntPtr SendMessage(IntPtr h, uint msg, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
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
  public static IntPtr FindChildById(IntPtr parent, int id) {
    IntPtr found = IntPtr.Zero;
    EnumChildWindows(parent, (h, l) => {
      if (GetDlgCtrlID(h) == id) { found = h; return false; }
      return true;
    }, IntPtr.Zero);
    return found;
  }
}
"@

New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$utf8 = New-Object System.Text.UTF8Encoding($false)
$sandboxAppData = Join-Path $Sandbox 'ReadingAssistant'
New-Item -ItemType Directory -Force -Path $sandboxAppData | Out-Null
# A fresh profile every run: the evidence of this run must not depend on an earlier one.
foreach ($stale in @('learning.db', 'tts')) {
  $path = Join-Path $sandboxAppData $stale
  if (Test-Path $path) { Remove-Item -Recurse -Force $path }
}

$source = Join-Path $env:APPDATA 'ReadingAssistant\config.json'
if (-not (Test-Path $source)) { throw "missing $source" }
$config = Get-Content $source -Raw | ConvertFrom-Json
if ($NoModel) { $config.lifecycle = 'manual' } else { $config.lifecycle = 'resident' }
$config.PSObject.Properties.Remove('popupWidth')
$config.PSObject.Properties.Remove('popupHeight')
[IO.File]::WriteAllText((Join-Path $sandboxAppData 'config.json'), ($config | ConvertTo-Json -Depth 6), $utf8)
# The 词典 card reads the offline 欧路 index out of APPDATA; the sandbox starts with a copy so
# the real one is never opened for writing.
$eudicSource = Join-Path $env:APPDATA 'ReadingAssistant\eudic-dicts.db'
if (Test-Path $eudicSource) {
  Copy-Item $eudicSource (Join-Path $sandboxAppData 'eudic-dicts.db') -Force
} else {
  Write-Output 'eudic index: missing in APPDATA, the 词典 card will show its empty state'
}

$log = Join-Path $sandboxAppData 'app.log'
$ttsDir = Join-Path $sandboxAppData 'tts'
$app = Start-Process -FilePath $Exe -PassThru -Environment @{
  APPDATA = $Sandbox
  LOCALAPPDATA = $Sandbox
  READING_ASSISTANT_TEST_HOOK = '1'
}

function Log-Size { if (Test-Path $log) { return ([IO.FileInfo]$log).Length } else { return 0 } }
function Log-Since([int]$from) {
  if (-not (Test-Path $log)) { return '' }
  $bytes = [IO.File]::ReadAllBytes($log)
  if ($from -ge $bytes.Length) { return '' }
  return $utf8.GetString($bytes, $from, $bytes.Length - $from)
}
function Wait-Log([int]$from, [string]$pattern, [int]$timeoutMs) {
  $until = (Get-Date).AddMilliseconds($timeoutMs)
  do {
    if ((Log-Since $from) -match $pattern) { return $true }
    Start-Sleep -Milliseconds 250
  } while ((Get-Date) -lt $until)
  return $false
}

try {
  $hostWin = [IntPtr]::Zero
  $homeWin = [IntPtr]::Zero
  $deadline = (Get-Date).AddSeconds(25)
  do {
    Start-Sleep -Milliseconds 400
    $hostWin = [HubSearch]::FindByClass('ReadingAssistantHost')
  } while ($hostWin -eq [IntPtr]::Zero -and (Get-Date) -lt $deadline)
  if ($hostWin -eq [IntPtr]::Zero) { throw 'host window not found' }
  Start-Sleep -Milliseconds 800

  $homeMessage = [HubSearch]::RegisterWindowMessage('ReadingAssistant.Home')
  $homeCmd = [HubSearch]::RegisterWindowMessage('ReadingAssistant.HomeCmd')
  # Section 4 = 查词 (see HomeSection in src/app/home_window.h).
  [void][HubSearch]::PostMessage($hostWin, $homeMessage, [UIntPtr]4, [IntPtr]::Zero)
  $deadline = (Get-Date).AddSeconds(15)
  do {
    Start-Sleep -Milliseconds 300
    $homeWin = [HubSearch]::FindByClass('ReadingAssistantHome')
  } while ($homeWin -eq [IntPtr]::Zero -and (Get-Date) -lt $deadline)
  if ($homeWin -eq [IntPtr]::Zero) { throw 'hub window not found' }
  Start-Sleep -Milliseconds 700

  function Save-Shot([string]$name) {
    $rect = New-Object HubSearch+RECT
    [void][HubSearch]::GetWindowRect($homeWin, [ref]$rect)
    $w = $rect.Right - $rect.Left; $h = $rect.Bottom - $rect.Top
    $bmp = New-Object System.Drawing.Bitmap $w, $h
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $hdc = $g.GetHdc()
    [void][HubSearch]::PrintWindow($homeWin, $hdc, 2)
    $g.ReleaseHdc($hdc)
    $g.Dispose()
    $bmp.Save((Join-Path $OutDir "$name.png"), [System.Drawing.Imaging.ImageFormat]::Png)
    $bmp.Dispose()
    Write-Output "shot -> $name.png ($w x $h)"
  }
  function Send-Command([int]$cmd) {
    [void][HubSearch]::PostMessage($hostWin, $homeCmd, [UIntPtr]$cmd, [IntPtr]::Zero)
    Start-Sleep -Milliseconds 700
  }
  # Commands of src/app/home_window.h (the Cmd enum; tests/test_repository.py locks the order).
  $CmdSearchSpeakUk = 35
  $CmdSearchSave = 37
  $CmdSearchRetry = 41
  $CmdNavSearch = 32

  # ---- 1. the empty 查词 page + the header search box ----
  Save-Shot 'search-empty'
  $edit = [HubSearch]::FindChildById($homeWin, 309)
  if ($edit -eq [IntPtr]::Zero) { throw 'header search EDIT (id 309) not found' }
  $editRect = New-Object HubSearch+RECT
  [void][HubSearch]::GetWindowRect($edit, [ref]$editRect)
  Write-Output ("search box: {0}x{1} at ({2},{3})" -f ($editRect.Right - $editRect.Left), ($editRect.Bottom - $editRect.Top), $editRect.Left, $editRect.Top)

  # ---- 2. type a word and submit with Enter ----
  $mark = Log-Size
  [void][HubSearch]::SendMessage($edit, 0x000C, [IntPtr]::Zero, $Query)          # WM_SETTEXT
  Start-Sleep -Milliseconds 300
  Save-Shot 'search-typed'
  $submitMark = Log-Size
  [void][HubSearch]::SendMessage($edit, 0x0100, [IntPtr]0x0D, [IntPtr]0x001C0001) # WM_KEYDOWN VK_RETURN
  $answered = Wait-Log $submitMark 5
  $wait = if ($NoModel) { 6000 } else { 90000 }
  $done = Wait-Log $submitMark 'query tpl=\w+ status=\w+' $wait
  Start-Sleep -Milliseconds 600
  Save-Shot 'search-word'
  $logNow = Log-Since $submitMark
  Write-Output ("submit: lookup_logged={0} detail={1}" -f ($logNow -match 'home lookup mode=\w+'), ([regex]::Match($logNow, 'home lookup mode=\w+').Value))
  Write-Output ("answer: done={0} detail={1}" -f $done, ([regex]::Match($logNow, 'query tpl=\w+ status=\w+[^\r\n]*').Value))

  # ---- 3. 英音 chip: real Piper (or SAPI) synthesis of the headword ----
  $ttsBefore = @()
  if (Test-Path $ttsDir) { $ttsBefore = @(Get-ChildItem $ttsDir -Filter *.wav | Select-Object -ExpandProperty Name) }
  [void][HubSearch]::PostMessage($hostWin, $homeCmd, [UIntPtr]$CmdSearchSpeakUk, [IntPtr]::Zero)
  # A word is read out in well under a second: this frame catches the chip in its reading state
  # (stop square) instead of the idle speaker.
  Start-Sleep -Milliseconds 320
  Save-Shot 'search-speaking'
  Start-Sleep -Milliseconds 1800
  $ttsAfter = @()
  if (Test-Path $ttsDir) { $ttsAfter = @(Get-ChildItem $ttsDir -Filter *.wav | Select-Object -ExpandProperty Name) }
  Write-Output ("pronounce: wav_before={0} wav_after={1} new={2}" -f $ttsBefore.Count, $ttsAfter.Count, (@($ttsAfter | Where-Object { $ttsBefore -notcontains $_ }) -join ','))

  # ---- 4. 收藏: the word lands in learning.db with its 音标 ----
  Send-Command $CmdSearchSave
  $db = Join-Path $sandboxAppData 'learning.db'
  if (Test-Path $db) {
    $probe = "import sqlite3,sys;sys.stdout.reconfigure(encoding='utf-8',errors='replace');d=sqlite3.connect(sys.argv[1]);n=d.execute('select count(*) from vocabulary').fetchone()[0];r=d.execute('select selected, ipa, ipaUk, ipaUs from vocabulary order by created desc limit 1').fetchone();print(n, r)"
    $row = & python -c $probe $db
    Write-Output "favorite: count, word, ipa, ipaUk, ipaUs = $row"
  } else {
    Write-Output 'favorite: learning.db not created'
  }
  Save-Shot 'search-saved'

  # ---- 5. a whole sentence: wrapped 大词头 + 词典 empty note ----
  $sentenceMark = Log-Size
  [void][HubSearch]::SendMessage($edit, 0x000C, [IntPtr]::Zero, $Sentence)
  Start-Sleep -Milliseconds 250
  $buffer = New-Object System.Text.StringBuilder 512
  [void][HubSearch]::SendMessage($edit, 0x000D, [IntPtr]512, $buffer)   # WM_GETTEXT
  Write-Output ("search box text: '{0}'" -f $buffer.ToString())
  [void][HubSearch]::SendMessage($edit, 0x0100, [IntPtr]0x0D, [IntPtr]0x001C0001)
  # A sentence is the long answer: the frame a little after Enter catches the 详解 card while
  # the text is still growing (the same page, before the stream ends).
  if (-not $NoModel) {
    Start-Sleep -Milliseconds 620
    Save-Shot 'search-streaming'
  }
  $sentenceDone = Wait-Log $sentenceMark 'query tpl=\w+ status=\w+' $wait
  Start-Sleep -Milliseconds 700
  Save-Shot 'search-sentence'
  $logNow = Log-Since $sentenceMark
  Write-Output ("sentence: mode={0} done={1} detail={2}" -f ([regex]::Match($logNow, 'home lookup mode=\w+').Value), $sentenceDone, ([regex]::Match($logNow, 'query tpl=\w+ status=\w+[^\r\n]*').Value))

  # ---- 6. switching sections keeps the answer; coming back shows it again ----
  Send-Command 1                                   # CmdNavOverview
  Save-Shot 'overview-search-prompt'
  Send-Command $CmdNavSearch
  Save-Shot 'search-back'
  $cmd = if ($NoModel) { 43 } else { $CmdSearchRetry }   # CmdSearchLoad / CmdSearchRetry
  $retryMark = Log-Size
  Send-Command $cmd
  Start-Sleep -Milliseconds 1200
  $logNow = Log-Since $retryMark
  Write-Output ("retry: load_or_query={0}" -f ([regex]::Match($logNow, 'query (needs_load|tpl=\w+ status=\w+|cache=hit)[^\r\n]*').Value))
  Save-Shot 'search-retry'
} finally {
  if (-not $KeepRunning -and $app -and -not $app.HasExited) { Stop-Process -Id $app.Id -Force }
}
