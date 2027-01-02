# 07 · Flight & Control — 当前进度

RCS 可辅助滚转、俯仰、偏航，允许组合平移与转向。HUD 增加 TURN 和 MOVE + TURN 状态。 [RCS 验证](../../Verification/RCS_ATTITUDE_2027-01-02.md)

**2027-01-02 成品包**　Win64 Development 包 Baseline 34/34 与 Map/Mods/旧档/转移 smoke 通过；Flight 批在成品包中因 `LaunchPadCoRotation`（PQS 流送时序）、`PadToDustmoon`（60 s 步骤超时）与 `ScreenPriority`（批内挂起、独立通过）未完成，待修复后重跑。见[成品包验收](../../Verification/WIN64_PACKAGE_2027-01-02.md)。

**2027-01-02**　自动转移旧式点火改按发动机积分 Δv 计量并启用末帧羽化，后台转移允许在无 warp 所有权时降回 1×，恒星 SOI 过渡后保持解析轨道；`PadToDustmoon`、`BackgroundTransferAfterSwitch`、`InterplanetaryWindow` 均通过（见[自动转移有限点火修复](../../Verification/AUTO_TRANSFER_FINITE_BURN_FIX_2027-01-02.md)）。D01 上面级核对后换用 Vesta，双发射锁定余量 3,790.82 kg（见[D01 燃料与部件核对](../../Verification/D01_FUEL_AND_PART_AUDIT_2027-01-02.md)）。 [接管回归](../../Verification/INTEGRATION_HANDOFF_2027-01-01.md)

> [阶段核对 · 2027-01-01](../../PROGRESS.md)　地图交互、SAS/RCS、机动和 D01 连续交会已接入。三种起点均有自动对接记录。 [详细依据](../../Verification/D01_CONTINUOUS_2027-01-01.md)
>
> **下一步**　在同一构建中验证有画面对接、手动接管和低余量退出。

下方保留各轮开发记录，日期和估算仅适用于对应阶段。

**2026-12-26**　[大气采样](../../Design/AERO_ENVIRONMENT.md)用于上升限流、着陆与落点预测。仪表增加攻角、升阻力和合力矩。沙盒 REENTRY 使用完整大气入口，保留指定高度的控制台探针。

> 更新：2026-12-26
> 成熟度：Beta  

## 1. 已完成

