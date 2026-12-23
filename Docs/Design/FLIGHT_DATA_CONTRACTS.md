# 飞行数据契约与任务状态机（Phase 0）

> 日期：2026-12-23
> 状态：**已实施**（S18）
> 对应目标规格：[航天自动规划与飞行可视化系统开发目标](AUTONOMOUS_FLIGHT_PLANNING_AND_VISUALIZATION_GOALS.md) Phase 0、§4、§8、§9、§10.4
> 代码入口：`Source/CosmFoundry/Public/CosmFlightContracts.h`、`Source/CosmFoundry/Public/CosmFlightState.h`、`Source/CosmFoundry/Public/CosmTelemetry.h`、`Source/CosmFoundry/Private/CosmTelemetrySubsystem.cpp`、`Source/CosmFoundry/Private/CosmAutoTransfer.cpp`、`Source/CosmFoundry/Private/CosmFlightControlSubsystem.cpp`

## 1. 目标与非目标

**目标**

- 为规划器、预测器、执行器和可视化提供一组统一的纯数据类型：`FCosmFlightStateSnapshot`、`FCosmPlanningRequest`、`FCosmPlanCandidate`、`FCosmPredictionResult`、`FCosmExecutionReport`。
- 为所有对外可见/参与规划的字段建立参数来源：名称、单位、参考系、时间基准、有效性和数据源（`CosmFlightContracts::ParameterDictionary()`）。
- 建立存在于代码而非仅 UI 的统一任务状态机 `FCosmTaskStateMachine`（`Idle → Configuring → Planning → PlanReady → AwaitingConfirmation → Executing → … → Completed`），并记录每次转换的触发原因、时间、状态/计划版本、控制器状态、飞行状态摘要与失败说明。
- 将“状态版本 / 计划版本”关联落到现有飞行状态与常开遥测中：`FCosmVesselFlightState::StateVersion` 随规划/执行状态变化递增，遥测样本与快照携带版本，计划的 `SourceStateVersion` 必须等于请求的 `StartStateVersion`。
- 对不确定性摘要设发布门槛：没有样本数、置信水平、方法和模型假设时不得展示“3σ / 成功率”等统计（`FCosmUncertaintySummary::IsPublishable()`）。

**非目标**

- 不改动现有规划算法、飞行物理或 UI 布局的行为（除状态版本与遥测列追加外，运行行为保持一致）。
- 不试图在本阶段把全部现有 guidance/auto transfer 字段迁入新结构；现有结构通过版本字段与契约对象逐步对接，具体映射在后续阶段补齐。
- 不提供存档格式变更：`StateVersion`、`TaskMachine` 为飞行期间状态，旧档读取后从 0/Idle 开始。

## 2. 单位、时间与参考系规范

| 量 | 规范 |
|---|---|
| 长度 / 位置 | 米（m）；宇宙惯性系 `UniverseInertial` 为恒星系统质心双精度米；体相对惯性系 `BodyInertial` 为父体中心、轴与宇宙惯性系平行的米 |
| 速度 | m/s，参考系同上 |
| 加速度 | m/s² |
| 质量 / 推进剂 | kg |
| 推力 | N |
| 角度 | 弧度（除非字段带 `Deg` 后缀）；倾角等外部参数可为 `deg`，字典注明 |
| 时间 | `EpochSec` 为宇宙秒（`UCosmTimeSubsystem`）；`GeneratedAtSec`/`CreatedAtSec`/`CreatedEpochSec` 同为宇宙秒；日志/`UtcStamp` 才使用 UTC 墙钟 |
| 姿态 | `FQuat`，机体到参考系的单位四元数 |
| 角速度 | rad/s，机体系 |
| 坐标系 ID | `ECosmVectorsFrame`：`UniverseInertial`、`BodyInertial`、`BodyFixed`、`Lvlh`（X 沿迹 / Y 径向 / Z 法向）、`VesselBody`、`ManeuverLocal`（X 顺行 / Y 轨道法向 / Z 径向外） |
| 有效性 | `ECosmDataValidity`：`Valid`、`Stale`、`Estimated`、`Missing`、`Invalid`，由 `ClassifyFreshness` 按新鲜度与来源判定 |

