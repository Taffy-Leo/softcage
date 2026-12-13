# Changelog

## v0.1.0-dev (2026-12-12)

### Added
- 统一工程结构：driver / shell / tools / scripts / docs / dist
- 统一构建脚本 `build.ps1`（shell exe + minifilter driver + softboxctl + dist 组装）
- VM 测试流水线 `scripts/test-vm.ps1`（构建 → 签名 → ISO → 注入 → 安装 → 测试 → 日志）
- 驱动 P1a：控制设备 `\\.\SoftBox` + IOCTL（REGISTER/SET_ACTIVE/QUERY/LOG/CLEAR）
- 受管进程识别（按镜像名）与写路径计算（`C:\SoftBox\Apps\<id>\Files\<原路径>`）
- 环形日志（64 条）供测试读取
- `softboxctl.exe`：register / active / list / log / clear

### Verified
- VM（Win10 22H2）加载新驱动，`sc query` = RUNNING
- 注册 cmd.exe 后写文件，驱动日志正确记录虚拟路径：
  `[test] \Device\HarddiskVolume1\SoftBox\Apps\test\Files\Temp\sb_test.txt`

## v0.1.0-dev (2026-12-12) - P1b 写重定向

### Added
- 写/创建重定向：`IoReplaceFileObjectName` 把受管进程的写目标改写到
  `\SoftBox\Apps\<appId>\Files\<原卷相对路径>`（卷相对路径传入，避免重复设备名）
- 父目录链自动创建（`FltCreateFileEx2` + `FILE_DIRECTORY_FILE`，重入时按虚拟根前缀放行）
- 虚拟根前缀检测防递归

### Verified
- 受管 cmd.exe 写 `C:\Temp\sb_test.txt`：
  - `C:\Temp\sb_test.txt` 不存在（真实层零变化）
  - `C:\SoftBox\Apps\test\Files\Temp\sb_test.txt` 存在
  - 内容 = `hello-softbox`（写入完整落盘）

### Known / Lessons
- 读合并（PreCreate 中对读请求同步 `FltCreateFileEx2`）导致 VM bugcheck，已回退；
  读合并改用安全的 post-op/更稳方案（P1c）
- `IoReplaceFileObjectName` 必须传**卷相对路径**；传完整 `\Device\...` 会拼出重复设备名
- `FltCreateFileEx2` 重定向后虚拟文件 0 字节（fileObject 引用/写路径问题），
  最终改用 `IoReplaceFileObjectName` 方案

## v0.1.0-dev (2026-12-12) - M3a 注册表观测

### Added
- `CmRegisterCallbackEx`（altitude 385100）接入，拦截受管进程 `RegNtPreCreateKeyEx` 并记录路径

### Verified
- 受管 `reg.exe` 执行 `reg add HKCU\Software\SoftBoxTest`，驱动日志记录 `REG:Software\SoftBoxTest`

## v0.1.0-dev (2026-12-12) - M3b 注册表影子树

### Added
- `RegNtPreCreateKeyEx` 里对受管进程的写打开做影子树重定向：
  - `ObOpenObjectByPointer` 把 `RootObject` 转 HANDLE（否则 `ZwCreateKey` 返回 `0xC0000008`）
  - 逐级创建 `Software\SoftBox\Apps\<id>\Reg`（`CreateRegChain`）
  - `ZwCreateKey` 创建目标键，`ObReferenceObjectByHandle` 取对象，设置
    `*ResultObject` / `*Disposition`，返回 **`STATUS_CALLBACK_BYPASS`**
  - 影子树前缀检测防递归

### Verified
- 受管 `reg add HKCU\Software\SoftBoxTest`（先清理历史残留）：
  - 真实 `HKCU\Software\SoftBoxTest` 不存在
  - 影子 `HKCU\Software\SoftBox\Apps\regtest\Reg\SoftBoxTest` 存在且值 `x=y`

### Lessons
- 注册表回调**不能靠修改 `CompleteName` 重定向**（相对打开完全无效）
- 必须返回 `STATUS_CALLBACK_BYPASS`（返回 `STATUS_SUCCESS` 时系统仍执行原生创建，真实键照样被写）
- 测试前必须清理历史残留键，否则会误判

## v0.1.0-dev (2026-12-12) - M4a 安装捕获