- 自动上升在滑行段估算远点时间、在圆化段计算径向推力时均使用相对母星的完整水平速度，计入新发射地点可能带来的侧向运动。
- 统一飞行数据契约与任务状态机（Phase 0，S18）：`CosmFlightContracts.h` 提供 `FlightStateSnapshot`/`PlanningRequest`/`PlanCandidate`/`PredictionResult`/`ExecutionReport`、参数与坐标系字典、`FCosmTaskStateMachine` 与版本关联校验；`FCosmFlightState.StateVersion`、自动转移/节点燃烧/上升递增；遥测样本追加 `state_version`、summary 写入 `contract_schema`/`model_version`。见 [S18 验证](../../Verification/S18_FLIGHT_CONTRACTS_2026-12-23.md)。
- 规划器版本绑定与过期计划（Phase 2，S19）：`FCosmTransferCandidate` 携带 `PlanId/PlanVersion/SourceStateVersion/bStale`；状态版本变化或中止后旧候选标 `STALE` 并禁用启动/跃迁；求解失败保留旧候选并标记过期；PLAN 窗口顶部显示 `plan vN` 与 `STALE - REPLAN`。见 [S19 验证](../../Verification/S19_PLAN_VERSIONING_STALE_2026-12-23.md)。
- Phase 1 可视化收尾（S20）：`UNITS: KM|SI m` 显示偏好持久化（内部仍 SI）；六窗口标题栏有效性/数据年龄徽标；`ORBIT` 高度剖面可拖拽时间游标（过去取遥测环、未来取轨道预测，±300 s）并同步 2D `CURSOR` 与 3D `TIME CURSOR` 标记。见 [S20 验证](../../Verification/S20_PHASE1_UNITS_VALIDITY_CURSOR_2026-12-23.md)。
- 自动上升性能分析（Phase 3，S21）：`FCosmAscentTask` 增加理想推力/重力/阻力/转向损失积分、MaxQ/MaxG/MaxAoA/qα 峰值与时间、1 Hz 高度/速度剖面、模式更新日志与最终轨道误差；新增第七个窗口 `ASCENT PERFORMANCE`（损失分解、约束峰值表、Flown/Current projection/Target 剖面图与规划日志）。见 [S21 验证](../../Verification/S21_ASCENT_PERFORMANCE_2026-12-23.md)。
- Phase 6（S22）：`CosmDispersion.h` Monte Carlo 二体离散预测与统计门槛；`FCosmVesselFlightState::ExecutionReport` 记录节点燃烧/自动转移计划-实际偏差与事件日志（`delta_v_mps`、`burn_delta_v_mps`、`arrival_pe/ap/e`）；`FCosmVizNav::Explanation` 输出 WHY/PLAN/CONSTRAINTS/NEXT/ABORT IF；`ORBIT` 面板显示不确定性摘要与包络 sparkline；事件 CSV 追加 `mass_kg/fuel_kg`。见 [S22 验证](../../Verification/S22_PHASE6_UNCERTAINTY_EXECUTION_EXPLANATION_2026-12-23.md)。
- Phase 7（S23）：`CosmPorkchop.h/.cpp` 兄弟体出发×TOF Lambert 网格（唯一 TOTAL dV 指标、模型假设、取消/超时/失败）；PLAN 窗口新增 `PORKCHOP` 页签（热图/图例/点击选格/最优格/RECOMPUTE/EXPORT JSON）；`ExportPlanningReport`/`CosmExportPlan` 导出规划 JSON 到 `Saved/Telemetry/Plans`；可视化命名布局预设（保存/加载/删除，`CosmVizPresetSave|Load`）。见 [S23 验证](../../Verification/S23_PHASE7_PORKCHOP_EXPORT_PRESETS_2026-12-23.md)。
- 定步长与刚体核心（S24）：新增纯核心 `CosmRigidBody.h/.cpp`（`FCosmVesselFixedStepClock` 1/120 s 固定步累加器与 DroppedSec，`FCosmVesselRigidBodyState` 半隐式平动/RK4 陀螺转动/COM 与点速度/局部冲量）；`AVessel` 以 `ManualBodyState` 作为手动运动学唯一权威，新增 `GetPhysicsAttitude()/GetPhysicsUpVector()`，Actor 变换仅作渲染发布（固定步余量外推 + 渲染时刻父天体中心）；手动积分委托核心并保留 `cosm.RigidBody.FixedStep` 回滚开关。见 [S24 验证](../../Verification/S24_FIXED_STEP_RIGID_BODY_CORE_2026-12-23.md)。
- 接触与约束求解器（S25）：新增纯核心 `CosmContact.h/.cpp`（球/盒-平面、球-球、球-盒解析窄相与材料组合）与 `CosmConstraintSolver.h/.cpp`（默认 2 子步软/硬接触、PGS 顺序冲量、2D 摩擦锥、恢复系数阈值、warm start、NGS split 位置纠偏、约束行与 6-DOF 固定关节块行）；手动地形接触（腿/机腹/发射台）迁移到新求解器，保留 `cosm.RigidBody.Solver=0` 旧弹簧/速度后处理回滚路径，新增接触/求解器性能指标与 6 项纯核心测试。见 [S25 设计](../../Design/S25_CONTACT_CONSTRAINT_SOLVER.md)、[S25 验证](../../Verification/S25_CONTACT_CONSTRAINT_SOLVER_2026-12-23.md)。
- 多刚体、柔性连接与闭环（S26）：`FCosmJoint` 追加向后兼容的关节类型/轴/刚度阻尼/锁止字段；新增纯核心 `CosmMultibody.h/.cpp`（刚性簇合并与 COM 参考帧求解/解包、柔性/铰链/滑块/球铰/支撑杆闭环/对接 6-DOF 约束行、实时锚点与姿态软误差、岛屿与休眠、按关节反力与按体力账本、对接锁定与解锁冲量），`FCosmConstraintRow` 支持实时锚点/相对姿态误差；默认 `AVessel` 手动单刚体路径保持不变，11 项 `CosmFoundry.Multibody.*` 纯核心测试通过（含 P1 `BraceLoadSharing` 6000 N 静力对照、1:100 质量比、闭环无自增能、解锁冲量 ≤1e-8）。见 [S26 设计](../../Design/S26_MULTIBODY_FLEXIBLE_CLOSED_LOOP.md)、[S26 验证](../../Verification/S26_MULTIBODY_FLEXIBLE_CLOSED_LOOP_2026-12-23.md)。
- 损伤时间窗、断裂重构、托管交接与持久化（S27）：新增纯核心 `CosmDamage.h/.cpp`（峰值包络时间窗 + 累计损伤 D + 冲量等效损伤 + 极端瞬断 + 快照校验），`FCosmJoint` 追加剪切/弯曲/扭转容量覆盖与 `JointCapacityForEdge`；`AVessel` 接入 `JointDamageTracker` 与 `cosm.RigidBody.DamageWindow`（0 回滚旧单步断裂），新增只读/快照 API；`CosmMultibody` 追加 `BreakJointsAndSplit`（分量合并与质量/线/角动量守恒 ≤1e-8）、`PrepareRailsHandoff/ResumeRailsHandoff`；`FCosmVesselSystemsState` 与 `FCosmFlightCheckpoint` 追加可选关节损伤持久化字段（旧档兼容，schema 6 不变）。新增 8 项 Editor 测试（`Damage.*`、`Multibody.BreakJointsAndSplit/RailsHandoffCycles/ScalePerformance`、`FlightData.CheckpointJointDamage/LongCoast183Days`）与 2 项玩法测试（`DamagePersistence`、`RailsHandoff100`），20/100/500 部件纯核心 p99 为 0.049/0.301/1.778 ms。见 [S27 设计](../../Design/S27_DAMAGE_FRACTURE_HANDOFF_PERSISTENCE.md)、[S27 验证](../../Verification/S27_DAMAGE_FRACTURE_HANDOFF_PERSISTENCE_2026-12-23.md)。
- 刚体测试 T1/T2（2026-12-24）：补齐 10 项纯核心测试（插值/接触/多体/接触反力账本）与 6 项玩法/真实 `AVessel` 测试（固定步渲染外推、旋转发射台共转与 rebase、损伤时间窗、RCS 点冲量、旧档/坏档校验、100 次交接+rebase+183 天滑行）；`AVessel` 新增固定步渲染只读 getter 并修正非零 COM legacy 自由飞行参考原点速度与角冲量一致性（`Δv_com=J_total/m`）；三条回滚线通过。见 [T1 验证](../../Verification/T1_RIGID_BODY_CORE_TESTS_2026-12-24.md)、[T2 验证](../../Verification/T2_RIGID_BODY_GAMEPLAY_2026-12-24.md)。
- 刚体测试 T3（2026-12-24）：`ACosmRigidBodyLab` 九站点固定相机场景/英文 HUD/`-CosmRigidBodyLab` 启动参数/`CosmRigidBodyLab` 控制台命令/`cosm.RigidBody.Lab` 开关/`1..9`、Space、R、L 输入与截图（固定曝光、临时关闭 TAA 并在 EndPlay 恢复）；新增 `CosmFoundry.Rendered.RigidBodyLab`（不渲染模式跳过、逐站点断言/有限性/截图存在）与 `RunRigidBodyLab.ps1`（核心 77/77 + 渲染 1/1，失败保存 `RigidBodyLab-failure-*.log`）。全量回归 223/223、Baseline+Flight 74/74、RenderedGame 4/4、ManualScale 1/1、smoke/Monitor PASS。见 [T3 验证](../../Verification/T3_RIGID_BODY_LAB_2026-12-24.md)。
- 刚体测试 T4（2026-12-24）：`CosmVesselActor` 手动积分新增活跃物理体/岛 Gauge（`cosm.physics.bodies/islands`）；新增 RB-P02 `CosmFoundry.Performance.BackgroundSwarmNoSolve`（`PERF-014A/014`，10k 后台星群记录）验证不新增 Actor/接触/约束行/求解迭代，活跃 bodies/islands=1，`manual_integration_ms` p95 0.022702→0.019003 ms（预算 0.023837 ms）；新增 `RunRigidBodyRollback.ps1` 统一回滚矩阵（基线 8/8、`FixedStep=0` 2/2、`Solver=0` 2/2、`DamageWindow=0` 6/6）；全量回归 223/223、Baseline+Flight 74/74、RenderedGame 4/4、ManualScale 1/1、Lab 77+1、smoke/Monitor PASS。见 [T4 验证](../../Verification/T4_RIGID_BODY_PERF_ROLLBACK_2026-12-24.md)。

