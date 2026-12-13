# SoftBox P0 - sign and load the skeleton driver in the Win10 test VM.
#
# Run from the 4090 host (non-elevated):  powershell -NoProfile -File D:\AI\projects\softbox\test\p0_load_in_vm.ps1
#
# Steps:
#   1. Create a self-signed code-signing cert (once) and export pfx/cer.
#   2. Sign SoftBox.sys with signtool.
#   3. Copy driver + cer into the VM (base64 over PowerShell Direct).
#   4. In the VM: import cert into Root/TrustedPublisher, register the minifilter
#      service + instance altitude, start it, and read the status.

$ErrorActionPreference = 'Stop'

$driverDir = Join-Path (Split-Path -Parent $PSScriptRoot) 'driver'
$sysPath   = Join-Path $driverDir 'x64\Debug\SoftBox.sys'
$testDir   = $PSScriptRoot
$pfxPath   = Join-Path $testDir 'softbox_test.pfx'
$cerPath   = Join-Path $testDir 'softbox_test.cer'
$pfxPass   = 'softbox'

if (-not (Test-Path $sysPath)) { throw "build the driver first: $sysPath missing" }
New-Item -ItemType Directory -Force -Path $testDir | Out-Null

# 1. cert
if (-not (Test-Path $pfxPath)) {
    $cert = New-SelfSignedCertificate -Type CodeSigningCert -Subject 'CN=SoftBox Test' `
        -CertStoreLocation 'Cert:\CurrentUser\My' -KeyUsage DigitalSignature `
        -TextExtension @('2.5.29.37={text}1.3.6.1.5.5.7.3.3')
    Export-PfxCertificate -Cert $cert -FilePath $pfxPath -Password (ConvertTo-SecureString $pfxPass -AsPlainText -Force) | Out-Null
    Export-Certificate -Cert $cert -FilePath $cerPath | Out-Null
    "CERT_CREATED"
}

# 2. sign
$signtool = Get-ChildItem 'C:\Program Files (x86)\Windows Kits\10\bin' -Recurse -Filter signtool.exe -ErrorAction SilentlyContinue |
    Where-Object { $_.FullName -match 'x64' } | Select-Object -First 1
if (-not $signtool) { throw 'signtool.exe not found (Windows SDK missing)' }
& $signtool.FullName sign /fd sha256 /f $pfxPath /p $pfxPass $sysPath
if ($LASTEXITCODE -ne 0) { throw "signtool failed: $LASTEXITCODE" }
"SIGNED"

# 3. copy into VM (base64, driver is small)
$sysB64 = [Convert]::ToBase64String([IO.File]::ReadAllBytes($sysPath))
$cerB64 = [Convert]::ToBase64String([IO.File]::ReadAllBytes($cerPath))
$cred = New-Object System.Management.Automation.PSCredential('test', (ConvertTo-SecureString (if ($env:SOFTBOX_VM_PASS) { $env:SOFTBOX_VM_PASS } else { 'Test1234!' }) -AsPlainText -Force))

Invoke-Command -VMName 'CloudWin10' -Credential $cred -ScriptBlock {
    param($sysB64, $cerB64)
    [IO.File]::WriteAllBytes('C:\Windows\System32\drivers\SoftBox.sys', [Convert]::FromBase64String($sysB64))
    [IO.File]::WriteAllBytes('C:\SoftBoxTest.cer', [Convert]::FromBase64String($cerB64))
    "COPIED"
} -ArgumentList $sysB64, $cerB64

# 4. install + start in VM
Invoke-Command -VMName 'CloudWin10' -Credential $cred -ScriptBlock {
    certutil -addstore Root C:\SoftBoxTest.cer | Out-Null
    certutil -addstore TrustedPublisher C:\SoftBoxTest.cer | Out-Null
    sc.exe create SoftBox type= filesystem binPath= C:\Windows\System32\drivers\SoftBox.sys start= demand 2>&1
    reg add 'HKLM\SYSTEM\CurrentControlSet\Services\SoftBox\Instances\SoftBox Instance' /v Altitude /t REG_SZ /d 385000 /f | Out-Null
    reg add 'HKLM\SYSTEM\CurrentControlSet\Services\SoftBox\Instances\SoftBox Instance' /v Flags /t REG_DWORD /d 0 /f | Out-Null
    reg add 'HKLM\SYSTEM\CurrentControlSet\Services\SoftBox\Instances' /v DefaultInstance /t REG_SZ /d 'SoftBox Instance' /f | Out-Null
    "== start =="
    sc.exe start SoftBox 2>&1
    Start-Sleep -Seconds 2
    sc.exe query SoftBox 2>&1
    fltmc.exe filters 2>&1
}
