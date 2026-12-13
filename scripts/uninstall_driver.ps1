# SoftBox 驱动卸载（管理员，自提升）
$ErrorActionPreference = 'Continue'

$isAdmin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
if (-not $isAdmin) {
    Write-Host "Requesting administrator..."
    Start-Process powershell -Verb RunAs -ArgumentList "-NoProfile -ExecutionPolicy Bypass -File `"$PSCommandPath`""
    return
}

sc.exe stop SoftBox | Out-Null
sc.exe delete SoftBox | Out-Null
reg delete 'HKLM\SYSTEM\CurrentControlSet\Services\SoftBox' /f | Out-Null
Remove-Item "$env:SystemRoot\System32\drivers\SoftBox.sys" -Force -ErrorAction SilentlyContinue

Write-Host "== fltmc filters =="
fltmc filters | Select-String 'SoftBox'
Write-Host "DONE"
