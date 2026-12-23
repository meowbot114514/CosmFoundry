# 自动规划与飞行可视化目标：现状对照与实施基线

> 日期：2026-12-23
> 状态：生效（目标规格已纳入仓库）
> 目标规格：[航天自动规划与飞行可视化系统开发目标](AUTONOMOUS_FLIGHT_PLANNING_AND_VISUALIZATION_GOALS.md)（2026-12-23 原文纳入，正文语义未改）
> 工程约定：[AGENTS.md](../../AGENTS.md) · [开发规范](../CONVENTIONS.md) · [构建与测试](../BUILD_AND_TEST.md)

本文把上述目标规格与 CosmFoundry 当前实现、模块边界和验收流程对应起来，作为后续分阶段开发的基线。目标规格是长期方向；具体改动仍按 [AGENTS.md](../../AGENTS.md) 的“一次改动解决一个明确的问题”拆成独立提交，并各自提供设计说明与验证记录。

## 1. 目标与非目标

**目标**

- 以目标规格 §1.1 的九项原则为总约束：状态统一、规划与执行分离、预测与遥测分离、可解释、人机协同、模块化、时空基准明确、计算异步、可验证。
- 按 §11 的 Phase 0–7 逐步补齐：领域模型与数据契约 → 飞行状态与基础可视化 → 轨道机动规划与预览 → 自动上升与性能分析 → 交会与对接 → 再入与着陆 → 不确定性与记录 → 高级优化与可配置界面。
- 每个阶段优先复用现有 `CosmFoundry` / `CosmVessel` / `CosmOrbital` 等公开接口；跨模块或涉及存档、时间、坐标系的变化先在 `Docs/` 记录设计，必要时新增 ADR。

**非目标（当前阶段不做）**

- 不照搬 MechJeb2 的源码或类结构；不把游戏级模型宣称为真实航天飞行认证软件（目标规格 §2.2、§17）。
- 不在一次改动里同时实现多个阶段，也不为赶阶段而改写已验证的飞行/存档行为。
- 不允许 UI 或规划器直接写入物理状态（现有自动转移/节点燃烧只走节点与油门；规划器保持纯函数、无副作用）。
- 不把名义预测轨迹展示为必然轨迹；没有样本数、模型版本和置信水平时不显示“概率 / 3σ”等装饰性统计（§4.7、§6.8）。

## 2. 目标架构与现有载体对照

| 目标规格逻辑层（§3.1） | 仓库现有载体 | 现状与边界 |
|---|---|---|
| 状态与遥测层 | `UCosmTelemetrySubsystem`（`FCosmTelemetrySample`、`FCosmVisualizationSnapshot`、事件环、自动导出） | S14 已建立 0.25 s 采样、1/15 s 快照、六窗口共享状态；数据尚未带统一的 `source_state_version` / `model_version`。 |
| 任务管理层 | `FCosmVesselFlightState`、`UCosmFlightControlSubsystem`、各 guidance 任务结构 | 目前按船/任务分散保存；尚无目标规格 §8 的统一状态机（`Idle…Completed`）与集中状态转换记录。 |
| 规划层 | `CosmOrbital`（`CosmKepler` 等）+ `CosmTransferPlanner` / `CosmTransferCandidates`（S12/S17）+ `CosmAscentGuidance`（S13）+ `CosmLandingGuidance` + `CosmRendezvousGuidance` + 返航/离轨规划（`CosmParentReturn` 等） | 规划器是纯函数/只读查询；候选表覆盖同一恒星系内的本地/兄弟体转移与三种捕获模式。`PlanningRequest` / `PlanCandidate` 尚无跨规划器统一版本化契约。 |
| 制导控制层 | `CosmAscentGuidance`、`CosmLandingGuidance`、`CosmRendezvousGuidance`、节点燃烧执行（`CosmFlightControlSubsystem` + `CosmAutoTransfer`） | 上升采用 MechJeb 风格分段状态机与 MaxQ/过载节流；节点燃烧有限时长羽化；尚无统一控制权仲裁 API。 |
| 可视化层 | `SCosmVisualizationWindows`（六窗口 + F2 Hub）、`SCosmTransferPlanner`（F3 PLAN/TRACK）、`SCosmMonitor`（F4）、`ACosm3DMapPawn` / `ACosmSystemMapHUD`、`SCosmNavBall`、`Tools/FlightMonitor` | 界面只读快照；尚无通用单位切换、统一数据新鲜度标记与可配置字段面板；时间游标尚未联动三维轨迹。 |
| 记录与诊断层 | 遥测自动导出 `Saved/Telemetry/Flights/`、`UCosmMonitorSubsystem` 的 `live-<pid>.json`、`UCosmFlightRecorderSubsystem`、`Saved/TestReports/` | 已有样本/事件/摘要 CSV/JSON 与独立查看器；尚无自动回放界面、计划-实际比对与不确定性记录。 |

