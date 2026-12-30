# 构建与测试

## 1. 前置条件

- UE 5.8：默认 `E:\UE\UE_5.8`，可用环境变量 `UE_5_8_ROOT` 或 `-EngineRoot` 覆盖。
- Visual Studio 2022 + MSVC 14.44 + Windows SDK 10.0.26100。
- Git 2.56+；Git LFS 3.8+（`git lfs install`）。
- 首次构建前确认 `.uproject` 的 `EngineAssociation` 为 `5.8`。

## 2. 本地构建

```powershell
# 默认 Development Editor
.\Scripts\Build\Build.cmd

# 指定配置
.\Scripts\Build\Build.ps1 -Configuration Shipping -Target CosmFoundry

# 清理后重建（删除 Binaries/Intermediate，不删除源码）
.\Scripts\Build\Build.ps1 -Clean

# 使用 UBA（默认关闭，避免本机队列偶发挂起）
.\Scripts\Build\Build.ps1 -UseUBA

# 指定其他引擎/项目
.\Scripts\Build\Build.ps1 -EngineRoot "D:\UE\UE_5.8" `
  -ProjectFile "D:\Work\CosmFoundry\CosmFoundry.uproject"
```

输出：

- 日志：`Saved/Logs/Build-<Target>-<Config>-<timestamp>.log`
- 最新日志副本：`Saved/Logs/Build-latest.log`
- 二进制：`Binaries/Win64/`

退出码非 0 表示构建失败；CI 应直接使用该退出码。

## 3. 打包（BuildCookRun）

```powershell
# Development 包，输出到 Saved/Package/Win64-Development
.\Scripts\Build\Package.cmd

# Shipping 包
.\Scripts\Build\Package.ps1 -Configuration Shipping

# 只打包，不重新编译
.\Scripts\Build\Package.ps1 -SkipBuild

# 自定义输出目录与地图
.\Scripts\Build\Package.ps1 -ArchiveDir "D:\Builds\CosmFoundry" -Maps "/Engine/Maps/Entry"
```

脚本调用 `RunUAT.bat BuildCookRun`：

```text
-build -cook -stage -pak -archive -archivedirectory=...
```

日志：`Saved/Logs/Package-*.log`，最新副本 `Package-latest.log`。

### v0.2.0 Release 打包

```powershell
.\Scripts\Build\Build.ps1 -Target CosmFoundry -Configuration Development
.\Scripts\Build\Package.ps1 `
  -Configuration Development `
  -ArchiveDir "E:\uep\CosmFoundry\Saved\Release\CosmFoundry-v0.2.0-Win64-Dev" `
  -Maps "/Engine/Maps/Entry" -SkipBuild
```

产物：`Saved\Release\CosmFoundry-v0.2.0-Win64-Dev\Windows\CosmFoundry.exe`。  
v0.2.0 暂时使用 Development 配置以保留开发版参数 HUD 与材质/光照一致性。  
发布包额外附带 `LaunchDemo.cmd`、`README.md` 与 `RELEASE_NOTES_v0.2.0.md`。

`-SkipBuild` 要求已存在游戏 target 的 receipt（`Binaries/Win64/CosmFoundry.target`）；只构建 Editor 不够，必须先构建 `CosmFoundry` target 或省略 `-SkipBuild`。`-SkipCook` 使用已有 `Saved/Cooked`，脚本会传 `-skipcook`。

## 4. 运行 Automation 测试

每次开始测试都要先打开 Aero Monitor 和 Flight Monitor 性能诊断窗口，测试期间保持两边实时跟随。仓库的自动化、性能和成品包入口会在启动测试进程前执行 [StartTestMonitors.ps1](../Scripts/Test/StartTestMonitors.ps1)。它检查窗口可见性、跟随状态、目标目录和性能窗口心跳，并恢复最小化窗口。准备失败时本轮停止，先修复再重试。

手工启动测试的第一步是运行 `./Scripts/Test/StartTestMonitors.ps1`。使用不同工程或成品包时传入其实际 `-SavedDir`，再给 UE 添加 `-CosmStream` 并保持气动记录开启。窗口应分别读取该目录下的 `AeroLab/Flight` 与 `Telemetry`。纯编辑器测试没有飞行世界，脚本自测也可能没有实时飞行数据，注明原因并保持跟随。

渲染专项场景、同机对照和长时循环见[性能专项测试与减面验证](Performance/SPECIAL_SCENARIOS.md)。

