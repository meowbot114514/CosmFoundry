# S18 飞行数据契约与任务状态机（Phase 0）— 2026-12-23

依据 [Phase 0 设计](../Design/FLIGHT_DATA_CONTRACTS.md) 与目标规格 Phase 0 实施：统一飞行数据契约、参数/坐标系字典、任务状态机与状态版本关联，并把状态版本接入遥测导出与快照。

## 1. 变更文件

| 文件 | 内容 |
|---|---|
| `Source/CosmFoundry/Public/CosmFlightContracts.h` | 新增：`ECosmVectorsFrame`、`ECosmDataValidity`、`ECosmFlightTaskType/State`、`ECosmOrbitState`、`ECosmPlanStatus`、`FCosmTaskStateMachine`/`FCosmTaskTransition`、`FCosmFlightStateSnapshot`、`FCosmPlanningRequest`、`FCosmPlanCandidate`、`FCosmPredictionResult`、`FCosmExecutionReport`、`FCosmUncertaintySummary`、参数/坐标系/状态名、`ParameterDictionary()`、`ClassifyFreshness`、`Validate*Link` |
| `Source/CosmFoundry/Public/CosmFlightState.h` | `StateVersion` + `BumpStateVersion()`、`TaskMachine` 成员 |
| `Source/CosmFoundry/Private/CosmFlightControlSubsystem.h/.cpp` | `GetStateVersionFor` / `BumpStateVersion`；节点燃烧开始/结束递增状态版本 |
| `Source/CosmFoundry/Private/CosmAutoTransfer.cpp` | 自动转移启停/完成/换段递增状态版本；状态机记录 `Configuring→Planning→PlanReady→AwaitingConfirmation→Executing→…→Completed/Aborted` |
| `Source/CosmFoundry/Private/CosmAscentGuidance.cpp` | 上升开始/结束递增状态版本 |
| `Source/CosmFoundry/Public/CosmTelemetry.h`、`Private/CosmTelemetrySubsystem.cpp` | 样本 `StateVersion`；快照 `SourceStateVersion/ModelVersion/Validity/DataAgeSec`；CSV 追加 `state_version` 列；summary 增加 `contract_schema` 与 `model_version` |
| `Source/CosmFoundry/Private/SCosmTransferPlanner.cpp` | 局部/参数 `Accent` 改名 `PlanAccent`（修复新文件改变 unity 分组后与 `CosmVabScreen.cpp` 匿名命名空间 `Accent` 的 C4459 冲突） |
| `Source/CosmFoundry/Private/Tests/CosmFlightContractTests.cpp` | 新增 3 个编辑器自动化测试 |

## 2. 测试内容

- **`CosmFoundry.Contracts.StateMachine`**：初始 `Idle`；拒绝 `Idle→Executing` 且不改状态/历史并给出原因；完整正常链含暂停/恢复；每条转换记录 From/To/Epoch/StateVersion/PlanVersion/Trigger/Actor/ControllerStatus/Summary；终态可重新规划；`Planning→PlanningFailed（失败说明）→Planning→PlanReady→Rejected→Idle`；`Executing→ConstraintViolation`（记录超限说明，不得直接回 Executing）`→Aborting→Aborted`；历史上限 128；`Reset()` 清零。
- **`CosmFoundry.Contracts.Links`**：请求/计划/预测/执行报告版本关联通过；状态版本过期、任务类型不符、PlanVersion=0、PlanId 为空、Draft、预测旧 PlanVersion/错状态版本/未定义参考系/缺模型版本、执行报告错 PlanVersion/缺 TaskId 全部被拒；预测 `AgeSec/IsStale`；不确定性发布门槛（样本数 <2、缺置信度、缺模型假设均不可发布）；新鲜度分类与 `DataAgeSec`。
- **`CosmFoundry.Contracts.Dictionary`**：≥18 项参数均有 Id/名称/单位/时间基准/有效性规则/来源，Id 唯一；空间量参考系非 `Undefined`（含 `position_m`=BodyInertial、`velocity_mps`=BodyInertial、`delta_v_mps`=ManeuverLocal、`relative_position_lvlh_m`=LVLH）；标量 `mass_kg` frame 为 `Undefined`；未知 Id 返回空；Frame/Validity/TaskState/TaskType 名称稳定。

## 3. 验收证据

| 检查项 | 结果 | 日志 |
|---|---|---|
| 编辑器构建 | BUILD SUCCEEDED | `Saved\Logs\Build-CosmFoundryEditor-Development-20261223-113006.log` |
| 契约测试 `-TestFilter CosmFoundry.Contracts` | **3/3 PASS** | `Saved\Logs\Tests-20261223-113036.log` |
| 编辑器全量测试 | **179/179 PASS** | `Saved\Logs\Tests-20261223-113131.log` |

## 4. 说明与限制

- 不改变既有运行行为；状态机当前在自动转移（启停/完成/换段）、节点燃烧与上升上接入，着陆/交会/脚本的旧任务结构后续阶段逐步迁移。
- 遥测 CSV 的新列在末尾，旧列顺序保持不变；`Tools/FlightMonitor` 读取 `live-*.json`，本次未改其字段。
- 纯状态机历史/契约对象暂不进入存档；如需跨读档保留将在后续阶段设计可选字段及旧档兼容。
