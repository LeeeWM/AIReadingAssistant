param(
  [string]$OutDir = (Join-Path $PSScriptRoot '..\build\mini-shots'),
  [string]$Sandbox = (Join-Path $PSScriptRoot '..\build\mini-shots-appdata'),
  [string]$Exe = (Join-Path $PSScriptRoot '..\build\Release\ReadingAssistant.exe'),
  [string]$Query = 'trying',
  [switch]$NoModel,
  [switch]$Prefill,
  [switch]$TestCtrlM,
  [switch]$KeepRunning
)
# 迷你查词 (Ctrl+M) end-to-end evidence: opens the real window through the app's own hotkey
# path (WM_HOTKEY id 3 → triggerMiniLookup), types into the single-line input row, submits with
# Enter, waits for the real answer and captures the layout. Uses a throwaway APPDATA sandbox
# and READING_ASSISTANT_TEST_HOOK=1, so the user's own tray instance and config are untouched.
# -NoModel puts lifecycle=manual into the sandbox config: nothing is loaded, the answer area
# only shows the "模型未加载" state (fast, no GPU).
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
Add-Type @"
using System;
using System.Text;
using System.Runtime.InteropServices;
public class Mini {
  public delegate bool EnumProc(IntPtr h, IntPtr l);
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc p, IntPtr l);
  [DllImport("user32.dll")] public static extern bool EnumChildWindows(IntPtr parent, EnumProc p, IntPtr l);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetClassName(IntPtr h, StringBuilder sb, int n);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint msg, UIntPtr w, IntPtr l);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr SendMessage(IntPtr h, uint msg, IntPtr w, string l);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr SendMessage(IntPtr h, uint msg, IntPtr w, StringBuilder l);
  [DllImport("user32.dll")] public static extern IntPtr SendMessage(IntPtr h, uint msg, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
  [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
  [DllImport("user32.dll")] public static extern void keybd_event(byte vk, byte scan, uint flags, UIntPtr extra);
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
  public static IntPtr FindChildByClass(IntPtr parent, string cls) {
    IntPtr found = IntPtr.Zero;
    EnumChildWindows(parent, (h, l) => {
      var sb = new StringBuilder(256);
      GetClassName(h, sb, 256);
      if (sb.ToString() == cls) { found = h; return false; }
      return true;
    }, IntPtr.Zero);
    return found;
  }
}
"@
[void][Mini]::SetProcessDPIAware()

New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$sandboxAppData = Join-Path $Sandbox 'ReadingAssistant'
New-Item -ItemType Directory -Force -Path $sandboxAppData | Out-Null
$source = Join-Path $env:APPDATA 'ReadingAssistant\config.json'
if (-not (Test-Path $source)) { throw "missing $source" }
$config = Get-Content $source -Raw | ConvertFrom-Json
if ($NoModel) { $config.lifecycle = 'manual' } else { $config.lifecycle = 'resident' }
# Start from the default sizes: a size the user dragged last time must not change the shots.
$config | Add-Member -Force -NotePropertyName popupWidth -NotePropertyValue 420
$config | Add-Member -Force -NotePropertyName popupHeight -NotePropertyValue 336
$config.PSObject.Properties.Remove('miniWidth')
$config.PSObject.Properties.Remove('miniHeight')
$utf8 = New-Object System.Text.UTF8Encoding($false)
[IO.File]::WriteAllText((Join-Path $sandboxAppData 'config.json'), ($config | ConvertTo-Json -Depth 6), $utf8)

$log = Join-Path $sandboxAppData 'app.log'
# Both AppData roots point at the sandbox: the result store lives in APPDATA, app.log in
# LOCALAPPDATA\ReadingAssistant (see app/log.cpp), so the checks read this run's own log.
$app = Start-Process -FilePath $Exe -PassThru -Environment @{
  APPDATA = $Sandbox
  LOCALAPPDATA = $Sandbox
  READING_ASSISTANT_TEST_HOOK = '1'
}
try {
  $host_ = [IntPtr]::Zero
  $popup = [IntPtr]::Zero
  $deadline = (Get-Date).AddSeconds(25)
  do {
    Start-Sleep -Milliseconds 400
    $host_ = [Mini]::FindByClass('ReadingAssistantHost')
    $popup = [Mini]::FindByClass('ReadingAssistantPopup')
  } while (($host_ -eq [IntPtr]::Zero -or $popup -eq [IntPtr]::Zero) -and (Get-Date) -lt $deadline)
  if ($host_ -eq [IntPtr]::Zero -or $popup -eq [IntPtr]::Zero) { throw 'app windows not found' }
  Start-Sleep -Milliseconds 1500

  function Save-Shot([string]$name) {
    $rect = New-Object Mini+RECT
    [void][Mini]::GetWindowRect($popup, [ref]$rect)
    $w = $rect.Right - $rect.Left; $h = $rect.Bottom - $rect.Top
    $bmp = New-Object System.Drawing.Bitmap $w, $h
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.CopyFromScreen($rect.Left, $rect.Top, 0, 0, $bmp.Size)
    $g.Dispose()
    $bmp.Save((Join-Path $OutDir "$name.png"), [System.Drawing.Imaging.ImageFormat]::Png)
    $bmp.Dispose()
    Write-Output "shot -> $name.png ($w x $h)"
  }
  function Log-Since([int]$from) {
    if (-not (Test-Path $log)) { return '' }
    $bytes = [IO.File]::ReadAllBytes($log)
    if ($from -ge $bytes.Length) { return '' }
    return $utf8.GetString($bytes, $from, $bytes.Length - $from)
  }
  function Log-Size { if (Test-Path $log) { return ([IO.FileInfo]$log).Length } else { return 0 } }
  # The app's own 迷你查词 hotkey path: WM_HOTKEY (0x0312) with wParam = kMiniHotkeyId (3).
  function Hotkey-Mini {
    [void][Mini]::PostMessage($host_, 0x0312, [UIntPtr]3, [IntPtr]::Zero)
    Start-Sleep -Milliseconds 900
  }

  # ---- 1. open through the hotkey path (toggle 1): the empty input state ----
  [void][Mini]::SetCursorPos(720, 420)
  $mark = Log-Size
  Hotkey-Mini
  $visible = [Mini]::IsWindowVisible($popup)
  $rect = New-Object Mini+RECT
  [void][Mini]::GetWindowRect($popup, [ref]$rect)
  Write-Output ("open: visible={0} {1}x{2} at ({3},{4})" -f $visible, ($rect.Right - $rect.Left), ($rect.Bottom - $rect.Top), $rect.Left, $rect.Top)
  Save-Shot 'mini-empty'
  $logNow = Log-Since $mark
  $logNowOpen = $logNow -match "mini hotkey fired"
  Write-Output ("log: mini hotkey fired={0} prefill={1}" -f ($logNow -match 'mini hotkey fired'), ([regex]::Match($logNow, 'mini prefill issue=\d+ ms=\d+').Value))

  # ---- 2. type the word into the input row and submit with Enter ----
  $edit = [Mini]::FindChildByClass($popup, 'Edit')
  if ($edit -eq [IntPtr]::Zero) { throw 'input EDIT child not found' }
  $editRect = New-Object Mini+RECT
  [void][Mini]::GetWindowRect($edit, [ref]$editRect)
  Write-Output ("input row: {0}x{1} at ({2},{3})" -f ($editRect.Right - $editRect.Left), ($editRect.Bottom - $editRect.Top), $editRect.Left, $editRect.Top)
  [void][Mini]::SendMessage($edit, 0x000C, [IntPtr]::Zero, $Query)          # WM_SETTEXT
  Start-Sleep -Milliseconds 300
  $submitMark = Log-Size
  [void][Mini]::SendMessage($edit, 0x0100, [IntPtr]0x0D, [IntPtr]0x001C0001) # WM_KEYDOWN VK_RETURN
  $answer = $false
  $wait = if ($NoModel) { 4000 } else { 60000 }
  $until = (Get-Date).AddMilliseconds($wait)
  do {
    Start-Sleep -Milliseconds 500
    $text = Log-Since $submitMark
    if ($text -match 'query tpl=\w+ status=\w+') { $answer = $true; break }
  } while ((Get-Date) -lt $until)
  Start-Sleep -Milliseconds 1200
  Save-Shot 'mini-result'
  $logNow = Log-Since $submitMark
  Write-Output ("submit: query_logged={0} detail={1}" -f $answer, ([regex]::Match($logNow, 'query tpl=\w+ status=\w+[^\r\n]*').Value))
  Write-Output ("log: mini lookup mode={0}" -f ([regex]::Match($logNow, 'mini lookup mode=\w+').Value))

  # ---- 3. same window, next word: the input row is still there (no close, no reopen) ----
  [void][Mini]::SendMessage($edit, 0x000C, [IntPtr]::Zero, 'granted')
  Start-Sleep -Milliseconds 250
  $secondMark = Log-Size
  [void][Mini]::SendMessage($edit, 0x0100, [IntPtr]0x0D, [IntPtr]0x001C0001)
  $until = (Get-Date).AddMilliseconds($wait)
  do {
    Start-Sleep -Milliseconds 500
    $text = Log-Since $secondMark
    if ($text -match 'query tpl=\w+ status=\w+') { break }
  } while ((Get-Date) -lt $until)
  Start-Sleep -Milliseconds 1000
  Save-Shot 'mini-result-2'
  Write-Output ("second word: {0}" -f ([regex]::Match((Log-Since $secondMark), 'query tpl=\w+ status=\w+[^\r\n]*').Value))

  # ---- 4. toggle: the same hotkey closes the window ----
  $closeMark = Log-Size
  Hotkey-Mini
  Write-Output ("toggle close: visible={0} closed_log={1}" -f [Mini]::IsWindowVisible($popup), ((Log-Since $closeMark) -match 'mini hotkey closed'))

  # ---- 5. 最近查词: reopening shows the lookups of this run ----
  Hotkey-Mini
  Save-Shot 'mini-recent'
  Write-Output ("reopen: visible={0}" -f [Mini]::IsWindowVisible($popup))

  # ---- 6. real Ctrl+M with injected keyboard input (RegisterHotKey path) ----
  if ($TestCtrlM -and $logNowOpen -and (!$config.miniHotkey -or $config.miniHotkey -eq 'ctrl+m')) {
    $keyMark = Log-Size
    [void][Mini]::SetCursorPos(720, 420)
    [Mini]::keybd_event(0x11, 0, 0, [UIntPtr]::Zero)                    # Ctrl down
    Start-Sleep -Milliseconds 60
    [Mini]::keybd_event(0x4D, 0, 0, [UIntPtr]::Zero)                    # M down
    Start-Sleep -Milliseconds 60
    [Mini]::keybd_event(0x4D, 0, 2, [UIntPtr]::Zero)                    # M up
    [Mini]::keybd_event(0x11, 0, 2, [UIntPtr]::Zero)                    # Ctrl up
    Start-Sleep -Milliseconds 1200
    $afterKey = Log-Since $keyMark
    Write-Output ("real ctrl+m: fired={0} closed={1} visible={2}" -f ($afterKey -match 'mini hotkey fired'), ($afterKey -match 'mini hotkey closed'), [Mini]::IsWindowVisible($popup))
  } else {
    Write-Output 'real ctrl+m: skipped (requires -TestCtrlM and active sandbox Ctrl+M)'
  }

  # ---- 7. config.json: the mini size keys exist next to the popup ones ----
  $saved = Get-Content (Join-Path $sandboxAppData 'config.json') -Raw | ConvertFrom-Json
  Write-Output ("config: miniWidth={0} miniHeight={1} popupWidth={2} popupHeight={3}" -f $saved.miniWidth, $saved.miniHeight, $saved.popupWidth, $saved.popupHeight)

  # ---- 8. 划词带入 (-Prefill): the selection of another process's text control is read into
  # the input row before the window takes the keyboard. Needs a WinForms text box, so the
  # script has to run with -STA: `pwsh -STA -File scripts\mini_shots.ps1 -Prefill`.
  if ($Prefill) {
    if ([Threading.Thread]::CurrentThread.GetApartmentState() -ne 'STA') {
      Write-Output 'prefill: skipped (-Prefill needs -STA for the WinForms fixture)'
    } else {
      Add-Type -AssemblyName System.Windows.Forms | Out-Null
      $form = New-Object System.Windows.Forms.Form
      $form.Text = 'mini prefill fixture'; $form.Width = 760; $form.Height = 220
      $box = New-Object System.Windows.Forms.TextBox
      $box.Multiline = $true; $box.Dock = 'Fill'
      $box.Text = 'The plan looked simple. She found his attitude rather trying. Nobody argued.'
      $form.Controls.Add($box); $form.Show()
      [System.Windows.Forms.Application]::DoEvents()
      $selStart = $box.Text.IndexOf($Query)
      $box.Focus() | Out-Null; $box.Select($selStart, $Query.Length)
      [System.Windows.Forms.Application]::DoEvents()
      # The foreground may only be taken after an ALT press from a background process.
      [Mini]::keybd_event(0x12, 0, 0, [UIntPtr]::Zero); [Mini]::keybd_event(0x12, 0, 2, [UIntPtr]::Zero)
      [void][Mini]::SetForegroundWindow($form.Handle)
      $box.Focus() | Out-Null; $box.Select($selStart, $Query.Length)
      [System.Windows.Forms.Application]::DoEvents()
      $prefillMark = Log-Size
      [void][Mini]::PostMessage($host_, 0x0312, [UIntPtr]3, [IntPtr]::Zero)
      $until = (Get-Date).AddMilliseconds(2500)
      do {                     # the fixture keeps pumping: UIA talks to it across processes
        [System.Windows.Forms.Application]::DoEvents()
        Start-Sleep -Milliseconds 30
      } while ((Get-Date) -lt $until)
      $edit = [Mini]::FindChildByClass($popup, 'Edit')
      $buffer = New-Object System.Text.StringBuilder 512
      [void][Mini]::SendMessage($edit, 0x000D, [IntPtr]512, $buffer)     # WM_GETTEXT
      Write-Output ("prefill: input='{0}' {1}" -f $buffer.ToString(), [regex]::Match((Log-Since $prefillMark), 'mini prefill issue=\d+ ms=\d+').Value)
      Save-Shot 'mini-prefill'
      $form.Close()
    }
  }
} finally {
  if (-not $KeepRunning -and $app -and -not $app.HasExited) { Stop-Process -Id $app.Id -Force }
}