### Added
- `softboxctl capture <appId> <installer> <targetDir>`：创建目标目录 → 运行安装器（带目标目录参数、
  等待退出）→ 递归扫描文件数与大小 → 在目标目录写 `manifest.txt`（format/appId/installer/files/size）

### Verified
- VM 内用模拟安装器（复制 notepad.exe + 写 readme）执行 capture：
  - `captured: files=2 size=200712`
  - 目标目录含 2 个文件 + manifest.txt

## v0.1.0-dev (2026-12-12) - M4b 壳集成捕获

### Added
- 软件库页新增「捕获安装…」按钮：选安装程序 → 选目标目录 → 调用同目录 `softboxctl.exe capture`
  → 完成提示

### Verified
- 壳启动后软件库页显示「＋ 添加本机程序」与「捕获安装…」两个按钮（截图确认）

## v0.1.0-dev (2026-12-12) - M5 壳与驱动联动

### Added
- 壳「启动」时自动调用同目录 `softboxctl register <appId> <imageName> 1`，把目标进程登记给驱动
- 壳「隐藏/显示」时调用 `softboxctl active <appId> 0|1`，切换驱动重定向开关
- 驱动未加载时静默降级（register/active 失败不影响 UI 级隐藏与启动）

### Verified
- 壳启动正常（进程 26804、窗口标题「SoftBox 软盒」），编译零错误

## v0.1.0-dev (2026-12-12) - M6 测试加固

### Verified
- **Driver Verifier（standard，SoftBox.sys）**：完整功能测试（文件写/读/删、注册表影子树、捕获）通过，无违规
- **卸载残留**：服务（1060 未安装）、`drivers\SoftBox.sys`、服务注册表键均无残留；
  `C:\SoftBox` 数据目录保留（设计：卸载驱动不动用户数据）
- Win10 19045 (22H2) 测试机通过

### Known
- Verifier 启用 + 强制重启时序下出现过一次 VM 启动挂起（无 dump，原因未确认；关闭 verifier 后恢复）
- Win11 未测（无测试机）；长路径/磁盘满故障注入未做

## v0.1.0-dev (2026-12-13) - Win11 兼容性测试（暂不兼容）

### Verified（Win10 19045）
- 全部核心功能正常（文件写/删/读、目录、重命名、注册表、捕获、壳联动）

### 测试结论（Win11 25H2，GPD DESKTOP-123AUTP）
- 自签驱动在测试模式下**能加载**（RUNNING）、主程序正常、目录重定向与子进程继承部分生效
- ❌ 调用 `softboxctl register/clear`（IOCTL）后驱动崩溃/被系统停止（STOPPED 1077），稳定版与诊断版均复现
- ❌ 文件写重定向未生效（“系统找不到指定的路径”，日志无写记录）
- 结论：Win11 暂标记为**不兼容（待调试）**，需在 Win11 VM + WinDbg 排查 IOCTL 处理差异

## v0.1.0-dev (2026-12-13) - 目录可见性突破

### Added
- PreCreate 对**目录打开**（`FILE_DIRECTORY_FILE`）做虚拟优先重定向：虚拟层对应目录存在时用
  `IoReplaceFileObjectName` 把目录句柄指向虚拟目录

### Verified
- 受管 `cmd dir C:\Temp` 看到虚拟层内容（`rn_a.txt`、`sb_test.txt`），`DIR_HAS_RN=True`——绕过了
  QueryDirectory 输出 buffer 改写（Post 追加/替换 + FltSetCallbackDataDirty、Pre COMPLETE 均无效）
- 文件写/读合并、注册表影子树、安装捕获回归全过

