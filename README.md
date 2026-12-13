# SoftCage 软笼

复刻云端软件平台原理的应用管理工具（对外名 SoftCage，内部标识沿用 SoftBox：驱动名、服务名、虚拟路径前缀）：应用装进隔离层、不写真实系统、可一键激活/隐藏/删除/备份迁移。

**形态**：纯 Win32 C 单 exe（零运行时依赖）+ 单 minifilter 驱动（x64）。

## 目录

```
softbox/
  driver/     SoftBox.sys（minifilter：文件重定向 + 控制设备 IOCTL）
  shell/      SoftBox.exe（Win32 原生 UI：软件库/我的应用/快捷面板/设置）
  tools/      softboxctl.exe（驱动控制 CLI：register/active/list/log/clear）
  scripts/    test-vm.ps1（VM 测试流水线）
  docs/       DESIGN.md / CLOUD_ANALYSIS.md / PRODUCT_ALIGNMENT.md / CHANGELOG.md
  test/       测试证书（自签 pfx/cer）与 P0 脚本
  dist/       发布产物（build.ps1 生成）
  build.ps1   统一构建（shell + driver + tools + dist）
```

## 构建

```powershell
powershell -NoProfile -File build.ps1            # 全部构建
powershell -NoProfile -File build.ps1 -SkipDriver # 只构建 shell/tools
```

产物：`dist\SoftBox\`（SoftBox.exe + driver\SoftBox.sys + softboxctl.exe）。

## 测试（VM）

```powershell
# 需管理员（Hyper-V）
powershell -NoProfile -File scripts\test-vm.ps1
```

流程：构建 → 自签驱动 → 生成 ISO → 挂到 `CloudWin10` → 安装驱动 → 注册 cmd.exe → 写文件 → 读取驱动日志 → 卸载 ISO。

## 当前状态

- **A 阶段（管理壳）**：完成。软件库 / 我的应用 / 快捷面板 / 设置，启动/隐藏/收藏/导出/重置/移除，系统托盘。
- **P1a（驱动识别链路）**：完成。控制设备 + IOCTL、受管进程按镜像名识别、写路径计算、环形日志。
- **P1b（写重定向）**：完成。受管进程写/创建被 `IoReplaceFileObjectName` 重定向到
  `C:\SoftBox\Apps\<id>\Files\...`，真实层零变化；VM 实测内容正确落盘。
- **P1c（读合并 + 删除隔离）**：完成。虚拟层文件集合缓存实现安全读合并（命中才走虚拟），
  受管进程删除只作用于虚拟层。
- **目录可见性（虚拟优先）**：完成。受管进程打开目录时若虚拟层对应目录存在，用
  `IoReplaceFileObjectName` 把目录句柄重定向到虚拟目录，`dir`/`FindFirstFile` 能看到虚拟层文件
  （真实目录条目此时被隐藏）。
- **P2（注册表影子树 + 读合并）**：完成。`RegNtPreCreateKeyEx` + `STATUS_CALLBACK_BYPASS` 重定向写打开到
  `HKCU\Software\SoftBox\Apps\<id>\Reg\...`；`RegNtPreOpenKeyEx` 查影子集合命中则读影子（真实键不被写）。
- **重命名重定向**：完成。受管进程 rename 虚拟层文件时用 `FltSetInformationFile` 在虚拟层内完成改名，
  真实层不受影响（`cmd ren` 实测通过）。
- **M4a（安装捕获）**：完成。`softboxctl capture <appId> <installer> <targetDir>` 运行安装器、
  扫描目标目录、生成 manifest（VM 用模拟安装器验证）。
- **M4b（壳集成捕获按钮）**：完成。软件库页「捕获安装…」调用同目录 softboxctl 完成捕获。
- **M5（壳与驱动联动）**：完成。启动自动 `register` 受管进程、隐藏/显示切换 `active`，
  驱动未加载时静默降级。
- **M6（测试加固）**：完成。Driver Verifier 标准规则下功能测试通过；卸载无残留。
  已知：verifier+强制重启时序下 VM 出现过一次启动挂起（无 dump）；长路径/磁盘满未测。
- **Win11 兼容性**：⚠️ **暂标记为不兼容（待调试）**。2026-12-13 在 Win11 25H2（GPD 掌机）实测：
  驱动在测试模式下能加载、主程序正常，但 `softboxctl` 发 IOCTL（register/clear）后驱动崩溃/被系统停止
  （STOPPED 1077），文件写重定向也未生效。Win10 19045 正常。需在 Win11 VM + WinDbg 调试后再支持。

## 环境与签名

- 目标：Win10 19045 / Win11 23H2+ x64（纯 64 位）。
- 构建：VS Build Tools + WDK 10.0.26100。
- 测试机：Hyper-V `CloudWin10`（Win10 22H2，testsigning 已开，检查点 `softbox-baseline`）。
- 驱动为自签，加载需要测试模式；正式分发需 EV 证书 + Microsoft attestation。

## 开源

- 许可证：MIT（见 `LICENSE`）。
- 测试证书（`test\*.pfx` / `*.cer`）不入库（`.gitignore` 已排除）；首次构建/测试前用
  `test\p0_load_in_vm.ps1` 或 `New-SelfSignedCertificate` 自行生成，密码可用环境变量
  `SOFTBOX_PFX_PASS` 覆盖。
- 构建产物（`dist\`、`x64\`、`*.sys`、`*.exe`）不入库（`.gitignore` 已排除）。

## 免责声明

- SoftBox 是**独立重写**的开源项目，与原「云端软件平台」及其厂商无任何关联，不使用其名称作商标、不使用其代码或资源；文中提及该名称仅为描述技术背景。
- 「SOFTBOX」在部分类别存在第三方商标，本项目不以该名称做商业标识；商业分发前请自行做商标与专利检索。
- 内核驱动以最高权限运行，使用、编译与加载风险自担（详见 `LICENSE` 末尾声明）。