## 3. Phase 0–7 现状与差距

| 阶段 | 已有基础（证据） | 主要差距（后续开发入口） |
|---|---|---|
| Phase 0 领域模型与数据契约 | `CosmTelemetry.h` 快照/事件结构；`CosmTransferCandidates.h` 候选、搜索选项与捕获模式；`CosmFlightState.h` 自动转移状态；[CONVENTIONS.md](../CONVENTIONS.md) §3 坐标/单位规则 | 缺跨模块统一的 `FlightStateSnapshot` / `PlanningRequest` / `PlanCandidate` / `PredictionResult` / `ExecutionReport` 数据契约、字段单位/参考系/时间戳/有效性规范、模型与状态版本号；建议作为下一阶段起点先落文档与纯数据类型。 |
| Phase 1 飞行状态与基础可视化 | S14（遥测环、六窗口、3D 叠加、自动导出）、S15（F4 面板、桌面 Monitor、`--telemetry`）、S16（全 UI 命中/置顶审计） | 单位切换与数据新鲜度/过期标签的统一规范；时间游标与 3D 轨迹/全窗口联动；按状态版本丢弃过期结果。 |
| Phase 2 轨道机动规划与预览 | S12（候选规划器、PLAN 窗口、地图多弧、Pin/过滤/排序、选中候选执行）；S17（三种可执行捕获模式、TOF/RESERVE/TGT ALT 搜索选项） | 计划版本/状态绑定（当前靠 0.75 s 重算与 Key 映射保持选中）；修改目标后旧计划的“过期”标记；候选编辑/删除与通用多脉冲序列；直接圆化/仅椭圆模式整段真实飞行的端到端回归。 |
| Phase 3 自动上升与飞行性能分析 | S13（MechJeb 风格上升状态机、MaxQ 42 kPa / 4 g 节流、真实尺度部件；`CosmFoundry.Flight.AscentPlanner`） | 目标规格 §5.3/§5.9：Pad / Current / Flown 轨迹对比图、重力/气动/转向损失分解、规划更新记录、约束峰值时刻表与超限暂停/中止。 |
| Phase 4 交会与对接 | `CosmRendezvousGuidance`、双船交会/端口对接/读档回归（`CosmFoundry.Flight.VesselApproach.*`）、S14 `RENDEZVOUS & DOCKING` 面板（LVLH、TCA、端口对准、六项上锁检查） | 相对参考系需在数据契约中显式标识；远距相位规划、自动交会/对接状态机接入统一任务模型；安全走廊/禁入区与人工接管。 |
| Phase 5 再入与着陆 | `CosmLandingGuidance`、`CosmFoundry.Flight.Landing.*`、`Deorbit` / `ParentReturn`、再入热状态与硬着陆判定 | 气动热/动压/过载峰值与阈值表；着陆模式分类与多条件完成确认；预测落点/误差/模型版本统一进入快照与遥测。 |
| Phase 6 不确定性、解释与记录 | 自动 CSV/JSON 导出、飞行记录器、`FCosmVizAutopilot` 控制权/事件日志、Monitor 任务卡 | 协方差/蒙特卡洛包络、落点分布、计划-实际回放比较、任务决策解释（为何选此方案/下一步/中止条件）。 |
| Phase 7 高级优化与可配置界面 | 当前有六窗口固定布局、桌面监测器、多候选规划器 | Porkchop Plot、多目标优化、异步任务取消/超时/过期丢弃、用户自定义参数组合与导出接口。 |

