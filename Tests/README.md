# 测试体系

## 分层

| 层 | 位置 | 运行方式 |
|---|---|---|
| 纯函数/数学 | `Plugins/*/Source/*/Private/Tests/` | Automation |
| 框架/追踪 | `Source/CosmFoundry/Private/Tests/` | Automation |
| 无渲染游戏流程 | `Source/CosmFoundry/Private/Tests/CosmGameplayBaselineTests.cpp` | `RunTests.cmd -Game -TestFilter CosmFoundry.Baseline` |
| 地图视口与菜单 | `Source/CosmFoundry/Private/Tests/CosmGameplayBaselineTests.cpp` | `RunTests.cmd -RenderedGame -TestFilter CosmFoundry.Rendered.MapVesselMenu` |
| 手工验收 | `Tests/ManualChecks.md` | 游戏内 |

## 命名

```text
CosmFoundry.<Domain>.<Behavior>
```

示例：

- `CosmFoundry.Orbital.KeplerRoundTrip`
- `CosmFoundry.Orbital.HyperbolicRoundTrip`
- `CosmFoundry.Arch.TraceCapture`

## 本地运行

```powershell
.\Scripts\Test\RunTests.cmd
.\Scripts\Test\RunTests.ps1 -TestFilter "CosmFoundry.Orbital"
.\Scripts\Test\RunTests.ps1 -BuildFirst
.\Scripts\Test\RunTests.cmd -Game -TestFilter CosmFoundry.Baseline
.\Scripts\Test\RunTests.cmd -RenderedGame -TestFilter CosmFoundry.Rendered.MapVesselMenu
```

报告：`Saved/TestReports/`；日志：`Saved/Logs/Tests-*.log`。

游戏场景、报告位置与旧数据样本见 [阶段 0 游戏行为基线](Stage0Baseline.md)。

## 新增测试

1. 在对应模块 `Private/Tests/` 新建 `.cpp`。
2. 使用 `#if WITH_DEV_AUTOMATION_TESTS` 包裹。
3. 使用 `IMPLEMENT_SIMPLE_AUTOMATION_TEST`。Editor 测试使用 `EditorContext | EngineFilter`，真实游戏世界测试使用 `ClientContext | EngineFilter`。需要渲染视口的用例追加 `NonNullRHI`。
4. 自动化测试使用可重现的场景与输入。模拟和状态验收默认无渲染，视口命中用离屏渲染。
5. 需要 World 或 GameMode 的用例用游戏模式运行，并明确场景初始化与清理步骤。
6. 失败时输出足够上下文（输入值、期望/实际）。

## 手工验收

无法自动化的 LOD、相机、输入、视觉回归记录在 `ManualChecks.md`；每条包含：

- 前置状态/命令行参数；
- 操作步骤；
- 期望结果；
- 实际结果/截图路径；
- 已知限制。
