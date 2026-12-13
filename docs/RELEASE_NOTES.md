# SoftCage v0.1.0 发布说明（内部标识 SoftBox）

## 这是什么

复刻「云端软件平台」原理的应用虚拟化工具：应用装进隔离层、不写真实系统、可一键启动/隐藏/删除/备份迁移。
纯 Win32 C 单 exe（零运行时依赖）+ 单 minifilter 驱动（x64）。

## 功能清单（v0.1.0）

**管理壳（SoftBox.exe）**
- 软件库：6 个本地模板 + 「添加本机程序」+ 「捕获安装…」
- 我的应用：启动 / 隐藏·显示 / 收藏 / 导出备份 / 重置 / 移除
- 快捷面板：收藏与最近使用，点击启动
- 设置：缓存目录、内核驱动状态/安装/卸载、导入备份、退出
- 系统托盘，最小化到托盘

**内核驱动（SoftBox.sys）**
- 受管进程按镜像名识别；**子进程继承**——当前进程不在列表时检查父进程镜像名，受管进程启动的子进程同样虚拟化
- 文件写/创建重定向：受管进程写入 `C:\SoftBox\Apps\<id>\Files\...`，真实层零变化
- 读合并：虚拟层集合命中才读虚拟，否则回退真实；**注册 App 时驱动会递归扫描虚拟层目录并登记**，
  覆盖捕获/安装写入的文件（集合上限 4096 项）
- 删除隔离：受管进程删除只作用于虚拟层
- 目录可见性（虚拟优先）：受管进程打开目录时，若虚拟层对应目录存在则把目录句柄重定向到
  虚拟目录，`dir`/`FindFirstFile` 能看到虚拟层文件（真实目录条目此时被隐藏）
- 重命名重定向：受管进程 rename 虚拟层文件时用 `FltSetInformationFile` 在虚拟层内完成改名，
  真实层不受影响
- 注册表影子树：受管进程写 `HKCU\Software\...` 重定向到
  `HKCU\Software\SoftBox\Apps\<id>\Reg\...`，真实键不写
- 控制设备 IOCTL（register/active/query/log/capture 配合）

**工具（softboxctl.exe）**
- `register <appId> <imageName> [active]`、`active <appId> 0|1`、`list`、`log`、`clear`
- `capture <appId> <installer> <targetDir>`：运行安装器 → 扫描 → 生成 manifest

## 安装与使用

1. 把 `SoftBox.exe`、`softboxctl.exe`、`driver\SoftBox.sys` 放同一目录（发布包已就位）
2. 双击 `SoftBox.exe`
3. 使用隔离能力：设置 → 内核驱动 → 安装驱动（需管理员 + 测试模式）
4. 添加/捕获应用后，「启动」会自动把目标进程登记给驱动；「隐藏/显示」切换驱动 active

## 签名策略

- **当前版本**：自签测试证书，加载需开启测试模式：
  `bcdedit /set testsigning on` → 重启（右下角显示"测试模式"水印）
- **正式分发**：EV 代码签名证书 + Microsoft Partner Center attestation（未实施）

## 已知限制

- 仅 x64；**Win10 19045 已验证；Win11 暂不兼容**（2026-12-13 在 Win11 25H2 实测：驱动能加载，但调用
  IOCTL 后崩溃/停止，写重定向未生效，需在 Win11 VM 调试后再支持）
- 读合并只覆盖"写入过的文件"集合；目录为"虚拟优先"（虚拟目录存在时看不到真实条目，未做真合并）
- 注册表读不合并（读真实、写影子）
- Driver Verifier + 强制重启时序下出现过一次 VM 启动挂起（无 dump）
- 长路径、磁盘满等故障注入未做

## 回滚 / 卸载

- 设置 → 「卸载驱动」：停止并删除服务、删 `drivers\SoftBox.sys`、删服务注册表键
- 应用数据在 exe 旁 `data\`，删除该目录即清理应用库与备份；虚拟层数据在 `C:\SoftBox\Apps\`

## 构建与测试

```powershell
powershell -NoProfile -File build.ps1          # shell + driver + tools + dist
powershell -NoProfile -File scripts\test-vm.ps1  # 管理员：构建→签名→ISO→VM 测试
```

测试机：Hyper-V `CloudWin10`（Win10 22H2，testsigning）。