任何空间向量字段都必须能说明自己的参考系；`Undefined` 只允许标量/抽象量（质量、推力、能量等）。轨道根数必须结合中心天体、历元与参考平面解读，不得跨天体直接比较。`FCosmLlh`/轨道根数等现有数据不在此阶段改写，统一通过上述规范解释。

### 2.1 参数字典（`CosmFlightContracts::ParameterDictionary()`）

| ID | 单位 | 参考系 | 时间基准 | 有效性规则 | 来源 |
|---|---|---|---|---|---|
| `epoch_sec` | s | 标量 | 宇宙秒 | 模拟推进期间有效 | `UCosmTimeSubsystem` |
| `state_version` | counter | 标量 | 每船单调 | > 0 且等于 `plan.SourceStateVersion` | `FCosmVesselFlightState` |
| `position_m` | m | `BodyInertial` | 采样历元 | 有限且参考系明确 | `AVessel::GetBodyRelativeState` |
| `velocity_mps` | m/s | `BodyInertial` | 采样历元 | 有限且参考系明确 | `AVessel::GetBodyRelativeState` |
| `acceleration_mps2` | m/s² | `BodyInertial` | 瞬时 | 有限 | AVessel telemetry |
| `attitude_quaternion` | unit quaternion | `VesselBody` | 瞬时 | 归一化 | `AVessel::GetActorQuat` |
| `angular_velocity_rad_s` | rad/s | `VesselBody` | 瞬时 | 有限 | `AVessel::GetAngularVelocityLocalRad` |
| `mass_kg` | kg | 标量 | 瞬时 | > 0 | `AVessel::GetWetMassKg` |
| `propellant_mass_kg` | kg | 标量 | 瞬时 | ≥ 0 且 ≤ 总质量 | `AVessel::GetFuelKg` |
| `thrust_n` | N | 标量 | 瞬时实际推力 | ≥ 0 | `AVessel::GetLastAppliedThrustN` |
| `orbit_a_m` / `orbit_e` / `orbit_i_deg` | m / ratio / deg | 标量（依赖中心天体/平面） | 历元密切根数 | 中心天体、历元、参考平面明确 | `CosmKepler::StateToElements` |
| `altitude_m` | m | 标量（相对天体参考面） | 历元 | ≥ −半径 | AVessel telemetry |
| `dynamic_pressure_pa` | Pa | 标量 | 瞬时 | 大气内且 manual | `AVessel::LastAero` |
| `heat_flux_wm2` | W/m² | 标量 | 瞬时 | ≥ 0 | `AVessel::HeatFluxWm2` |
| `delta_v_mps` | m/s | `ManeuverLocal` | 点火历元 | 可执行且在预算内 | planner candidate |
| `ignition_epoch_sec` | s | 标量 | 宇宙秒 | > 0 且有限 | planner candidate |
| `burn_time_sec` | s | 标量 | 持续时间 | > 0 | `GetNodeBurnTiming` |
| `relative_position_lvlh_m` | m | `Lvlh` | 历元 | 存在目标船 | telemetry snapshot |
| `relative_velocity_lvlh_mps` | m/s | `Lvlh` | 历元 | 存在目标船 | telemetry snapshot |

`CosmFoundry.Contracts.Dictionary` 断言：字典不少于 18 项；每项 Id/名称/单位/时间基准/有效性规则/来源非空且 Id 唯一；所有空间向量条目的 Frame 不得为 `Undefined`；未知 Id 返回 `nullptr`。

## 3. 数据接口

全部定义于 `CosmFlightContracts.h`，为纯值类型（无 UObject 反射/序列化依赖），可被规划器、遥测、测试直接引用。

