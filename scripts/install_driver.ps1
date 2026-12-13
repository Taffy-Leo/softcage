# SoftBox 驱动安装（管理员，自提升）
# 绿色包里的 softbox 外壳调用本脚本安装 minifilter。
$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent $PSScriptRoot
$sys = Join-Path $root 'driver\SoftBox.sys'
$cer = Join-Path $root 'driver\SoftBoxTest.cer'
if (-not (Test-Path $sys)) { throw "driver not found: $sys" }

$isAdmin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
if (-not $isAdmin) {
    Write-Host "Requesting administrator..."
    Start-Process powershell -Verb RunAs -ArgumentList "-NoProfile -ExecutionPolicy Bypass -File `"$PSCommandPath`""
    return
}

# 测试签名证书（自用；正式分发应换 EV 证书）
if (Test-Path $cer) {
    certutil -addstore Root $cer | Out-Null
    certutil -addstore TrustedPublisher $cer | Out-Null
}

# 测试模式检查
$ts = (& bcdedit /enum '{current}' | Select-String 'testsigning').ToString()
if ($ts -notmatch 'Yes') {
    Write-Warning "testsigning is OFF. Self-signed driver will not load without test mode."
}

Copy-Item $sys "$env:SystemRoot\System32\drivers\SoftBox.sys" -Force

$svc = Get-Service SoftBox -ErrorAction SilentlyContinue
if ($svc) {
    Stop-Service SoftBox -Force -ErrorAction SilentlyContinue
    sc.exe delete SoftBox | Out-Null
}

sc.exe create SoftBox type= filesys binPath= "$env:SystemRoot\System32\drivers\SoftBox.sys" start= demand | Out-Null
reg add 'HKLM\SYSTEM\CurrentControlSet\Services\SoftBox\Instances\SoftBox Instance' /v Altitude /t REG_SZ /d 385000 /f | Out-Null
reg add 'HKLM\SYSTEM\CurrentControlSet\Services\SoftBox\Instances\SoftBox Instance' /v Flags /t REG_DWORD /d 0 /f | Out-Null
reg add 'HKLM\SYSTEM\CurrentControlSet\Services\SoftBox\Instances' /v DefaultInstance /t REG_SZ /d 'SoftBox Instance' /f | Out-Null

sc.exe start SoftBox
Start-Sleep -Seconds 1
Write-Host "== fltmc filters =="
fltmc filters | Select-String 'SoftBox'
Write-Host "DONE"