- 油门/姿态/分级/切断输入。
- 舱内程序音效随实际推力、分级、首次接地变化。分级提示显示当前级及全船推进剂，菜单音量或 `cosm.FlightSound 0` 可静音。
- Manual 使用当前级推力，并由引擎安装位置和湿质心计算力矩。调试 HUD 显示飞行器局部质心坐标。
- 12 种 SAS 模式（含 Node/Target）。
- 相机模式、地面高度 clamp、鼠标滚轮缩放。
- NavBall、飞行 HUD、虚拟控制面板。
- 3D 系统地图、目标选择、rebase 暂停。
- 地图多船标记/轨道，LMB 点击飞行器标记弹出菜单（切换控制 / 设为目标 / 取消）；目标有红框并可用于 SAS Target。
- 节点/自动转移/固定任务入口。
- 节点队列、有限点火和自动转移可按船存读档，等待与点火途中均可恢复。两艘船的回归已从后台点火读档实飞至 Dustmoon 捕获。
- 常用轨道操作可串联圆化、设置远近点和调整倾角，已有有限点火实飞至目标远点的回归。任务脚本可以串联录制、等待、分级、轨道操作与转移，读档后继续原步骤。
- RCS 平移按各部件喷口与湿质心分配推力。偏心布局与发动机关闭时的实际速度变化、推进剂消耗和半程读档均已验证。RCS 操作方案采用 `R` 总开关、`H/N`（前/后）、`K/I`（上/下）、`J/L`（右/左）按住平移，并在 SAS 面板右侧新增独立 `RCS` 窗口（`RCS ON/OFF` 启动键、状态行、六个按住开火按钮）；按住输入在解析与近地 Chaos 路径均施力，松开即停，总开关随飞控检查点保存。着陆键改为 `G`，冲突的调试快捷键移到 `Ctrl` 组合键。见 [RCS 操作方案验证](../../Verification/RCS_CONTROLS_2026-12-25.md)。2026-12-26 修复：SAS `PRO`/`RET` 改为最短旋转对齐并保留滚转、低速保持上一非零速度方向，消除对跖/陡峭再入滚转与零速目标翻转造成的摆动；地图期间通过 `bRemoteControlActive` 放行手动 `StepAttitudeControl` 与 legacy `ApplySas`，避免开地图后姿态失控、切回视角才恢复；CF25R 四向 RCS 目录推力调为 3000 N/喷口（着陆级横向权限 0.105 m/s²）；顶部 HUD/飞行仪表/地图 HUD 同时显示轨道速度与地面（共转）速度。见 [飞行控制修复验证](../../Verification/FLIGHT_SAS_RCS_MAP_HUD_2026-12-26.md)。
- 飞行面板支持八组可选仪表、按船录制、历史浏览、CSV 导出与读档续录。共享世界测绘飞机已支持航向、离地高度、地速保持和手动接管。
- 地表助手使用与飞船积分器相同的气动和地形接口预测滑行落点。在 55 m 横向偏移、点火中读档的末段实飞中，积分器测得 Foundry-1 首次接地垂直速率为 0.42 m/s，Dustmoon 为 0.41 m/s。另一次 81 m/s 硬着陆触发任务失败。
- 从 Dustmoon 的 14 km 圆轨道可等待目标地面轨迹、制动并完成定点降落。首次物理接触的垂直速率为 0.41 m/s，目标偏差小于 0.01 m。
- 地图选船后可执行双船交会、近距端口对接与分离。实飞覆盖异轨出发、相对速度匹配、对接时读档及连接后读档。自定义零件可在内容包中定义各喷口方向、端口尺寸及安装位姿。
- 接管或返回对接中的飞船时，使用对接主船作为控制和原点焦点。地图和殖民地视图的回归覆盖原飞船在视图打开期间成为从船的情况。
- 同一母体的行星之间可搜索出发历元和航行时长，同时估计逃逸与捕获代价。从 Foundry-1 到 Ceria 的双 Terrier 探测器实飞已完成出发、中途修正、捕获与圆化，抵达后仍有推进剂。预览的逃逸速度增量与执行节点相符。
- 月球任务和转移窗口通过逐步更新抵达点火或出发时刻，遵守后台飞船的倍率限制。
- UI 指针抑制。
- 近地默认 PQS-only 控制路径。
- 共享世界的地表 EVA 随出舱生成角色，接管登船目标后回收角色。地表步行使用当前行星 PQS。[EVA 设计](../../EVA_Design.md)
- 地表 EVA 的移动与跳跃统一由控制器分发。出舱时恢复第一人称隐藏的船体并把初始视角朝向原船。火箭与测绘飞机共享 PQS。

