# SoftBox VM test pipeline
# Run elevated (Hyper-V required):
#   powershell -NoProfile -File scripts\test-vm.ps1 [-SkipBuild]
#
# Steps: build -> sign driver -> ISO -> mount -> inject -> install/register/test -> read log -> unmount
param([switch]$SkipBuild, [string]$VMName = 'CloudWin10')

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$vsRoot = if ($env:VS_BUILDTOOLS) { $env:VS_BUILDTOOLS } else { 'D:\VS2022BuildTools' }
$vcvars = Join-Path $vsRoot 'VC\Auxiliary\Build\vcvars64.bat'
$signtool = Get-ChildItem 'C:\Program Files (x86)\Windows Kits\10\bin' -Recurse -Filter signtool.exe -ErrorAction SilentlyContinue |
    Where-Object { $_.FullName -match 'x64' } | Select-Object -First 1
$mkisofs = 'C:\Program Files (x86)\VMware\VMware Workstation\mkisofs.exe'
$pfx = Join-Path $root 'test\softbox_test.pfx'
$cer = Join-Path $root 'test\softbox_test.cer'
$pass = if ($env:SOFTBOX_PFX_PASS) { $env:SOFTBOX_PFX_PASS } else { 'softbox' }

$isAdmin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
if (-not $isAdmin) { throw 'run this script elevated (Hyper-V commands need admin)' }
if (-not (Get-VM -Name $VMName -ErrorAction SilentlyContinue)) { throw "VM not found: $VMName" }

if (-not $SkipBuild) {
    & (Join-Path $root 'build.ps1')
    if ($LASTEXITCODE -ne 0) { throw 'build failed' }
}

$sys = Join-Path $root 'driver\x64\Debug\SoftBox.sys'
$ctl = Join-Path $root 'tools\softboxctl.exe'

# sign driver
if (Test-Path $pfx) {
    & $signtool.FullName sign /fd sha256 /f $pfx /p $pass $sys
    if ($LASTEXITCODE -ne 0) { throw 'sign failed' }
    Write-Host 'sign: OK'
}

# ISO
$isoDir = Join-Path $root 'test-deps'
New-Item -ItemType Directory -Force -Path $isoDir | Out-Null
Copy-Item $sys (Join-Path $isoDir 'SoftBox.sys') -Force
Copy-Item $ctl (Join-Path $isoDir 'softboxctl.exe') -Force
$iso = Join-Path $isoDir 'softbox.iso'
if (Test-Path $iso) { Remove-Item $iso -Force }
& $mkisofs -o $iso -J -R $isoDir | Out-Null
Write-Host 'iso: OK'

# clean driver state: force power off (handles a bugchecked guest) then boot
Stop-VM -Name $VMName -TurnOff -Force -Confirm:$false -ErrorAction SilentlyContinue
Start-Sleep -Seconds 2
Start-VM -Name $VMName
Start-Sleep -Seconds 100

# mount
Set-VMDvdDrive -VMName $VMName -ControllerNumber 1 -ControllerLocation 0 -Path $iso -ErrorAction SilentlyContinue
Start-Sleep -Seconds 3

