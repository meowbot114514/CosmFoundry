# Phase 0–3、6–7 总验收记录（S18–S23）— 2026-12-23

本文件汇总本轮按目标规格完成的 Phase 0–3、6–7 交付（Phase 4/5 按约定等待相应系统完善），记录最终全量回归结果。分阶段设计与说明见各 `S18`–`S23` 验证文档。

## 1. 交付清单

| 阶段 | 提交 / 文档 | 主要交付 |
|---|---|---|
| Phase 0 | S18 `f7d1663` · [S18](S18_FLIGHT_CONTRACTS_2026-12-23.md) · [数据契约](../Design/FLIGHT_DATA_CONTRACTS.md) | `CosmFlightContracts.h`（5 个数据对象、参数/坐标系/时间/有效性字典、`FCosmTaskStateMachine`、版本关联与不确定性发布门槛）；`StateVersion`/`TaskMachine` 接入自动转移/节点燃烧/上升；遥测 CSV 追加 `state_version`、summary 写 `contract_schema`/`model_version`；快照携带 `SourceStateVersion/ModelVersion/Validity/DataAgeSec`。 |
| Phase 2 | S19 `15520b2` · [S19](S19_PLAN_VERSIONING_STALE_2026-12-23.md) | `FCosmTransferCandidate::{PlanId, PlanVersion, SourceStateVersion, bStale}`；状态版本变化/中止后旧候选过期，PLAN 窗口 `plan vN`/`STALE - REPLAN`/`STALE` 行与详情警告、禁用启动/跃迁；求解失败保留旧候选并标记过期；状态版本变化后启动前自动重算。 |
| Phase 1 | S20 `28fad84` · [S20](S20_PHASE1_UNITS_VALIDITY_CURSOR_2026-12-23.md) | `UNITS: KM|SI m` 显示偏好（仅显示层转换、持久化）；六/七窗口标题栏有效性/数据年龄徽标；时间游标（过去取遥测环、未来取轨道预测，±300 s，ORBIT 高度剖面拖拽 + 读数 + 2D `CURSOR` 标记 + 3D `TIME CURSOR` 标记）。 |
| Phase 3 | S21 `e27982b` · [S21](S21_ASCENT_PERFORMANCE_2026-12-23.md) | 上升损失分解（理想推力/重力/阻力/转向）、MaxQ/MaxG/MaxAoA/qα 峰值及发生时刻、1 Hz 高度/速度剖面、模式更新日志、完成时最终轨道误差；新增第七个可视化窗口 `ASCENT PERFORMANCE`（损失分解、约束峰值表、Flown/Current projection/Target 剖面图、规划日志）。 |
| Phase 6 | S22 `8cf3e6b` · [S22](S22_PHASE6_UNCERTAINTY_EXECUTION_EXPLANATION_2026-12-23.md) | `CosmDispersion.h` 二体 Monte Carlo（样本数/置信度/种子/方法/模型假设、σ、分位包络）；`FCosmVesselFlightState::ExecutionReport`（节点燃烧 `delta_v_mps`；自动转移 START/NODE/BURN/NEXT LEG/COMPLETE/ABORTED、`burn_delta_v_mps`、`arrival_pe/ap/e` 偏差、`ActualStateVersion`）；`Nav.Explanation`（EXECUTION/WHY/PLAN/CONSTRAINTS/NEXT/ABORT IF）；ORBIT 面板不确定性摘要与包络 sparkline；事件 CSV `mass_kg/fuel_kg`。 |
| Phase 7 | S23 · [S23](S23_PHASE7_PORKCHOP_EXPORT_PRESETS_2026-12-23.md) | `CosmPorkchop.h/.cpp`（兄弟体出发×TOF Lambert 网格、唯一 TOTAL dV 指标与模型假设、最优格、取消/超时/失败）；PLAN 窗口 `PORKCHOP` 页签（热图、图例、点选单元格详情、RECOMPUTE/EXPORT JSON）；`ExportPlanningReport`/`CosmExportPlan` 规划 JSON 导出到 `Saved/Telemetry/Plans`；可视化命名布局预设保存/加载/删除（`CosmVizPresetSave|Load`）。 |

## 2. 最终全量验收

所有命令在 `C:\Users\meowb\.codex\worktrees\pr5-current-dev\CosmFoundry` 执行。