- **系统地图轨道/焦点/操作升级（2026-12-26）**：实际轨道和机动预测轨道统一显示近/远点、逃逸后父天体参考系轨道、下级天体飞掠/捕获/撞击与目标 `CA`/`TCA`；机动节点六向轴改为屏幕固定 56 px 并由 HUD 绘制；可视化窗口共用稳定宿主并原位修改 ZOrder，修复拖拽先跳中心，转移规划器可拖动标题栏；`B` 机库 / `Q` 殖民地 / `M` 地图互斥切换；地图焦点支持飞行器与 `TAB` 循环；地图行星使用真实 `FarShell` 细节预览。见 [设计](../../Design/MAP_ORBIT_AND_PLANET_PRESENTATION.md)、[验证](../../Verification/MAP_ORBIT_UI_2026-12-26.md)。
- **机动节点中心拖动 T+/T-（2026-12-26）**：地图机动节点中心新增屏幕固定 14 px 圆环（命中 18 px），按住沿所选阶段基础轨道拖动即可连续调整节点时间；`NodeTimeSec` 变化时保留 P/N/R Δv 分量并把后续阶段按同一时间差平移，`T+`/`T-` 仅改时间；松开提交、`Esc` 或关闭地图取消并恢复整条节点链；`CosmMapOrbit::ClosestOrbitOccurrence` 保证跨轨道周期接缝连续，时间夹在 `[Now+5 s, Now+max(1.5×T, 60 s)]`（多阶段还需晚于前一节点 5 s）。见 [验证](../../Verification/MANEUVER_NODE_TIME_DRAG_2026-12-26.md)。
- **手动滚转阻尼与高变速光照同步（2026-12-27）**：推力期间 `UpdateEngineGimbal` 改为速率/力矩闭环（`SolveEngineThrustTorqueDeflectionLocal` 用线性化推力力矩模型求摆角，稳态回配平），反作用轮不再在长按摇杆时持续抵消高偏角推力力矩而饱和；SAS 关闭时 `StepAttitudeControl` 松杆后以速率 0 + 6/s 增益阻尼残余角速度，推力中摆角也参与 `-I·6·ω` 阻尼；新增 `CosmFoundry.Flight.ManualReleaseDampsSpin`。高倍率变速下 `UCosmosLightingSubsystem` 每帧 `Apply(State)` 同步太阳/补光方向（100000x 变速中恒星视体与 SunLight 最大偏差 0.2056°→0.0022°），`UpdateAtmosphereForAltitude` 在曝光 bias 变化 ≥0.05 时重新提交 look（夜间 bias 随太阳位置更新 -2.10→-4.10）；银河穹顶加法淡入与太阳 1.6° HDR 圆盘/光球见 [验证](../../Verification/SKY_AND_MANUAL_CONTROL_2026-12-27.md)。
- **光照环境统一（方案 A，2026-12-26）**：`UCosmosLightingSubsystem` 成为唯一光照写入调度者；`UpdateAtmosphereForAltitude` 仅经纯函数 `CosmLighting::BuildAtmosphereLook` 提交 look，`ACosmosLightingRig::ApplyEnvironment` 统一写灯光/大气/后处理并缓存散射参数；`SkyLight` 保留实时捕获（方案 A）；太阳平行光启用 `bPerPixelAtmosphereTransmittance`（修复全局透射率按世界 +Z 极点假设导致的 lit 地表纯红）；地面大气 look 校准（Rayleigh 0.085、中性 Mie、天光增益 3.2、曝光 bias −2.1，轨道/无大气 look 不变）；VAB 通过 `SetVabOverride` 固定曝光 bias 0 并将天光基强度减半，`UCosmVabSubsystem::UpdateStarLighting` 不再旋转太阳/补光或写曝光；`CosmSpaceSky` 共享晨昏/大气可见度阈值；星球 PBR 默认开启。见 [验证](../../Verification/LIGHTING_AND_LUNAR_MORPHOLOGY_2026-12-26.md)。

