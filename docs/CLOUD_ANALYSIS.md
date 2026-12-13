# 云端软件平台（Cloud）行为分析与设计总结

> 免责：本文档是对已停运商业软件的独立**行为分析**（非官方、非破解），仅用于 SoftBox 的技术研究，不含原软件的代码或资源；原软件名称仅作描述性引用。

> SoftBox 开发基础文档。信息源：官方 3.4 安装包（`D:\AI\backups\cloud\`）、驱动二进制、配置文件、百度百科条目、吾爱破解存档帖。不确定处标注「待核」。

## 0. 结论先行

云端本质是 **「网页软件库 + 客户端 UI + 内核驱动虚拟化 + 本地缓存」** 四件套：
- 驱动负责把受管进程的**文件/注册表写操作**重定向到本地缓存（`cloudcache`），实现「不安装、不写系统」；
- 客户端负责「下载、激活、隐藏、删除、备份、迁移」的闭环；
- 网站负责软件库/账号/在线备份（2014 已停，客户端变成本地工具）。

## 1. 产品范围

| 项 | 内容 |
|---|---|
| 时间 | 2008-12 公测 → 2014-03 停更 → 2014-04-17 关站 |
| 定位 | 个人 PC 应用虚拟化平台：软件不安装、不写注册表、不写系统目录、可隐藏/激活 |
| 组成 | 客户端（Cloud.exe + CloudServer.exe + 驱动）+ 云端软件库网站 |
| 目标系统 | XP / Win7 / Win8，32/64 位（3.4 起支持 64 位） |
| 代码形态 | 闭源商业软件，C/C++（MFC100 运行库），NSIS 安装包，驱动 2012 年 Win7 编译 |

## 2. 功能矩阵

| 功能 | 入口 | 说明 |
|---|---|---|
| 软件库/搜索 | 主面板标签页 | 近万款虚拟化软件，一键下载 |
| 游戏库/书籍库 | 主面板标签页 | 已随关站失效 |
| 装机必备 | 主面板 | 常用软件清单 |
| 软件更新 | 主面板 | 检测/下载新版本 |
| 一键使用 | 快捷面板图标 | 激活 → 启动，无需安装 |
| 一键隐藏/激活 | 右键/状态图标 | 撤销/恢复虚拟层投影 |
| 一键删除 | 右键 | 删缓存 + 虚拟注册表 |
| 一键重置 | 右键 | 从备份包恢复初始状态 |
| 备份/导出/导入 | 右键/设置 | 生成 `.lva` 包、复制缓存、列表导入 |
| 缓存设置 | 设置面板 | 缓存目录可放非系统盘；重装后指定原目录恢复 |
| 虚拟化工具 | 独立窗口 | 把本地安装的程序「捕获」成云端软件包 |
| 在线备份 | 设置 | 备份列表上传服务器（已停） |
| 软件分享 | 设置 | 缓存复制 / 列表导入 / 链接分享 |

## 3. UI 结构（四层）

1. **主面板（Cloud.exe 主窗口）**：标签式浏览器（软件库、游戏库、书籍库、装机必备、软件更新）+ 左侧「我的软件」分类树（我的软件/我的文档/我的网址，含常用、桌面软件、未分类、精品推荐）+ 下载管理列表 + 软件详情页。
2. **快捷面板（C 面板 / C 菜单）**：桌面贴边悬浮条/任务栏 C 按钮；图标启动、本地文件/文件夹拖入、搜索、触摸模式、换肤、透明度、自动隐藏；分主面板模式和快捷面板模式两种。
3. **托盘/悬浮按钮**：常驻任务栏的 C 按钮，右键菜单切换模式、设置、退出。
4. **设置面板**：缓存目录、开机自启、随系统启动、热键、最小化、皮肤、自动隐藏、软件默认行为等（配置落在 `otherConfig.ini` 等）。
5. **虚拟化工具窗口**：选择本地安装程序 → 捕获安装 → 生成软件包（对应 `SkinDef` 里「虚拟工具 绿软/安装」按钮皮肤）。

## 4. 操作逻辑（核心闭环）

```
软件库浏览 → 下载到缓存 → 激活(投影) → 运行 → 关闭(可选自动隐藏)
     ↑                                        ↓
  删除(清缓存) ← 重置(从lva恢复) ← 备份/导出(生成lva)
```

- **获取**：软件库点击下载 → 下载到 `cloudcache` 下载目录 → 自动解包为软件层。
- **激活**：驱动把该软件的虚拟文件层/注册表层「投影」到真实系统命名空间，程序启动。
- **隐藏**：撤销投影，系统里看不到该软件（文件/注册表项消失），缓存保留。
- **自动隐藏**：程序退出后自动隐藏（可配置）。
- **删除**：删除软件缓存 + 虚拟注册表项，真实系统无残留。
- **重置**：用备份包 `.lva` 把软件层恢复为初始状态。
- **迁移**：把缓存目录复制到移动盘/另一台机器；重装系统后指定原缓存目录即可恢复全部软件。
- **捕获安装**：虚拟化工具在受控环境跑安装程序，拦截写入生成软件层 → 加入「我的软件」。
- **分享**：导出 `.lva`/软件列表，导入到其他机器。

## 5. 底层架构

```
Cloud.exe（UI线程）
   │ 命名管道 / 窗口消息
   ▼
