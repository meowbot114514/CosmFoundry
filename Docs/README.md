# CosmFoundry 技术文档

**[当前开发进度与阶段验收](PROGRESS.md)** · [九个模块](Modules/README.md)

本目录是项目技术文档的唯一入口。代码注释解释“怎么做”，文档解释“为什么这样做、边界是什么、如何验证”。

## 入门

- [RCS 姿态辅助、喷流与验证](Verification/RCS_ATTITUDE_2027-01-02.md)
- [Win64 Development 成品包验收（2027-01-02）](Verification/WIN64_PACKAGE_2027-01-02.md)

- [主工作树接管与玩法回归](Verification/INTEGRATION_HANDOFF_2027-01-01.md)
- [自动转移有限点火与后台转移修复（2027-01-02）](Verification/AUTO_TRANSFER_FINITE_BURN_FIX_2027-01-02.md)
- [D01 燃料余量与部件数值核对（2027-01-02）](Verification/D01_FUEL_AND_PART_AUDIT_2027-01-02.md)

- [PQS 地形碰撞与历史工作树核对](Verification/PQS_INTEGRATION_2027-01-01.md)
- [阶段性收尾：分级重建、共转面摩擦与多发动机尾焰整合（2027-01-01）](Verification/WRAPUP_CONTACT_STAGING_PLUME_2027-01-01.md)

- [D01 轨道交会、对接与补给任务](Verification/ORBITAL_DOCKING_D01_2026-12-27.md) · [双发射与连续对接测试](Verification/D01_CONTINUOUS_2027-01-01.md)
- [浮动原点 float→double 与抖动验证（2026-12-29）](Verification/ORIGIN_DOUBLE_AND_FLOAT_AUDIT_2026-12-29.md)
- [物理公式总览（Markdown 数学渲染）](PHYSICS_FORMULAS.md)
- [时间变速精度与自动变速倍率优化（2026-12-30）](Verification/TIME_WARP_PRECISION_AND_AUTO_RATE_2026-12-30.md)
- [星球生成器高低差可见性排查与修复（2026-12-30）](Verification/PLANET_RELIEF_VISIBILITY_2026-12-30.md)
- [全球生态水文场第一阶段与 Planet Lab 图层（2026-12-30）](Verification/ECOLOGY_HYDROLOGY_FIELD_2026-12-30.md)
- [星球绘制器绘图导入与主星重新生成（2026-12-31）](Verification/PLANET_PAINTER_IMPORT_AND_NEW_HOME_2026-12-31.md)
- [F/A-18D Hornet 凸包、完整气动与全可动部件操控（2026-12-31）](Verification/FA18D_AIRCRAFT_2026-12-31.md)
- [F/A-18D 几何/建模一致性绘图与分块体 SU2 CFD 校核（2026-12-31，优化前基线）](Verification/FA18D_GEOMETRY_AND_SU2_2026-12-31.md)
- [F/A-18D 真实几何气动与可动部件联动优化（2026-12-31）](Verification/FA18D_REAL_AERO_OPTIMIZATION_2026-12-31.md)
- [F-35A 接入与标定（2026-12-29）](Verification/F35A_AIRCRAFT_2026-12-29.md) · [超声速气动参考与验证（2026-12-31）](Verification/SUPERSONIC_AERO_REFERENCE_AND_VALIDATION_2026-12-31.md)


- [行星大气、飞行和再入](Design/AERO_ENVIRONMENT.md) · [部件气动](Design/VESSEL_AERO.md) · [超音速试飞与逐件受力](Design/MACH_FLIGHT.md) · [逐件热力](Design/VESSEL_HEAT.md)
- [飞船热网络与轨道推进的架构决策](adr/0009-thermal-network.md)
- [飞船气动一致性修复与后续标定方案](Design/AERO_CONSISTENCY_PLAN.md)
- [气动、热力与程序化生态联合验收（2026-12-26）](Verification/AERO_THERMAL_ECOLOGY_2026-12-26.md)

