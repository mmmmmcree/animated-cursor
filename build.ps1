param(
    [ValidateSet("Release", "Debug")]
    [string]$Config = "Release",
    [switch]$RunTests
)

$ErrorActionPreference = "Stop"

$Root = Split-Path -Parent $MyInvocation.MyCommand.Path
$BuildDir = Join-Path $Root "build-win"

$VcVarsCandidates = @(
    "K:\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat",
    "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat",
    "C:\Program Files\Microsoft Visual Studio\2022\Professional\VC\Auxiliary\Build\vcvars64.bat",
    "C:\Program Files\Microsoft Visual Studio\2022\Enterprise\VC\Auxiliary\Build\vcvars64.bat"
)

$VcVars = $null
foreach ($cand in $VcVarsCandidates) {
    if (Test-Path $cand) { $VcVars = $cand; break }
}

if (-not $VcVars) {
    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    if (Test-Path $vswhere) {
        $inst = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
        if ($inst) {
            $cand = Join-Path $inst "VC\Auxiliary\Build\vcvars64.bat"
            if (Test-Path $cand) { $VcVars = $cand }
        }
    }
}

if (-not $VcVars) { throw "Could not locate vcvars64.bat." }

$CmakeExe = "K:\dev\CMake\bin\cmake.exe"
if (-not (Test-Path $CmakeExe)) { $CmakeExe = (Get-Command cmake -ErrorAction Stop).Source }
$NinjaExe = "K:\dev\ninja\ninja.exe"
if (-not (Test-Path $NinjaExe)) { $NinjaExe = (Get-Command ninja -ErrorAction Stop).Source }

Write-Host "Using vcvars64: $VcVars"
Write-Host "Using cmake:    $CmakeExe"
Write-Host "Using ninja:    $NinjaExe"

$Cmd = "call `"$VcVars`" >nul && `"$CmakeExe`" -S `"$Root`" -B `"$BuildDir`" -G Ninja -DCMAKE_MAKE_PROGRAM=`"$NinjaExe`" -DCMAKE_BUILD_TYPE=$Config && `"$CmakeExe`" --build `"$BuildDir`" --config $Config"
cmd.exe /c $Cmd
if ($LASTEXITCODE -ne 0) { throw "Build failed with exit code $LASTEXITCODE" }

Write-Host "Build succeeded: $BuildDir\AnimatedCursor.exe"

if ($RunTests) {
    Push-Location $BuildDir
    try {
        & (Join-Path $BuildDir "core_tests.exe")
        if ($LASTEXITCODE -ne 0) { throw "core_tests failed with exit code $LASTEXITCODE" }
    } finally {
        Pop-Location
    }
}
