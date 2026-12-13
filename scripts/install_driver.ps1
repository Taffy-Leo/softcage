# SoftCage 驱动安装（管理员，自提升）
# 绿色包里的外壳会调用本脚本安装 minifilter。用法：
#   powershell -NoProfile -ExecutionPolicy Bypass -File scripts\install_driver.ps1
$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent $PSScriptRoot
$sys = Join-Path $root 'driver\SoftBox.sys'
if (-not (Test-Path $sys)) { $sys = Join-Path $root 'SoftBox.sys' }
if (-not (Test-Path $sys)) { throw "driver not found (SoftBox.sys)" }

$cerCandidates = @(
    (Join-Path $root 'driver\SoftBoxTest.cer'),
    (Join-Path $root 'SoftBoxTest.cer'),
    (Join-Path $root '..\test\softbox_test.cer'),
    (Join-Path $root 'test\softbox_test.cer')
)
$cer = $cerCandidates | Where-Object { Test-Path $_ } | Select-Object -First 1

$isAdmin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
if (-not $isAdmin) {
    Write-Host "Requesting administrator..."
    Start-Process powershell -Verb RunAs -ArgumentList "-NoProfile -ExecutionPolicy Bypass -File `"$PSCommandPath`""
    return
}

# 测试签名证书（自用；正式分发应换 EV 证书）
if ($cer) {
    certutil -addstore Root $cer | Out-Null
    certutil -addstore TrustedPublisher $cer | Out-Null
    Write-Host "cert imported: $cer"
} else {
    Write-Warning "test certificate not found; if the driver is unsigned it will not load."
}

# 测试模式检查（自签驱动必须开启）
$bcd = (& bcdedit /enum '{current}' 2>&1) -join "`n"
if ($bcd -notmatch 'testsigning\s+Yes') {
    Write-Host "testsigning is OFF. Enabling it now (requires reboot)..."
    bcdedit /set testsigning on | Out-Null
    Write-Host "已设置 testsigning on。请重启 Windows 后重新运行本脚本完成安装。"
    $ans = Read-Host "现在重启？(y/N)"
    if ($ans -eq 'y') { Restart-Computer -Force }
    return
}

Copy-Item $sys "$env:SystemRoot\System32\drivers\SoftBox.sys" -Force

$svc = Get-Service SoftBox -ErrorAction SilentlyContinue
if ($svc) {
    sc.exe stop SoftBox | Out-Null
    Start-Sleep -Milliseconds 500
    sc.exe delete SoftBox | Out-Null
    Start-Sleep -Milliseconds 500
}

sc.exe create SoftBox type= filesys binPath= "$env:SystemRoot\System32\drivers\SoftBox.sys" start= demand | Out-Null
reg add 'HKLM\SYSTEM\CurrentControlSet\Services\SoftBox\Instances\SoftBox Instance' /v Altitude /t REG_SZ /d 385000 /f | Out-Null
reg add 'HKLM\SYSTEM\CurrentControlSet\Services\SoftBox\Instances\SoftBox Instance' /v Flags /t REG_DWORD /d 0 /f | Out-Null
reg add 'HKLM\SYSTEM\CurrentControlSet\Services\SoftBox\Instances' /v DefaultInstance /t REG_SZ /d 'SoftBox Instance' /f | Out-Null

sc.exe start SoftBox | Out-Null
Start-Sleep -Seconds 1

$q = (sc.exe query SoftBox 2>&1) -join ' '
if ($q -match 'RUNNING') {
    Write-Host "SoftBox driver: RUNNING"
} else {
    Write-Warning "SoftBox driver did not start: $q"
    Write-Host "若提示签名/无法加载：确认已重启进入测试模式，且证书已导入。"
}
Write-Host "DONE"