- [星球生成 v2 与 Planet Lab](Design/PLANET_LAB.md)
- [星球美术与可复用生态分布](Design/PLANET_ART_ECOLOGY.md)
- [星球生成与实验室验证（2026-12-26）](Verification/PLANET_LAB_2026-12-26.md)
- [游戏内定制的可搭建整流罩（Fairing Kit，2026-12-25）](Design/FAIRING_KIT.md)
- [整流罩套件验证（2026-12-25）](Verification/FAIRING_KIT_2026-12-25.md)
- [轨道地图操作 01～06](Design/MAP_INTERACTION.md)
- [系统地图轨道显示、焦点与操作体验升级（2026-12-26）](Design/MAP_ORBIT_AND_PLANET_PRESENTATION.md)
- [系统地图轨道显示、焦点与操作体验升级验证（2026-12-26）](Verification/MAP_ORBIT_UI_2026-12-26.md)
- [机动节点中心拖动 T+/T- 验证（2026-12-26）](Verification/MANEUVER_NODE_TIME_DRAG_2026-12-26.md)
- [光照环境统一与 Dustmoon 月球形态修复验证（2026-12-26）](Verification/LIGHTING_AND_LUNAR_MORPHOLOGY_2026-12-26.md)
- [手动操控滚转、天空过渡、太阳视觉与高变速光照验证（2026-12-27）](Verification/SKY_AND_MANUAL_CONTROL_2026-12-27.md)
- [S12 动态载荷与断裂交接（2026-12-21）](DEVELOPMENT_HANDOFF_2026-12-21.md)

- [最新开发交接（2026-12-20，S12 分部件物理）](DEVELOPMENT_HANDOFF_2026-12-20.md)

- [开发进度与合入前审查（2026-12-15）](Verification/PROGRESS_2026-12-15.md)
- [开发交接（更新至 2026-12-15）](DEVELOPMENT_HANDOFF_2026-12-13.md)
- [开发待办与历史任务编号](DEVELOPMENT_BACKLOG_2026-12-13.md)

