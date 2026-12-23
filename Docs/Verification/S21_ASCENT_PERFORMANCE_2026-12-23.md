# S21 自动上升性能分析（Phase 3）— 2026-12-23

依据目标规格 §5.3、§5.9 与 Phase 3 完成标准，在 S13 上升规划器基础上补齐性能/约束分析：损失分解、约束峰值及发生时刻、飞行剖面记录、模式更新日志、最终轨道误差，以及新增 `ASCENT PERFORMANCE` 可视化面板。

## 1. 设计

### 1.1 损失分解定义（`FCosmAscentTask`，文档同步）

在 `AdvanceAscent` 每个物理步按上一帧到当前的 `LossDt` 积分（`LossDt` 上限 5 s）：

| 指标 | 定义 | 说明 |
|---|---|---|
| `IdealDeltaVMps` | `∫ (MaxThrustN / mass) * Throttle dt` | 理想推力速度增量（基于制导指令油门与当前级最大推力/瞬时质量） |
| `GravityLossMps` | `∫ g * sin(gamma) dt`，`g = μ/r²`，`sin(gamma) = verticalSpeed / speed`（速度 <10 m/s 时取 1） | 重力沿速度反方向的分量；下降段可为负 |
| `DragLossMps` | `∫ (DragN / mass) dt`，`DragN = LastAero.DragN` | 仅 manual 气动有值，轨道/真空为 0 |
| `SteeringLossMps` | `∫ (MaxThrustN/mass * Throttle) * (1 - cos α) dt`，`cos α = CommandDir · v̂`（速度 <10 m/s 用 Up） | 推力方向与速度方向不一致造成的转向损失 |

这些量是沿飞行路径的标量积分，各自有独立定义，**不相加等于某个单一速度变化**；UI 与文档均按此说明展示，避免不同模型损失项混加。

### 1.2 约束峰值与发生时刻

- `MaxDynamicPressurePa` / `MaxDynamicPressureTimeSec`、`MaxAccelerationG` / `MaxAccelerationTimeSec` 记录峰值与宇宙时刻（替换原来仅记录峰值）。
- 新增 `MaxAngleOfAttackDeg` / `MaxAngleOfAttackTimeSec`（`|LastAero.AngleOfAttackDeg|`）与 `MaxQAlphaPaDeg` / `MaxQAlphaTimeSec`（`q * AoA`，Pa·deg）。
- 快照 `FCosmVizAscent` 给出 `MaxQLimitPa=42000`、`MaxGLimit=4.0` 与 `bMaxQExceeded` / `bMaxGExceeded` 文本判定；AoA 与 qα 当前仅监控记录（不在本轮新增中止条件）。

### 1.3 飞行剖面与模式更新

- `FCosmAscentTask::AltitudeProfile` / `SpeedProfile`：每 1 s 模拟时间采样 `(elapsedSec, altitudeM)` 与 `(elapsedSec, speedMps)`，上限 2048 点。
- `FCosmAscentTask::ModeEvents`（`FCosmAscentModeChange { EpochSec, Mode, Reason }`，上限 32）：`liftoff`、`pitch program`、`apoapsis target reached`、`circularization burn` 以及 `FinishAscent` 的完成/失败/取消原因。
- 完成时写入 `bHasFinalOrbit`、`FinalPeriapsisAltM`、`FinalApoapsisAltM`、`FinalEccentricity`、`OrbitAltitudeErrorM = FinalPe - TargetAltitudeM`。
- 这些字段随 `FCosmAscentTask` 作为 `UPROPERTY` 自动进入飞控检查点；`CosmFlightCheckpoint.cpp` 的 `ValidProgram` 增加有限值与数组上限检查。

### 1.4 快照与可视化