## 2. 进行中

- 控制器拆分（FLT-T10）尚未开始。
- 新增上升制导剖面待气动完善后实施。现有发射台、入轨与 Dustmoon 任务继续使用原有入口。[ADR 0005](../../adr/0005-flight-assistant.md)
- Enhanced Input（FLT-T11）仍是 legacy axis/action。
- 控制权仲裁/自动驾驶 API（FLT-T12/T13）未实现。
- 太空 EVA 已接入原船速度继承、引力、喷气平移和相对制动。地表与轨道共用舱口选址和登船检查。舱内移动待实现。

## 3. 验证基线

| 项 | 结果 |
|---|---|
| 构建 | 通过 |
| 本模块自动化 | 节点、按船恢复、月球与行星际转移、落点与着陆、双船交会和对接、RCS、巡航、脚本、飞行记录和面板。见[测试清单](TESTS.md) |
| 自动转移 smoke | PASS（出发段） |
| 手工 | 发射/分级/SAS/地图/着陆可用 |

## 3.1 性能回归（2026-12-09）

- Manual 飞行已接入 tick/积分/substeps/SAS 耗时与全局 rails/manual/sleeping/part 计数。
- PERF-004 的 1/10/50 艘 manual 阶梯 3/3 通过；报告含 `manual_count`、`manual_integration_count`。
- 详见 [性能测试计划](../../../Tests/PerformancePlan.md)。
- 2026-12-23 S24 固定步与渲染外推后 `PERF-004-20261223-060740-001`：`manual_integration_ms` mean 0.0075 / median 0.0082 / p95 0.0124 / max 1.400 ms（S23 基线 mean 0.0151 / median 0.0161 / p95 0.0256 / max 1.399 ms），p95 改善 51.6%。
- 2026-12-23 S25 接触求解器接入后 `PERF-004-20261223-085552-001`（ManualScale 为轨道场景，接触计数 0）：`manual_integration_ms` mean 0.0076 / median 0.0082 / p95 0.0118 / max 1.377 ms，p95 相对 S24 基线再降 4.8%。
- 2026-12-23 S26 多体核心落地后 `PERF-004-20261223-111953-001`（默认单刚体路径未改动，轨道场景接触/多体行计数 0）：`manual_integration_ms` mean 0.0083 / median 0.0098 / p95 0.0130 / max 1.047 ms；测量时宿主机背景负载约 75%，相对 S25 约 +10%（绝对增量约 1 µs/积分），已记录在 [S26 验证](../../Verification/S26_MULTIBODY_FLEXIBLE_CLOSED_LOOP_2026-12-23.md)。
- 2026-12-23 S27 损伤时间窗接入后 `PERF-004-20261223-152553-001`（默认单刚体路径，轨道场景接触/多体行计数 0）：`manual_integration_ms` mean 0.008132 / median 0.008401 / p95 0.011802 / p99 0.025801 / max 1.529500 ms；p95 与 S25 持平，均值绝对增量约 0.55 µs/积分。20/100/500 部件纯核心性能场景 p99 为 0.049/0.301/1.778 ms（预算 0.5/2.0/8.0 ms），详见 [S27 验证](../../Verification/S27_DAMAGE_FRACTURE_HANDOFF_PERSISTENCE_2026-12-23.md)。
- 2026-12-24 T1 纯核心测试补洞（默认玩法路径未改动，轨道场景接触/多体行计数仍 0）：`PERF-004-20261223-162856-001` `manual_integration_ms` mean 0.008895 / median 0.010200 / p95 0.013500 / p99 0.026401 / max 1.118198 ms，ManualScale 1/1 PASS；编辑器 223/223、Baseline+Flight 68/68、RenderedGame 3/3、smoke/Monitor PASS；见 [T1 验证](../../Verification/T1_RIGID_BODY_CORE_TESTS_2026-12-24.md)。
- 2026-12-24 T2 玩法集成测试（`AVessel` 新增渲染只读 getter 与 legacy 非零 COM 自由飞行速度校正）：`PERF-004-20261223-173523-001` `manual_integration_ms` mean 0.008729 / median 0.010200 / p95 0.013400 / p99 0.029497 / max 1.004599 ms，ManualScale 1/1 PASS；编辑器 223/223、Baseline+Flight 74/74、RenderedGame 3/3、smoke/Monitor PASS，回滚 `FixedStep=0` 2/2、`Solver=0` 2/2、`DamageWindow=0` 4/4；见 [T2 验证](../../Verification/T2_RIGID_BODY_GAMEPLAY_2026-12-24.md)。
- 2026-12-24 T3 Rigid Body Lab（新增仅测试场景 `Private/Lab/CosmRigidBodyLab.*`、渲染测试与脚本，未改默认玩法物理路径）：`PERF-004-20261223-185915-001` `manual_integration_ms` mean 0.008022 / median 0.008497 / p95 0.011399 / p99 0.025600 / max 1.386099 ms（count=130944），ManualScale 1/1 PASS；Lab 九站 9/9 + 9 张截图，`RunRigidBodyLab.ps1` 核心 77/77 + 渲染 1/1；编辑器 223/223、Baseline+Flight 74/74、RenderedGame 4/4、smoke/Monitor PASS；见 [T3 验证](../../Verification/T3_RIGID_BODY_LAB_2026-12-24.md)。
- 2026-12-24 T4 性能断言与回滚矩阵（`AVessel` 手动积分发布活跃 `bodies/islands=1` Gauge；无玩法物理改动）：`PERF-004-20261223-192639-001` `manual_integration_ms` mean 0.008001 / median 0.008501 / p95 0.011299 / p99 0.024099 / max 1.399100 ms（count=131758），ManualScale 1/1 PASS（相对 T3 p95 无回归）；RB-P02 `PERF-014A/014` 10k 后台星群记录 p95 0.022702→0.019003 ms（预算 0.023837 ms）且 bodies/islands=1、contacts/rows/solver_iterations=0；`RunRigidBodyRollback.ps1` 4/4 行（8/2/2/6）PASS；编辑器 223/223、Baseline+Flight 74/74、RenderedGame 4/4、Lab 77+1、smoke/Monitor PASS；见 [T4 验证](../../Verification/T4_RIGID_BODY_PERF_ROLLBACK_2026-12-24.md)。