### Known
- 目录重定向为"虚拟优先"：虚拟目录存在时只看到虚拟层条目（真实目录条目被隐藏）
- 重命名：已恢复 PreSetInformation（处理 `\??\` 前缀 + 按 FileNameLength 复制），但 `cmd ren` 返回
  `0xC0000035`（STATUS_OBJECT_NAME_COLLISION），原因待查

## v0.1.0-dev (2026-12-13) - 重命名重定向成功

### Added
- PreSetInformation 里用 `FltSetInformationFile(Instance, TargetFileObject, info, len, FileRenameInformation)`
  自己完成 rename 到虚拟层：目标为完整 NT 路径（`\Device\HarddiskVolumeX\SoftBox\Apps\<id>\Files\<相对名>`），
  返回 `FLT_PREOP_COMPLETE` 阻止原生 rename；防递归用"包含 `\SoftBox\Apps\`"判断

### Verified
- 受管 `cmd ren C:\Temp\rn_a.txt rn_b.txt`：虚拟层 rn_b.txt 出现、rn_a.txt 消失、真实层无变化
- 完整回归：写重定向 / 读合并 / 注册表影子树+读合并 / 目录可见性 / 重命名 / 安装捕获 全过

### Lessons
- 直接替换 `InfoBuffer` 的 FileName 会得到 `0xC0000035`/`0xC0000022`（FltMgr 对 SetInformation 的 buffer 替换语义不同）
- `FltSetInformationFile` 的目标必须是**完整 NT 路径**，卷相对路径会报 `STATUS_OBJECT_PATH_NOT_FOUND`
- rename 的新名要处理 `\??\` 前缀，且按 `FileNameLength` 复制（该字符串不以 null 结尾）

## v0.1.0-dev (2026-12-13) - 捕获文件登记进读合并集合

### Added
- `SOFTBOX_MAX_VIRT` 256 → 4096
- IOCTL REGISTER 成功后驱动递归扫描虚拟层目录（`ScanVirtDirRecurse`，深度上限 8），把每个文件路径
  登记进 `VirtLookup` 集合——解决"捕获/安装的文件（非受管写入）不在集合里，受管进程读原始路径会回退真实"的问题

### Verified
- 注册 App 后日志出现 `SCAN-DONE`；完整回归（写/读/目录/重命名/捕获）全过

## v0.1.0-dev (2026-12-13) - 子进程继承

### Added
- `MatchParentApp`：当前进程镜像名不在受管列表时，检查父进程镜像名（`PsGetProcessInheritedFromUniqueProcessId` +
  `PsGetProcessImageFileName`），命中则按受管处理——受管 cmd 启动的 powershell/notepad 等子进程继承虚拟化

### Verified
- 受管 `cmd` 启动 `powershell` 写 `C:\Temp\inh_test.txt`：真实不存在（`INH_REAL=False`）、虚拟层存在（`INH_VIRT=True`）

## v0.1.0-dev (2026-12-12) - 三项增强尝试

### Done
- **注册表读合并**：`RegNtPreOpenKeyEx` 查影子集合（写影子时登记），命中则 `ZwOpenKey` 影子键 +
  `ResultObject` + `STATUS_CALLBACK_BYPASS`。VM 验证：受管读回影子值，`REAL_RAW=False` / `SHADOW_RAW=True`

### 未完成（代码已回退，保持驱动稳定）
- **重命名重定向**：`cmd ren` 用 `FindFirstFile`（目录枚举）检查源文件，而读合并只覆盖
  `IRP_MJ_CREATE` → 重命名依赖目录枚举合并，单独改 `IRP_MJ_SET_INFORMATION` 无效
- **目录枚举合并**：进展到 Pre 回调能打开虚拟目录（`OPEN-OK`）、Post 追加链路能执行（`POST-ADD`），
  已按 `FileDirectoryInformation`/`FileBothDirectoryInformation`/`FileNamesInformation`/
  `FileIdBothDirectoryInformation`/`FileIdFullDirectoryInformation` 五种类构造条目；
  但 `cmd` 的 `FindFirstFile` 仍看不到追加条目（追加位置/信息类匹配待查）。实验代码已回退。

### Added
- 读合并：驱动维护虚拟层文件集合（`VirtLookup`/`VirtInsert`，256 项环形表），
  写重定向成功后登记；受管进程读时命中集合才改写到虚拟路径，否则回退真实路径。
  不做同步 I/O，避免 PreCreate 里打开文件导致的 bugcheck。

### Verified
- 受管 cmd 写 `C:\Temp\sb_test.txt` 后再 `type`：`READ_BACK=hello-softbox`（读到虚拟层内容）
- 真实层仍不存在该文件

### Known
- 重命名重定向（FILE_RENAME_INFORMATION）、目录枚举合并尚未实现（延后）
- 注册表虚拟化未实现（P2）
- 驱动未签名（自签），需测试模式加载