## 4. 后续开发的工程约定（来自 AGENTS.md / CONVENTIONS.md）

1. **先文档后实现**：涉及任务状态机、坐标/时间约定、存档格式或模块依赖的改动，先在 `Docs/` 写设计说明（必要时 `Docs/adr/NNNN-*.md` 并更新 `Docs/adr/README.md`）。
2. **一次改动一个明确问题**：按阶段拆分为可独立回滚的提交（Conventional Commits）；代码、对应自动化测试、验证文档放同一变更。
3. **模块边界不越线**：底层轨道/飞船/行星/资源能力放对应插件；`Source/CosmFoundry` 只做世界组装、飞控编排、UI 与会话。跨模块复用公开接口；接收/返回位置、速度、时间的接口写清单位与参考系（`M`/`Mps`/`Sec`、`UniM`/`RelM`/`WorldCm`）。
4. **只读规划，不写物理**：规划器保持纯函数/无副作用；执行只通过节点燃烧、姿态/油门请求和现有 `UCosmTimeSubsystem` 推进，禁止在自动路径 `SetUniverseTime` 或直接改轨道状态（测试/调试捷径除外）。
5. **验证随改动交付**：
   - 编译：`Scripts\Build\Build.cmd`（`CosmFoundryEditor`）。
   - 单元/编辑器：`Scripts\Test\RunTests.cmd`（默认 filter `CosmFoundry`）。
   - 玩法基线：`Scripts\Test\RunTests.cmd -Game -TestFilter CosmFoundry.Baseline+CosmFoundry.Flight`（`-TestFilter` 不加单引号）。
   - Slate/渲染 UI：`Scripts\Test\RunTests.cmd -RenderedGame -TestFilter CosmFoundry.Flight.<Name>`。
   - 性能（改动手动物理/采样热路径时）：`Scripts\Test\RunTests.cmd -Game -TestFilter CosmFoundry.Performance.ManualScale`。
   - 自动转移冒烟：`Scripts\Test\RunAutoTransferSmoke.cmd`。
   - 修改飞行、地图、装配、殖民或存档时复跑 [Tests/Stage0Baseline.md](../../Tests/Stage0Baseline.md) 对应场景。
   - 每次在 `Docs/Verification/Sxx_*.md` 记录实际命令、日志文件名、报告 ID 与结果；纯文档改动记录路径/链接/`git diff --check` 检查。
6. **同步模块文档**：行为变化时同一提交内更新受影响模块的 `Docs/Modules/<NN>/STATUS.md` 与 `TESTS.md`；新文档从 [Docs/README.md](../README.md) 可达；过时文档移入 `Docs/Archive/` 不删除。
7. **记录与可追踪性**：新数据字段逐步携带时间、单位、参考系、模型/状态版本与有效性；兼容旧存档时新字段缺省为安全默认值。

## 5. 边界条件与兼容性

