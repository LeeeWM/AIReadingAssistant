param(
  [string]$Sample = '3',
  [string]$Shot = 'D:\AIReadingAssistant\build\e2e.png',
  [switch]$Start,
  [int]$WaitMs = 2200,
  [switch]$NoHook,
  [int]$Command = -1,
  [int]$WaitAfterCommandMs = 1200
)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
Add-Type -AssemblyName System.Windows.Forms
Add-Type @"
using System; using System.Text; using System.Runtime.InteropServices;
public class E2E {
  public delegate bool EnumProc(IntPtr h, IntPtr l);
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc p, IntPtr l);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetWindowText(IntPtr h, StringBuilder sb, int n);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetClassName(IntPtr h, StringBuilder sb, int n);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr FindWindow(string cls, string title);
  [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint msg, UIntPtr w, IntPtr l);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern uint RegisterWindowMessage(string name);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int c);
  [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr after, int x, int y, int cx, int cy, uint flags);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
  public static IntPtr FindByTitle(string part) {
    IntPtr found = IntPtr.Zero;
    EnumWindows((h, l) => { if (!IsWindowVisible(h)) return true; var sb = new StringBuilder(512); GetWindowText(h, sb, 512); if (sb.ToString().Contains(part)) { found = h; return false; } return true; }, IntPtr.Zero);
    return found;
  }
  public static IntPtr FindByClass(string cls) {
    IntPtr found = IntPtr.Zero;
    EnumWindows((h, l) => { var sb = new StringBuilder(256); GetClassName(h, sb, 256); if (sb.ToString() == cls) { found = h; return false; } return true; }, IntPtr.Zero);
    return found;
  }
}
"@
[void][E2E]::SetProcessDPIAware()

if ($Start) {
  $app = Start-Process -FilePath 'D:\AIReadingAssistant\build\Release\ReadingAssistant.exe' -Environment @{ READING_ASSISTANT_TEST_HOOK = '1' } -PassThru
  Write-Output "app pid=$($app.Id)"
  Start-Sleep -Seconds 5
  Start-Process msedge.exe -ArgumentList '--user-data-dir=D:\AIReadingAssistant\build\edge-ui', '--remote-debugging-port=9333', '--no-first-run', '--no-default-browser-check', '--new-window', 'file:///D:/AIReadingAssistant/tests/fixtures/reading.html'
  $deadline = (Get-Date).AddSeconds(25)
  do { Start-Sleep -Milliseconds 700; $edge = [E2E]::FindByTitle('Reader Lab') } while ($edge -eq [IntPtr]::Zero -and (Get-Date) -lt $deadline)
  Write-Output "edge hwnd=$edge"
  Start-Sleep -Milliseconds 1200
} else {
  $edge = [E2E]::FindByTitle('Reader Lab')
}

function Invoke-Cdp([string]$expr) {
  $targets = Invoke-RestMethod 'http://127.0.0.1:9333/json'
  $page = $targets | Where-Object { $_.url -like '*reading.html*' } | Select-Object -First 1
  if (-not $page) { throw 'CDP page not found' }
  $ws = [System.Net.WebSockets.ClientWebSocket]::new()
  $ct = [System.Threading.CancellationToken]::None
  $ws.ConnectAsync([Uri]$page.webSocketDebuggerUrl, $ct).Wait()
  $msg = '{"id":1,"method":"Runtime.evaluate","params":{"expression":' + ($expr | ConvertTo-Json) + '}}'
  $bytes = [Text.Encoding]::UTF8.GetBytes($msg)
  $ws.SendAsync([ArraySegment[byte]]::new($bytes), [System.Net.WebSockets.WebSocketMessageType]::Text, $true, $ct).Wait()
  $buf = New-Object byte[] 8192
  $seg = [ArraySegment[byte]]::new($buf)
  $res = $ws.ReceiveAsync($seg, $ct).Result
  $text = [Text.Encoding]::UTF8.GetString($buf, 0, $res.Count)
  $ws.Dispose()
  return $text
}

