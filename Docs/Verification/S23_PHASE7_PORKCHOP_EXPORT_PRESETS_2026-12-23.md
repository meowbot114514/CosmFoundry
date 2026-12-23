# S23 Porkchop Plot、规划导出与可配置窗口（Phase 7）— 2026-12-23

依据目标规格 §5.2、§9、§10.1、Phase 7 与 §12.4，补齐：Porkchop 出发窗口图（可点击查看单元格、最优单元格）、明确的单一优化指标与模型假设、取消/超时/失败处理、规划 JSON 导出（外部分析接口）、信息窗口布局预设（可配置窗口）。

## 1. 设计

### 1.1 Porkchop 求解模块（`Public/CosmPorkchop.h`、`Private/CosmPorkchop.cpp`）

- `CosmPorkchop::Compute(Orbit, Vessel, TargetHandle, Options, ShouldCancel)`：
  - 要求目标为当前 SOI 天体的兄弟天体（同一父体）；本地月球/非兄弟目标返回 `bValid=false` 并给出原因；飞行器需位于出发天体的束缚停车轨道。
  - 网格：`DepartureSamples × TofSamples`（默认 32×14，钳制 2–128）；出发窗 `StartOffsetSec + DepartureSpanSec`（默认 360 天，钳制 1 天–3 年）；TOF 为 Hohmann 转移时间的 `TofMinFactor..TofMaxFactor` 倍（默认 0.5–2.0）。
  - 每个单元格：`CosmKepler::SolveState` 求出发/到达时刻两体状态 → 顺行 Lambert（`CosmLambert::LambertVelocities`，`bLongWay` 可选）→ 出发代价 `CosmEncounterWindow::EscapeVelocity` 从实际出发停车轨道求逃逸所需速度差 → 到达代价为在目标标准停车半径处做切向近拱点捕获的速度差（`sqrt(v_inf² + 2μ/Rp) - sqrt(μ/Rp)`）。
  - **唯一优化指标（ObjectiveLabel）**：`TOTAL dV (m/s) = departure escape burn + tangential capture burn at target parking orbit`；每格同时输出 `DepartureDeltaVMps/ArrivalDeltaVMps/DepartureVInfMps/ArrivalVInfMps`，不在不同指标间混算“最佳颜色”。
  - **模型假设（ModelAssumption）**：二体 patched-conic 估计；Lambert 日心弧；从当前出发停车轨道的逃逸点火；目标标准停车轨道处的切向捕获；不做平面变化优化。UI 与导出均显示该说明。
  - **取消/超时/失败**：每个出发行检查 `ShouldCancel()` 与 `MaxComputeMs`（默认 500 ms，`<=0` 关闭）；中断时保留已完成部分并标记 `bCancelled=true` 与 `Error`（`cancelled by request` / `timed out after ... ms`）；无有效格时 `bValid=false` 带原因。`ComputedCells/ValidCells/ComputeMs` 可审计。
  - 记录 `BestDepIndex/BestTofIndex/BestTotalDeltaVMps/BestDepartureSec/BestArrivalSec/BestTofSec`；`CellAt(dep,tof)` 越界返回空。

### 1.2 控制器与规划窗口

- `ACosmPlayerController`：新增 `PorkchopGrid`、`PorkchopOptions`、`bPorkchopComputed`、`bPorkchopCancelRequested`；`SetPorkchopOptions` 钳制（DepartureSamples 6–64、TofSamples 4–32、Span 7–720 天、TofMin 0.25–2.0、TofMax ≥ TofMin+0.1 且 0.4–4.0、MaxComputeMs 10–5000）并使缓存失效；`ComputePorkchop()` 调用模块并记录 `CosmPorkchop:` 日志（valid/cells/best/depT+/tof/ms/error）；切换目标时清除缓存。
- `SCosmTransferPlanner`（900×620）新增第三个页签 `PORKCHOP`（`EPage::Porkchop`，`EHitType::TabPorkchop/PorkchopCell/PorkchopRecompute/ExportPlan`）：
  - 首次点击页签自动计算；头部显示 `BEST ... m/s @ dep T+.. d TOF .. d | grid dims, valid cells, ms`，取消/超时显示 `[PARTIAL - CANCELLED/TIMEOUT]`。
  - 自绘热图：X=出发时刻（左早右晚），Y=TOF（下短上长），颜色由单一 `TOTAL dV` 归一化蓝→青→黄→红；无效格深灰；白框标记当前选中/最优格；右侧图例条标 Min/Max m/s；点击任意格选中并显示该格出发/到达/TOF/出发 dV/v_inf/到达 dV/v_inf/总 dV 与模型假设；错误态显示原因与前置条件。
  - 底部 `RECOMPUTE` / `BACK TO PLAN` / `EXPORT JSON` 与超时/导出说明。

### 1.3 规划 JSON 导出（外部分析接口）