| 对象 | 关键字段 | 约束 |
|---|---|---|
| `FCosmFlightStateSnapshot` | `EpochSec`、`VehicleId`、`StateVersion`、`ReferenceFrame`、`PositionM`、`VelocityMps`、`Attitude`、`AngularVelocityRadSec`、`MassKg`、`PropellantMassKg`、`ThrustN`、`OrbitState`、`Validity`、`ModelVersion` | 空间量由 `ReferenceFrame` 统一解释（默认 `BodyInertial`）；`ModelVersion` 默认 `cosmfoundry.flight.v1` |
| `FCosmPlanningRequest` | `RequestId`、`TaskType`、`StartStateVersion`、`CreatedEpochSec`、`TargetDefinition`、`Constraints`、`ObjectiveWeights`、时间窗、`ResourceLimits` | `ResourceLimits` 明确最大 Δv、保留比例、最大时长 |
| `FCosmPlanCandidate` | `PlanId`、`PlanVersion`、`SourceStateVersion`、`TaskType`、`CreatedAtSec`、`ManeuverSequence`、`ResourceEstimate`、`ConstraintReport`、`ObjectiveMetrics`、`Uncertainty`、`Status` | 每个机动 `FCosmPlanManeuver` 带 `Frame`（默认 `ManeuverLocal`）、点火历元、Δv、预估燃烧时长；候选状态含 `PreviewOnly`/`Stale`/`Executing` 等 |
| `FCosmPredictionResult` | `PredictionId`、`SourceStateVersion`、`PlanVersion`、`ModelVersion`、`GeneratedAtSec`、`HorizonSec`、`Frame`、`NominalTrajectory`、`Uncertainty`、`EventPredictions`、`ConstraintExtrema`、`Validity` | 轨迹 `Frame` 不得为 `Undefined`；`AgeSec`/`IsStale` 提供过期判断 |
| `FCosmExecutionReport` | `TaskId`、`PlanVersion`、`ExecutionState`、`CurrentStep`、`ActualStateVersion`、`CommandedControl`、`ConstraintStatus`、`Deviations`、`EventLog`、`UpdatedEpochSec` | 偏差 `FCosmExecutionDeviation` 按（Planned, Actual）记录；事件带告警标记 |

**关联校验（`CosmFlightContracts::Validate*Link`）**

- `ValidatePlanLink(request, plan)`：`PlanId` 非空、`PlanVersion > 0`、`Status != Draft`、`SourceStateVersion == Request.StartStateVersion`（且非 0）、`TaskType` 一致。
- `ValidatePredictionLink(plan, prediction)`：`PredictionId`、`ModelVersion` 非空；`SourceStateVersion` 与 `PlanVersion` 与计划一致；`Frame != Undefined`。
- `ValidateExecutionLink(plan, execution)`：`TaskId` 非空；`PlanVersion` 与计划一致。

**不确定性发布门槛（`FCosmUncertaintySummary::IsPublishable`）**

必须同时满足：`bEnabled`、`SampleCount >= 2`、`ConfidenceLevel ∈ (0, 1]`、`Method` 非空、`ModelAssumption` 非空。缺任一项时 UI/导出只能显示“未启用/样本不足”，不得输出 3σ 或成功率。

**新鲜度分类（`ClassifyFreshness`）**

`!bHasData → Missing`；年龄非有限或 < 0 → `Invalid`；年龄 > `StaleAfterSec` → `Stale`；否则 `Estimated`（估计值）或 `Valid`（实测）。`DataAgeSec(now, sample)` 对负年龄返回 −1。

## 4. 任务状态机（`FCosmTaskStateMachine`）

状态集合：`Idle`、`Configuring`、`Planning`、`PlanningFailed`、`PlanReady`、`Rejected`、`AwaitingConfirmation`、`Executing`、`Paused`、`Aborting`、`Aborted`、`ConstraintViolation`、`Failed`、`Completed`。

合法转换（`CanTaskStateTransition`）：