if ($Sample -ne '') {
  $r = Invoke-Cdp "(() => { selectSample('$Sample'); const s = getSelection(); return s.toString() + '|' + s.getRangeAt(0).startOffset + '|' + s.getRangeAt(0).endOffset; })()"
  Write-Output "cdp: $r"
}
# Bring the test window to the foreground at a fixed frame.
if ($edge -ne [IntPtr]::Zero) {
  [void][E2E]::ShowWindow($edge, 9)
  [void][E2E]::SetWindowPos($edge, [IntPtr]::Zero, 60, 40, 1200, 900, 0x0040)
  Start-Sleep -Milliseconds 300
  [void][E2E]::SetForegroundWindow($edge)
  Start-Sleep -Milliseconds 400
  Write-Output ("fg={0} edge={1} match={2}" -f [E2E]::GetForegroundWindow(), $edge, ([E2E]::GetForegroundWindow() -eq $edge))
}
if ($edge -ne [IntPtr]::Zero) {
  Add-Type -AssemblyName UIAutomationClient
  Add-Type -AssemblyName UIAutomationTypes
  $root = [System.Windows.Automation.AutomationElement]::FromHandle($edge)
  $cond = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::ControlTypeProperty, [System.Windows.Automation.ControlType]::Document)
  $docs = $root.FindAll([System.Windows.Automation.TreeScope]::Descendants, $cond)
  $target = $null
  for ($i = 0; $i -lt $docs.Count; $i++) {
    $d = $docs.Item($i)
    Write-Output ("doc[{0}] name='{1}' offscreen={2}" -f $i, $d.Current.Name, $d.Current.IsOffscreen)
    if (-not $d.Current.IsOffscreen -and (-not $target -or $d.Current.Name -like '*Reader Lab*' -or $d.Current.Name -like '*同一个词*')) { $target = $d }
  }
  if ($target) {
    try { $target.SetFocus() } catch { Write-Output "SetFocus: $_" }
    Start-Sleep -Milliseconds 300
    $f = [System.Windows.Automation.AutomationElement]::FocusedElement
    Write-Output ("focused element: " + $f.Current.ControlType.ProgrammaticName + " | " + $f.Current.Name)
  }
}
if (-not $NoHook) {
  $hook = [E2E]::RegisterWindowMessage('ReadingAssistant.TestHook')
  $hostw = [E2E]::FindByClass('ReadingAssistantHost')
  if ($hostw -eq [IntPtr]::Zero) { Write-Output 'host window not found'; exit 3 }
  [void][E2E]::PostMessage($hostw, $hook, [UIntPtr]::Zero, [IntPtr]::Zero)
  Write-Output 'hook posted'
  Start-Sleep -Milliseconds $WaitMs
}
if ($Command -ge 0) {
  $popup = [E2E]::FindByClass('ReadingAssistantPopup')
  if ($popup -eq [IntPtr]::Zero) { Write-Output 'popup not found'; exit 4 }
  [void][E2E]::PostMessage($popup, 0x8000 + 30, [UIntPtr]$Command, [IntPtr]::Zero)
  Write-Output "command $Command posted"
  Start-Sleep -Milliseconds $WaitAfterCommandMs
}
$popup = [E2E]::FindByClass('ReadingAssistantPopup')
if ($popup -ne [IntPtr]::Zero) {
  $rect = New-Object E2E+RECT
  [void][E2E]::GetWindowRect($popup, [ref]$rect)
  Write-Output ("popup rect: {0},{1} - {2},{3} visible={4}" -f $rect.Left, $rect.Top, $rect.Right, $rect.Bottom, [E2E]::IsWindowVisible($popup))
}
$bounds = [System.Windows.Forms.Screen]::PrimaryScreen.Bounds
$bmp = New-Object System.Drawing.Bitmap $bounds.Width, $bounds.Height
$g = [System.Drawing.Graphics]::FromImage($bmp)
$g.CopyFromScreen($bounds.Left, $bounds.Top, 0, 0, $bmp.Size)
$bmp.Save($Shot, [System.Drawing.Imaging.ImageFormat]::Png)
$g.Dispose(); $bmp.Dispose()
Write-Output "shot -> $Shot"
