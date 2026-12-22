# S14 飞行信息可视化、机动节点手柄与遥测自动导出 — 2026-12-23

依据 `Docs/Refactor/INFO_VISUALIZATION_DESIGN_2026-12-23.md` 实施：

1. **六个独立窗口**：`VESSEL STATUS`、`ORBIT & TRAJECTORY`、`MANEUVER PLANNER`、`FLIGHT & NAVIGATION`、`RENDEZVOUS & DOCKING`、`AUTOPILOT`；各自标题栏（拖动/折叠/关闭/HOLD-LIVE）与位置持久化（`GGameUserSettingsIni [CosmFoundry.Visualization]`）。
2. **F2（+ Ctrl+F2）可视化 Hub** + 控制面板 `VISUALIZATION [F2]` 区（六窗口开关、`VIZ HUB`、`STEP`、`CLOSE ALL`）。
3. **机动节点微调**：STEP 阶梯 50/10/5/1/0.1 m/s；Shift ×0.1、Ctrl ×0.01、Shift+Ctrl ×0.001；底部节点面板/虚拟面板/调试键全部接入。
4. **KSP 风格地图手柄**：选中节点处绘制 PRO/RET、NRM/ANTI-NRM、RAD/ANTI-RAD 六手柄；拖拽幅度按像素投影、灵敏度随地图缩放与轨道尺度变化（`ManeuverHandleMpsPerPixel`）；hover 高亮、Shift/Ctrl 精调、取消恢复。
5. **2D + 3D 可视化**：窗口内自绘轨道图、高度剖面、地面轨迹、sparkline、LVLH 相对图、对接靶、时间轴；3D 地图叠加 `TRAIL / GROUND / SOI / TARGET / PORTS`，旧层 `ORBITS / NODE / ARCS` 可关。
6. **独立自动落盘导出**：`UCosmTelemetrySubsystem` 默认把主控船 4 Hz 样本与全船事件写到 `Saved/Telemetry/Flights/flight-<stamp>-<id>-samples.csv / -events.csv / -summary.json`，缓冲刷盘、>16 MB 分段轮转，不依赖 opt-in 飞行录制器。

## 1. 变更文件

| 文件 | 内容 |
|---|---|
| `Source/CosmFoundry/Public/CosmTelemetry.h` | 快照/采样/事件/overlay 枚举、`CosmVisualizationMath`（手柄灵敏度/拖拽/修饰键）、`FCosmVizSampleRing` |
| `Source/CosmFoundry/Private/CosmTelemetrySubsystem.h/.cpp` | 常开采样环（0.25 s 模拟/船，1024 条）、事件环（256 条）、15 Hz 缓存快照、自动 CSV/JSON 导出与轮转 |
| `Source/CosmFoundry/Private/SCosmVisualizationWindows.h/.cpp` | `SCosmVisualizationHub` + `SCosmVizWindow` + `SCosmVizPanelWidget` 自绘六页 |
| `Source/CosmFoundry/Public/CosmPlayerController.h`、`Private/CosmPlayerController.cpp` | 窗口生命周期/指针命中/overlay flags/设置持久化；微调步长与修饰键；手柄拖拽 API；`VizTakeOverGuidance`/`VizCancelAutopilot`/`VizStopNodeBurn`/`VizToggleMap`；控制面板 `VISUALIZATION` 区；底部节点面板/虚拟面板/调试键改用 `AdjustManeuverNodeByStep`/`MoveManeuverNodeByStep`；节点摘要显示 STEP |
| `Source/CosmFoundry/Public/Cosm3DMapPawn.h`、`Private/Cosm3DMapPawn.cpp` | `GetManeuverHandleScreen` / `HitTestManeuverHandleAtScreen` / 手柄绘制；`DrawVizOverlays`；`ORBITS/NODE/ARCS` 开关接入 |
| `Source/CosmFoundry/Private/CosmInputRouterComponent.cpp` | `ToggleVisualizationHub` 绑定 F2 / Ctrl+F2 |
| `Plugins/CosmVessel/Source/CosmVessel/Public/CosmVesselActor.h`、`Private/CosmVesselActor.cpp` | 只读访问器 `GetAutomationCommand`、`GetLastAppliedThrustN`、`GetHullMaxTemperatureK`、`GetLastJointUtilization`（随性能 gauge 同步缓存） |
| `Source/CosmFoundry/Private/Tests/CosmVisualizationTests.cpp` | 新增 `CosmFoundry.Viz.Math`（编辑器）与 `CosmFoundry.Flight.VisualizationWindows`（玩法） |

## 2. 实测摘要

