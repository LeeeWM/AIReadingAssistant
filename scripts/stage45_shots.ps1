param(
  [string]$OutDir = (Join-Path $PSScriptRoot '..\docs\design-brief\images\round4'),
  [string]$Sandbox = (Join-Path $PSScriptRoot '..\build\stage45-shots-appdata'),
  [string]$Exe = (Join-Path $PSScriptRoot '..\build\Release\ReadingAssistant.exe'),
  [string]$Query = 'trying',
  [switch]$NoModel,
  [switch]$KeepRunning
)
# 阶段 4 + 5 end-to-end evidence:
#   · 设置页「网页搜索」卡片（三组引擎 chips + 自定义模板 EDIT）与「启动与常规」卡片（4 个开关）
#   · 四个开关点一下立即生效并写盘：注册表 Run 键（值名 ReadingAssistant，键路径用
#     READING_ASSISTANT_RUN_KEY 指到沙盒键，绝不动真实自启项）+ config.json 三项
#   · 概览页「开机自启 / 静默启动」两个快捷开关与设置页同一状态
#   · 引擎选择 → 主界面「网页搜索」「百科」按钮交出的 URL（READING_ASSISTANT_NO_BROWSER=1
#     时只写日志，不开浏览器；实测过一次真实 ShellExecute）
#   · 静默启动关掉后启动弹出主界面、preloadModel=false 启动不加载模型、closeToTray=false
#     点 ✕ 直接退出（走托盘「退出」同一条 DestroyWindow(host) 路径）
# 全部在一次性 APPDATA / LOCALAPPDATA / 注册表键沙盒里跑，用户自己的实例、配置、学习库不受影响。
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
Add-Type @"
using System;
using System.Text;
using System.Runtime.InteropServices;
public class Stage45 {
  public delegate bool EnumProc(IntPtr h, IntPtr l);
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc p, IntPtr l);
  [DllImport("user32.dll")] public static extern bool EnumChildWindows(IntPtr parent, EnumProc p, IntPtr l);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetClassName(IntPtr h, StringBuilder sb, int n);
  [DllImport("user32.dll")] public static extern int GetDlgCtrlID(IntPtr h);
  [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint msg, UIntPtr w, IntPtr l);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr SendMessage(IntPtr h, uint msg, IntPtr w, string l);
  [DllImport("user32.dll")] public static extern IntPtr SendMessage(IntPtr h, uint msg, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr dc, uint flags);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern uint RegisterWindowMessage(string name);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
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
  // Only a window of the given process: the sandbox runs next to nothing else, but a stale
  // window of an earlier run must never be mistaken for this one.
  public static IntPtr FindByClassOf(string cls, uint pid) {
    IntPtr found = IntPtr.Zero;
    EnumWindows((h, l) => {
      var sb = new StringBuilder(256);
      GetClassName(h, sb, 256);
      if (sb.ToString() == cls) {
        uint owner; GetWindowThreadProcessId(h, out owner);
        if (owner == pid) { found = h; return false; }
      }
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

# The non-test-hook launches of step 8/9 use the app's real single-instance mutex: they only
# work while the user's own tray instance is not running.
$otherInstance = @(Get-Process ReadingAssistant -ErrorAction SilentlyContinue | Where-Object { $_.Id -ne 0 })
if ($otherInstance.Count -gt 0) {
  Write-Output 'WARNING: ReadingAssistant is already running; steps 8/9 (normal start) will be skipped'
}

New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$utf8 = New-Object System.Text.UTF8Encoding($false)
$sandboxAppData = Join-Path $Sandbox 'ReadingAssistant'
New-Item -ItemType Directory -Force -Path $sandboxAppData | Out-Null
foreach ($stale in @('learning.db', 'tts')) {
  $path = Join-Path $sandboxAppData $stale
  if (Test-Path $path) { Remove-Item -Recurse -Force $path }
}

# A sandbox registry key: the real Run key is never read or written by this script.
$runKey = 'Software\ReadingAssistantTest\Run'
$env:READING_ASSISTANT_RUN_KEY = $runKey
Remove-Item -Path "HKCU:\$runKey" -Recurse -Force -ErrorAction SilentlyContinue

function Read-RunValue {
  try { return (Get-ItemProperty -Path "HKCU:\$runKey" -Name 'ReadingAssistant' -ErrorAction Stop).ReadingAssistant }
  catch { return $null }
}

$source = Join-Path $env:APPDATA 'ReadingAssistant\config.json'
if (-not (Test-Path $source)) { throw "missing $source" }
$config = Get-Content $source -Raw | ConvertFrom-Json
if ($NoModel) { $config.lifecycle = 'manual' } else { $config.lifecycle = 'resident' }
$config | Add-Member -NotePropertyName webSearchEngine -NotePropertyValue 'cambridge' -Force
$config | Add-Member -NotePropertyName webEncyclopedia -NotePropertyValue 'baike' -Force
$config | Add-Member -NotePropertyName webSearchTemplate -NotePropertyValue 'https://example.com/s?q={q}' -Force
$config | Add-Member -NotePropertyName silentStart -NotePropertyValue $true -Force
$config | Add-Member -NotePropertyName preloadModel -NotePropertyValue $true -Force
$config | Add-Member -NotePropertyName closeToTray -NotePropertyValue $true -Force
$config.PSObject.Properties.Remove('popupWidth')
$config.PSObject.Properties.Remove('popupHeight')
$configPath = Join-Path $sandboxAppData 'config.json'
[IO.File]::WriteAllText($configPath, ($config | ConvertTo-Json -Depth 6), $utf8)
if (Test-Path (Join-Path $env:APPDATA 'ReadingAssistant\eudic-dicts.db')) {
  Copy-Item (Join-Path $env:APPDATA 'ReadingAssistant\eudic-dicts.db') (Join-Path $sandboxAppData 'eudic-dicts.db') -Force
}

$log = Join-Path $sandboxAppData 'app.log'
$app = Start-Process -FilePath $Exe -PassThru -Environment @{
  APPDATA = $Sandbox
  LOCALAPPDATA = $Sandbox
  READING_ASSISTANT_TEST_HOOK = '1'
  # URLs are proven from app.log; no browser window opens on every click.
  READING_ASSISTANT_NO_BROWSER = '1'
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
function Read-Config { return (Get-Content $configPath -Raw | ConvertFrom-Json) }

try {
  $hostWin = [IntPtr]::Zero
  $deadline = (Get-Date).AddSeconds(25)
  do {
    Start-Sleep -Milliseconds 400
    $hostWin = [Stage45]::FindByClassOf('ReadingAssistantHost', [uint32]$app.Id)
  } while ($hostWin -eq [IntPtr]::Zero -and (Get-Date) -lt $deadline)
  if ($hostWin -eq [IntPtr]::Zero) { throw 'host window not found' }
  Start-Sleep -Milliseconds 800

  $homeMessage = [Stage45]::RegisterWindowMessage('ReadingAssistant.Home')
  $homeCmd = [Stage45]::RegisterWindowMessage('ReadingAssistant.HomeCmd')
  [void][Stage45]::PostMessage($hostWin, $homeMessage, [UIntPtr]3, [IntPtr]::Zero)   # 3 = 设置
  $homeWin = [IntPtr]::Zero
  $deadline = (Get-Date).AddSeconds(15)
  do {
    Start-Sleep -Milliseconds 300
    $homeWin = [Stage45]::FindByClassOf('ReadingAssistantHome', [uint32]$app.Id)
  } while ($homeWin -eq [IntPtr]::Zero -and (Get-Date) -lt $deadline)
  if ($homeWin -eq [IntPtr]::Zero) { throw 'hub window not found' }
  Start-Sleep -Milliseconds 700

  function Save-Shot([string]$name) {
    $rect = New-Object Stage45+RECT
    [void][Stage45]::GetWindowRect($homeWin, [ref]$rect)
    $w = $rect.Right - $rect.Left; $h = $rect.Bottom - $rect.Top
    $bmp = New-Object System.Drawing.Bitmap $w, $h
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $hdc = $g.GetHdc()
    [void][Stage45]::PrintWindow($homeWin, $hdc, 2)
    $g.ReleaseHdc($hdc)
    $g.Dispose()
    $bmp.Save((Join-Path $OutDir "$name.png"), [System.Drawing.Imaging.ImageFormat]::Png)
    $bmp.Dispose()
    Write-Output "shot -> $name.png ($w x $h)"
  }
  # wParam = command id, lParam = data (an engine chip's list index).
  function Send-Command([int]$cmd, [int]$data = -1) {
    [void][Stage45]::PostMessage($hostWin, $homeCmd, [UIntPtr]$cmd, [IntPtr]$data)
    Start-Sleep -Milliseconds 600
  }
  # One wheel notch down: WM_MOUSEWHEEL with delta -120 in the high word (0xFF880000).
  function Scroll-Down([int]$notches) {
    for ($i = 0; $i -lt $notches; $i++) {
      [void][Stage45]::PostMessage($homeWin, 0x020A, [UIntPtr]4287102976, [IntPtr](60 * 65536))
      Start-Sleep -Milliseconds 90
    }
  }
  # Command ids of src/app/home_window.h (tests/test_repository.py locks the enum order).
  $CmdNavOverview = 1
  $CmdClose = 6
  $CmdSaveSettings = 26
  $CmdNavSearch = 32
  $CmdSearchWeb = 39
  $CmdSearchWiki = 40
  $CmdPickWebEngine = 44
  $CmdPickWebEncyclopedia = 45
  $CmdToggleAutostart = 46
  $CmdToggleSilentStart = 47
  $CmdTogglePreloadModel = 48
  $CmdToggleCloseToTray = 49

  # ---- 1. 设置页顶部（原有卡片没被改坏）----
  Save-Shot 'settings-top'

  # ---- 2. 滚到底：网页搜索卡片 + 启动与常规卡片 ----
  Scroll-Down 16
  Start-Sleep -Milliseconds 400
  Save-Shot 'settings-web-startup'

  # ---- 3. 网页搜索卡片：模板 EDIT 只在选「自定义」时出现 ----
  $templateEdit = [Stage45]::FindChildById($homeWin, 310)
  if ($templateEdit -eq [IntPtr]::Zero) { throw 'template EDIT (id 310) not found' }
  $visibleBefore = [Stage45]::IsWindowVisible($templateEdit)
  Send-Command $CmdPickWebEngine 1              # 引擎表第 2 个 = google
  $cfg = Read-Config
  Write-Output ("custom template EDIT visible (cambridge selected): {0}" -f $visibleBefore)
  Write-Output ("config after picking google (未保存): webSearchEngine={0}" -f $cfg.webSearchEngine)
  Send-Command $CmdSaveSettings
  $cfg = Read-Config
  Write-Output ("saved: webSearchEngine={0} webEncyclopedia={1} template={2}" -f $cfg.webSearchEngine, $cfg.webEncyclopedia, $cfg.webSearchTemplate)
  Send-Command $CmdPickWebEngine 3              # 自定义（引擎表 0 必应 / 1 Google / 2 百度 / 3 自定义）
  Send-Command $CmdPickWebEncyclopedia 7        # 维基英文（… 6 维基中文 / 7 维基英文 / 8 百度百科）
  Start-Sleep -Milliseconds 400
  $visibleAfter = [Stage45]::IsWindowVisible($templateEdit)
  Save-Shot 'settings-web-custom'
  Send-Command $CmdSaveSettings
  $cfg = Read-Config
  Write-Output ("saved: webSearchEngine={0} webEncyclopedia={1} template={2} (模板框可见={3})" -f $cfg.webSearchEngine, $cfg.webEncyclopedia, $cfg.webSearchTemplate, $visibleAfter)

  # ---- 4. 启动与常规卡片四个开关：点一下立即生效并写盘 ----
  Send-Command $CmdToggleAutostart
  $value = Read-RunValue
  Write-Output ("autostart on -> registry value: {0}" -f $value)
  Write-Output ("autostart on -> value name / build ok: {0}" -f ($value -like '*ReadingAssistant.exe" --autostart'))
  Save-Shot 'settings-autostart-on'
  Send-Command $CmdToggleSilentStart
  Send-Command $CmdTogglePreloadModel
  Send-Command $CmdToggleCloseToTray
  $cfg = Read-Config
  Write-Output ("config switches: silentStart={0} preloadModel={1} closeToTray={2}" -f $cfg.silentStart, $cfg.preloadModel, $cfg.closeToTray)
  Save-Shot 'settings-switches-off'
  Send-Command $CmdToggleAutostart
  Write-Output ("autostart off -> registry value present: {0}" -f ($null -ne (Read-RunValue)))

  # ---- 5. 概览页的两个快捷开关（与设置页同一状态、同一逻辑）----
  Send-Command $CmdNavOverview
  Save-Shot 'overview-quick-switches'
  Send-Command $CmdToggleSilentStart        # 由 概览 打开 → config 里 silentStart 回到 true
  Send-Command $CmdTogglePreloadModel
  Send-Command $CmdToggleCloseToTray
  $cfg = Read-Config
  Write-Output ("overview switches back: silentStart={0} preloadModel={1} closeToTray={2}" -f $cfg.silentStart, $cfg.preloadModel, $cfg.closeToTray)

  # ---- 6. 引擎 → 主界面「网页搜索」「百科」交出的 URL ----
  # config 里此刻是 webSearchEngine=custom + template，百科 = wiki_en：两个按钮的 URL 应各自成立。
  Send-Command $CmdNavSearch
  $edit = [Stage45]::FindChildById($homeWin, 309)
  if ($edit -eq [IntPtr]::Zero) { throw 'header search EDIT (id 309) not found' }
  [void][Stage45]::SendMessage($edit, 0x000C, [IntPtr]::Zero, $Query)     # WM_SETTEXT
  Start-Sleep -Milliseconds 250
  $mark = Log-Size
  Send-Command $CmdSearchWeb
  Send-Command $CmdSearchWiki
  Start-Sleep -Milliseconds 500
  $logNow = Log-Since $mark
  foreach ($line in ($logNow -split "`r?`n" | Where-Object { $_ -match 'web open' })) {
    Write-Output "log: $line"
  }

  # ---- 7. closeToTray=false：✕ 直接退出（和托盘「退出」同一条路径）----
  Send-Command $CmdToggleCloseToTray        # 关掉「关闭主窗口最小化到托盘」
  $cfg = Read-Config
  Write-Output ("before close: closeToTray={0}" -f $cfg.closeToTray)
  Send-Command $CmdClose                    # ✕ 的同一个命令
  Start-Sleep -Milliseconds 900
  Write-Output ("after ✕ with closeToTray=false: process exited={0}" -f $app.HasExited)
} finally {
  if (-not $KeepRunning -and $app -and -not $app.HasExited) { Stop-Process -Id $app.Id -Force }
}

# ---- 8./9. 启动行为：这两项只能在「非 test hook 的正常启动」里看 ----
# A test-hook instance deliberately never opens the hub window on its own, so 静默启动关掉后
# 是否弹主界面 只能用一次普通启动来核对（这也是普通用户真正的启动路径）。
if (-not $KeepRunning -and $otherInstance.Count -eq 0) {
  $sandbox2 = Join-Path $Sandbox 'normal'
  $appData2 = Join-Path $sandbox2 'ReadingAssistant'
  New-Item -ItemType Directory -Force -Path $appData2 | Out-Null
  foreach ($stale in @('learning.db', 'tts', 'app.log')) {
    $path = Join-Path $appData2 $stale
    if (Test-Path $path) { Remove-Item -Recurse -Force $path }
  }
  $cfg2 = Get-Content $configPath -Raw | ConvertFrom-Json
  $cfg2 | Add-Member -NotePropertyName silentStart -NotePropertyValue $false -Force
  $cfg2 | Add-Member -NotePropertyName preloadModel -NotePropertyValue $false -Force
  $cfg2 | Add-Member -NotePropertyName closeToTray -NotePropertyValue $false -Force
  $cfg2 | Add-Member -NotePropertyName lifecycle -NotePropertyValue 'resident' -Force
  [IO.File]::WriteAllText((Join-Path $appData2 'config.json'), ($cfg2 | ConvertTo-Json -Depth 6), $utf8)
  $log2 = Join-Path $appData2 'app.log'

  function Wait-NormalLog([string]$pattern, [int]$timeoutMs) {
    $until = (Get-Date).AddMilliseconds($timeoutMs)
    do {
      if ((Test-Path $log2) -and ((Get-Content $log2 -Raw -Encoding UTF8) -match $pattern)) { return $true }
      Start-Sleep -Milliseconds 250
    } while ((Get-Date) -lt $until)
    return $false
  }

  # ---- 8. 静默启动关闭 + preloadModel=false 的普通启动 ----
  $env:READING_ASSISTANT_RUN_KEY = $runKey
  $normal = Start-Process -FilePath $Exe -PassThru -Environment @{
    APPDATA = $sandbox2
    LOCALAPPDATA = $sandbox2
  }
  try {
    $started = Wait-NormalLog 'start silent=off' 20000
    Start-Sleep -Milliseconds 2500
    $text = if (Test-Path $log2) { Get-Content $log2 -Raw -Encoding UTF8 } else { '' }
    Write-Output ("normal start: silent=off logged={0}" -f $started)
    Write-Output ("normal start: {0}" -f ([regex]::Match($text, 'start silent=\w+[^\r\n]*').Value))
    Write-Output ("normal start: warmup line = '{0}'" -f ([regex]::Match($text, 'start warmup=\w+').Value))
    Write-Output ("normal start: model load lines (runtime ready/failed) = {0}" -f (($text -match 'runtime (ready|failed)').ToString()))
    $hub2 = [Stage45]::FindByClassOf('ReadingAssistantHome', [uint32]$normal.Id)
    $visible = ($hub2 -ne [IntPtr]::Zero) -and [Stage45]::IsWindowVisible($hub2)
    Write-Output ("normal start: hub window opened without asking={0} visible={1}" -f ($hub2 -ne [IntPtr]::Zero), $visible)
    if ($visible) {
      $rect = New-Object Stage45+RECT
      [void][Stage45]::GetWindowRect($hub2, [ref]$rect)
      $bmp = New-Object System.Drawing.Bitmap ($rect.Right - $rect.Left), ($rect.Bottom - $rect.Top)
      $g = [System.Drawing.Graphics]::FromImage($bmp)
      $hdc = $g.GetHdc()
      [void][Stage45]::PrintWindow($hub2, $hdc, 2)
      $g.ReleaseHdc($hdc)
      $g.Dispose()
      $bmp.Save((Join-Path $OutDir 'overview-quick-switches.png'), [System.Drawing.Imaging.ImageFormat]::Png)
      $bmp.Dispose()
      Write-Output 'shot -> overview-quick-switches.png (normal start)'
    }
  } finally {
    if ($normal -and -not $normal.HasExited) { Stop-Process -Id $normal.Id -Force }
    Start-Sleep -Milliseconds 600
  }

  # ---- 9. --autostart 参数（开机自启走的就是这条命令行）----
  # · 命令行不报错，语义同静默启动：即使 config 里 silentStart=false 也不弹主界面
  # · 便携包挪目录后，启动一次就把 Run 键里的命令刷新成当前路径
  New-Item -Path "HKCU:\$runKey" -Force | Out-Null
  Set-ItemProperty -Path "HKCU:\$runKey" -Name 'ReadingAssistant' -Value '"D:\old\ReadingAssistant.exe" --autostart'
  Remove-Item (Join-Path $appData2 'app.log') -ErrorAction SilentlyContinue
  $auto = Start-Process -FilePath $Exe -ArgumentList '--autostart' -PassThru -Environment @{
    APPDATA = $sandbox2
    LOCALAPPDATA = $sandbox2
  }
  try {
    $started = Wait-NormalLog 'start silent=off' 20000
    Start-Sleep -Milliseconds 2500
    $text = if (Test-Path $log2) { Get-Content $log2 -Raw -Encoding UTF8 } else { '' }
    Write-Output ("--autostart: started={0} {1}" -f $started, ([regex]::Match($text, 'start silent=\w+[^\r\n]*').Value))
    Write-Output ("--autostart: autostart refreshed log = {0}" -f (($text -match 'autostart refreshed').ToString()))
    Write-Output ("--autostart: registry value after start = {0}" -f (Read-RunValue))
    $hub3 = [Stage45]::FindByClassOf('ReadingAssistantHome', [uint32]$auto.Id)
    $visible3 = ($hub3 -ne [IntPtr]::Zero) -and [Stage45]::IsWindowVisible($hub3)
    Write-Output ("--autostart: hub window opened={0} (must be False even with silentStart=false)" -f $visible3)
  } finally {
    if ($auto -and -not $auto.HasExited) { Stop-Process -Id $auto.Id -Force }
  }
}

if ($app -and -not $app.HasExited -and -not $KeepRunning) { Stop-Process -Id $app.Id -Force }
Remove-Item -Path "HKCU:\$runKey" -Recurse -Force -ErrorAction SilentlyContinue
Remove-Item Env:\READING_ASSISTANT_RUN_KEY -ErrorAction SilentlyContinue
