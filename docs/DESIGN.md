# SoftBox（软盒）设计文档

> 目标：复刻「云端软件平台」的应用虚拟化原理——软件装进隔离层、不写真实系统、可一键激活/隐藏/删除。
> 现代实现：内核 minifilter（文件）+ 注册表回调（注册表）+ 用户态控制服务。仅自用，先走测试模式 + 自签名。

## 1. 与云端原版的关系

| 能力 | 云端 3.4（2012） | SoftBox |
|---|---|---|
| 文件虚拟化 | 驱动拦截写，投影到 cloudcache | minifilter 拦截写，重定向到 `C:\SoftBox\Apps\<id>\Files` |
| 注册表虚拟化 | KTM 事务 + 重定向 | CmRegisterCallbackEx 改写路径到影子树 `HKLM\SOFTWARE\SoftBox\Apps\<id>\Reg` |
| 激活/隐藏 | 投影/撤销投影到真实系统 | 开关重定向；隐藏 = 受管程序看不到自己的虚拟层 |
| 软件库 | 官方云端软件库 | 本地软件库 + 安装捕获 |
| 系统支持 | XP/Win7 | Win10 19041+ / Win11 |
| 签名 | 2012 过期证书 | 开发期测试模式 + 自签名；长期看 EV 证书 |

## 2. 架构

```
SoftBoxCtl (CLI/GUI)
      │  IOCTL / 命名管道
      ▼
SoftBoxSvc (用户态服务, LocalSystem)
      │  IOCTL
      ▼
SoftBox.sys (minifilter + registry callback)
      │
      ├── C:\SoftBox\Apps\<appId>\Files\...   （虚拟文件层）
      ├── HKLM\SOFTWARE\SoftBox\Apps\<appId>\Reg\...（虚拟注册表影子树）
      └── C:\SoftBox\State\<appId>.json       （激活状态/元数据）
```

## 3. 核心机制

### 3.1 受管进程识别
- `PsSetCreateProcessNotifyRoutineEx`：进程创建时按镜像路径匹配已注册应用（`<app>\manifest.json` 里的 image 白名单），命中则打标（进程对象/EPROCESS 保留字段）。
- 子进程继承：创建的子进程按父进程打标（或再按路径匹配）。
- 兼容：按进程路径匹配，不依赖父进程（避免启动器/服务拉起的情况）。

### 3.2 文件重定向
- 拦截：`IRP_MJ_CREATE`（写意图）、`IRP_MJ_SET_INFORMATION`（删除/重命名）、`IRP_MJ_DIRECTORY_CONTROL`（枚举合并）。
- 路由表：每个 app 一组"虚拟路径前缀"，默认：
  - `C:\Program Files\*`、`C:\Program Files (x86)\*`
  - `C:\ProgramData\*`（部分）
  - `%USERPROFILE%\AppData\*`
  - `C:\Windows\System32\*`（只读放行，写重定向到虚拟层）
- 映射：`C:\Program Files\Foo\bar.dll` → `C:\SoftBox\Apps\<id>\Files\C\Program Files\Foo\bar.dll`。
- 读：虚拟层存在则返回虚拟文件；否则回退真实路径。
- 写/删除：只作用于虚拟层，真实路径不动。
- 枚举：合并虚拟层 + 真实层（虚拟优先，去重）。

### 3.3 注册表重定向
- `CmRegisterCallbackEx` 拦截：
  - `RegNtPreCreateKeyEx`：受管进程 + 路径命中 → 改写为 `HKLM\SOFTWARE\SoftBox\Apps\<id>\Reg\...`，并预创建。
  - `RegNtPreSetValueKey` / `RegNtPreDeleteValueKey` / `RegNtPreDeleteKey` / `RegNtPreRenameKey`：同样改写。
- 注意：`RegNtPreCreateKey` 是旧版回调，Win10 用 `Ex`。
- 读合并：`RegNtPreQueryValueKey` 先查影子树。

### 3.4 激活 / 隐藏 / 删除
- 激活：`SOFTBOX_IOCTL_SET_APP_STATE(appId, ACTIVE)`——重定向开启。
- 隐藏：`INACTIVE`——受管进程打开虚拟路径时返回 `STATUS_OBJECT_NAME_NOT_FOUND`（或按需只禁止启动）。
- 删除：服务删 `C:\SoftBox\Apps\<id>` 和影子注册表树。

## 4. 阶段计划

- **P0（当前）**：VS Build Tools + WDK 环境；空 minifilter 能编译、测试签名、在 VM 加载（打出 DbgPrint）。
- **P1**：文件重定向 MVP——单应用固定路径映射 + CLI 注册/激活；能跑 Notepad++ 这种绿色软件不写系统。
- **P2**：进程打标（通知例程 + 子进程继承）、删除/重命名、目录枚举合并。
- **P3**：注册表影子树重定向。
- **P4**：安装捕获（在虚拟层里跑安装器，自动生成 app 层）、软件库、GUI。

## 5. 测试与签名

- 测试机：复用 `D:\AI\vms\CloudWin10\CloudWin10.vhdx`（Win10 22H2，已开测试模式）。
- 签名：`New-SelfSignedCertificate` + `signtool` 签 `.sys`，证书导入 `Root` + `TrustedPublisher`；`bcdedit /set testsigning on`。
- 日常使用机（4090）：**不开**测试模式；等 P2 稳定后再评估 EV 证书（Certum/SSL.com EV，约 300–500 元/年）+ Microsoft Partner Center attestation 签名。

## 6. 风险

1. 内核驱动蓝屏风险：所有路径必须做异常保护；用 Driver Verifier + 测试机。
2. 反作弊/杀软误报：驱动会拦截文件操作，杀软可能拦；自用环境加白名单。
3. 兼容性：部分软件依赖真实注册表/服务/驱动安装，虚拟化后要按需放行。
4. Win11 测试模式：可开，但角标/水印；长期要签名。
