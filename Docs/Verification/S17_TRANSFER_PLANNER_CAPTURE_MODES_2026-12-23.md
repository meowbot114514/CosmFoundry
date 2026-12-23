# S17 自动转移规划器完善：可执行捕获模式与搜索选项 — 2026-12-23

在 S12 规划器基础上继续完善（用户：“现在开始继续完善规划器”）：把此前只能预览的捕获变体接入自动转移执行器，并在 PLAN 页开放 TOF 因子、预算保留与目标高度编辑。

## 1. 可执行捕获模式

- `CosmTransferCandidates.h` 新增 `ECosmTransferCaptureMode`：`EllipseCircularize`（0，默认）、`DirectCircular`（1）、`EllipseOnly`（2）；`FCosmTransferCandidate` 增加 `CaptureMode` 字段，`CosmTransferCandidates.cpp` 的三个候选构造器（标准、直接圆化、仅椭圆）全部 `bExecutable = true` 并写入类型；直接圆化加入 `DIRECT` 标签（`ELLIPTICAL` 已有）。
- `CosmFlightState.h` 的 `FCosmVesselFlightState` 增加 `AutoSelectedCaptureMode`（uint8，默认 0）；`StartAutoTransferTo` 在采用规划器候选时写入 `Candidate->CaptureMode`，`Abort` / 完成时清零。
- `CosmAutoTransfer.cpp`：
  - 新增 `CurrentCaptureMode()`：仅当采用规划器候选且当前为最后一段路线时返回所选捕获模式，中间航段固定标准模式。
  - `CreateLunarCaptureNode()` 按模式生成捕获节点：
    - `EllipseCircularize`：与原先一致，椭圆捕获 + 后续圆化（父体返回保持原先的直接圆化行为）。
    - `DirectCircular`：`CaptureApR = RPe`（目标为停车半径本身的圆轨道），单次近拱点制动直接圆化；有限燃烧模型仍按目标 Ap 迭代修正推力 Δv，阶段 3 保留“若残余偏心率仍大则补圆化”的兜底。
    - `EllipseOnly`：仍使用椭圆捕获节点（与标准相同的捕获 Δv），阶段 3 跳过 `StartAutoCircularize`，保留捕获椭圆并直接进入 `AdvanceAutoLeg()`（末段即完成转移）。
  - 阶段 3 的圆化分支按 `ArrivalMode` 决定是否圆化；日志区分 `capture circular / ellipse-only / ellipse`，捕获节点文本带 `(direct circular)` / `(ellipse only)` / `(ellipse + circularize)`。
- 推荐与排序：可行+可执行且最终为圆轨道（`EllipseCircularize` / `DirectCircular`）的候选排在 `EllipseOnly` 之前；`bRecommended` 优先选择圆轨道到达候选，仅当没有可负担的圆轨道候选时才推荐仅椭圆到达；`CHEAPEST`/`FASTEST` 标签仍按真实 Δv/时长计算（仅椭圆候选可同时是 CHEAPEST）。
- 新候选自动继承总 Δv：直接圆化与“椭圆捕获+圆化”总 Δv 相同（少一次点火）；仅椭圆 = 出发 + 椭圆捕获（不含圆化）。

## 2. 规划器 UI 新选项（PLAN 页）

- 新增第三行选项（`OptionRow3Y = 150`）：
  - `TOF MIN`：0.25–1.50，步长 0.05
  - `TOF MAX`：0.40–3.00，步长 0.05（`SetTransferSearchOptions` 保证 Max ≥ Min + 0.10）
  - `RESERVE`：0–20%，步长 1%（对应 `BudgetReserveFraction`，预算条显示 `x(1-reserve)`）
  - `TGT ALT`：`AUTO`（0，使用目标默认停车轨道）或 50–2000 km，步长 50 km（写入 `TargetAltitudeM`）