- `ACosmPlayerController::ExportPlanningReport(FString& OutPath)`（`UFUNCTION(Exec) CosmExportPlan`，规划器 `EXPORT JSON` 按钮）写入 `Saved/Telemetry/Plans/plan-<yyyyMMdd-HHmmss>-<guid6>.json`：
  - 顶层：`schema=1`、`contract_schema=1`、`model_version`、`generated_unix`、`vessel`、`target`、`state_version`、`vessel_summary`、`route_summary`；
  - `planning_options`：窗口/TOF 采样/最大候选/TOF 因子/目标高度/预算保留/开关/求解耗时/plan_version/陈旧标志/错误/**目标函数定义**（`score = total_dv_mps + 0.02 m/s per hour of launch wait; tie-break prefers circular arrivals`）；
  - `candidates[]`：每个候选的合同字段（`plan_id/key/plan_version/source_state_version/stale/executable/recommended/feasibility/kind/capture_mode/...`）、Δv 分解、余量、出发/到达/TOF、到达轨道、burns、tags、warnings；
  - `uncertainty`（样本数/置信度/种子/时长/σ/包络/方法/模型假设）、`execution`（任务/计划版本/状态/step/实际状态版本/指令/约束/偏差数组/事件数组）、`porkchop`（是否计算/有效/取消/错误/指标/假设/网格规模/耗时/最优格）、`explanation[]`、`model_note`；
  - 所有字符串做 JSON 转义；路径由 `Saved/Telemetry/Plans` 推导（不写绝对仓库路径）；写入失败返回 false 并记录日志。

### 1.4 可配置信息窗口：命名布局预设

- `ACosmPlayerController`：`SaveVisualizationPreset(Name)`、`LoadVisualizationPreset(Name)`、`DeleteVisualizationPreset(Name)`、`ListVisualizationPresets()`，控制台命令 `CosmVizPresetSave <Name>` / `CosmVizPresetLoad <Name>`。
- 预设保存在 `GGameUserSettingsIni [CosmFoundry.Visualization.Preset.<Name>]`：七窗口 `PanelX_/PanelY_/Collapsed_`、8 个 overlay 开关、`DisplayUnits`；名称规范化（仅字母数字/`_`/`-`，空格转 `_`，≤24 字符），保留名称列表 `PresetNames`。加载恢复位置/折叠/叠加层/单位并同步现有窗口、写回设置、使快照失效；不存在/空名/无效名被拒并返回说明。
- 说明：用户定义的**参数组合**当前通过（a）规划器搜索选项（S17）、（b）`CosmPorkchop::FOptions`、（c）`CosmFlightContracts::ParameterDictionary()` + JSON 导出供外部分析组合实现；本轮未新增任意字段拖拽式仪表盘编辑器。

## 2. 测试

- 新增玩法测试 `CosmFoundry.Flight.PorkchopPlot`：
  - Dustmoon（本地月球）被拒且错误说明兄弟/同父体要求；
  - Ceria 正常返回 10×6 网格、60 格全部访问、有效格>0、最优格在搜索窗与 TOF 范围内、Objective/ModelAssumption 定义完整、耗时有限、越界 `CellAt` 返回空、每格 `total = dep + arr` 且 ≥ 最优值；
  - 相同输入确定性一致；取消谓词在第 2 次调用后中断（`bCancelled=true`、`ComputedCells<60`、错误含 `cancelled`）；`MaxComputeMs=1e-6` 触发超时（错误含 `timed out`）；
  - 控制器选项钳制（999→64、1→4、span→7 天、TofMin→2.0、TofMax≥2.1、MaxComputeMs→10 ms）、设置选项使缓存失效、重新计算有效；`ExportPlanningReport` 成功且 JSON 含 schema/model/planning_options/candidates/uncertainty/execution/porkchop/explanation、最优指标、objective、state_version、plan_id/plan_version/source_state_version。
  - 实测日志：`CosmPorkchopTest: valid=1 cells=10/60 best=3227 m/s depT+=360.0 d tof=166.7 d in 0.2 ms`；导出样例 `Saved/Telemetry/Plans/plan-20261223-121455-F291A9.json`（12 个候选）。
- `CosmFoundry.Flight.VisualizationWindows` 新增布局预设往返：保存 `test_layout`（面板位置/折叠/overlay/单位 SI）→ 改动 → 加载后全部恢复；未知预设、空名被拒；删除后不再列出；随后恢复默认测试状态。

## 3. 验收证据

| 检查项 | 结果 | 日志 |
|---|---|---|
| 编辑器构建 | BUILD SUCCEEDED | `Saved\Logs\Build-CosmFoundryEditor-Development-20261223-121413.log`（Export 按钮重编）与最终构建 `Saved\Logs\Build-CosmFoundryEditor-Development-20261223-121623.log` |
| `CosmFoundry.Flight.PorkchopPlot` + `CosmFoundry.Flight.VisualizationWindows`（`-Game`） | **2/2 PASS** | `Saved\Logs\GameplayTests-20261223-121436.log` |

最终收尾构建/全量回归见 [Phase 0–3、6–7 总验收记录](S23_FINAL_ACCEPTANCE_2026-12-23.md)（编辑器 180/180、Baseline+Flight 65/65、RenderedGame 3/3、ManualScale 1/1、smoke PASS、桌面 Monitor PASS）。

## 4. 已知限制

- Porkchop 求解为同步调用（32×14 默认网格在实测 ~10×6 上 0.2 ms，大网格受 `MaxComputeMs` 限制并返回部分结果）；支持取消谓词/超时但尚无后台线程与逐帧续算；UI 尚未提供 Span/采样数微调控件（通过 `SetPorkchopOptions` API 设置）。
- 指标为二体 patched-conic 估计，未做平面变化优化/多圈/借力；与 S12/S17 候选规划的捕获模型（椭圆捕获+圆化/直接圆化）存在简化差异，因此 Porkchop 最优格用于窗口初筛，最终执行仍以 PLAN 候选与执行器为准。
- 高级上升轨迹优化器（多目标 3-DOF 上升优化）未实施，Phase 3 保留 S13 的 MechJeb 风格上升制导与 S21 的性能分析；多目标搜索目前由规划器排序（CHEAPEST/FASTEST/BEST + 等待时间权重）与 Porkchop 单一指标覆盖。
- 自定义仪表盘编辑器（任意字段拖拽组合）未实施；布局预设覆盖窗口位置/折叠/叠加层/单位，参数组合通过搜索选项、Porkchop 选项、参数字典与 JSON 导出支持。
