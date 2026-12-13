# 组装 SoftBox 绿色便携包 -> 同级 softbox-portable 目录\SoftBox
$ErrorActionPreference = 'Stop'
$src = Split-Path -Parent $PSScriptRoot
$root = Join-Path (Split-Path -Parent $src) 'softbox-portable'
$out = Join-Path $root 'SoftBox'
Remove-Item $out -Recurse -Force -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force -Path $out | Out-Null

Copy-Item "$src\app" "$out\app" -Recurse
Copy-Item "$src\web" "$out\web" -Recurse
Copy-Item "$src\scripts" "$out\scripts" -Recurse

New-Item -ItemType Directory -Force -Path "$out\driver" | Out-Null
Copy-Item "$src\driver\x64\Debug\SoftBox.sys" "$out\driver\SoftBox.sys"
if (Test-Path "$src\test\softbox_test.cer") { Copy-Item "$src\test\softbox_test.cer" "$out\driver\SoftBoxTest.cer" }

$run = @'
# SoftBox 便携版启动：自动找 Python 3
$ErrorActionPreference = 'Stop'
$python = Get-Command python.exe -ErrorAction SilentlyContinue
if (-not $python) { $python = Get-Command py.exe -ErrorAction SilentlyContinue }
if (-not $python) { throw '未找到 Python 3，请先安装 Python 3.10+' }
& $python.Source "$PSScriptRoot\app\server.py"
'@
$utf8bom = New-Object System.Text.UTF8Encoding $true
[IO.File]::WriteAllText("$out\run.ps1", $run, $utf8bom)

$cmd = @'
@echo off
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0run.ps1"
pause
'@
[IO.File]::WriteAllText("$out\SoftBox-启动.cmd", $cmd, [Text.Encoding]::ASCII)

$readme = @'
SoftBox 软盒（绿色版）
=====================
启动：双击 SoftBox-启动.cmd，浏览器打开 http://127.0.0.1:8120

绿色部分：程序、数据、软件包都在本目录（data\），不写系统注册表。
驱动部分：系统级激活/隐藏需要 minifilter 驱动，在 设置 -> 内核驱动 里
          一键安装/卸载（需测试模式或签名，安装时弹 UAC）。
依赖：Python 3.10+（仅标准库）。
'@
[IO.File]::WriteAllText("$out\README.txt", $readme, $utf8bom)

"PORTABLE_OK $out"
Get-ChildItem $out | Select-Object Name