| 检查项 | 结果 | 日志 / 报告 |
|---|---|---|
| 编辑器构建（最终源码） | **BUILD SUCCEEDED** | `Saved\Logs\Build-CosmFoundryEditor-Development-20261223-121623.log` |
| 编辑器全量 `CosmFoundry` | **180/180 PASS** | `Saved\Logs\Tests-20261223-121639.log` |
| 玩法 `CosmFoundry.Baseline+CosmFoundry.Flight`（`-Game`） | **65/65 PASS** | `Saved\Logs\GameplayTests-20261223-121718.log` |
| RenderedGame：`VisualizationWindows` / `TransferPlannerWindow` / `PorkchopPlot` | **3/3 PASS** | `Saved\Logs\RenderedGameplayTests-20261223-122551.log` |
| 性能 `CosmFoundry.Performance.ManualScale`（`-Game`） | **1/1 PASS**；报告 `PERF-004-20261223-042653-001`：`manual_integration_count` 129,030；`manual_integration_ms` median 0.0161 / max 1.399 ms；`max_joint_utilization` max **0.021024** | `Saved\Logs\GameplayTests-20261223-122635.log`；`Saved\TestReports\Performance\PERF-004\PERF-004-20261223-042653-001\` |
| 自动转移冒烟 `RunAutoTransferSmoke.cmd` | **PASS**（`CosmSmoke: AutoTransfer PASS target=Dustmoon phase=1 ... node dV 1483 m/s Pe 220 km`） | `Saved\Logs\AutoTransferSmoke-20261223-122707.log` |
| 桌面监测器 `Tools\FlightMonitor\Test.ps1` | **PASS**（heartbeat/reconnect/malformed sample recovery/telemetry view/replay） | `Saved\Tools\Test-8471f3957cba4604aee5f7fdd1f44970` |

关键实测摘要：

- 捕获 Δv：椭圆 403.0 / 直接圆化 493.3 / 仅椭圆 403.0 m/s。
- `CosmAscentPerf: ideal=5672 gravity=1049 drag=89 steering=352 maxQ=19.3@52.4s maxG=4.00@123.1s maxAoA=13.6@108.7s qAlpha=195827@61.3s profile=346 modeEvents=5 finalPe=145.0km err=-4970.1m`（3 级 VAB 火箭 345.6 s 入轨 145.0×207.1 km）。
- `CosmPorkchopTest: valid=1 cells=10/60 best=3227 m/s depT+=360.0 d tof=166.7 d in 0.2 ms`；导出样例 `Saved\Telemetry\Plans\plan-20261223-121455-F291A9.json`（12 个候选，state_version=1）。
- 规划器专项：`TransferCandidates` / `TransferCaptureProfiles` / `TransferPlannerWindow` 3/3；`AscentPlanner` / `PorkchopPlot` / `VisualizationWindows` 均通过（含于 65/65 与 RenderedGame 3/3）。

## 3. 与目标规格的差距（如实记录，后续可继续）

- **Phase 0**：统一状态机已接入自动转移/节点燃烧/上升，但着陆/交会/任务脚本仍使用旧任务字段；`ModelVersion` 为全局值。
- **Phase 1**：显示单位仅作用于 VESSEL/ORBIT 面板；时间游标 ±300 s、不持久化；F4 面板/桌面 Monitor/规划器内部仍沿用既有 km/m/s 与旧布局。
- **Phase 2**：无候选删除/手动编辑与通用多脉冲序列 UI；直接圆化/仅椭圆模式的捕获节点与到达流程有构件/到达测试，但缺少“从出发到到达整段实飞”的专门自动化。
- **Phase 3**：`ASCENT PERFORMANCE` 的 Pad baseline 为目标轨道参考线，Current projection 为当前密切轨道弹道外推，不是完整 3-DOF 重新规划；AoA/qα 仅记录监控；未实现多目标 3-DOF 上升轨迹优化器。
- **Phase 4/5**：按约定暂缓，等待交会/对接与再入/着陆系统进一步完善后实施。
- **Phase 6**：Monte Carlo 为二体 Kepler + 初始高斯扰动，无推力/阻力/第三体/协方差与落点分布；执行报告为运行态，不进入存档；无内置回放 UI（遥测 CSV/JSON 可离线重建）。
- **Phase 7**：Porkchop 为同步求解（支持取消谓词/超时并返回部分网格），无后台线程/逐帧续算，UI 未提供 Span/采样数控件；自定义仪表盘字段编辑器未实现（布局预设 + 搜索/Porkchop 选项 + 参数字典与 JSON 导出覆盖当前需求）。

## 4. 文档与兼容性检查

- 新文档均已从 [Docs/README.md](../README.md) 与 [现状基线](../Design/AUTONOMOUS_FLIGHT_SYSTEM_BASELINE.md) 可达；`Docs/Modules/07_FlightControl/{STATUS,TESTS}.md` 已同步。
- 新增 `FCosmAscentTask` 字段均为带默认值的 `UPROPERTY`，`FCosmFlightCheckpoint::ValidProgram` 校验有限值与数组上限，旧档缺省兼容；`StateVersion/TaskMachine/ExecutionReport/Porkchop` 等为运行态，不改变存档格式。
- 遥测 CSV 仅追加列（samples 末尾 `state_version`；events 末尾 `mass_kg,fuel_kg`），旧列位置不变；summary 追加 `contract_schema`/`model_version`。
- 可视化窗口由六个扩展为七个，F2 Hub、位置/折叠持久化与测试均按 `ECosmVizPanel::Count` 泛化。