CloudServer.exe（LocalSystem，SERVICE_INTERACTIVE_PROCESS）
   │ DeviceIoControl(\\.\LongRADrv)
   ▼
LongraDrv.sys（文件系统过滤驱动 + 注册表回调 + 进程通知）
   │
   ▼
<缓存目录>\cloudcache\<软件>\{文件层, 注册表层, lva 备份包}
```

### 5.1 驱动
- 服务名 `LongRADrv`，设备 `\\.\LongRADrv`，目录文件 `LongraDrv.cat`。
- 按系统选择：`LongraDrvAMD64.sys`（x64）/ `LongraDrvx86.sys` / `LongraDrvxp.sys` / `LongRADrv.sys`（备用，x86，WXP 构建）。
- 文件过滤：**老式 WDM 文件系统过滤**，`IoAttachDeviceToDeviceStack` / `IoAttachDeviceByPointer` 挂到卷设备，内部字符串称 `HookDrive`；不是现代 minifilter。
- 注册表：`CmRegisterCallbackEx` 回调 + `ZwCreateTransactionManager` / `ZwCreateResourceManager` / `ZwOpenKeyTransacted`（KTM/TxF 事务）做注册表虚拟化。
- 进程：`PsSetCreateProcessNotifyRoutine` 标记受管进程。
- 版本分支：`RtlGetVersion`（Win7 编译，Win8 有专门分支）。
- 其他：`KeBugCheckEx`（严重错误主动蓝屏）、`MmGetSystemRoutineAddress` 动态取函数、`PsCreateSystemThread`。

### 5.2 用户态
- `Cloud.exe`：主 UI，4.2MB，SQLite/资源 + Dock_UI 皮肤资源。
- `CloudServer.exe`：203KB，LocalSystem 交互式服务，负责驱动加载、IOCTL 控制、管道。
- `CloudAssist.exe / CloudAssistx64.exe`：辅助/64 位补丁。
- `LongRAShell.exe`：外壳辅助。
- `CloudFlashPlayer.exe`、`Module.exe`、`FTKernelAPI.dll/FTKTCPxAPI.dll/FTKUDPxAPI.dll`（网络/内核 API 封装）。
- 64 位补丁：`cloudpatchfor64\`（`cloudPatchFor64.exe`、`xmenu64.dll`）。

## 6. 数据布局（推断，待核）

```
<缓存目录>\
  cloudcache\
    <软件ID>\
      files\...          虚拟文件层（对应 C:\Program Files\... 等）
      reg\...            虚拟注册表层（事务 hive）
      *.lva              软件备份包
    下载\ / lva\ / 临时\  下载与打包临时区
```
- `.lva`：自有压缩格式（`7zxr.dll` + `mycompress.dll` 参与，具体格式待核）。
- 配置：`filter.ini`（下载目录过滤）、`oem.ini`（标签页定义）、`otherConfig.ini`（自启/热键/设置）、`groupconfig.xml`（我的软件/文档/网址分组）、`pk.ini`（皮肤）。

## 7. 与 SoftBox 的映射

| 云端原版 | SoftBox 现代实现 |
|---|---|
| 老式文件系统过滤（IoAttachDevice） | minifilter（FltMgr，高度 385000） |
| KTM 事务注册表虚拟化 | `CmRegisterCallbackEx` + 影子树 `HKLM\SOFTWARE\SoftBox\Apps\<id>\Reg` |
| 交互式服务 CloudServer | 普通 LocalSystem 服务（session 0 安全） |
| 网站软件库 | 本地软件库 + 安装捕获 |
| `.lva` 包 | 目录 + JSON 清单，可导出 zip |
| 2012 过期签名 | 测试模式 + 自签名；长期 EV 证书 + attestation |
| 投影/隐藏 | 重定向开关（激活/隐藏语义） |

## 8. 原版在 Win10/11 上的已知问题（我们实测）

1. 驱动签名证书 2012-10-11 过期且无时间戳 → 必须测试模式才能加载。
2. `CloudServer` 是交互式服务，Win10 Session 0 隔离下启动即退（`CloudServer:Failed to Init, Exit`）。
3. 驱动卸载未清理 DPC/线程，卸载后触发 `0xD4 DRIVER_VERIFIER_DETECTED_VIOLATION`（崩溃点 `LongraTest.s+0x16d20`）。
4. 2012 年 Win7 时代编译，Win10 内核行为变化（TxF 弃用、对象结构变化）风险高。

## 9. 待补信息

- UI 截图/交互细节：吾爱破解帖附件有原版截图，可作参考。
- `.lva` 包格式：需在 Win7 环境跑一次导出，抓文件结构。
- 注册表虚拟层的实际 hive 布局：Win7 里 Procmon + 驱动调试抓取。
- `filter.ini` 下载目录过滤的具体语义（哪些路径写进虚拟层）。
- 软件层与进程的关联方式（镜像路径匹配 or 启动参数/父进程标记）。