- `Idle → Configuring`
- `Configuring → Planning | Idle`
- `Planning → PlanningFailed | PlanReady | Rejected | Idle`
- `PlanningFailed → Configuring | Planning | Idle`
- `PlanReady → AwaitingConfirmation | Rejected | Configuring | Planning`
- `Rejected → Configuring | Idle`
- `AwaitingConfirmation → Executing | Rejected | Configuring | Idle`
- `Executing → Paused | Aborting | ConstraintViolation | Failed | Completed`
- `Paused → Executing | Aborting | Failed`
- `Aborting → Aborted`
- `ConstraintViolation → Aborting | Failed | Configuring | Idle`（不得直接恢复 `Executing`）
- 终态 `Aborted/Failed/Completed → Configuring | Idle`（可重新规划）；同状态转换被拒绝。

每次成功转换向 `History`（上限 128 条）追加 `FCosmTaskTransition { From, To, EpochSec, StateVersion, PlanVersion, Trigger, Actor, FlightStateSummary, ControllerStatus, FailureNote }`。非法转换不改变状态/历史，并返回可读错误（`Illegal task transition X -> Y`）。

**现有代码接入**

- `FCosmVesselFlightState` 新增 `uint64 StateVersion`（带 `BumpStateVersion()`）与 `FCosmTaskStateMachine TaskMachine`；`UCosmFlightControlSubsystem::BumpStateVersion(Vessel)` / `GetStateVersionFor(Vessel)` 提供访问。
- 自动转移（`CosmAutoTransfer.cpp`）：
  - `StartAutoTransferTo` 在完成全部校验（目标、停车轨道、路线、候选可执行性/预算/时效）后，重置状态机并按 `Configuring → Planning（selected planner candidate / route scan 或 eccentricity circularization）→ PlanReady → AwaitingConfirmation → Executing` 记录启动过程，`PlanVersion = 1`。
  - 任务完成时进入 `Completed`；正常/失败停止（`DisableAutoTransfer`）从执行态走 `Aborting → Aborted`，未进入执行态的取消回到 `Idle`；每次启停/完成/换段都递增 `StateVersion`。
- 节点燃烧：`BeginNodeBurn` 与 `ResetBurn` 递增 `StateVersion`。
- 上升：`StartAscent` 与 `FinishAscent` 递增 `StateVersion`。

**遥测与快照接入**

- `FCosmTelemetrySample::StateVersion` 写入 `SamplesVesselCore`，`-samples.csv` 尾部追加 `state_version` 列（旧列位置不变）；`-summary.json` 增加 `"contract_schema": 1` 与 `"model_version": "cosmfoundry.flight.v1"`。
- `FCosmVisualizationSnapshot` 增加 `SourceStateVersion`、`ModelVersion`、`Validity`、`DataAgeSec`，由 `BuildSnapshot` 填充（有效为 `Valid`，子对象/轨道不可用为 `Invalid`，无船为 `Missing`）。

## 5. 边界条件与兼容性

- **运行行为**：不改变既有规划/执行/渲染结果；仅新增版本字段、状态机记录与遥测列。
- **旧存档**：`StateVersion` 与 `TaskMachine` 为非 `UPROPERTY` 运行态字段，不进入 `FCosmFlightCheckpoint`；读档后为 0/Idle。旧遥测 CSV 读取器按列名解析；新列追加在末尾，按索引读取前 28 列的工具仍兼容（`Tools/FlightMonitor` 只读 `live-*.json`，不受影响）。
- **Unity build**：新增 `CosmFlightContracts.h` 不定义匿名命名空间全局变量；顺带修复 `SCosmTransferPlanner.cpp` 中 `Accent` 与 `CosmVabScreen.cpp` 匿名命名空间 `Accent` 的 unity 编译冲突（改名 `PlanAccent`）。
- **回滚**：本阶段改动独立；如回退只需撤销本节涉及文件，不影响 S13–S17 已验收功能。

## 6. 验证方式

- 自动化：`CosmFoundry.Contracts.StateMachine`、`CosmFoundry.Contracts.Links`、`CosmFoundry.Contracts.Dictionary`（见 `Source/CosmFoundry/Private/Tests/CosmFlightContractTests.cpp`）。
- 记录见 [S18 验证记录](../Verification/S18_FLIGHT_CONTRACTS_2026-12-23.md)。