- **`CosmFoundry.Viz.Math`**：手柄灵敏度随相机距离线性（10× 拉远 ≈ 10× m/s/px）、随 FOV 单调增大；退化输入返回 0；极值钳制 0.01/2000；修饰键 ×1/×0.1/×0.01/×0.001；拖拽线性；overlay 8 项开关往返；遥测环容量 1024 且保持时序（最旧为第 8 条）。
- **`CosmFoundry.Flight.VisualizationWindows`**（`-Game` 与 `-RenderedGame` 均 PASS）：
  - 打开 F2 Hub、六窗口同时打开（计数 6）、逐个独立关闭、位置/折叠/overlay 持久化、Hub 关闭；
  - 采集遥测后启动 `WAIT 5` 任务脚本：快照 `bValid`、VESSEL/ORBIT/SERIES/GROUND 记录完整、`Autopilot.bOwnsControls && bScript && ProgramName` 含 MISSION、`Nav.TaskKind == MISSION SCRIPT`、overlay 复制到快照；
  - `FlushExports()` 后 `Saved/Telemetry/Flights/flight-*-samples.csv`（含 `universe_sec`、`guidance_kind`、船名）、`-events.csv`（含 `SCRIPT` 行）、`-summary.json`（`"schema": 1`）存在且行数增长；`VizCancelAutopilot()` 释放控制权；
  - 微调：STEP=0.1 时 +1 步增加 0.1 m/s，STEP=5 时增加 5 m/s，STEP=1 时 N- 减少 1 m/s，`CycleManeuverStep` 前进一档；
  - 手柄拖拽：PRO 手柄 +4 px @10 m/s/px → +40 m/s×修饰；RET 手柄向外 +5 px → −50 m/s×修饰；NRM+ 拖拽 +100 m/s×修饰后 `EndManeuverHandleDrag(true)` 恢复原值；
  - 机动快照：节点链、选中节点 Δv、预算、结果轨道轮廓（>16 点）、日程含 `NODE BURN`；清除后无节点；
  - 交会/对接快照：6 m 间距、同尺寸对准端口 → `bHasTarget`、`RelTrack`（含 NowIndex）、TCA 预测（有限）、端口匹配、`bSizeMatch/bAlignOk/bClosingOk/bTargetPassive/bPortFree` 真、`!bRangeOk`、6 项清单、横向偏移 > 4 m。
- **自动导出样例**（`Saved/Telemetry/Flights/flight-20261223-034103-00B70B-events.csv`）：
  `... "CONTACT",0,"terrain contact"` / `... "SCRIPT",0,"step 1: Foundry-1"` 等；`-samples.csv` 首行完整 28 列；`-summary.json` 计 11 行样本 + 事件。

## 3. 验收证据

| 检查项 | 命令 | 结果 | 日志 / 报告 |
|---|---|---|---|
| 编辑器构建 | `Scripts\Build\Build.cmd` | BUILD SUCCEEDED | `Saved\Logs\Build-CosmFoundryEditor-Development-20261223-033829.log` |
| 编辑器全量测试 | `Scripts\Test\RunTests.cmd` | **175/175 PASS** | `Saved\Logs\Tests-20261223-034131.log` |
| 可视化窗口（渲染） | `Scripts\Test\RunTests.cmd -RenderedGame -TestFilter CosmFoundry.Flight.VisualizationWindows` | **1/1 PASS** | `Saved\Logs\RenderedGameplayTests-20261223-033945.log` |
| 玩法回归（Baseline+Flight） | `Scripts\Test\RunTests.cmd -Game -TestFilter CosmFoundry.Baseline+CosmFoundry.Flight` | **63/63 PASS** | `Saved\Logs\GameplayTests-20261223-034254.log` |
| 性能（ManualScale） | `Scripts\Test\RunTests.cmd -Game -TestFilter CosmFoundry.Performance.ManualScale` | **1/1 PASS** | `Saved\Logs\GameplayTests-20261223-035143.log`；`Saved\TestReports\Performance\PERF-004\PERF-004-20261222-195201-001\Summary.json` |
| 自动转移冒烟 | `Scripts\Test\RunAutoTransferSmoke.cmd` | **PASS** | `Saved\Logs\AutoTransferSmoke-20261223-035317.log` |

- ManualScale（`PERF-004-20261222-195201-001`，PASS，NullRHI，5 s）：`manual_integration_count` 96,591；`manual_integration_ms` median 0.0175 ms / max 1.084 ms；`ledger_rows` median 1 / max 13；`max_joint_utilization` median 1.83e-14 / max **0.021024**（与上一轮 PERF-004 的 0.021024 一致，新增常开遥测未影响手动物理性能）。
- 冒烟：`CosmSmoke: AutoTransfer PASS target=Dustmoon phase=1 status=AUTO TRANSFER: ON -> Dustmoon  leg 1/1  DEPARTURE node dV 1483 m/s  Pe 220 km`。

## 4. 测试更新说明

- `CosmFoundry.Viz.Math`（新，编辑器）：见 §2。
- `CosmFoundry.Flight.VisualizationWindows`（新，玩法 `ClientContext`）：5 个步骤（窗口/Hub、遥测采集+脚本、快照+自动导出、微调+手柄+机动快照、交会/对接快照）；清理时关闭所有窗口与 Hub。
- 既有测试未改动（本次新增只读访问器不改变现有行为；地图旧层默认值保持原样）。

## 5. 已知限制

- 遥测自动导出只写主控船样本（避免大集群文件爆炸）；事件包含所有船。
- 遥测历史仅内存（1024 条/船）；落盘为 CSV 文本，无自动回放界面。
- 手柄灵敏度用当前轨道半径/速度计算；双曲/极高轨道会自动钳制到 0.01–2000 m/s/px。
- UI 英文（现有界面约定），文档中文。