## 4. 已知风险

1. **控制器过大**：输入/相机/地图/转移/地表/HUD 混在 `ACosmPlayerController`。
2. **输入冲突**：legacy 映射 + 虚拟面板 + UI 抑制，组合行为难回归。
3. **相机 PQS 采样**：地面 clamp 依赖高度采样，陡坡/悬崖可能穿山。
4. **地表 EVA 碰撞**：飞船、机库墙柱和建筑使用网格定向包围盒，曲面与尖角的实际阻挡范围可能略大。步行地面使用 PQS。
5. **控制权**：自动转移/玩家/远程控制没有统一优先级。

## 5. 下一里程碑

**M7：输入/相机可回归**

1. 抽出 `UCosmInputRouter` / `UCosmCameraController`，行为不变。
2. 增加 SAS/输入抑制/相机 clamp 自动化或最小 world 测试。
3. 定义 `EControlOwner` 并接入自动转移。
4. PQS-only 着陆/低空巡航手工回归。

验收：

```text
- 拆分后输入行为与拆分前一致
- 面板/地图输入不穿透
- 自动转移期间玩家输入不会破坏节点执行
```

## 6. 相关文档

- [需求](REQUIREMENTS.md)
- [技术设计](DESIGN.md)
- [开发任务](TASKS.md)
- [测试用例](TESTS.md)
- [模块索引](../README.md)
- [运行时架构调试器](../../RuntimeArchitectureDebugger.md)