$cred = New-Object System.Management.Automation.PSCredential('test', (ConvertTo-SecureString (if ($env:SOFTBOX_VM_PASS) { $env:SOFTBOX_VM_PASS } else { 'Test1234!' }) -AsPlainText -Force))
$result = Invoke-Command -VMName $VMName -Credential $cred -ErrorAction Continue -ScriptBlock {
    $ErrorActionPreference = 'Continue'
    $cd = Get-CimInstance Win32_CDROMDrive | Select-Object -First 1
    $letter = $cd.Drive
    Copy-Item ($letter + '\SoftBox.sys') 'C:\SoftBox.sys' -Force
    Copy-Item ($letter + '\softboxctl.exe') 'C:\softboxctl.exe' -Force

    Remove-Item 'C:\Temp\sb_test.txt' -Force -ErrorAction SilentlyContinue
    Remove-Item 'C:\SoftBox\Apps\test' -Recurse -Force -ErrorAction SilentlyContinue

    sc.exe stop SoftBox 2>&1 | Out-Null
    Start-Sleep -Seconds 2
    sc.exe delete SoftBox 2>&1 | Out-Null
    Start-Sleep -Seconds 1
    Copy-Item 'C:\SoftBox.sys' 'C:\Windows\System32\drivers\SoftBox.sys' -Force
    sc.exe create SoftBox type= filesys binPath= C:\Windows\System32\drivers\SoftBox.sys start= demand 2>&1 | Out-Null
    reg add 'HKLM\SYSTEM\CurrentControlSet\Services\SoftBox\Instances\SoftBox Instance' /v Altitude /t REG_SZ /d 385000 /f | Out-Null
    reg add 'HKLM\SYSTEM\CurrentControlSet\Services\SoftBox\Instances\SoftBox Instance' /v Flags /t REG_DWORD /d 0 /f | Out-Null
    reg add 'HKLM\SYSTEM\CurrentControlSet\Services\SoftBox\Instances' /v DefaultInstance /t REG_SZ /d 'SoftBox Instance' /f | Out-Null
    sc.exe start SoftBox 2>&1 | Out-Null
    Start-Sleep -Seconds 1

    "STATE=" + ((sc.exe query SoftBox) -join ' ')
    "REG=" + (& C:\softboxctl.exe register test cmd.exe 1)
    "LIST=" + (& C:\softboxctl.exe list)
    New-Item -ItemType Directory -Force -Path 'C:\Temp' | Out-Null
    & cmd.exe /c 'echo hello-softbox > C:\Temp\sb_test.txt'
    Start-Sleep -Milliseconds 800
    "LOG=" + (& C:\softboxctl.exe log)
    "REAL_EXISTS=" + (Test-Path 'C:\Temp\sb_test.txt')
    "VIRT_EXISTS=" + (Test-Path 'C:\SoftBox\Apps\test\Files\Temp\sb_test.txt')
    try {
        $virt = [IO.File]::ReadAllText('C:\SoftBox\Apps\test\Files\Temp\sb_test.txt')
        "VIRT_CONTENT=" + $virt.Trim()
    } catch {
        "VIRT_CONTENT_ERR=" + $_.Exception.Message
    }
    try {
        $readBack = (& cmd.exe /c 'type C:\Temp\sb_test.txt') -join ' '
        "READ_BACK=" + $readBack
    } catch {
        "READ_BACK_ERR=" + $_.Exception.Message
    }
    "== registry test =="
    Remove-Item 'HKCU:\Software\SoftBoxTest' -Recurse -Force -ErrorAction SilentlyContinue
    Remove-Item 'HKCU:\Software\SoftBox\Apps\regtest\Reg\SoftBoxTest' -Recurse -Force -ErrorAction SilentlyContinue
    & C:\softboxctl.exe register regtest reg.exe 1 | Out-Null
    & reg.exe add 'HKCU\Software\SoftBoxTest' /v x /t REG_SZ /d y /f 2>&1 | Out-Null
    Start-Sleep -Milliseconds 600
    "REGLOG=" + (& C:\softboxctl.exe log)
    "REAL_KEY=" + ((reg.exe query 'HKCU\Software\SoftBoxTest' 2>&1) -join ' ')
    "SHADOW_KEY=" + ((reg.exe query 'HKCU\Software\SoftBox\Apps\regtest\Reg\SoftBoxTest' 2>&1) -join ' ')
    "REG_READ=" + ((reg.exe query 'HKCU\Software\SoftBoxTest' 2>&1) -join ' ')
    "REAL_RAW=" + (Test-Path 'HKCU:\Software\SoftBoxTest')
    "SHADOW_RAW=" + (Test-Path 'HKCU:\Software\SoftBox\Apps\regtest\Reg\SoftBoxTest')
    "== rename test =="
    & cmd.exe /c 'echo rn > C:\Temp\rn_a.txt'
    Start-Sleep -Milliseconds 400
    $dirOut = (& cmd.exe /c 'dir C:\Temp' 2>&1) -join ' '
    "DIR_HAS_RN=" + ($dirOut -match 'rn_a')
    "DIR_OUT=" + $dirOut.Substring(0, [Math]::Min(600, $dirOut.Length))
    $rnOut = (& cmd.exe /c 'ren C:\Temp\rn_a.txt rn_b.txt' 2>&1) -join ' '
    "RN_OUT=" + $rnOut
    Start-Sleep -Milliseconds 400
    "RN_NEW_VIRT=" + (Test-Path 'C:\SoftBox\Apps\test\Files\Temp\rn_b.txt')
    "RN_OLD_VIRT=" + (Test-Path 'C:\SoftBox\Apps\test\Files\Temp\rn_a.txt')
    "RN_REAL=" + (Test-Path 'C:\Temp\rn_b.txt')
    "RN_LOG=" + (& C:\softboxctl.exe log)
    "== inherit test =="
    Remove-Item 'C:\Temp\inh_test.txt' -Force -ErrorAction SilentlyContinue
    Remove-Item 'C:\SoftBox\Apps\test\Files\Temp\inh_test.txt' -Force -ErrorAction SilentlyContinue
    & cmd.exe /c 'powershell -NoProfile -Command "Set-Content C:\Temp\inh_test.txt hi"'
    Start-Sleep -Milliseconds 800
    "INH_REAL=" + (Test-Path 'C:\Temp\inh_test.txt')
    "INH_VIRT=" + (Test-Path 'C:\SoftBox\Apps\test\Files\Temp\inh_test.txt')
    "== capture test =="
    & C:\softboxctl.exe active test 0 | Out-Null
    $lines = @(
        'mkdir "%~1\bin"',
        'copy /y C:\Windows\System32\notepad.exe "%~1\bin\notepad.exe"',
        'echo hello > "%~1\readme.txt"'
    )
    Set-Content 'C:\Temp\fake_installer.cmd' -Value $lines -Encoding ASCII
    Remove-Item 'C:\SoftBox\Apps\testapp' -Recurse -Force -ErrorAction SilentlyContinue
    & C:\softboxctl.exe capture testapp 'C:\Temp\fake_installer.cmd' 'C:\SoftBox\Apps\testapp\Files'
    "CAPTURE_FILES=" + (Get-ChildItem 'C:\SoftBox\Apps\testapp\Files' -Recurse -File -ErrorAction SilentlyContinue | Measure-Object).Count
    "CAPTURE_MANIFEST=" + ((Test-Path 'C:\SoftBox\Apps\testapp\Files\manifest.txt'))
}

# unmount ISO
Set-VMDvdDrive -VMName $VMName -ControllerNumber 1 -ControllerLocation 0 -Path $null -ErrorAction SilentlyContinue

$result