```powershell
# 全部 CosmFoundry.* 测试
.\Scripts\Test\RunTests.cmd

# 指定过滤
.\Scripts\Test\RunTests.ps1 -TestFilter "CosmFoundry.Orbital"

# 玩法基线及飞行场景必须在游戏上下文运行
.\Scripts\Test\RunTests.cmd -Game -TestFilter CosmFoundry.Baseline
.\Scripts\Test\RunTests.cmd -Game -TestFilter CosmFoundry.Flight

# 校验成品包测试清单的匹配和失败处理，无需启动引擎
.\Scripts\Test\TestPackagedTestInventory.ps1

# 按默认路径核对 Win64 Development 成品。可为整个飞行测试进程留出更多时间，单项超时和清单校验保持不变。
.\Scripts\Test\RunPackagedChecks.ps1 -PackageArchive .\Saved\Package\Win64-Development -FlightTimeoutSeconds 1800

# 先构建再测试
.\Scripts\Test\RunTests.ps1 -BuildFirst

# 只编译不运行
.\Scripts\Build\Build.ps1
```

测试以 `UnrealEditor-Cmd.exe` 无渲染方式运行：

```text
-nullrhi -unattended -nop4 -NoSound
-ExecCmds="Automation RunTests CosmFoundry; Quit"
-TestExit="Automation Test Queue Empty"
-ReportExportPath=Saved/TestReports
```

输出：

- 日志：`Saved/Logs/Tests-<timestamp>.log`
- 报告：`Saved/TestReports/`
- 退出码非 0 或日志中出现 `LogAutomationController: Error` / `Result: Failed` 视为失败。

### 自动转移无渲染 smoke

```powershell
.\Scripts\Test\RunAutoTransferSmoke.cmd
```

以 `-game -nullrhi -ExecCmds="CosmAutoTransferSmoke; Quit"` 启动，验证：

- 找到/接管 DemoVessel；
- 轨道为 rails；
- 选择当前 SOI 的子天体作为目标；
- `StartAutoTransferTo` 真正进入自动转移状态机；
- 日志出现 `CosmSmoke: AutoTransfer PASS`。

这是启动路径 smoke，不替代端到端有限点火飞行验收；完整流程仍见 `Tests/ManualChecks.md`。

## 5. CI 入口

```powershell
.\Scripts\CI\BuildAndTest.ps1
```

该脚本先校验 `Docs/Modules/` 的 9×5 模块文档，再构建 `CosmFoundryEditor`，最后运行 `CosmFoundry` 测试；任一步失败即返回非 0。默认在构建前/后执行：

```powershell
git status --porcelain
git ls-files | Select-String '\.cosmplanet$|\.cosmhydro$'
```

工作区不干净或生成星球缓存被跟踪时立即失败。本地有未提交改动时可显式使用 `-AllowDirty` 仅跳过脏工作区检查（生成缓存检查仍生效）。

GitHub Actions 模板：`.github/workflows/ue-build.yml`，默认使用 self-hosted Windows runner（需安装 UE 5.8 并设置 `UE_5_8_ROOT`）。

## 6. 测试分层

| 层 | 位置 | 例子 |
|---|---|---|
| 纯函数/数学 | `Plugins/*/Source/*/Private/Tests/` | Kepler 状态↔根数往返、双曲轨道 |
| 框架/追踪 | `Source/CosmFoundry/Private/Tests/` | `CosmArchTrace` 捕获、环形缓冲 |
| 无渲染 smoke | 控制器/子系统测试（后续） | 自动转移状态机、SOI 重根 |
| 模块文档 | `Docs/Modules/` | 8 个一级模块各 5 份文档 |
| 手工验收 | `Tests/ManualChecks.md` | 端到端飞行、视觉/LOD、输入冲突 |

## 7. 常见问题

### 构建使用了错误的引擎

检查 `UE_5_8_ROOT`、`-EngineRoot` 和 `CosmFoundry.uproject` 的 `EngineAssociation`。脚本会打印实际使用的 `Build.bat`。

### 测试找不到

- 确认测试文件位于模块 `Private/Tests/`，且被模块编译。
- 确认 `WITH_DEV_AUTOMATION_TESTS` 在 Development Editor 下为 1。
- 运行 `UnrealEditor-Cmd.exe ... -ExecCmds="Automation List; Quit"` 检查注册名称。

### 大型资产导致提交缓慢

确认 `.gitattributes` 已覆盖扩展名，并执行 `git lfs install`；不要直接提交 `*.cosmplanet` / `*.cosmhydro`，它们默认被忽略。

### E: 源文件偶发 0 字节

仓库脚本默认使用仓库根目录构建。如果本机磁盘/编辑器写入不稳定，可先用镜像目录构建，再用 `-ProjectFile` 指向镜像；不要在两个副本之间双向覆盖 `Intermediate/`。
