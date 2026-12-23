# S19 规划器版本绑定、过期计划与失败保留（Phase 2：规划与授权）— 2026-12-23

依据 [Phase 0 数据契约](../Design/FLIGHT_DATA_CONTRACTS.md) 与目标规格 §5.1、§8、§10.1/§10.2 收尾规划器“计划生成与执行授权分离、修改目标/状态后旧计划过期、求解失败保留最近有效结果”。

## 1. 设计

- **候选绑定**：`FCosmTransferCandidate` 新增 `PlanId`（= Key）、`PlanVersion`（每次成功求解递增）、`SourceStateVersion`（生成时的 `FCosmVesselFlightState::StateVersion`）、`bStale`。`GenerateTransferCandidates(..., SourceStateVersion, PlanVersion)` 参数新增，纯函数仍无副作用。
- **状态版本**：`FCosmVesselFlightState::StateVersion` 从 1 起（0 仅表示未绑定）；自动转移启停/完成/换段、节点燃烧开始/结束、上升开始/结束、以及 `UCosmFlightControlSubsystem::BumpStateVersion` 都会递增。
- **过期判定** `CosmTransferCandidates::IsStale(Candidate, CurrentStateVersion)`：`bStale`（上次求解失败/被标记）或 `SourceStateVersion != CurrentStateVersion` 即过期；`0` 版本不参与比较以兼容旧夹具。
- **控制器行为**（`ACosmPlayerController`）：
  - `RefreshTransferCandidates()` 传递 `GetStateVersionFor(Vessel)` 与递增的 `TransferPlannerPlanVersion`；成功后写入新候选列表并清除过期；记录 `TransferPlannerPlanVersion`。
  - **失败保留**：求解失败时若已有旧候选，不再清空列表，而是保留旧候选并将全部 `bStale = true`、错误文本更新、修订号递增；仅从未有候选时才清空选中/悬停。`HasStaleTransferCandidates()` 按当前状态版本实时判断。
  - `UpdateTransferCandidateValidity()` 在 `TickTransferPlanner` 开头、`StartSelectedTransferCandidate`、`WarpToSelectedTransferWindow` 中把旧状态版本的候选标记为过期（修订号变化触发 UI 重绘）。
  - `StartSelectedTransferCandidate()`：若存在过期候选自动重新求解（并保留选中映射）；重算后仍过期则拒绝并提示 `candidate is stale - press REPLAN`；`WarpToSelectedTransferWindow()` 同样拒绝过期候选；`SyncTransferPlannerSelection()` 不把过期候选同步为地图/HUD 的活动计划。
- **规划窗口（`SCosmTransferPlanner.cpp`）**：
  - 顶部计时行显示 `plan vN`，过期时追加 `STALE - REPLAN`。
  - 候选行过期时显示 `STALE` 状态与灰红底色（文字+颜色双重表达），标签列追加 `STALE`。
  - 详情区首条警告：`! STALE PLAN: source state changed or the last solve failed - press REPLAN before starting.`
  - 过期候选禁用 `START TRANSFER [7]` 与 `WARP TO WINDOW`。

## 2. 测试更新（`CosmTransferPlannerTests.cpp`）

- **`CosmFoundry.Flight.TransferCandidates`**：新增断言：每个候选 `PlanId == Key`、`PlanVersion >= 1`、不陈旧；显式版本生成（state=77, plan=9）全部绑定正确；`IsStale` 在同版本为 false、状态版本变化为 true、显式 `bStale` 保持 true。
- **`CosmFoundry.Flight.TransferPlannerWindow`**：新增断言：打开后选中候选绑定当前 `StateVersion`（非 0）、`PlanId == Key`、`PlanVersion == GetTransferPlannerPlanVersion()`；启动自动转移后状态版本递增、原有候选变为陈旧；中止后旧计划仍为过期；`ReplanTransfer()` 清除过期、绑定新状态版本、`PlanVersion` 前进且 `bStale=false`。既有启动/捕获变体/`[7]`/窗口跃迁流程在“过期自动重算”路径下继续通过。

## 3. 验收证据

| 检查项 | 结果 | 日志 |
|---|---|---|
| 编辑器构建 | BUILD SUCCEEDED | `Saved\Logs\Build-CosmFoundryEditor-Development-20261223-113917.log` |
| 规划器玩法测试（TransferCandidates / TransferCaptureProfiles / TransferPlannerWindow） | **3/3 PASS** | `Saved\Logs\GameplayTests-20261223-114004.log` |

说明：本轮先记录规划器专项验证；全量 `Baseline+Flight` 与渲染测试在后续阶段统一复跑并记录在最终验收文档。

## 4. 边界与已知限制

- 求解失败时窗口仍会每 0.75 s 重试（REPLAN 或下一次自动刷新），成功即恢复；失败期间保留可用于查看的旧方案，但禁止启动/跃迁。
- “取消非执行态”的任务状态机转换在 `DisableAutoTransfer` 中回到 `Idle`；自动转移内部的换段不改变 `TaskMachine` 状态，仍为 `Executing`。
- 候选的删除/手动编辑尚未作为独立 UI 操作提供；当前通过修改搜索/目标参数、REPLAN 与节点面板编辑来调整方案。
