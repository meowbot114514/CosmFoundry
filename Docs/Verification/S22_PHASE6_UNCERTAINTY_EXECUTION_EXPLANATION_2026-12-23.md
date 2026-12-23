# S22 不确定性、执行偏差与任务解释（Phase 6）— 2026-12-23

依据目标规格 §4.7、§6.7/§6.8、§9、§10.3 与 Phase 6 完成标准，补齐：Monte Carlo 轨迹离散预测及统计说明、计划-实际执行报告（偏差/事件/版本关联）、任务决策解释（WHY/PLAN/CONSTRAINTS/NEXT/ABORT IF）、事件与资源快照关联。

## 1. 设计

### 1.1 Monte Carlo 不确定性（`Public/CosmDispersion.h`）

- 纯函数 `CosmDispersion::Build(Elements, ParentGM, NowSec, Options)`：在当前 SOI 天体的二体 Kepler 模型上做高斯初始状态扰动（默认 1σ：位置 50 m、速度 0.5 m/s / 轴），`SampleCount` 默认 32（钳制 4–256）、`TimeSamples` 12（2–64）、默认种子 12345、置信度 0.95，`HorizonSec` 必填（>0）。确定性：同种子+同输入结果完全一致。
- 每个时间点输出 `FCosmDispersion::FPoint`：名义位置/速度、样本均值位置、RMS 位置/速度离散（σ）、置信水平分位包络半径（`|sample - nominal|` 的 95% 分位）。结果携带 `SampleCount/ConfidenceLevel/Seed/Method/ModelAssumption`；`ToSummary()` 返回 `FCosmUncertaintySummary`，有效结果通过 `IsPublishable()` 门槛。
- 不模拟推力/阻力/第三体，模型假设在 `ModelAssumption` 中明确写出；零扰动时包络收敛为 0（不制造虚假不确定性）。
- 快照接入：`FCosmVisualizationSnapshot::Uncertainty`（`FCosmVizUncertainty`）在 `BuildSnapshot` 中对束缚轨道构建（horizon = min(周期, 3600 s)，至少 60 s），保存 `EnvelopeRadiusM` 与 `PositionSigmaMByTime`（X=相对现在秒，Y=米）。
- UI（`ORBIT & TRAJECTORY`）：头部新增 `UNCERTAINTY Monte Carlo N=32 95% seed 12345 | sigma pos ... vel ... @ horizon ... | envelope ...` 文本；右列新增 `UNCERTAINTY ENVELOPE [m] (95% sample, Kepler MC)` sparkline（地面轨迹高度从 130 压到 78 px 以腾出空间）。

### 1.2 计划-实际执行报告（`FCosmExecutionReport`）

- `FCosmVesselFlightState` 新增运行态 `ExecutionReport`（`bHasExecutionReport`，非 UPROPERTY，不改变存档格式）。
- **独立节点燃烧**（`BeginNodeBurn` / `AdvanceBurn` / `CancelNodeBurn`）：
  - 武装：`TaskId="node-burn"`、`PlanVersion=max(1, TaskMachine.PlanVersion)`、`ExecutionState=Executing`、`CommandedControl="node dV .. (P/N/R)"`、偏差 `delta_v_mps { Planned=Δv, Actual=0 }`、事件 `ARMED`。
  - 完成/失败：`delta_v_mps.Actual=Progress`，`ExecutionState=Completed|Failed`，`ConstraintStatus=within tolerance|propellant depleted...`，事件 `COMPLETE|FAILED` 带 `delivered/planned/error/elapsed`；`ActualStateVersion` 取 `ResetBurn` 递增后的 `StateVersion`。
  - 取消：`ExecutionState=Aborted`、事件 `ABORTED`、`ActualStateVersion=StateVersion`。
- **自动转移**（`StartAutoTransferTo` / `DisableAutoTransfer` / `AdvanceAutoLeg` 完成分支）：
  - 启动：`TaskId="auto-transfer[<CandidateKey>]"`（扫描启动为 `auto-transfer[scan]`）或 `auto-transfer[circularize-first]`，`CommandedControl="route legs=N capture=<mode>"`，`ConstraintStatus` 记录候选余量，事件 `START`。
  - 自动转移内的节点燃烧不再覆盖主报告（`BeginNodeBurn` 检测 `bAutoTransferActive && TaskId` 前缀）：更新 `CurrentStep/CommandedControl`，追加 `NODE` 事件；单次燃烧完成后追加/更新 `burn_delta_v_mps` 偏差与 `BURN` 事件，主状态保持 `Executing`。
  - 换段：`CurrentStep=ActiveRouteStep`，事件 `NEXT LEG`。
  - 完成：取目标体实际最终轨道，若有选中候选的计划到达值则记录偏差 `arrival_pe_alt_m`、`arrival_ap_alt_m`、`arrival_ecc`（Planned/Actual/Epoch），事件 `COMPLETE` 带实际 `Pe/Ap/e`；`ExecutionState=Completed`，`ActualStateVersion` 为完成后的状态版本。
  - 中止/停止：事件 `ABORTED`，`ExecutionState=Aborted`，`ConstraintStatus="cancelled or stopped"`。
