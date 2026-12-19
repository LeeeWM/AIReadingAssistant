<#
便携发布包打包脚本（Phase 6）。
默认行为：
  1. 调用 scripts/build.ps1 做 Release 编译与 CTest（可 -SkipBuild 跳过）；
  2. 把主程序、命令行工具、prompts、用户/发布/离线验收文档与许可声明复制到
     dist\ReadingAssistant-<版本>-win-x64；
  3. 自动发现本机 LM Studio 的 llama.cpp CUDA12 运行时并随包复制（可 -RuntimeDir/-VendorDir
     指定，或 -SkipRuntime 不打包运行时）；
  4. 可选 -ModelPath 把 GGUF 模型复制进包内 models\（默认不复制数 GB 的模型）；
  5. 生成 configure.ps1（把包内相对路径写入 %APPDATA%\ReadingAssistant\config.json）、
     manifest.json 与 SHA256SUMS.txt；-Zip 额外生成 zip 与 zip 的 sha256。
只做安装/打包与校验，不联网下载任何运行时或模型。dist/ 已被 .gitignore 忽略，不提交二进制。

校验已有包目录：
  .\scripts\package.ps1 -VerifyDir dist\ReadingAssistant-0.1.0-win-x64
#>
param(
    [ValidateSet("Debug", "Release")][string]$Config = "Release",
    [string]$BuildDir = "build",
    [string]$OutDir = "dist",
    [ValidatePattern('^[0-9][0-9A-Za-z.-]*$')][string]$Version = "",
    [switch]$SkipBuild,
    [string]$RuntimeDir = "",
    [string]$VendorDir = "",
    [string]$ModelPath = "",
    [switch]$SkipRuntime,
    [switch]$Zip,
    [string]$VerifyDir = ""
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot

function Get-Sha256([string]$path) {
    $sha = [System.Security.Cryptography.SHA256]::Create()
    $stream = [System.IO.File]::OpenRead($path)
    try {
        $bytes = $sha.ComputeHash($stream)
    } finally {
        $stream.Dispose()
        $sha.Dispose()
    }
    return (($bytes | ForEach-Object { $_.ToString("x2") }) -join "")
}

function Assert-File([string]$path, [string]$what) {
    if (!(Test-Path -LiteralPath $path -PathType Leaf)) { throw "缺少${what}：$path" }
}

function Verify-Package([string]$dir) {
    $manifestPath = Join-Path $dir "manifest.json"
    if (!(Test-Path -LiteralPath $manifestPath -PathType Leaf)) { throw "找不到 manifest.json：$dir" }
    $manifest = Get-Content -LiteralPath $manifestPath -Raw -Encoding UTF8 | ConvertFrom-Json
    $checked = 0
    foreach ($prop in $manifest.files.PSObject.Properties) {
        $rel = $prop.Name
        $expected = $prop.Value
        if ($rel -eq "manifest.json" -or $rel -eq "SHA256SUMS.txt") { continue }
        $path = Join-Path $dir ($rel -replace '/', '\')
        Assert-File $path "清单文件 $rel"
        $actualHash = Get-Sha256 $path
        $actualSize = (Get-Item -LiteralPath $path).Length
        if ($actualHash -ne $expected.sha256) { throw "SHA-256 不一致：$rel`n  期望 $($expected.sha256)`n  实际 $actualHash" }
        if ($actualSize -ne [int64]$expected.size) { throw "文件大小不一致：$rel 期望 $($expected.size) 实际 $actualSize" }
        $checked++
    }
    if ($checked -eq 0) { throw "manifest.json 中没有可校验的文件" }
    # 再核对 SHA256SUMS.txt 与清单一致，方便外部工具复核。
    $sumsPath = Join-Path $dir "SHA256SUMS.txt"
    Assert-File $sumsPath "SHA256SUMS.txt"
    $sumLines = Get-Content -LiteralPath $sumsPath -Encoding UTF8 | Where-Object { $_.Trim() }
    foreach ($line in $sumLines) {
        if ($line -notmatch '^([0-9a-fA-F]{64})\s+\*?(.+)$') { throw "SHA256SUMS.txt 行格式无效：$line" }
        $hash = $Matches[1].ToLowerInvariant()
        $rel = $Matches[2].Trim()
        $path = Join-Path $dir ($rel -replace '/', '\')
        Assert-File $path "校验和清单文件 $rel"
        if ((Get-Sha256 $path) -ne $hash) { throw "SHA256SUMS.txt 校验失败：$rel" }
    }
    Write-Output "OK: $($manifest.name) $($manifest.version)，$checked 个文件通过 SHA-256 与大小校验（$dir）。"
}

if ($VerifyDir) {
    Verify-Package $VerifyDir
    exit 0
}

if (!$Version) {
    $cmakeText = Get-Content -LiteralPath (Join-Path $root "CMakeLists.txt") -Raw -Encoding UTF8
    if ($cmakeText -match 'project\s*\(\s*ReadingAssistant\s+VERSION\s+([0-9][0-9A-Za-z.\-]*)') {
        $Version = $Matches[1]
    } else {
        $Version = "0.0.0"
    }
}

if (!$SkipBuild) {
    & (Join-Path $PSScriptRoot "build.ps1") -Config $Config -BuildDir $BuildDir
    if (!$?) { throw "构建或测试失败，已停止打包。" }
}

$binDir = Join-Path $root (Join-Path $BuildDir $Config)
$exes = @("ReadingAssistant.exe", "ReaderAsk.exe", "ReaderProbe.exe")
foreach ($name in $exes) { Assert-File (Join-Path $binDir $name) $name }

$packageName = "ReadingAssistant-$Version-win-x64"
$outRoot = if ([System.IO.Path]::IsPathRooted($OutDir)) { $OutDir } else { Join-Path $root $OutDir }
New-Item -ItemType Directory -Path $outRoot -Force | Out-Null
$outRoot = (Resolve-Path -LiteralPath $outRoot).Path
$destination = Join-Path $outRoot $packageName
$zipPath = Join-Path $outRoot "$packageName.zip"

# 只替换清单完整、没有额外文件的旧包。保留模型、符号链接和用户放入的内容。
function Assert-ReplaceablePackage([string]$dir) {
    if ((Resolve-Path -LiteralPath $dir).Path -ne (Join-Path $outRoot $packageName) -or
        ((Get-Item -LiteralPath $dir -Force).Attributes -band [IO.FileAttributes]::ReparsePoint)) {
        throw "包目录异常，请指定其他 -OutDir。"
    }
    $items = Get-ChildItem -LiteralPath $dir -Recurse -Force
    if ($items | Where-Object { ($_.Attributes -band [IO.FileAttributes]::ReparsePoint) -or $_.Extension -eq '.gguf' }) {
        throw "原包有链接或模型，已保留。请指定其他 -OutDir。"
    }
    $old = Get-Content -LiteralPath (Join-Path $dir "manifest.json") -Raw -Encoding UTF8 | ConvertFrom-Json
    if ($old.name -ne "ReadingAssistant" -or $old.version -ne $Version -or $old.modelBundled) {
        throw "原目录不是可替换的同版本程序包，请指定其他 -OutDir。"
    }
    foreach ($file in $items) {
        if ($file.PSIsContainer) { continue }
        $rel = $file.FullName.Substring($dir.Length + 1).Replace('\', '/')
        if ($rel -notin @('manifest.json', 'SHA256SUMS.txt') -and !$old.files.PSObject.Properties[$rel]) {
            throw "原包有额外文件 $rel，已保留。请指定其他 -OutDir。"
        }
    }
    Verify-Package $dir
}
if ($Zip -and ((Test-Path -LiteralPath $zipPath) -or (Test-Path -LiteralPath "$zipPath.sha256"))) {
    Assert-File $zipPath "旧压缩包"
    Assert-File "$zipPath.sha256" "旧压缩包校验码"
    $expected = Get-Content -LiteralPath "$zipPath.sha256" -Raw -Encoding UTF8
    if ($expected.Trim() -ne "$(Get-Sha256 $zipPath)  $packageName.zip") {
        throw "原压缩包校验失败，已保留。请指定其他 -OutDir。"
    }
}
$stage = Join-Path $outRoot "$packageName.new-$([guid]::NewGuid().ToString('N'))"
New-Item -ItemType Directory -Path $stage | Out-Null

# 1. 程序与提示词模板
foreach ($name in $exes) { Copy-Item -LiteralPath (Join-Path $binDir $name) -Destination $stage }
$promptsSrc = Join-Path $root "prompts"
if (!(Test-Path -LiteralPath $promptsSrc -PathType Container)) { throw "缺少 prompts 目录：$promptsSrc" }
Copy-Item -LiteralPath $promptsSrc -Destination $stage -Recurse
$tplCount = @(Get-ChildItem -LiteralPath (Join-Path $stage "prompts") -Filter *.txt).Count
if ($tplCount -lt 10) { throw "提示词模板不足 10 个（实际 $tplCount），请检查 prompts/" }

# 2. 文档与许可声明
$docsDir = Join-Path $stage "docs"
New-Item -ItemType Directory -Path $docsDir -Force | Out-Null
$docFiles = @("user-manual.md", "release.md", "offline-acceptance.md", "compatibility.md",
              "dictionary-format.md", "benchmark-results.md", "hover-lookup.md", "ocr-benchmark.md",
              "ocr-support-plan.md", "quality-report.md", "产品需求与实施指南.md")
foreach ($doc in $docFiles) {
    $src = Join-Path $root "docs\$doc"
    Assert-File $src $doc
    Copy-Item -LiteralPath $src -Destination $docsDir
}
foreach ($rootDoc in @("THIRD-PARTY-NOTICES.md", "LICENSE")) {
    $src = Join-Path $root $rootDoc
    if (Test-Path -LiteralPath $src -PathType Leaf) { Copy-Item -LiteralPath $src -Destination $stage }
}
if (!(Test-Path -LiteralPath (Join-Path $stage "THIRD-PARTY-NOTICES.md"))) {
    throw "缺少 THIRD-PARTY-NOTICES.md，发布包必须包含许可说明。"
}

# 3. 试用样本（构造数据，不含用户资料）
$samples = Join-Path $stage "samples"
New-Item -ItemType Directory -Path $samples -Force | Out-Null
foreach ($sample in @("tests\fixtures\reading.html", "tests\fixtures\dictionary-sample.json",
                      "tests\fixtures\compat\reading-scanned.pdf", "tests\fixtures\compat\reading-scanned-page.png")) {
    $src = Join-Path $root $sample
    Assert-File $src $sample
    Copy-Item -LiteralPath $src -Destination $samples
}

# 4. 可选运行时（llama-server + CUDA 运行库）
function Find-LatestRuntime {
    $backends = Join-Path $env:USERPROFILE ".lmstudio\extensions\backends"
    if (!(Test-Path -LiteralPath $backends -PathType Container)) { return @{ Engine = ""; Vendor = "" } }
    $engines = @(Get-ChildItem -LiteralPath $backends -Directory |
        Where-Object { $_.Name -like "llama.cpp-*cuda12*" -and (Test-Path -LiteralPath (Join-Path $_.FullName "llama-server.exe")) } |
        Sort-Object Name)
    $engine = if ($engines.Count -gt 0) { $engines[-1].FullName } else { "" }
    $vendorRoot = Join-Path $backends "vendor"
    $vendor = ""
    if (Test-Path -LiteralPath $vendorRoot -PathType Container) {
        $candidates = @(Get-ChildItem -LiteralPath $vendorRoot -Directory |
            Where-Object { $_.Name -like "*cuda12*" } | Sort-Object Name)
        if ($candidates.Count -gt 0) { $vendor = $candidates[-1].FullName }
    }
    return @{ Engine = $engine; Vendor = $vendor }
}

$runtimeBundled = $false
$runtimeEngineRel = ""
$runtimeVendorRel = ""
if (!$SkipRuntime) {
    if (!$RuntimeDir -or !$VendorDir) {
        $found = Find-LatestRuntime
        if (!$RuntimeDir) { $RuntimeDir = $found.Engine }
        if (!$VendorDir) { $VendorDir = $found.Vendor }
    }
    if (!$RuntimeDir -and !$VendorDir) {
        throw "未找到可用 llama.cpp CUDA12 运行时。请用 -RuntimeDir 和 -VendorDir 指定，或使用 -SkipRuntime 只生成程序包。"
    }
    if (!$RuntimeDir -or !$VendorDir) { throw "需要同时提供 -RuntimeDir 和 -VendorDir（或两者都可自动发现）。" }
    Assert-File (Join-Path $RuntimeDir "llama-server.exe") "llama-server.exe"
    if (!(Test-Path -LiteralPath $VendorDir -PathType Container)) { throw "找不到 CUDA 运行库目录：$VendorDir" }
    $vendorDlls = @(Get-ChildItem -LiteralPath $VendorDir -Filter *.dll -File)
    if ($vendorDlls.Count -eq 0) { throw "CUDA 运行库目录中没有 DLL：$VendorDir" }
    $rtEngine = Join-Path $stage "runtime"
    $rtVendor = Join-Path $stage "runtime\vendor"
    New-Item -ItemType Directory -Path $rtEngine -Force | Out-Null
    New-Item -ItemType Directory -Path $rtVendor -Force | Out-Null
    # 仅复制运行时本体与必要的运行库/清单，不复制 LM Studio 的私有扩展节点。
    # 目录布局与程序自动发现一致：<包目录>\runtime\llama-server.exe + <包目录>\runtime\vendor\*.dll。
    foreach ($item in Get-ChildItem -LiteralPath $RuntimeDir -File) {
        if ($item.Extension -in @(".exe", ".dll") -or $item.Name -in @("backend-manifest.json", "engine-protocol-server-artifacts.json")) {
            Copy-Item -LiteralPath $item.FullName -Destination $rtEngine
        }
    }
    foreach ($item in $vendorDlls) { Copy-Item -LiteralPath $item.FullName -Destination $rtVendor }
    $runtimeBundled = $true
    $runtimeEngineRel = "runtime/llama-server.exe"
    $runtimeVendorRel = "runtime/vendor"
}

# 5. 可选模型
$modelBundled = $false
$modelRel = ""
if ($ModelPath) {
    Assert-File $ModelPath "模型文件"
    if ([System.IO.Path]::GetExtension($ModelPath) -notin @(".gguf", ".GGUF")) { throw "模型文件应为 .gguf：$ModelPath" }
    $modelDir = Join-Path $stage "models"
    New-Item -ItemType Directory -Path $modelDir -Force | Out-Null
    $leaf = Split-Path -Leaf $ModelPath
    Copy-Item -LiteralPath $ModelPath -Destination (Join-Path $modelDir $leaf)
    $modelBundled = $true
    $modelRel = "models/$leaf"
}

# 5b. 离线语音合成运行时（Piper 神经网络音色：英式 en_GB + 美式 en_US）
#     目录布局与程序自动发现一致：<包目录>\runtime\piper\piper.exe + voices\*.onnx。
$piperBundled = $false
$piperNote = "未随包复制；朗读回落到 Windows 本地语音（SAPI）。"
$piperSrc = Join-Path $root "runtime\piper"
if (Test-Path -LiteralPath (Join-Path $piperSrc "piper.exe") -PathType Leaf) {
    $rtDir = Join-Path $stage "runtime"
    New-Item -ItemType Directory -Path $rtDir -Force | Out-Null
    $piperDst = Join-Path $rtDir "piper"
    Copy-Item -LiteralPath $piperSrc -Destination $piperDst -Recurse
    $piperBundled = $true
    $piperNote = "runtime/piper（piper.exe + 英式 en_GB / 美式 en_US 音色）"
}

# 5c. 与开发入口相同的本地 OCR。只复制运行文件，避免夹带测试截图。
$ocrBundled = $false
$ocrSrc = Join-Path $root 'runtime\tesseract'
if (Test-Path -LiteralPath (Join-Path $ocrSrc 'tesseract.exe') -PathType Leaf) {
    $ocrDst = Join-Path $stage 'runtime\tesseract'
    New-Item -ItemType Directory -Path (Join-Path $ocrDst 'tessdata\configs') -Force | Out-Null
    foreach ($part in @('tesseract.exe', 'LICENSE-tesseract.txt', 'tessdata\eng.traineddata', 'tessdata\configs\tsv')) {
        $src = Join-Path $ocrSrc $part
        Assert-File $src "OCR $part"
        Copy-Item -LiteralPath $src -Destination (Join-Path $ocrDst $part)
    }
    Get-ChildItem -LiteralPath $ocrSrc -File -Filter '*.dll' | Copy-Item -Destination $ocrDst
    $ocrBundled = $true
}

# 6. 包内配置助手：把包内运行时/模型/prompts 的绝对路径写入用户配置。
$configureScript = @'
param(
    [string]$ModelPath = "",
    [string]$PackageDir = ""
)
$ErrorActionPreference = "Stop"
if (!$PackageDir) { $PackageDir = $PSScriptRoot }
$cfgDir = Join-Path $env:APPDATA "ReadingAssistant"
$cfgPath = Join-Path $cfgDir "config.json"
$cfg = [ordered]@{ hotkey = "ctrl+alt+q"; temperature = 0.2; engine = ""; vendor = ""; model = ""; prompts = (Join-Path $PackageDir "prompts"); lifecycle = "resident"; idle_unload_minutes = 10 }
if (Test-Path -LiteralPath $cfgPath) {
    $raw = Get-Content -LiteralPath $cfgPath -Raw -Encoding UTF8
    if ($raw -notmatch '^\s*\{') { throw "原配置不是 JSON 对象，已保留原文件。" }
    $old = $raw | ConvertFrom-Json -ErrorAction Stop
    foreach ($prop in $old.PSObject.Properties) { $cfg[$prop.Name] = $prop.Value }
}
$engine = Join-Path $PackageDir "runtime\llama-server.exe"
$vendor = Join-Path $PackageDir "runtime\vendor"
if (Test-Path -LiteralPath $engine -PathType Leaf) { $cfg.engine = $engine } else { throw "包内未包含运行时：$engine" }
if (Test-Path -LiteralPath $vendor -PathType Container) { $cfg.vendor = $vendor } else { throw "包内未包含 CUDA 运行库：$vendor" }
if (!$ModelPath) { $ModelPath = $cfg.model }
if (!$ModelPath) {
    $modelsDir = Join-Path $PackageDir "models"
    if (Test-Path -LiteralPath $modelsDir -PathType Container) {
        $gguf = Get-ChildItem -LiteralPath $modelsDir -Filter *.gguf -File | Select-Object -First 1
        if ($gguf) { $ModelPath = $gguf.FullName }
    }
}
if ($ModelPath) {
    if (!(Test-Path -LiteralPath $ModelPath -PathType Leaf)) { throw "找不到模型文件：$ModelPath" }
    $cfg.model = (Resolve-Path -LiteralPath $ModelPath).Path
} else {
    throw "未提供模型。请用 -ModelPath 指定 Qwen3.5-4B-Q5_K_M.gguf 的路径；现有配置里的模型路径会保留。"
}
$cfg.prompts = (Join-Path $PackageDir "prompts")
New-Item -ItemType Directory -Path $cfgDir -Force | Out-Null
$encoding = New-Object System.Text.UTF8Encoding($false)
[System.IO.File]::WriteAllText($cfgPath, ($cfg | ConvertTo-Json -Depth 32), $encoding)
Write-Output "已写入 $cfgPath"
Write-Output "  engine : $($cfg.engine)"
Write-Output "  vendor : $($cfg.vendor)"
Write-Output "  model  : $($cfg.model)"
Write-Output "  prompts: $($cfg.prompts)"
'@
$encoding = New-Object System.Text.UTF8Encoding($false)
$psEncoding = New-Object System.Text.UTF8Encoding($true)
[System.IO.File]::WriteAllText((Join-Path $stage "configure.ps1"), $configureScript, $psEncoding)

# 7. 包说明与清单
$buildDate = (Get-Date).ToString("yyyy-MM-dd HH:mm:ss zzz")
$modelNote = if ($modelBundled) { $modelRel } else { "未随包复制；需自备 Qwen3.5-4B-Q5_K_M.gguf 或其路径，或沿用已有 config.json。" }
$runtimeNote = if ($runtimeBundled) { "$runtimeEngineRel + $runtimeVendorRel" } else { "未随包复制；程序会读取已有配置或自动发现本机 LM Studio 运行时。" }
$readme = @"
# ReadingAssistant $Version 便携包

- 解压整个目录到本地磁盘，运行 ReadingAssistant.exe。
- 选中文字或把指针移到图片上的英文，按 Ctrl+Alt+Q 取词。点击结果左上角的词头或 OCR 纠错，Enter 重查，Esc 取消编辑。
- 按 Ctrl+M 打开迷你查词，点「框选识别」，拖动圈出英文，核对后按 Enter。实际按键以设置页为准。
- 用 samples\reading-scanned.pdf 中的两个 duck 试试按语境查词，也可在 samples\reading-scanned-page.png 上框选 for granted。
- 首次使用请阅读 docs\user-manual.md，离线验收步骤见 docs\offline-acceptance.md，发布说明与已知限制见 docs\release.md。
- 随包运行时：$runtimeNote
- 随包语音：$piperNote
- 随包英文 OCR（Tesseract）：$ocrBundled
- 随包模型：$modelNote
- 若使用包内运行时/模型，运行 powershell -ExecutionPolicy Bypass -File .\configure.ps1 -ModelPath <GGUF路径> 写入 %APPDATA%\ReadingAssistant\config.json（未随包模型时保留现有模型路径）。
- 校验文件完整性：powershell -ExecutionPolicy Bypass -File .\verify.ps1 或对照 SHA256SUMS.txt。
- 提示词模板在 prompts\，请保留。样本在 samples\。
"@
[System.IO.File]::WriteAllText((Join-Path $stage "README.txt"), $readme, $encoding)
[System.IO.File]::WriteAllText((Join-Path $stage "README.md"), $readme, $encoding)

$verifyScript = @'
$ErrorActionPreference = "Stop"
$root = $PSScriptRoot
$manifest = Get-Content -LiteralPath (Join-Path $root "manifest.json") -Raw -Encoding UTF8 | ConvertFrom-Json
$count = 0
foreach ($prop in $manifest.files.PSObject.Properties) {
    $rel = $prop.Name
    if ($rel -eq "manifest.json" -or $rel -eq "SHA256SUMS.txt") { continue }
    $path = Join-Path $root ($rel -replace '/', '\')
    if (!(Test-Path -LiteralPath $path -PathType Leaf)) { throw "缺少文件：$rel" }
    $sha = [System.Security.Cryptography.SHA256]::Create()
    $stream = [System.IO.File]::OpenRead($path)
    try { $hash = (($sha.ComputeHash($stream) | ForEach-Object { $_.ToString("x2") }) -join "") } finally { $stream.Dispose(); $sha.Dispose() }
    if ($hash -ne $prop.Value.sha256) { throw "SHA-256 不一致：$rel" }
    if ((Get-Item -LiteralPath $path).Length -ne [int64]$prop.Value.size) { throw "大小不一致：$rel" }
    $count++
}
Write-Output "校验通过：$count 个文件。"
'@
[System.IO.File]::WriteAllText((Join-Path $stage "verify.ps1"), $verifyScript, $psEncoding)

$manifestFiles = [ordered]@{}
$allFiles = Get-ChildItem -LiteralPath $stage -Recurse -File | Sort-Object FullName
foreach ($file in $allFiles) {
    $rel = $file.FullName.Substring($stage.Length + 1).Replace('\', '/')
    if ($rel -in @("manifest.json", "SHA256SUMS.txt")) { continue }
    $manifestFiles[$rel] = [ordered]@{ sha256 = (Get-Sha256 $file.FullName); size = $file.Length }
}
$manifest = [ordered]@{
    name = "ReadingAssistant"
    version = $Version
    configuration = $Config
    platform = "win-x64"
    builtAt = $buildDate
    runtimeBundled = $runtimeBundled
    piperBundled = $piperBundled
    ocrBundled = $ocrBundled
    modelBundled = $modelBundled
    model = $modelNote
    files = $manifestFiles
}
[System.IO.File]::WriteAllText((Join-Path $stage "manifest.json"), ($manifest | ConvertTo-Json -Depth 6), $encoding)
$sumLines = foreach ($key in $manifestFiles.Keys) { "$($manifestFiles[$key].sha256)  $key" }
[System.IO.File]::WriteAllText((Join-Path $stage "SHA256SUMS.txt"), (($sumLines -join "`n") + "`n"), $encoding)
$totalBytes = (Get-ChildItem -LiteralPath $stage -Recurse -File | Measure-Object Length -Sum).Sum
Verify-Package $stage
if ($Zip) {
    $newZip = "$stage.zip"
    Compress-Archive -Path (Join-Path $stage "*") -DestinationPath $newZip -CompressionLevel Optimal
    $zipHash = Get-Sha256 $newZip
    [System.IO.File]::WriteAllText("$newZip.sha256", "$zipHash  $packageName.zip`n", $encoding)
}

# 生成并校验新包后才替换原输出，构建或压缩中途失败时原包仍可用。
if (Test-Path -LiteralPath $destination) {
    Assert-ReplaceablePackage $destination
    Remove-Item -LiteralPath $destination -Recurse -Force
}
Move-Item -LiteralPath $stage -Destination $destination
Write-Output "打包完成：$destination"
Write-Output "  文件数 $($manifestFiles.Count)，总大小 $([math]::Round($totalBytes / 1MB, 1)) MB，运行时随包=$runtimeBundled，语音随包=$piperBundled，英文 OCR 随包=$ocrBundled，模型随包=$modelBundled"
if ($Zip) {
    Move-Item -LiteralPath $newZip -Destination $zipPath -Force
    Move-Item -LiteralPath "$newZip.sha256" -Destination "$zipPath.sha256" -Force
    Write-Output "ZIP：$zipPath"
    Write-Output "SHA-256：$zipHash"
}