- `SetTransferSearchOptions` 新增 `TargetAltitudeM` 钳制 `[0, 5,000,000]` m；`TargetParkingRadiusM` 已按表面+大气安全下限与 SOI*0.9 上限钳制。
- 布局调整：可见候选行 10 → 8（`RowsTop 194, RowsHeight 192`），表头 175，详情区 `DetailsTop 391`（高度 187，仍有充足空间显示时间线/说明）。
- 文案：PLAN 页提示改为 `DIRECT CIRCULAR = 1 BURN | ELLIPSE ONLY SKIPS CIRCULARIZE`；详情区按捕获模式显示对应执行器流程；TRACK 页候选说明同步；候选行标签新增 `DIRECT` / `ELLIPSE`。

## 3. 测试更新

- `CosmFoundry.Flight.TransferCandidates`：捕获变体断言改为“可执行 + 类型化捕获模式”（`DirectCircular` / `EllipseOnly`、`CircularizeDeltaVMps == 0`）；推荐候选必须为圆轨道到达；关闭捕获变体后只剩标准 `EllipseCircularize`。
- `CosmFoundry.Flight.TransferPlannerWindow`：
  - 默认推荐为圆轨道到达；直接圆化/仅椭圆候选可选中；
  - 选项钳制扩展：`TofMinFactor 0.05 → 0.25`、`TofMaxFactor 9.0 → 3.0`、`BudgetReserveFraction 0.9 → 0.2`、`TargetAltitudeM -500 → 0`；
  - `TargetAltitudeM = 300 km` 后 Hohmann 基线到达近拱点为 300 km（Lambert 约 338 km，瞄准残差），恢复默认后为 AUTO；
  - 启动标准/直接圆化/仅椭圆候选时 `State.AutoSelectedCaptureMode` 分别等于对应枚举，Abort 清零。
- 新增 `CosmFoundry.Flight.TransferCaptureProfiles`（玩法）：
  1. 在 Dustmoon 双曲到达轨道（v∞ = 550 m/s、近拱点 680 km 半径）上按三种模式调用 `CreateLunarCaptureNode`：实测 Δv 椭圆 403.0 / 直接圆化 493.3 / 仅椭圆 403.0 m/s；仅椭圆与标准捕获 Δv 相同；直接圆化结果轨道束缚且 e < 0.05；椭圆捕获结果 e ≈ 0.207。
  2. 用偏心捕获椭圆（e=0.207）模拟阶段 3：仅椭圆到达在下一模拟步直接完成（无圆化节点、无点火）；标准到达进入阶段 5 并建立圆化节点。

## 4. 验收证据

| 检查项 | 结果 | 日志 / 报告 |
|---|---|---|
| 编辑器构建 | BUILD SUCCEEDED | `Saved\Logs\Build-CosmFoundryEditor-Development-20261223-094856.log` |
| 规划器玩法测试（TransferCandidates / TransferCaptureProfiles / TransferPlannerWindow） | **3/3 PASS** | `Saved\Logs\GameplayTests-20261223-094905.log` |
| 编辑器全量测试 | **176/176 PASS** | `Saved\Logs\Tests-20261223-095040.log` |
| 玩法回归 Baseline+Flight（含新测试） | **64/64 PASS** | `Saved\Logs\GameplayTests-20261223-095120.log` |
| 渲染模式规划器测试（TransferCandidates / TransferCaptureProfiles / TransferPlannerWindow） | **3/3 PASS** | `Saved\Logs\RenderedGameplayTests-20261223-095946.log` |
| ManualScale 性能 | **1/1 PASS**（`PERF-004-20261223-020047-001`：count 132,363；manual_integration_ms median 0.0165 ms / max 1.416 ms；max_joint_utilization max **0.021024**） | `Saved\Logs\GameplayTests-20261223-100030.log` |
| 自动转移冒烟 | **PASS**（`CosmSmoke: AutoTransfer PASS target=Dustmoon ...`） | `Saved\Logs\AutoTransferSmoke-20261223-100128.log` |

### 实测摘要

```text
CosmMission: capture ellipse-only Pe=80 km Ap=435 km dv=403
CosmPlannerTest: capture dV ellipse=403.0 direct=493.3 ellipseOnly=403.0
CosmAutoDiag: post-capture soi=Dustmoon pe=80.0 km ap=434.8 km e=0.207 soiRadius=1478 km
CosmAuto: ellipse-only arrival - skipping circularization at Dustmoon
```
