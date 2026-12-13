# SoftCage 安装说明

SoftCage（软笼）是一个 Windows 应用虚拟化工具：程序装进隔离层、不写真实系统、可一键启动/隐藏/删除。

## 1. 系统要求

- Windows 10 19045 / Windows 11 x64（**仅 64 位**）
- 管理员权限（安装驱动用）
- 当前版本驱动为**自签**，需要开启 Windows 测试模式

## 2. 安装步骤

### 2.1 解压
把发布包解压到任意目录（建议非系统盘），例如 `D:\SoftCage\`。目录结构：

```
SoftCage\
  SoftBox.exe        # 主程序（软Cage 外壳）
  softboxctl.exe     # 驱动控制命令行
  driver\SoftBox.sys # 内核驱动
  driver\SoftBoxTest.cer # 测试证书（自签）
  scripts\install_driver.ps1
  scripts\uninstall_driver.ps1
```

### 2.2 安装驱动（管理员）

在解压目录打开 PowerShell（管理员），执行：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\install_driver.ps1
```

脚本会自动：
1. 导入测试证书到「受信任的根证书颁发机构」
2. 检查测试模式；未开启时自动执行 `bcdedit /set testsigning on` 并提示重启
3. 安装并启动 SoftBox 驱动

> **首次安装会要求重启**：脚本设置测试模式后请重启 Windows，重新执行一次本脚本完成驱动安装。
> 重启后桌面右下角会显示「测试模式」水印，这是自签驱动的正常现象。

### 2.3 启动主程序

双击 `SoftBox.exe`。首次启动后：

- 「软件库」页：点「添加本机程序」或「捕获安装…」添加应用
- 启动应用时，外壳会自动把该进程登记给驱动（受进程虚拟化）
- 「隐藏/显示」切换驱动重定向开关

> 驱动未加载时，程序会静默降级为纯 UI 管理（不影响添加/启动/备份）。

## 3. 卸载

```powershell
# 管理员
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\uninstall_driver.ps1
# 如需关闭测试模式（可选，重启生效）
bcdedit /set testsigning off
```

卸载脚本会停止并删除服务、删除驱动文件和服务注册表键；`C:\SoftBox\` 下的应用数据会保留（按设计不删用户数据，可手动删除）。

## 4. 常见问题

**Q：驱动启动失败，提示签名/无法加载？**
A：确认已重启进入测试模式（`bcdedit /enum {current}` 中 `testsigning Yes`），且证书已导入（`certutil -addstore Root driver\SoftBoxTest.cer`）。不要跳过重启。

**Q：不想开测试模式？**
A：需要 EV 代码签名证书 + 微软 Partner Center attestation（付费），本项目当前未提供正式签名版本。

**Q：驱动卸载后无法删除 .sys？**
A：驱动可能仍在运行，重启 Windows 后再删除。

**Q：「测试模式」水印能去掉吗？**
A：不能，这是开启测试模式的系统提示；关闭测试模式后水印消失，但自签驱动也无法加载。