- **单位/坐标系/时间基准**：宇宙空间使用双精度米和恒星系统质心惯性系；界面厘米/局部系只在边界转换；时间只通过 `UCosmTimeSubsystem` 推进。任何新规划/预测结果须记录其中心天体、历元与参考系，不跨天体直接比较轨道根数。
- **存档兼容**：`FCosmVesselFlightState`、`FCosmAscentTask` 等新增字段必须可选并带缺省，旧档读取后视为无对应任务；不得改变既有已完成对接/自动转移/制导任务的恢复语义。
- **UI 可用性**：新 Slate 窗口沿用 S16 约束——全屏宿主 `SelfHitTestInvisible`，只有实际面板区域接收命中；注意 Unity build 命名冲突与测试覆盖（见 [S16 文档](../Verification/S16_UI_AVAILABILITY_2026-12-23.md)）。
- **性能**：规划/预测不得阻塞物理更新；UI 查询走缓存快照（15 Hz）；大数据/蒙特卡洛异步执行并支持取消与按状态版本丢弃过期结果。
- **回滚**：每个阶段拆成独立提交，新增功能默认不改变旧入口与旧数值；若回归可单独回退对应提交而不影响此前验收通过的 S12–S17 功能。

## 6. 建议的近期实施顺序（待确认）

1. **Phase 0 数据契约设计文档 + 纯类型/版本字段试点**：先在文档中定义 `FlightStateSnapshot` / `PlanningRequest` / `PlanCandidate` / `PredictionResult` / `ExecutionReport` 的项目内映射与字段字典，再接入规划器→执行器→遥测的版本关联；优先不改运行行为，只增加可选字段与测试。
2. **Phase 2 收尾**：把候选 Key 映射升级为显式状态版本与“计划过期”状态；补齐直接圆化/仅椭圆模式的整段自动转移端到端回归（含有限燃烧残余偏心兜底）。
3. **Phase 3 性能分析**：上升损失分解、Pad/Current/Flown 轨迹对比、约束峰值与事件表。
4. 之后按 Phase 1 可视化细化 → Phase 4/5 统一任务模型 → Phase 6 → Phase 7 推进。

## 7. 本次文档纳入的验证记录

- 纯文档改动，未修改 C++、配置或脚本，无需重新编译或运行自动化测试。
- 目标规格正文按用户提供文件复制，仅在文首追加仓库归档说明和本基线链接，正文语义未改。
- 已核对：[Docs/README.md](../README.md) 新链接指向存在文件；本文所有相对链接目标存在；`git diff --check` 通过。

## 8. 相关文档

- [目标规格原文](AUTONOMOUS_FLIGHT_PLANNING_AND_VISUALIZATION_GOALS.md)
- [S12 自动转移规划窗口](../Verification/S12_TRANSFER_PLANNER_2026-12-22.md) · [S17 捕获模式与搜索选项](../Verification/S17_TRANSFER_PLANNER_CAPTURE_MODES_2026-12-23.md)
- [S13 真实尺度部件与上升规划器](../Verification/S13_PART_SCALE_ASCENT_2026-12-23.md)
- [S14 飞行信息可视化与遥测自动导出](../Verification/S14_INFO_VISUALIZATION_2026-12-23.md)
- [S15 监测器整合](../Verification/S15_MONITOR_TELEMETRY_2026-12-23.md) · [S16 UI 可用性](../Verification/S16_UI_AVAILABILITY_2026-12-23.md)
- [S18 飞行数据契约与任务状态机（Phase 0）](../Verification/S18_FLIGHT_CONTRACTS_2026-12-23.md)
- [S19 规划器版本绑定与过期计划（Phase 2）](../Verification/S19_PLAN_VERSIONING_STALE_2026-12-23.md)
- [S20 Phase 1 收尾：显示单位、数据新鲜度与时间游标](../Verification/S20_PHASE1_UNITS_VALIDITY_CURSOR_2026-12-23.md)
- [S21 自动上升性能分析（Phase 3）](../Verification/S21_ASCENT_PERFORMANCE_2026-12-23.md)
- [S22 不确定性、执行偏差与任务解释（Phase 6）](../Verification/S22_PHASE6_UNCERTAINTY_EXECUTION_EXPLANATION_2026-12-23.md)
- [07 · Flight & Control 当前进度](../Modules/07_FlightControl/STATUS.md)
- [游戏行为基线](../../Tests/Stage0Baseline.md)
