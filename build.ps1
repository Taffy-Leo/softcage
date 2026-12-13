# SoftBox unified build: shell exe + minifilter driver + softboxctl
# Usage: powershell -NoProfile -File build.ps1 [-SkipDriver]
param([switch]$SkipDriver)

$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
$vsRoot = if ($env:VS_BUILDTOOLS) { $env:VS_BUILDTOOLS } else { 'D:\VS2022BuildTools' }
$vcvars = Join-Path $vsRoot 'VC\Auxiliary\Build\vcvars64.bat'
$msbuild = Join-Path $vsRoot 'MSBuild\Current\Bin\MSBuild.exe'
if (-not (Test-Path $vcvars)) { throw "vcvars64.bat not found: $vcvars" }

# stop running shell to avoid file lock
Get-Process -Name SoftBox -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 300

# 1) shell
$shellDir = Join-Path $root 'shell'
$clShell = 'call "' + $vcvars + '" >nul && cd /d "' + $shellDir + '" && cl /nologo /MT /O2 /W3 /utf-8 /D_UNICODE /DUNICODE /Fe:SoftBox.exe /Fo:SoftBox.obj SoftBox.c /link /SUBSYSTEM:WINDOWS user32.lib gdi32.lib comctl32.lib shell32.lib ole32.lib comdlg32.lib advapi32.lib'
cmd /c $clShell
if ($LASTEXITCODE -ne 0) { throw 'shell build failed' }
Write-Host 'shell: OK'

# 2) tools
$toolsDir = Join-Path $root 'tools'
$clTools = 'call "' + $vcvars + '" >nul && cd /d "' + $toolsDir + '" && cl /nologo /MT /O2 /W3 /utf-8 /Fe:softboxctl.exe /Fo:softboxctl.obj softboxctl.c'
cmd /c $clTools
if ($LASTEXITCODE -ne 0) { throw 'tools build failed' }
Write-Host 'tools: OK'

# 3) driver
$driverSys = Join-Path $root 'driver\x64\Debug\SoftBox.sys'
if (-not $SkipDriver) {
    & $msbuild (Join-Path $root 'driver\SoftBox.vcxproj') /p:Configuration=Debug /p:Platform=x64 /m /v:minimal
    if ($LASTEXITCODE -ne 0) { throw 'driver build failed' }
}
if (-not (Test-Path $driverSys)) { throw "driver sys not found: $driverSys" }
Write-Host 'driver: OK'

# 4) dist
$dist = Join-Path $root 'dist\SoftBox'
if (Test-Path $dist) { Remove-Item $dist -Recurse -Force }
New-Item -ItemType Directory -Force -Path (Join-Path $dist 'driver') | Out-Null
Copy-Item (Join-Path $root 'shell\SoftBox.exe') $dist -Force
Copy-Item $driverSys (Join-Path $dist 'driver\SoftBox.sys') -Force
Copy-Item (Join-Path $root 'tools\softboxctl.exe') $dist -Force
Copy-Item (Join-Path $root 'README.md') $dist -Force
Copy-Item (Join-Path $root 'docs\RELEASE_NOTES.md') $dist -Force
Copy-Item (Join-Path $root 'docs\INSTALL.md') $dist -Force
New-Item -ItemType Directory -Force -Path (Join-Path $dist 'scripts') | Out-Null
Copy-Item (Join-Path $root 'scripts\install_driver.ps1') (Join-Path $dist 'scripts') -Force
Copy-Item (Join-Path $root 'scripts\uninstall_driver.ps1') (Join-Path $dist 'scripts') -Force
if (Test-Path (Join-Path $root 'test\softbox_test.cer')) {
    Copy-Item (Join-Path $root 'test\softbox_test.cer') (Join-Path $dist 'driver\SoftBoxTest.cer') -Force
}

"BUILD_OK: $dist"
Get-ChildItem $dist -Recurse -File | Select-Object FullName, Length | Format-Table -AutoSize
