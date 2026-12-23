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

| 阶段 | 状态与证据 | 本轮后的剩余边界 |
|---|---|---|
| Phase 0 领域模型与数据契约 | **已实施（S18）**：`CosmFlightContracts.h` 提供 5 个数据对象、参数/坐标系字典、`FCosmTaskStateMachine`、版本关联校验；`StateVersion`/`TaskMachine` 接入自动转移/节点燃烧/上升/遥测；[FLIGHT_DATA_CONTRACTS.md](FLIGHT_DATA_CONTRACTS.md) | 着陆/交会/脚本旧任务结构尚未迁入统一状态机；参数/模型版本目前为全局 `cosmfoundry.flight.v1`，未按求解器细分。 |
| Phase 1 飞行状态与基础可视化 | **已实施（S14–S16、S20）**：遥测环与自动导出、F4/桌面 Monitor、S16 命中/置顶；[S20](../Verification/S20_PHASE1_UNITS_VALIDITY_CURSOR_2026-12-23.md) 增加 `UNITS: KM|SI m` 偏好持久化、标题栏有效性/数据年龄徽标、时间游标（过去取环、未来取轨道预测，±300 s，2D 读数 + 3D 标记）；可视化窗口现为七个（新增 `ASCENT PERFORMANCE`） | 显示单位偏好仅接入 VESSEL/ORBIT 面板；时间游标范围 ±300 s 且不持久化；F4/桌面 Monitor/规划器仍为既有 km/m/s。 |
| Phase 2 轨道机动规划与预览 | **已实施（S12、S17、S19）**：多候选规划、PLAN/TRACK、地图多弧、三种可执行捕获模式、搜索选项；[S19](../Verification/S19_PLAN_VERSIONING_STALE_2026-12-23.md) 为候选绑定 `PlanId/PlanVersion/SourceStateVersion`，状态版本变化/中止后旧候选 `STALE` 并禁用启动/跃迁，求解失败保留旧候选并标记过期 | 尚无通用多脉冲序列编辑与候选删除 UI（当前靠改参数/重算与节点面板）；从出发到到达的整段真实飞行（含直接圆化/仅椭圆）仍主要依赖 S17 构件测试与既有自动转移回归，缺少专门的两种新捕获模式全程自动化。 |
| Phase 3 自动上升与飞行性能分析 | **已实施（S13、S21）**：MechJeb 风格上升状态机、MaxQ/4 g 节流；[S21](../Verification/S21_ASCENT_PERFORMANCE_2026-12-23.md) 增加理想/重力/阻力/转向损失、MaxQ/MaxG/MaxAoA/qα 峰值与时刻、1 Hz 高度/速度剖面、模式更新日志、最终轨道误差与第七窗口 `ASCENT PERFORMANCE` | Pad baseline 为目标轨道参考线而非完整 3-DOF 弹道，Current solution 为密切轨道弹道外推；AoA/qα 仅监控不中止；未实现高级 3-DOF 上升轨迹优化器。 |
| Phase 4 交会与对接 | 暂缓（等待相应系统完善）：已有 `CosmRendezvousGuidance`、双船交会/对接回归、S14 `RENDEZVOUS & DOCKING` 面板（LVLH、TCA、端口对准、六项上锁检查） | 相对参考系入契约、远距相位规划/自动交会对接状态机接入统一任务模型、安全走廊与人工接管。 |
| Phase 5 再入与着陆 | 暂缓（等待相应系统完善）：已有 `CosmLandingGuidance`、着陆/离轨回归、再入热状态与硬着陆判定 | 气动热/动压/过载峰值与阈值表；着陆模式分类与多条件完成确认；落点预测/误差/模型版本统一进入快照与遥测。 |
| Phase 6 不确定性、解释与记录 | **已实施（S22）**：`CosmDispersion.h` 二体 Monte Carlo（样本数/置信度/种子/方法/假设、RMS σ、分位包络）；`ExecutionReport` 记录节点/自动转移的计划-实际偏差（`delta_v_mps`、`burn_delta_v_mps`、`arrival_pe/ap/e`）与事件；`Nav.Explanation` 输出 WHY/PLAN/CONSTRAINTS/NEXT/ABORT IF；事件 CSV 带 `mass_kg/fuel_kg`；ORBIT 面板显示不确定性摘要与包络 sparkline；[S22](../Verification/S22_PHASE6_UNCERTAINTY_EXECUTION_EXPLANATION_2026-12-23.md) | 预测仅二体 Kepler + 初始高斯扰动，无推力/阻力/第三体/协方差；未做落点分布；执行报告不持久化；无内置回放 UI（依赖遥测 CSV 离线重建）。 |
| Phase 7 高级优化与可配置界面 | **已实施（S23）**：`CosmPorkchop` 兄弟体出发×TOF Lambert 网格（唯一 TOTAL dV 指标、模型假设、取消/超时/失败）、PLAN 窗口 `PORKCHOP` 页签与点选单元格/最优格、`ExportPlanningReport`/`CosmExportPlan` JSON 导出、可视化命名布局预设（保存/加载/删除）；[S23](../Verification/S23_PHASE7_PORKCHOP_EXPORT_PRESETS_2026-12-23.md) | Porkchop 为同步求解（支持超时/取消谓词，无后台线程/逐帧续算）且无 UI 的 Span/采样控件；未实现高级上升优化器与任意字段仪表盘编辑器；用户参数组合通过搜索选项/Porkchop 选项/参数字典+导出支持。 |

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

## 6. 后续实施顺序（当前状态）

1. ~~Phase 0 数据契约~~ **完成（S18）**：统一数据契约、参数字典、任务状态机与版本关联。
2. ~~Phase 1 可视化收尾~~ **完成（S20）**：单位偏好、有效性徽标、时间游标；可视化窗口扩展为七个。
3. ~~Phase 2 收尾~~ **完成（S19，部分）**：候选状态/计划版本绑定与过期计划；整段新捕获模式实飞回归与候选删除 UI 留待后续。
4. ~~Phase 3 上升性能分析~~ **完成（S21，部分）**：损失分解、约束峰值时刻、剖面/模式日志与 `ASCENT PERFORMANCE` 面板；3-DOF 上升优化器留待后续。
5. ~~Phase 6 不确定性/执行报告/解释~~ **完成（S22，部分）**：二体 Monte Carlo、执行偏差报告、决策解释、事件资源关联；协方差/落点分布/内置回放 UI 留待后续。
6. ~~Phase 7 Porkchop/导出/布局预设~~ **完成（S23，部分）**：Porkchop 网格与页签、规划 JSON 导出、命名布局预设；后台线程求解、高级上升优化器、自定义仪表盘编辑器留待后续。
7. Phase 4/5 保持等待相应系统开发完善后按 [S17 规划器](../Verification/S17_TRANSFER_PLANNER_CAPTURE_MODES_2026-12-23.md) 与目标规格 §5.4–§5.7 推进。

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
- [S23 Porkchop Plot、规划导出与可配置窗口（Phase 7）](../Verification/S23_PHASE7_PORKCHOP_EXPORT_PRESETS_2026-12-23.md)
- [Phase 0–3、6–7 总验收记录（S18–S23）](../Verification/S23_FINAL_ACCEPTANCE_2026-12-23.md)
- [07 · Flight & Control 当前进度](../Modules/07_FlightControl/STATUS.md)
- [游戏行为基线](../../Tests/Stage0Baseline.md)