- [项目 README](../README.md)
- [项目模块树](Modules/README.md)
- [架构总览](ARCHITECTURE.md)
- [重构前后架构](TARGET_ARCHITECTURE.md)
- [PlayerController 拆分与 UI/输入解耦方案](Refactor/PLAYER_CONTROLLER_SPLIT_PLAN.md)
- [火箭操控与部件物理重构方案](Refactor/ROCKET_PART_PHYSICS_PLAN.md)
- [刚体物理系统完善方案（S24–S27，2026-12-23）](Refactor/RIGID_BODY_PHYSICS_PLAN_2026-12-23.md)
- [刚体物理系统耦合程度审计（2026-12-23）](Refactor/RIGID_BODY_COUPLING_AUDIT_2026-12-23.md)
- [S24 定步长与刚体核心验证（2026-12-23）](Verification/S24_FIXED_STEP_RIGID_BODY_CORE_2026-12-23.md)
- [S25 接触与约束求解器设计（2026-12-23）](Design/S25_CONTACT_CONSTRAINT_SOLVER.md)
- [S25 接触与约束求解器验证（2026-12-23）](Verification/S25_CONTACT_CONSTRAINT_SOLVER_2026-12-23.md)
- [S26 多刚体、柔性连接与闭环设计（2026-12-23）](Design/S26_MULTIBODY_FLEXIBLE_CLOSED_LOOP.md)
- [S26 多刚体、柔性连接与闭环验证（2026-12-23）](Verification/S26_MULTIBODY_FLEXIBLE_CLOSED_LOOP_2026-12-23.md)
- [S27 损伤时间窗、断裂重构、托管交接与持久化设计（2026-12-23）](Design/S27_DAMAGE_FRACTURE_HANDOFF_PERSISTENCE.md)
- [S27 损伤时间窗、断裂重构、托管交接与持久化验证（2026-12-23）](Verification/S27_DAMAGE_FRACTURE_HANDOFF_PERSISTENCE_2026-12-23.md)
- [刚体物理测试与 Rigid Body Lab 设计（2026-12-23）](Design/RIGID_BODY_TEST_DESIGN.md)
- [T1 纯核心刚体测试补洞验证（2026-12-24）](Verification/T1_RIGID_BODY_CORE_TESTS_2026-12-24.md)
- [T2 刚体玩法集成测试验证（2026-12-24）](Verification/T2_RIGID_BODY_GAMEPLAY_2026-12-24.md)
- [T3 刚体物理实验室（Rigid Body Lab）验证（2026-12-24）](Verification/T3_RIGID_BODY_LAB_2026-12-24.md)
- [T4 刚体性能断言与统一回滚矩阵验证（2026-12-24）](Verification/T4_RIGID_BODY_PERF_ROLLBACK_2026-12-24.md)
- [VAB 建造与部件显示升级设计（2026-12-24）](Refactor/VAB_BUILD_AND_VISUAL_UPGRADE.md)
- [VAB P0 部件显示与反馈验证（2026-12-24）](Verification/VAB_P0_VISUAL_FEEDBACK_2026-12-24.md)
- [美术方向与视觉 Token 规范（ART_DIRECTION，2026-12-24）](Design/ART_DIRECTION.md)
- [库存部件与演示构型建模（P0–P4）](Design/FLEET_MODELS.md)
- [VAB P1 数值 Transform 与美术 Token 验证（2026-12-24）](Verification/VAB_P1_TRANSFORM_ART_2026-12-24.md)
- [飞行稳定性、刚体残骸与远端进机库修复验证（2026-12-24）](Verification/STABILITY_VAB_RIGID_DEBRIS_2026-12-24.md)
- [S28 地形接触材质与多点船底接触设计（2026-12-24）](Design/S28_TERRAIN_CONTACT_MATERIALS.md)
- [S28 地形接触 P0 验证（2026-12-24）](Verification/TERRAIN_CONTACT_P0_2026-12-24.md)
- [默认飞行器四着陆腿与着陆物理回归（2026-12-24）](Verification/DEFAULT_VESSEL_LEGS_2026-12-24.md)
- [坠毁/滑行接触重复触发修复验证（2026-12-24）](Verification/CRASH_CONTACT_DEBOUNCE_2026-12-24.md)
- [近地 Chaos 刚体复合碰撞与发射台吸附验证（2026-12-25）](Verification/CHAOS_SURFACE_RIGID_BODY_2026-12-25.md)
- [矢量喷口、动量轮、分离参考原点与残骸去抖验证（2026-12-25）](Verification/VECTOR_ENGINE_WHEEL_SEPARATION_2026-12-25.md)
- [CF25R 建模资产合并与 CF25R Pathfinder 整机验证（2026-12-25）](Verification/CF25R_PATHFINDER_2026-12-25.md)
- [RCS 操作方案：总开关、平移键与 SAS 旁 HUD 面板验证（2026-12-25）](Verification/RCS_CONTROLS_2026-12-25.md)
- [项目规范](CONVENTIONS.md)
- [构建与测试](BUILD_AND_TEST.md)
- [版本管理](VERSIONING.md)
- [存档与飞船配方格式](SAVE_AND_CRAFT_FORMATS.md)
- [共享 PQS 地表迁移](Refactor/SHARED_PQS_WORLD.md)
- [世界尺度与数值设计](WorldScale.md)
- [真实尺度方案（提案）](WorldScale_Real.md)
- [星球光照系统诊断](Lighting_System.md)
- [历史待办快照（2026-12-12）](PENDING_WORK.md)

## 测试版玩法

- [会话启动、世界归属及读档](BETA_GAMEPLAY.md)
- [主菜单、暂停和发射重试](PLAY_MENU.md)
- [Foundry-1 进度任务](Career.md)
- [上升、返航、动力下降与接地判定](FlightOperations.md)
- [供电、受损、对接组和资源调拨](VESSEL_SYSTEMS.md)
- [遥控权限与科研回传](Modules/09_SignalSystem/CAREER.md)
- [地表与轨道 EVA](EVA_Design.md)

## 一级模块

每个模块固定包含需求、技术设计、开发任务、测试用例、当前进度五份文档。

