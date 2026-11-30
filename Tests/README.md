# 测试体系

## 分层

| 层 | 位置 | 运行方式 |
|---|---|---|
| 纯函数/数学 | `Plugins/*/Source/*/Private/Tests/` | Automation |
| 框架/追踪 | `Source/CosmFoundry/Private/Tests/` | Automation |
| 无渲染状态机 | 后续 `Source/.../Private/Tests/` | Automation / smoke |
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
```

报告：`Saved/TestReports/`；日志：`Saved/Logs/Tests-*.log`。

## 新增测试

1. 在对应模块 `Private/Tests/` 新建 `.cpp`。
2. 使用 `#if WITH_DEV_AUTOMATION_TESTS` 包裹。
3. 使用 `IMPLEMENT_SIMPLE_AUTOMATION_TEST`，flags 至少包含 `EditorContext | EngineFilter`。
4. 测试必须无渲染、无网络、无交互，不依赖外部世界状态。
5. 若必须依赖 World/GameMode，放到无渲染 smoke 测试并明确 setup/teardown。
6. 失败时输出足够上下文（输入值、期望/实际）。

## 手工验收

无法自动化的 LOD、相机、输入、视觉回归记录在 `ManualChecks.md`；每条包含：

- 前置状态/命令行参数；
- 操作步骤；
- 期望结果；
- 实际结果/截图路径；
- 已知限制。
