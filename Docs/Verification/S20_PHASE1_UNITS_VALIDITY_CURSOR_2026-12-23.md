# S20 Phase 1 收尾：显示单位切换、数据新鲜度徽标与时间游标联动 — 2026-12-23

依据目标规格 Phase 1（§6、§10.4、§12.4）与 [现状基线](../Design/AUTONOMOUS_FLIGHT_SYSTEM_BASELINE.md)，补齐基础可视化的三个缺口：显示单位偏好、快照有效性提示、时间游标与图表/三维标记联动。内部数据始终为 SI 单位，显示转换不影响任何状态量。

## 1. 设计

- **显示单位偏好（`CosmDisplayUnits`，`CosmTelemetry.h`）**：`ECosmDisplayUnitSystem { MetricKm, SiBase }`；`LengthValue`、`LengthUnit`、`SystemLabel`、`FormatLength`、`FormatSpeed`。Metric 模式长度用 km，SI 模式用 m，速度始终 m/s；非有限值输出 `--`。`ACosmPlayerController` 增加 `DisplayUnitSystem` 与 `Get/Set/ToggleDisplayUnitSystem()`，持久化到 `GGameUserSettingsIni [CosmFoundry.Visualization] DisplayUnits`，切换时使缓存快照失效；`FCosmVisualizationSnapshot::DisplayUnits` 携带当前偏好。
- **UI 应用**：`VESSEL STATUS` 面板高度格与高度 sparkline 标题按偏好显示 m/km，底部新增 `UNITS: KM|SI m` 可点击 Chip（`EHit::Action` + `ActToggleUnits`）；`ORBIT & TRAJECTORY` 面板的 a/Ap/Pe/当前高度/PLOT R 与高度剖面标题同步使用偏好单位。
- **数据新鲜度/有效性徽标**：`FCosmVizPanelWidget::PaintTitleBar` 在标题栏右侧绘制 `VALID 0.2s` / `EST` / `STALE` / `INVALID` / `NO DATA` 文本+颜色徽标（文本优先，不以颜色作为唯一表达）；`VESSEL STATUS` 第二行增加 `STATE vN  DATA <VALIDITY> <age>s`。快照的 `Validity`/`DataAgeSec`/`SourceStateVersion`/`ModelVersion` 由 S18 提供。
- **时间游标（`VizCursorRelSec`，范围 −300…+300 s）**：
  - `ACosmPlayerController::SetVizCursorRelSec()`/`GetVizCursorRelSec()`，非法/超限值钳制；变更使快照缓存失效。
  - `UCosmTelemetrySubsystem::BuildSnapshot`：`Snapshot.CursorRelSec` 写入快照；过去时刻优先取遥测环中 ±2 s 内最接近样本（实测位置/高度/速度），否则或未来时刻用 `CosmKepler::SolveState` 预测当前轨道；输出 `FCosmVizSeries::{bHasCursor, CursorRelSec, CursorAltitudeM, CursorSpeedMps}` 与 `FCosmVizOrbit::{bHasCursorPos, CursorPosRelM}`（`BodyInertial`，体相对米）。游标为 0 时不显示离“现在”标记。
  - 2D：`ORBIT` 高度剖面支持点击/拖拽（`SCosmVizPanelWidget` 记录 `TimeProfileRect`/`TimeProfileMinT/MaxT`，鼠标捕获并在拖动中更新游标）；剖面内绘制黄色游标竖线与 `T±x.xs ALT ... V ...` 读数；轨道小图画黄色方框 `CURSOR` 标记。
  - 3D：`ACosm3DMapPawn::DrawVizOverlays` 在可选叠加层开关之前绘制游标球体与 `TIME CURSOR T±x.xs ALT ...` 标签（不依赖 `TRAIL/GROUND/...` 开关）。
- **Unity build 稳定性**：新增文件再次改变 unity 分组后，`SCosmTransferPlanner.cpp` 与 `CosmVabScreen.cpp` 匿名命名空间常量冲突进一步暴露，已将前者 `PanelBg/PanelBorder/TextMain/TextDim` 一并改名为 `PlanPanelBg/PlanPanelBorder/PlanTextMain/PlanTextDim`（此前 S18 已改 `Accent → PlanAccent`）。

## 2. 测试

- `CosmFoundry.Viz.Math`：新增显示单位转换/格式断言（150000 m → `150.0 km` vs `150000.0 m`、速度均为 m/s、NaN → `--`、`SI m` 标签）。
- `CosmFoundry.Flight.VisualizationWindows`：
  - 快照 `Validity == Valid`、`ModelVersion == cosmfoundry.flight.v1`、`SourceStateVersion == GetStateVersionFor(Ship) >= 1`、`DataAgeSec >= 0`；
  - `DisplayUnits` 随控制器偏好捕获，切到 SI 后 `Refresh` 快照的 `Vessel.AltitudeM` 原值不变（仅显示层变化），切回 Metric；
  - 时间游标：`-1 s` 过去游标有有限位置/读数（`bHasCursor && bHasCursorPos && CursorSpeedMps > 0`），`+30 s` 未来游标来自轨道预测且与过去位置不同；`±10000 s` 钳制到 `±300 s`；回到 0 时不显示 off-now 标记。
- 既有窗口/Hub/遥测导出/微调/交会快照步骤保持通过。

## 3. 验收证据

| 检查项 | 结果 | 日志 |
|---|---|---|
| 编辑器构建 | BUILD SUCCEEDED | `Saved\Logs\Build-CosmFoundryEditor-Development-20261223-114637.log` |
| `CosmFoundry.Viz.Math` | **1/1 PASS** | `Saved\Logs\Tests-20261223-114703.log` |
| `CosmFoundry.Flight.VisualizationWindows`（`-Game`） | **1/1 PASS** | `Saved\Logs\GameplayTests-20261223-114728.log` |

渲染模式（`-RenderedGame`）与全量回归在最终阶段统一复跑，记录见最终验收文档。

## 4. 已知边界

- 显示单位偏好目前作用于 `VESSEL STATUS` 与 `ORBIT & TRAJECTORY` 两个窗口的关键长度字段；`F3` 规划器、`F4` 面板与桌面 Monitor 仍保持既有 km/m/s 约定，后续可按同一 helper 逐步接入。
- 时间游标仅支持 ±300 s 范围；过去时段超出遥测环（1024 × 0.25 s）时回落为轨道预测；游标不是存档字段，读档/重开面板后归零。
- 游标拖动依赖鼠标捕获；未在自动化中模拟真实鼠标拖拽（通过控制器 API 与快照断言覆盖，手工验收见下）：打开 `ORBIT & TRAJECTORY`，在高度剖面内按住左键左右拖动，应看到黄色竖线、读数与 3D 地图黄色 `TIME CURSOR` 标记同步移动；松开鼠标后保持；点击 `VESSEL STATUS` 底部 `UNITS` 在 km 与 m 间切换。