- [01 Core Framework](Modules/01_CoreFramework/REQUIREMENTS.md)
- [02 Planet & Terrain](Modules/02_PlanetTerrain/REQUIREMENTS.md)
- [03 Part System](Modules/03_PartSystem/REQUIREMENTS.md)
- [04 Assembly System](Modules/04_AssemblySystem/REQUIREMENTS.md)
- [05 Physics & Simulation](Modules/05_PhysicsSimulation/REQUIREMENTS.md)
- [06 Resource System](Modules/06_ResourceSystem/REQUIREMENTS.md)
- [07 Flight & Control](Modules/07_FlightControl/REQUIREMENTS.md)
- [飞行助手的任务归属、存读档与验收](adr/0005-flight-assistant.md)
- [08 Agent & Evaluation](Modules/08_AgentEvaluation/REQUIREMENTS.md)
- [09 Signal System](Modules/09_SignalSystem/REQUIREMENTS.md)
- [深空信号系统架构](SIGNAL_ARCHITECTURE.md)
- [可扩展飞船群架构](SCALABLE_VESSEL_SWARM.md)
- [10k 星群当前问题交接](SWARM_OPEN_ISSUES.md)

## 性能测试

- [性能专项测试与减面验证](Performance/SPECIAL_SCENARIOS.md)
- [飞行监测、独立窗口与任务定义](Performance/FLIGHT_MONITOR.md)
- [性能交接文档](Performance/HANDOFF.md)
- [性能系统设计](Performance/SYSTEM_DESIGN.md)
- [Phase 0 审计](Performance/CODE_AUDIT.md)
- [性能 CI 实测](Performance/CI.md)
- [性能测试计划](../Tests/PerformancePlan.md)
- [Runner 与场景说明](../Scripts/Test/Performance/README.md)
- [同机基线](Performance/SYSTEM_DESIGN.md#64-基线与回归比较)
- [阈值配置](../Scripts/Test/Performance/Thresholds.json)

## 运行时与调试

- [阶段 0 游戏行为基线](../Tests/Stage0Baseline.md)
- [运行时架构调试器](RuntimeArchitectureDebugger.md)
- [自动转移与地图修复](AutoTransferAndMapFixes.md)
- [节点式月球任务](NodeOnlyLunarMission.md)

## 设计与内容

- [航天自动规划与飞行可视化系统开发目标（2026-12-23 纳入）](Design/AUTONOMOUS_FLIGHT_PLANNING_AND_VISUALIZATION_GOALS.md)
- [自动规划与飞行可视化目标：现状对照与实施基线](Design/AUTONOMOUS_FLIGHT_SYSTEM_BASELINE.md)
- [飞行数据契约与任务状态机（Phase 0）](Design/FLIGHT_DATA_CONTRACTS.md)
- [VAB 设计](VAB_Design.md)
- [机库模型目录、拖动与吸附操作](Design/VAB_CATALOG_AND_MOVEMENT.md)
- [共享世界地表 EVA](EVA_Design.md)
- [殖民地区块架构](COLONY_ARCHITECTURE.md)
- [殖民地工业经济设计与验收 · 从航天基地到地月工业文明](COLONY_PROGRESSION_PLAN.md) · [架构决策](adr/0008-colony-industrial-economy.md)
- [Mod 接口清单](MOD_INTERFACES.md)
- [初始 Demo 设计](INITIAL_DEMO.md)
- [v0.2.0 Release Notes](RELEASE_NOTES_v0.2.0.md)

## 架构决策记录（ADR）

- [ADR 索引](adr/README.md)
- [0001 运行时架构调试器](adr/0001-runtime-architecture-debugger.md)

## 归档

- [旧版 README（2026-11-26）](Archive/README-2026-11-26-legacy.md)

## 文档规则

1. **先改文档，再改实现**：涉及状态机、坐标/时间、存档格式、网络协议时，先提交设计说明或 ADR。
2. **设计文档必须包含验证方式**：至少列出可执行的测试、日志关键字或手工验收步骤。
3. **避免“代码复述”**：文档说明约束、数据流、失败模式和边界条件，不逐行解释代码。
4. **链接优先**：新文档从本索引可达；新增 ADR 必须更新 `adr/README.md`。
5. **中文为主，标识符保留英文**：类名、函数名、配置键、命令保持原样，便于搜索。
6. **归档不删除**：过时文档移入 `Docs/Archive/`，保留历史决策上下文。