- 快照：`FCosmVisualizationSnapshot::{bHasExecution, Execution}` 直接携带当前报告；`FCosmTelemetrySample` 已有 `StateVersion`，计划/执行/实际状态可通过版本号追溯。

### 1.3 任务决策解释（`FCosmVizNav::Explanation`）

`BuildSnapshot` 结合当前状态生成最多 6 行说明，UI 在 `FLIGHT & NAVIGATION` 面板底部绘制（`EXPLANATION` 区域，青色首行）：

- 末尾执行报告摘要：`EXECUTION: <TaskId> plan vN <State> step K | <首条偏差> planned/actual/unit`。
- 自动转移：`WHY`（目标/捕获模式/选中候选或自动扫描）、`PLAN`（计划/状态版本、leg、捕获模式）、`CONSTRAINTS`（候选余量）、`NEXT`（阶段+下一事件）、`ABORT IF`（中止/失败条件）。
- 节点燃烧：为何执行、油门羽化/进度约束、下一步（对齐/等待点火/切停）、中止条件。
- 上升：为何执行（目标高度/状态版本）、约束与损失摘要（MaxQ/MaxG 峰值 + 理想/重力/阻力/转向损失）、下一步、中止条件。
- 任务脚本：脚本/步骤、下一步等待与恢复倒计时、中止条件。
- 空闲：说明当前手动飞行与如何进入规划器/启动转移，以及状态版本变化导致计划过期需重算。

### 1.4 事件与资源变化关联

- `FCosmTelemetryEvent` 新增 `MassKg`、`FuelKg`；`AddEvent(..., MassKg, FuelKg)` 在 `UpdateVessel` 的 `Emit` 中写入当前样本质量/推进剂；`-events.csv` 头部追加 `mass_kg,fuel_kg`（旧 7 列位置不变）。
- 现有遥测事件（分级/点火/关机/SOI/Ap/Pe/制导切换/节点/对接/接触/自动转移启停）因此都可直接关联触发时刻的质量与燃料余量。

## 2. 测试

- 新增编辑器测试 `CosmFoundry.Viz.Dispersion`：有效预测（32 样本/9 时间点/95%/种子/方法/模型假设）、名义位置匹配、统计有限非负、离散与包络随时间增长、预测可信发布、同种子一致、不同种子变化、零扰动收敛、样本数钳制到 4、零 horizon/零 GM 无效且不可发布。
- `CosmFoundry.Flight.VisualizationWindows`：新增断言快照不确定性字段完整且通过发布门槛；`Nav.Explanation` 非空且首条含 `WHY`（任务脚本运行中）；事件 CSV 含 `mass_kg`/`fuel_kg` 列。
- `CosmFoundry.Flight.TransferPlannerWindow`：启动后执行报告 `TaskId=auto-transfer[...]`、状态 `Executing`、事件 `START`+`NODE`、快照携带执行报告、解释含 `auto transfer`/`EXECUTION`/`ABORT IF`；中止后报告 `Aborted`、`ActualStateVersion == StateVersion`、事件 `ABORTED`。
- `CosmFoundry.Flight.TransferCaptureProfiles`：椭圆仅捕获到达完成后执行报告 `Completed`、含 `arrival_pe_alt_m` 偏差（计划与实际有限）和 `COMPLETE arrived at ...` 事件、`ActualStateVersion == StateVersion`。
- `CosmFoundry.Flight.AscentPlanner`：快照 `Nav.Explanation` 含 ASCENT 解释与损失摘要。

## 3. 验收证据

| 检查项 | 结果 | 日志 |
|---|---|---|
| 编辑器构建 | BUILD SUCCEEDED | `Saved\Logs\Build-CosmFoundryEditor-Development-20261223-120516.log` |
| `CosmFoundry.Viz.Dispersion`（编辑器） | **1/1 PASS** | `Saved\Logs\Tests-20261223-120209.log` |
| `TransferPlannerWindow` / `VisualizationWindows` / `TransferCaptureProfiles` / `AscentPlanner` 专项 | **全部 PASS** | `GameplayTests-20261223-120435.log`、`GameplayTests-20261223-120343.log`、`GameplayTests-20261223-120526.log` |

最终全量回归（编辑器、`Baseline+Flight`、RenderedGame、ManualScale、smoke）在收尾阶段统一执行并记录于最终验收文档。

## 4. 边界与已知限制

- Monte Carlo 为二体 Kepler + 初始状态高斯扰动，不含推力/阻力/第三体/导航更新；它用于展示离散趋势和包络量级，不是任务成功率或认证级统计。快照每帧重建约 32×12 次 Kepler 求解（无缓存），实测快照耗时仍在既有 S14 预算量级；若后续提高样本数需增加异步/缓存。
- 自动转移的计划到达偏差仅在“选中候选启动”（含计划到达 Pe/Ap/e）时生成；`[7]` 无候选扫描启动或自由扫描只有 `COMPLETE` 实际轨道事件。
- 执行报告为运行态，不写入存档；已落盘的遥测样本/事件 CSV 仍可用于离线重建（尚无内置回放 UI）。
- 节点燃烧报告在一次自动转移内以最新一次燃烧覆盖 `burn_delta_v_mps`，多段转移的各腿偏差需结合 `EventLog` 中的 `BURN` 行与遥测 CSV 查看。
