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

## 3. 运行 Automation 测试

```powershell
# 全部 CosmFoundry.* 测试
.\Scripts\Test\RunTests.cmd

# 指定过滤
.\Scripts\Test\RunTests.ps1 -TestFilter "CosmFoundry.Orbital"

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

## 4. CI 入口

```powershell
.\Scripts\CI\BuildAndTest.ps1
```

该脚本先构建 `CosmFoundryEditor`，再运行 `CosmFoundry` 测试；任一步失败即返回非 0。

GitHub Actions 模板：`.github/workflows/ue-build.yml`，默认使用 self-hosted Windows runner（需安装 UE 5.8 并设置 `UE_5_8_ROOT`）。

## 5. 测试分层

| 层 | 位置 | 例子 |
|---|---|---|
| 纯函数/数学 | `Plugins/*/Source/*/Private/Tests/` | Kepler 状态↔根数往返、双曲轨道 |
| 框架/追踪 | `Source/CosmFoundry/Private/Tests/` | `CosmArchTrace` 捕获、环形缓冲 |
| 无渲染 smoke | 控制器/子系统测试（后续） | 自动转移状态机、SOI 重根 |
| 手工验收 | `Tests/ManualChecks.md` | 端到端飞行、视觉/LOD、输入冲突 |

## 6. 常见问题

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
