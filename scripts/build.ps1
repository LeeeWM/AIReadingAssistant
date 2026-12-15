param([ValidateSet("Debug","Release")][string]$Config="Release", [string]$BuildDir="build")
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
$vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (!$vs) { throw "Visual Studio C++ x64 build tools required." }
$bin = Join-Path $vs 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin'
$cmake = Join-Path $bin 'cmake.exe'
$ctest = Join-Path $bin 'ctest.exe'
if (!(Test-Path -LiteralPath $cmake)) {
    $cmake = (Get-Command cmake.exe).Source
    $ctest = (Get-Command ctest.exe).Source
}
Push-Location $root
try {
    & $cmake -S . -B $BuildDir -G "Visual Studio 17 2022" -A x64
    if ($LASTEXITCODE) { throw "Configure failed" }
    & $cmake --build $BuildDir --config $Config --parallel -- /v:minimal
    if ($LASTEXITCODE) { throw "Compile failed" }
    & $ctest --test-dir $BuildDir -C $Config --output-on-failure
    if ($LASTEXITCODE) { throw "Tests failed" }
} finally {
    Pop-Location
}