- `CosmTelemetry.h` 新增 `ECosmVizPanel::Ascent`（`ASCENT PERFORMANCE` / 短名 `ASCENT`，尺寸 640×620）与 `FCosmVizAscent`；`FCosmVisualizationSnapshot::Ascent` 携带上述全部指标、剖面、模式事件，以及运行中由当前密切轨道用 `CosmKepler::SolveState` 外推 24 点的 `CurrentProjectionAlt`。
- `SCosmVisualizationWindows.cpp` 新增 `PaintAscent`：
  - 头部：阶段/模式/T+ 时间/目标高度；完成时显示最终 Pe×Ap、e、`target error`（按显示单位偏好格式化）；未完成显示状态说明。
  - `LOSS DECOMPOSITION`：四列数值（Ideal / Gravity / Drag / Steering）。
  - `CONSTRAINT PEAKS & TIME`：MAX Q（limit 42 kPa，OK/EXCEEDED）、MAX ACCEL（4 g）、MAX AoA、MAX q*alpha，均带 `@ T+xx.x s`。
  - `ASCENT PROFILE vs T+ s`：自绘剖面图——青色 FLOWN 高度曲线、黄色 CURRENT PROJECTION（弹道外推）、绿色目标高度参考线（Pad/Target baseline）、模式切换竖线与事件文字、Q/G 峰值标记。
  - `MODE UPDATES / PLANNING LOG`：最近 6 条模式/规划更新。
  - 底部说明当前 Pad baseline 为目标轨道参考线与理想推力预算，Current projection 为弹道外推而非完整 3-DOF 重新规划（已知边界）。
- 可视化窗口由六个增加为七个：F2 Hub、位置/折叠持久化、`VizZOrder` 与测试均按 `ECosmVizPanel::Count` 泛化；`CosmFoundry.Flight.VisualizationWindows` 的固定 `6/5` 断言改为 `Count / Count-1`。

## 2. 测试

- `CosmFoundry.Flight.AscentPlanner` 新增完成时断言：
  - `OrbitAltitudeErrorM == FinalPeriapsisAltM - TargetAltitudeM`，最终轨道与实时根数一致；
  - `IdealDeltaVMps > 5000`、`GravityLossMps > 500`、`DragLossMps >= 0`、`SteeringLossMps > 1` 且全部有限；Ideal 明显大于重力损失；
  - 四个约束峰值时间均落在 `[StartTimeSec, NowSec]` 内；
  - 剖面点数 ≥10 且高度/速度数组等长（上限 2048），末点高度 >50 km、速度 >1000 m/s；
  - `ModeEvents >= 4` 且按时间有序、首条为 `liftoff`；
  - `BuildSnapshot` 的 `Snap.Ascent` 与任务一致（completed、final orbit、profile 长度、mode 数量、IdealΔv、ModeLabel=`CIRCULARIZE`）。
- `CosmFoundry.Flight.VisualizationWindows` 验证七窗口全部可开/独立关闭/关闭全部。
- 实测日志：`CosmAscentPerf: ideal=5672 gravity=1049 drag=89 steering=352 maxQ=19.3@52.4s maxG=4.00@123.1s maxAoA=13.6@108.7s qAlpha=195827@61.3s profile=346 modeEvents=5 finalPe=145.0km err=-4970.1m`。

## 3. 验收证据

| 检查项 | 结果 | 日志 |
|---|---|---|
| 编辑器构建 | BUILD SUCCEEDED | `Saved\Logs\Build-CosmFoundryEditor-Development-20261223-115227.log` |
| `CosmFoundry.Flight.AscentPlanner` + `CosmFoundry.Flight.VisualizationWindows`（`-Game`） | **2/2 PASS** | `Saved\Logs\GameplayTests-20261223-115325.log` |

## 4. 边界与已知限制

- 当前 `Pad baseline` 为目标轨道参考线（不生成完整 3-DOF 发射弹道），`Current solution` 为当前密切轨道的开普勒弹道外推，不是带推力/气动的重新规划；若后续引入 3-DOF 预测器，可在同一 `FCosmVizAscent` 结构中替换该序列。
- `GravityLossMps`/`SteeringLossMps` 使用上一帧状态与当前指令推力；在轨道/高温/高倍速下为近似积分。`DragLossMps` 依赖 `LastAero.DragN`（manual 气动）。
- AoA/qα 仅记录与显示，不作为中止/节流约束；MaxQ/MaxG 仍由 S13 的油门限制器强制。
- 剖面采样 1 Hz / 上限 2048 点，坐标分别为相对起飞秒与米/米每秒；显示单位转换只影响 UI 文本。
