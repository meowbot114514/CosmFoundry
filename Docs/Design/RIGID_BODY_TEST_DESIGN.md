# 刚体物理测试与 Rigid Body Lab 设计（2026-12-23）

> 状态：T0 设计已完成（`fce28fc`）；T1 纯核心补洞、T2 玩法集成测试、T3 Rigid Body Lab 与 T4 性能/回滚矩阵均已实现并验证（2026-12-24）。S24–S27 实现与既有回归已完成并推送至 `05e7651`。
> 关联：[刚体物理方案](../Refactor/RIGID_BODY_PHYSICS_PLAN_2026-12-23.md) · [耦合审计](../Refactor/RIGID_BODY_COUPLING_AUDIT_2026-12-23.md) · [S24 验证](../Verification/S24_FIXED_STEP_RIGID_BODY_CORE_2026-12-23.md) · [S25 验证](../Verification/S25_CONTACT_CONSTRAINT_SOLVER_2026-12-23.md) · [S26 验证](../Verification/S26_MULTIBODY_FLEXIBLE_CLOSED_LOOP_2026-12-23.md) · [S27 验证](../Verification/S27_DAMAGE_FRACTURE_HANDOFF_PERSISTENCE_2026-12-23.md) · [T1 验证](../Verification/T1_RIGID_BODY_CORE_TESTS_2026-12-24.md) · [T2 验证](../Verification/T2_RIGID_BODY_GAMEPLAY_2026-12-24.md) · [T3 验证](../Verification/T3_RIGID_BODY_LAB_2026-12-24.md) · [T4 验证](../Verification/T4_RIGID_BODY_PERF_ROLLBACK_2026-12-24.md)

## 1. 目标与边界

**目标**

1. 在 S24–S27 已通过的 213 项编辑器测试与 68 项 `Baseline+Flight` 玩法测试之上，补齐**跨层集成、解析对照与可视化验收**的缺口：纯核心单元测试证明数学，真实 `AVessel` / 世界测试证明接入，Rigid Body Lab 证明肉眼可见的行为与调参入口。
2. 建立一套分层的刚体测试体系：`L0` 纯核心 → `L1` 组件/Actor → `L2` 玩法场景 → `L3` 渲染实验室 → `L4` 性能与回滚。每层有独立入口、明确容差和统一日志字段。
3. 所有关键结论都能由解析解或守恒量判定，不依赖“看起来对”或单帧速度/位置尖峰。

**边界**

- 不引入新物理功能（如关节马达/限位、通用凸体 GJK/EPA、部件级碰撞代理、多体默认游戏路径）；若测试发现需要修 bug 再单独修复。
- `Rigid Body Lab` 为开发/自动化场景，由命令行参数或 CVar 显式进入，默认不影响正常存档、控制器、玩法与性能基线。
- 不把测试辅助逻辑塞进纯物理核心：核心保持无 UWorld/Actor/Engine 依赖；Actor/场景逻辑只读核心状态或组合纯核心，不反向被核心 include。
- 旧档兼容、`cosm.RigidBody.FixedStep=0`、`cosm.RigidBody.Solver=0`、`cosm.RigidBody.DamageWindow=0` 三条回滚线继续作为验收项保留。

## 2. 现有覆盖盘点

### 2.1 已有自动化资产

| 层级 | 文件 | 代表测试 | 已覆盖内容 |
|---|---|---|---|
| L0 纯核心 | `Plugins/CosmVessel/.../Tests/CosmRigidBodyTest.cpp` | `CosmFoundry.Vessel.FixedStepClock`、`RigidBodyState`、`FixedStepFrameRateIndependence`、`RigidBodyLegacyParity` | 固定步累加/alpha/丢弃、COM/点速度/局部冲量、30/60/144/240 FPS 同轨迹、与旧 `FCosmVesselDynamics` 一致 |
| L0 纯核心 | `CosmVesselDynamicsTest.cpp` | `Vessel.RigidBodyGyroscopic`、`Vessel.ContactConvergence`、`Part.ManualDynamicsParity` | 无力矩非对称陀螺 L/E 守恒、120/240 Hz 收敛、旧动力学对齐 |
| L0 纯核心 | `CosmInertiaTensorTest.cpp`、`CosmStructureTests.cpp` | `InertiaTensor.*`、`Vessel.Structure*`、`Vessel.BraceLoadSharing` | 惯量旋转/平行轴/求逆、P1 载荷账本、断口/支撑杆 6000 N 静力 |
| L0 纯核心 | `CosmContactSolverTest.cpp` | `Contact.NarrowPhase`、`Restitution`、`InclineFriction`、`SphereStack`、`SoftPodConvergence`、`SampledFoot`、`SoftEquilibriumAndNgs` | 解析窄相、恢复/摩擦、堆叠、软四足 120/240 Hz、逐脚采样、NGS、6-DOF 块行 |
| L0 纯核心 | `CosmMultibodyTest.cpp` | `Multibody.RigidClusterMerge/JointDefaults/FreeFall.../Eccentric.../SpringDamper.../Brace.../HardLoop.../HingeAndSlider/Docking.../MassRatio100/IslandsSleep.../BreakJointsAndSplit/RailsHandoffCycles/ScalePerformance` | 刚性簇合并与解包、自由落体、偏心推力、弹簧-阻尼、闭环静/动、铰链/滑块、换向冲量、1:100、岛屿/休眠/确定性、拆分守恒、100 次交接、20/100/500 性能 |
| L0 纯核心 | `CosmDamageTest.cpp`、`CosmFlightDataTests.cpp` | `Damage.TimeWindow/ImpulseAccumulation/CapacityAndSnapshot`、`FlightData.CheckpointJointDamage/LongCoast183Days` | 峰值包络/持续过载/冲量累计/瞬断、容量覆盖、快照校验、检查点字段、183 天开普勒滑行 |
| L1 插件/Actor | `CosmRecoveryTest.cpp`、`CosmSurfaceAttachmentTest.cpp` 等 | `Vessel.GearSurface`、`GearPerFootLoads`、`RecoveryMath`、`SurfaceAttachment.*` | 逐脚接触求解、共转速度/摩擦、软着陆、表面固定休眠 |
| L2 玩法 | `CosmHullDamageTests.cpp`、`CosmLandingGuidanceTests.cpp`、`CosmGameplayBaselineTests.cpp`、`CosmS27FlightTests.cpp` | `Flight.LocalFracture/BraceRetainsBranch/HardContact/RepeatImpact/FractureFleetRoundTrip`、`Flight.DamagePersistence/RailsHandoff100`、`Baseline.EphemerisAndRebase/LegacySaveRestore/VabBraceRoundTrip`、`Landing.PadStability/FourLegSupport/SlopeSupport` | 真实世界着陆/断裂/存档/原点重定位/交接/损伤持久化 |
| L3 渲染 | `CosmLandingGuidanceTests.cpp`（Rendered）等 | `Rendered.SurfaceHandoff/SurfaceAudit/...` | 地表渲染与壳层；尚无刚体专用实验室 |

当前基线（S27 结束）：Editor **213/213**、`Baseline+Flight` **68/68**、RenderedGame 选中三项 **3/3**、ManualScale **1/1**、回滚 `DamageWindow=0` **4/4**、smoke/Monitor PASS；20/100/500 部件纯核心 p99 **0.049 / 0.301 / 1.778 ms**。

### 2.2 缺口清单

| 编号 | 缺口 | 风险 | 目标层 |
|---|---|---|---|
| G1 | 固定步余量的渲染插值只有 clock alpha 测试，没有 prev/current 位姿插值（位置 lerp + 四元数 slerp）与 actor 发布验证 | 低帧率/高刷视口出现抖动或回退，但物理测试看不出来 | L0/L1/L3 |
| G2 | `Spherical` 球铰实现存在，但 S26 测试文件未直接断言其“3 线性硬行 + 3 转动自由” | 旋转自由度被误锁或锚点漂移回归不会被发现 | L0 |
| G3 | 柔性关节悬臂端载荷（S26 方案测试项）目前只有弹簧-阻尼和支撑杆静力，没有“固定根 + 偏移关节 + 端点载荷”的静挠度解析对照 | 6-DOF 软关节的平动/转动耦合刚度错误可能漏检 | L0 |
| G4 | 多体反力账本只做了部分数值断言，没有系统校验“关节反力 A/B 抵消、`BodyForces` 总量与动量变化一致、簇内质量份额分配” | 反力/负载荷可能错号或漏分量，结构载荷下游受影响 | L0 |
| G5 | 多体核心的接触流形重映射（跨刚性簇的锚点/局部法线/点速度）没有专门测试；S26 多体测试均无接触 | 簇合并后接触力臂/动量不守恒可能只在真实碰撞出现 | L0 |
| G6 | 旋转发射台/地表共转与固定步累加、原点重定位组合未作为专门用例；现有 G2 逐脚接触测试不涉及 S24 固定步与渲染插值 | 旋转地表上静止漂移或 origin rebase 后接触跳变 | L1/L2 |
| G7 | 损伤时间窗在真实 `AVessel` 上没有“持续过载刚断、短尖峰不断”的玩法级对照；只有纯 tracker 测试与既有即时冲击/热断裂 | 接入层重置时机、CVar 回滚或单位（dt/冲量）可能接错 | L2 |
| G8 | 非零 COM 偏移下的 RCS/点冲量在真实 `AVessel` 上没有 `Δv=J/m`、`Δω=I⁻¹(r×J)` 与力账本对照；纯核心只有状态级参考 | 部件力入账与刚体冲量作用点不一致时会被掩盖 | L1/L2 |
| G9 | 无力矩非对称陀螺只在纯数学层验证 L/E，没有可视化验证（章动/翻转、轴向能量交换） | 视觉/单位/姿态发布问题难以发现 | L3 |
| G10 | 没有统一 Rigid Body Lab 场景：四列固定步自由落体、偏心推力、RCS 点冲量、旋转台同步、分离/对接、接触、损伤时间窗无法在一屏内对照调参 | 演示、回归复盘和参数标定成本高 | L3 |
| G11 | 10k 后台记录/休眠岛不产生常驻求解成本的 S27 性能验收尚无专门指标断言（`SwarmMapRoundTrip` 只测玩法功能） | 后台船规模增长后可能悄悄进入求解 | L4 |
| G12 | 三条回滚线（`FixedStep=0`、`Solver=0`、`DamageWindow=0`）只有分散的单项测试，没有统一回滚矩阵脚本/验收记录 | 后续修改可能只保住默认路径 | L4 |

## 3. 分层与通用规范

### 3.1 层级

| 层 | 运行方式 | 可访问 | 时间尺度 | 典型耗时 |
|---|---|---|---|---|
| L0 纯核心 | `RunTests.cmd`（Editor） | 纯 C++ 结构/函数，无 UWorld | 直接循环固定步 | ms 级 |
| L1 组件/Actor | `RunTests.cmd` 或 `-Game` 的 `FGameplayScenario` 轻步骤 | `AVessel` / 插件 Actor / `UCosmWorld` 子系统 | 固定步或 1–2 个场景步骤 | <1 s |
| L2 玩法 | `RunTests.cmd -Game` | 完整 `ACosmPlayerController`、`UCosmSaveSubsystem`、`UCosmTimeSubsystem`、`UCosmOriginSubsystem` | 场景 latent `AddStep` | 数秒 |
| L3 渲染/实验室 | `RunTests.cmd -RenderedGame` 或 `Scripts/Test/RunRigidBodyLab.ps1` | 可见世界、HUD、截图 | 固定物理步 + 渲染帧 | 数十秒 |
| L4 性能/回滚 | `RunTests.cmd -Game`（性能）、脚本/CVar 组合 | 全部 | 多秒采样 | 分钟级 |

### 3.2 固定约定

- **确定性**：L0/L1 使用 `1/120 s` 固定步、`SubstepsPerStep=2`、`VelocityIterations` 固定、`bWarmStart` 固定；禁止依赖真实帧率、随机数或未排序 `TMap` 遍历。L3 实验室固定相机、固定初始条件、关闭随机风/光照变化；性能测试单独串行运行。
- **参考解优先**：每个测试先给出解析通式或守恒量（见 §6），再给数值结果；`AddInfo` 输出实测与解析值，断言使用相对/绝对容差表（§5）。
- **守恒记账**：自由系统必须同时检查质量、线动量、关于固定点角动量与能量非增/守恒；拆分检查在拆分前后同一惯性系；损伤检查不把位置纠偏/加载纠偏计作损伤。
- **日志**：统一 `AddInfo` 前缀 `RBTest:<Area>:<TestId>` + key=value（如 `energyErr=... momentumErr=... maxPen=...`）；失败断言带单位；L3 实验室每 0.5 s 或事件时输出 `CosmRigidBodyLab` 单行；性能场景写 `Saved/TestReports/Performance/` CSV。
- **隔离**：测试临时存档槽/文件、临时 Cvar 用 `ON_SCOPE_EXIT` 还原；每个测试自建独立场景/系统，禁止依赖前一测试遗留世界状态。
- **构建卫生**：新增测试辅助函数必须放在唯一命名空间/匿名命名空间且避免与既有 `MakeSphereBody` 等重名（S25/S26 Unity 合并曾暴露同名匿名 helper）；跨文件共享夹具放 `Tests/CosmTestFixtures.h` 或测试专用头。
- **不改变默认行为**：L2/L3 不新增默认游戏 UI/按键；实验室走命令行/CVar 开关，纯核心 API 只增不改。

### 3.3 容差登记表

| 类别 | 指标 | 目标容差 | 说明 |
|---|---|---|---|
| 固定步/插值 | 步数、alpha、插值位姿 | 步数精确；alpha/位置/四元数 `1e-9`（L0），actor 渲染 `1e-3` m / `1e-4` rad | 位置 lerp + 四元数最短弧 slerp |
| 刚体状态 | 解析平动/转动、L/E | 相对 `1e-8`（RK4 自由转动），单步解析 `1e-9` | 见 §6.1/6.2 |
| 接触 | 窄相距离/法线、恢复系数、摩擦加速度 | 几何 `1e-9`；速度 `1e-6`；120/240 峰值/冲量差 `<2%` | 软接触用隐式平衡 `δ=F/k` |
| 多体 | 自由落体内力、弹簧阻尼解析、静力闭环、拆分守恒 | 内力相对 `<1e-6`；弹簧/静力 `<2%/5 N`；拆分质量/P/L `≤1e-8` | 近零动量用 `max(1, scale)` 归一 |
| 损伤 | 时间窗失效步、冲量累计、持久化 | 失效步 `±1` 步（纯核心公式精确时可精确）；冲量累计 `1e-12`；存档往返 `1e-9` | 估算参数不宣称为材料真值 |
| 玩法 | 着陆稳定/断裂/交接/重定位 | 沿用既有测试：Pad 漂移 `<1 cm`、速度 `1e-5` 级、交接漂移 `<1 cm`、质量守恒 `1e-6` | 轨道/着陆测试以既有日志阈值为基线 |

## 4. 测试矩阵

### 4.1 S24 时间推进与单刚体（新增补充，L0/L1/L3）

| ID | 测试名（拟定） | 层级/文件 | 场景与判据 | 状态 |
|---|---|---|---|---|
| RB-T08 | `CosmFoundry.Vessel.FixedStepInterpolation` | L0 `CosmRigidBodyTest.cpp` | 在纯核心新增 `InterpolatePose(Prev,Curr,Alpha)`（位置 lerp + `FQuat::Slerp` 最短弧，含 `Alpha=0/0.5/1`、反向旋转 `>180°`、非归一四元数下限幅）并断言与解析中点一致；alpha 钳制 `[0,1]` | PASS（T1） |
| RB-T09 | `CosmFoundry.Flight.FixedStepRenderPose` | L2 `CosmS27FlightTests.cpp` 或新 `CosmRigidBodyGameplayTests.cpp` | 真实 `AVessel` 在高空手动：连续 10 个 1/60 s 帧后 `GetStateUniversePosMeters` 走 20 个固定步；`PrevManualRelPos/Current` 与 `ActorLocation` 在 alpha 0/0.5/0.99 时符合插值；改帧率 30/60/144/240 FPS 轨迹一致（容差 `1e-5` m / `1e-5` rad） | PASS（T2，`CosmRigidBodyGameplayTests.cpp`） |
| RB-T10 | `CosmFoundry.Flight.LaunchPadCoRotation` | L2 `CosmS27FlightTests.cpp` | 在自转天体发射台（`cosm.PlanetRotation` 开/关）上静止 4 s + 1 次 origin rebase；接地平面/台面点相对船体速度为零，漂移 `<1 cm`，无重复支撑；对照 `PadStability`/G2 `GearSurface` | PASS（T2，`CosmLandingGuidanceTests.cpp`） |
| RB-T11 | `CosmFoundry.Vessel.FixedStepRollback` | L4 脚本 + `RunTests` -Cvar | `cosm.RigidBody.FixedStep 0` 跑 `FixedStepClock`/`RigidBodyState` 的核心不适用路径与 `Landing.PadStability+FourLegSupport`；记录旧路径行为与 `FixedStep=1` 差异，只保证基线通过 | 新增（回滚矩阵） |

### 4.2 S25 接触与约束（新增补充，L0/L1）

| ID | 测试名（拟定） | 层级/文件 | 场景与判据 | 状态 |
|---|---|---|---|---|
| RB-C08 | `CosmFoundry.Contact.RotatingSurface` | L0 `CosmContactSolverTest.cpp` | 静态平面带 `StaticSurfaceAngularVelocity=ω_s`；物块以相对地面速度释放：切向摩擦目标速度为 `ω_s × p`，静止块在表面速度坐标系下不滑移；摩擦冲量满足 `|λ_t| ≤ μλ_n`，接触点速度/能量耗散符合解析 | PASS（T1） |
| RB-C09 | `CosmFoundry.Contact.CacheReset` | L0 同上 | 手动设置 warm-start 缓存，改变 `FeatureId`/清空缓存后重新求解同一流形，结果与冷启动一致；`Cache->Reset()` 后无残留冲量；拓扑变更（S26 多体）不串用旧缓存 | PASS（T1） |
| RB-C10 | `CosmFoundry.Contact.EnergyAudit` | L0 同上 | `e=0` 接触与软阻尼接触：总机械能（KE+重力势能）单调不增（容差 `1e-9` 相对）；`e=0.5` 反弹能量不高于入射动能 | PASS（T1） |
| RB-C11 | `CosmFoundry.Flight.PerFootSlopeSupport` | L2 `CosmLandingGuidanceTests.cpp` | 已有 G2 `SlopeSupport`/`GearSurface`/`SampledFoot` 组合在 `cosm.RigidBody.Solver=1/0` 下复跑；检查逐脚法向/摩擦/共转与载荷账本顺序，记录回滚差异 | 回归组合 |

### 4.3 S26 多体/柔性/闭环（新增补充，L0/L1）

| ID | 测试名（拟定） | 层级/文件 | 场景与判据 | 状态 |
|---|---|---|---|---|
| RB-M15 | `CosmFoundry.Multibody.SphericalJoint` | L0 `CosmMultibodyTest.cpp` | 双球（或盒）在原点用 `AddSphericalJoint` 连接；给相对转速 `ω_A=(0.3,0.4,0.5)`、`ω_B=0` 与线速度；断言锚点重合（`<1e-6`）、相对 COM 速度闭合、相对 `ω` 保持（模长/方向在惯性系守恒，总 L 守恒 `1e-8`）、`MaxResidual<1e-6`，且与"锁死刚接"有可观察区别 | PASS（T1） |
| RB-M16 | `CosmFoundry.Multibody.Cantilever` | L0 `CosmMultibodyTest.cpp` | 根体大质量固定 + 软关节 `FlexibleWeld`（`kt, ct, kθ, cθ`），子体参考原点在关节、COM 在 `(L/2,0,0)`、端点 `(L,0,0)` 施加恒定法向力 `F`；过阻尼静平衡后端点位移 `y = -F/kt - F L²/kθ`（相对误差 `<2%`，含重力抵消/关闭重力），相对转角 `θ = -F L/kθ`；根反力 `F`；随后卸载 120 步观察回弹阻尼衰减、能量不增 | PASS（T1） |
| RB-M17 | `CosmFoundry.Multibody.ReactionLedger` | L0 `CosmMultibodyTest.cpp` | 3 体柔性链/闭环受非均匀外力 + 扭矩：每关节 `ForceOnA + ForceOnB == 0`（A/B 反力等大反向）、`TorqueOnA` 与 `B` 反对称；全系统 `Σ BodyForces.TotalForce = ΔP/Δt`、`Σ TotalTorque` 关于 COM 与 `ΔL/Δt` 一致（无接触时 `≤1e-6` 相对）；簇内成员分配之和等于簇合力/力矩 | PASS（T1） |
| RB-M18 | `CosmFoundry.Multibody.ClusterContact` | L0 `CosmMultibodyTest.cpp` | 两个 Weld 两体簇，用 `MakeSphereSphereManifold` 挂在原始刚体 B 上（非代表体、带旋转/偏移COM）；步内合并后接触流形重映射到簇本地锚点，碰撞前后总线动量/角动量守恒，接触反力出现在簇合力与 `BodyForces` 中；无穿透爆炸/NaN | PASS（T1，含接触反力账本） |
| RB-M19 | `CosmFoundry.Multibody.SleepIslandContact` | L0 同上 | 休眠岛被清醒体通过接触流形唤醒（含静止平面不唤醒）；唤醒后 constraint/warm-start 缓存无陈旧残留；再次 `SleepDelaySec` 后重新休眠，两次轨迹确定性一致 | PASS（T1） |
| RB-M20 | `CosmFoundry.Multibody.BreakSplitContinue` | L0 同上 | 已有 `BreakJointsAndSplit` 后继续 `Step` 若干步：分裂分量继续各自自由运动，分块内部不再出现被移除关节行；再次断裂（第二次 `BreakJointsAndSplit`）仍守恒；`bRemoveJoints=false` 保持关节表但按失效边分组 | PASS（T1） |

### 4.4 S27 损伤/断裂/交接/持久化（新增补充，L0/L2）

| ID | 测试名（拟定） | 层级/文件 | 场景与判据 | 状态 |
|---|---|---|---|---|
| RB-D09 | `CosmFoundry.Flight.DamageSustainedWindow` | L2 `CosmHullDamageTests.cpp` | 定制小型堆叠（或通过公开 `RestoreSystemsState` 种子损伤 + 持续超载姿态）：短时高载脉冲（单步 `< InstantBreak`）不立即断裂且 `GetJointDamage` 增加 `<1`；持续超载超过时间窗后 `bStructuralFailure` 且断裂守恒；`cosm.RigidBody.DamageWindow 0` 同场景立即断裂；无 NaN/负损伤 | PASS（T2） |
| RB-D10 | `CosmFoundry.Flight.RCSImpulsePoint` | L2 `CosmS27FlightTests.cpp` | 真实 `AVessel`（非零 COM/偏置部件）RCS 短喷/脉冲后：`Δv_com = J_total/m`、`Δω_local = I⁻¹ Σ r_i×J_i`，与 `ForceLedger`/`RcsOutput` 对应；关闭 RCS 后自由滑行/转动 L/E 保持；小冲量不被阈值吞掉（回归 S25 紧阈值） | PASS（T2，含非零 COM legacy 自由飞行校正） |
| RB-D11 | `CosmFoundry.Flight.DamagePersistenceOldSave` | L2 `CosmS27FlightTests.cpp` | 已有 `DamagePersistence` 扩展：对同一槽写入旧式空数组/缺字段（通过 `FCosmVesselSystemsState` 默认值路径）断言清空 tracker、不拒绝读档；损坏数组（NaN/越界）在保存校验与读档路径被拒绝；`FCosmFlightCheckpoint` 旧字段兼容 | PASS（T2） |
| RB-D12 | `CosmFoundry.Flight.RailsRebase183` | L2 `CosmS27FlightTests.cpp` | 组合 `RailsHandoff100` + `Baseline.EphemerisAndRebase`：在 100 次切换后执行真实 origin rebase，再 183 天 rails 滑行；检查 `GetUniversePosMeters` 与 `Origin->ToUniverseM(ActorLocation)` 一致（`<2 cm`）、质量/速度连续、no NaN、无结构损伤 | PASS（T2） |
| RB-D13 | `CosmFoundry.Vessel.DamageModeRollback` | L4 脚本/回滚矩阵 | `cosm.RigidBody.DamageWindow 1/0` 跑 `HardContact/RepeatImpact/LocalFracture/BraceRetainsBranch/FractureFleetRoundTrip/StructuralLoads` 记录 PASS 与差异；`0` 时不得残留损伤/缓存串扰 | PASS（T4：`RunRigidBodyRollback.ps1` 4/4 行，基线 8/8、`FixedStep=0` 2/2、`Solver=0` 2/2、`DamageWindow=0` 6/6；见 [T4 验证](../Verification/T4_RIGID_BODY_PERF_ROLLBACK_2026-12-24.md)） |

### 4.5 L4 性能与后台规模（新增补充）

| ID | 测试名（拟定） | 层级/文件 | 场景与判据 | 状态 |
|---|---|---|---|---|
| RB-P01 | `CosmFoundry.Multibody.ScalePerformance`（已有） | L0 | 20/100/500 部件纯核心 p99 `≤0.5/2.0/8.0 ms`，CSV 同时输出 mean/p50/p95/p99/max、能量/动量误差 | 已有 |
| RB-P02 | `CosmFoundry.Performance.BackgroundSwarmNoSolve` | L4 新性能命令或 `CosmPerformanceScenarios.cpp` | 10k 后台记录/休眠船下跑手动受控船，确认 `cosm.physics.bodies/islands/contacts/solver_iterations` 不随后台数增长（只统计活跃岛）；`manual_integration_ms` p95 不劣于基线 `+5%` | PASS（T4：PERF-014A/014，10k 记录，p95 0.022702→0.019003 ms ≤ 预算 0.023837 ms；见 [T4 验证](../Verification/T4_RIGID_BODY_PERF_ROLLBACK_2026-12-24.md)） |
| RB-P03 | 渲染实验室开销 | L3/L4 | `RigidBodyLab` 仅测试场景，记录 60 帧渲染/物理步耗时与 `CosmPerf` 指标；不进入默认 `ManualScale` 场景 | 待后续（Lab 已交付且不进入 `ManualScale`；60 帧 `CosmPerf` 采样未纳入 T4 验收） |

## 5. Rigid Body Lab 设计

### 5.1 形态与开关

- **载体**：仅开发/自动化使用的测试场景或 Actor，例如 `Source/CosmFoundry/Private/Lab/CosmRigidBodyLab.cpp/.h`（不进入插件纯核心）；通过以下任一方式开启：
  - 启动参数 `-CosmRigidBodyLab`（推荐，直接进入专用空场景/高轨无地形干扰区）；
  - 控制台命令 `CosmRigidBodyLab [station=all|fall|thrust|top|rcs|pad|dock|contact|damage|handoff]`；
  - CVar `cosm.RigidBody.Lab` 默认 `0`（显示实验室 HUD/重置等只在该模式生效）。
- **场景**：固定相机机位（可切换 station 1–9），深色背景/网格参考线，固定 1/120 s 物理步与 `Substeps=2`；可按 `Space` 暂停/单步，`R` 重置全部站点，`1..9` 切换站点，`L` 切换 legacy/新路径对照（仅实验室内部开关，不写全局配置）。
- **UI 文案**：英文标签（遵循项目界面约定）：`RIGID BODY LAB`、`STEP`、`ALPHA`、`KE`、`P`、`L`、`RESIDUAL`、`CONTACTS`、`ISLANDS`、`DAMAGE`、`REACTION` 等。
- **不污染生产**：不写入主存档，不改变控制器输入、导航或正常 Play 模式；测试结束 `ON_SCOPE_EXIT` 销毁 Lab Actor/停止计时并恢复 CVar。

### 5.2 站点与解析验收

| 站点 | 场景 | 可视化/读数 | 自动判据 | 对应测试 |
|---|---|---|---|---|
| 1 `FALL` | 四列自由落体：四条相同轨迹分别以 30/60/144/240 Hz 名义帧率驱动 `FCosmVesselFixedStepClock` 累加器，再以同一固定 1/120 s 步推进刚体；地面标尺 + 落点投影。旁边可选 legacy 变步长列作对照 | 每列 `steps`、`alpha`、`z(t)`、落点误差 | 固定步四列在相同模拟时间 `steps` 相同、位置/速度差 `<1e-9`（与 RB-T08/RB-T10 一致）；legacy 列偏移明显 | RB-T08 / RB-T04 已有 |
| 2 `THRUST` | 偏心推力：对称双体 Weld 合并为一个簇；只在 A 体质心施加 `F=(0,0,4·m_A)`；参考标尺显示 COM 直线轨迹与预测 `α=I⁻¹(r×F)`；另有施加纯力偶为 0 对照组 | `a_com=F/m`、`α_meas` vs `α_pred`、`KE/P/L`、簇数 | `a_com` 与 `α` 相对误差 `<0.2%`；无外部力偶时 L 变化与 `r×F·dt` 一致；P 与 `F·dt` 一致 | RB-T?（S26 偏心推力核心已测，Lab 为可视/集成） |
| 3 `TOP` | 无力矩非对称陀螺：刚体 `I=diag(1,2,3)`，初始 `ω` 接近中间轴（如 `(0.1,0.5,1.0)`），无外力矩；拖尾显示惯量/角速度矢量与主轴能量交换；显示 L/E 实时曲线 | `L`、`E` 相对初值误差、`|q|=1`、章动包络 | 10 s 内 `L/E` 相对误差 `<1e-8`，四元数归一 `<1e-9`；可切换 `cosm.RigidBody.FixedStep 0` 对照 | 已有 `Vessel.RigidBodyGyroscopic` + 新 L3 |
| 4 `RCS` | 点冲量/RCS：静止刚体在 COM 偏移硬点 `r` 施加瞬时冲量 `J`；随后无外力自由滑行/旋转；再施加反向成对冲量检验动量守恒；真实 `AVessel` 站点可选 RCS 短喷 | `Δv_meas/Δv_pred`、`Δω_meas/Δω_pred`、`P/L` | 单次冲量误差 `<1e-9`（核心）/真实 RCS `<1e-4`；反向成对后 P/L 回到初值 `≤1e-8` | 已有核心测试 + 新 RB-D10 |
| 5 `PAD` | 旋转发射台同步：自转天体表面/发射台静止船，1×/100× 时间与 origin rebase；接触点固定于台面，显示 `SurfaceVel=ω×r` 与船体系相对速度；关闭 `cosm.PlanetRotation` 对照 | 台面漂移、相对速度、接触数、rebase 次数、落点 | 4 s 漂移 `<1 cm`，接触连续一次，`cosm.RigidBody.Solver=1/0` 均可复现；越界/穿透不炸 | 新 RB-T10 + G2 测试 |
| 6 `DOCK` | 分离/对接：两个刚性簇由 Docking 硬关节锁定（合并且解包）；随后 `ReleaseJointWithImpulse` 成对反向冲量解除约束；轨迹显示两条质心轨迹与相对速度，HUD 显示前后 P/L | `P_before/after`、`L_before/after`、`relativeSpeed`、`jointCount` | 锁定后同簇运动；解锁前后质量/P/L 误差 `≤1e-8`；相对速度增量 `=J(1/m_A+1/m_B)`（解析值 `1e-9`） | 已有 `DockingReleaseImpulse` + Lab |
| 7 `CONTACT` | 接触与闭环：地面球弹跳（`e=0/0.5`）、斜面静/动摩擦、四腿软接触/发射台支撑、3 体硬支撑杆闭环；显示接触点数、总法向冲量、残差 | `contacts`、`normalImpulse`、`maxPen`、`restitution`、`energy` | 球反弹速度比 `e`（误差 `1e-6`）；斜面临界角；闭环无自增能（`≤1+1e-4`，残差 `<1e-5`） | 已有 `Contact.*`/`Multibody.HardLoop` |
| 8 `DAMAGE` | 持续过载时间窗 vs 短脉冲：两套相同小堆叠，A 施加单步 1.6x 脉冲（不瞬断，显示 envelope 衰减与 D 小增量），B 持续 1.3x 过载至 `D>=1` 断裂；再展示 2.0x 瞬断与解锁冲量；显示每个关节 `U_raw/U_env/D` 与断裂边 | `U_raw`、`U_env`、`D`、`failed`、`splitErr` | 短脉冲不失效；持续过载在时间窗内失效；瞬断立即；`DamageWindow=0` 时 A 也立即断（对照列）；断裂质量/P/L `≤1e-8` | 纯核心已有 + 新 RB-D09 |
| 9 `HANDOFF` | 手动↔rails：真实 `AVessel` 100 次 Toggle + origin rebase + 183 天滑行；显示每次切换前后状态、轨道根数、时间与纠偏量；不进入正常存档 | `cycle`、`maxDrift`、`rebaseCount`、`t=183d`、`orbits` | 100 次切换 `drift<1 cm`、无 NaN；183 天 `r/v` 有界且相位推进；rebase 与 `ToUniverseM` 一致 `<2 cm` | 已有 `RailsHandoff100` + 新 RB-D12 |

> Lab 首版优先实现 `FALL`、`THRUST`、`TOP`、`RCS`、`PAD`、`DAMAGE` 六个站点与只读 HUD，`DOCK`/`CONTACT`/`HANDOFF` 可在同一 Lab 框架内复用已有核心测试夹具；不阻塞自动化回归。

### 5.3 自动化入口

- `CosmFoundry.Rendered.RigidBodyLab`（`-RenderedGame`）：启动 Lab（默认全部站点或环境变量指定），推进固定模拟时长（例如每站 2 s / `TOP` 5 s / `HANDOFF` 可配短循环），断言站点指标与关键不变量；固定相机截图保存到 `Saved/Screenshots/RigidBodyLab/<station>_<step>.png`，并在日志输出路径；不在未渲染 `-nullrhi` 模式运行。
- `Scripts/Test/RunRigidBodyLab.ps1`：可选一键脚本（`-EngineRoot`、`-BuildFirst`、`-Station`、`-Static` 可选），先跑 `CosmFoundry.Vessel.*`/`Contact.*`/`Multibody.*`/`Damage.*`，再跑 `CosmFoundry.Rendered.RigidBodyLab`，失败时保存日志到 `Saved/Logs/RigidBodyLab-*.log`；与既有 `RunSurfaceParity.ps1` 风格一致。
- `CosmPerf` 指标建议：`cosm.physics.ke_j`、`cosm.physics.linear_momentum_kgmps`、`cosm.physics.angular_momentum_kgm2ps`、`cosm.physics.frame_alpha`、`cosm.physics.fixed_steps`、`cosm.physics.islands`、`cosm.physics.sleeping_islands`、`cosm.physics.damage_max`、`cosm.physics.fractures`（与 S25/S27 现有计数并列，由 Lab/Actor 可选写入；默认路径不增加热开销）。

## 6. 解析参考与测试公式

### 6.1 半隐式平动与固定步

`AdvanceTranslationSymplectic` / 求解器无约束单步：`v_{n+1}=v_n+a h`，`x_{n+1}=x_n+v_{n+1}h`，`h=1/120`。解析：
`v_n = v_0 + n a h`，`x_n = x_0 + n v_0 h + a h^2 n(n+1)/2`（注意不是 `n²/2`，半隐式多出 `n h²/2` 项；测试必须按离散式对照，不能直接与连续解析混淆）。

### 6.2 无力矩非对称刚体

局部惯量 `I=diag(Ix,Iy,Iz)`，欧拉方程 `I ω̇ + ω × (Iω)=0`，姿态 `Ṙ=R [ω]×`。惯性系角动量 `L=R Iω`、转动动能 `E=½ω·Iω` 守恒；四元数 `|q|=1`。章动/翻转测试以 `L`、`E` 相对误差与主轴能量交换特征判定，初始绕中间轴附近释放。

### 6.3 点冲量

在 local 点 `p` 施加局部冲量 `J`：`Δv_com = J/m`，`Δω_local = I_local^{-1} ((p-c) × J)`，参考原点速度增量 `Δv_ref = Δv_com - Δω × c`（世界系为 `R` 旋转）。成对反向冲量在同一点 `p` 施加 `+J/-J` 时，总线动量不变，关于任意固定点的总角动量不变（锚点重合条件）。

### 6.4 柔性关节/弹簧-阻尼与悬臂

- 双体弹簧-阻尼：`μ q̈ + c q̇ + k q = 0`，`μ=m_A m_B/(m_A+m_B)`，`ω_n=√(k/μ)`，`ζ=c/(2√(kμ))`，欠阻尼解析 `q(t)=q_0 e^{-ζω_n t}(cos ω_d t + ζ/√(1-ζ²) sin ω_d t)`，`ω_d=ω_n√(1-ζ²)`；测试覆盖初始位移/速度、振幅单调衰减、能量耗散。
- 悬臂（软关节，根固定）：节点锚点平动刚度 `k_t`、角刚度 `k_θ`，端点 `L` 处法向力 `F` 的静平衡：`y_tip ≈ -F/k_t - F L²/k_θ`，`θ ≈ -F L/k_θ`；动力学上过阻尼快速收敛、卸载无自增能。与 P1 `ComputeSectionLoads` 的悬臂 `M=F·L` 对照。

### 6.5 支撑杆/闭环

3 体（pod 900 / tank 400 / engine 200），两主关节 + pod→engine 支撑杆，刚度按 P1 `K_t=Strength/Length`、`K_r=Strength`；静态需求 10 m/s² 下 P1 与多体解应一致：pod-tank **4488.94 N**、tank-engine **488.94 N**、brace **1511.06 N**；pod-tank+brace=**6000.00 N**、tank-engine+brace=**2000.00 N**，残差 `≤1e-4`。硬闭环 3 杆零外载动能不增、残差 `<1e-5`。

### 6.6 损伤

- 持续包络：`U_env(n) = max(U_raw(n), U_env(n-1) e^{-h/τ})`，`D += (U_env-1) h / T_over`（`U_env>1`），`U_raw ≥ U_inst` 或 `D ≥ 1` 失效。
- 冲量：`D += max(0, U_raw-1) G_imp`（`bImpulse=true`）；参数默认 `τ=0.15 s, T_over=0.20 s, U_inst=2.0, G_imp=0.5`。测试以实际配置参数写断言，不把默认值当普适物理常数。

### 6.7 旋转发射台/地表同步

台面点惯性速度 `v_surf = v_center + ω_body × r`（r 为从天体中心到该点的向量，`ω_body` 为天体自转角速度）/相对于天体固连系为零。船体系接触点相对表面速度 `v_rel = v_body + ω_ship × r_local - v_surf`；静止要求 `v_rel≈0` 且接触法向支撑抵消重力/向心项；origin 仅平移渲染坐标，`ToUniverseM(ActorLocation)` 应与内部 universe 坐标一致（误差 `≤2 cm`，既有基线）。

## 7. 交付分阶段计划

| 阶段 | 内容 | 交付物 | 验收 |
|---|---|---|---|
| T0（本轮） | 设计文档、覆盖盘点、缺口、容差与 Lab 规格 | 本文档 + `Docs/README.md` 链接 | 文档评审通过 |
| T1（已完成，2026-12-24） | RB-T08 插值纯函数、RB-C08/C09/C10、RB-M15..M20 | `CosmRigidBody.h/.cpp`（仅新增插值函数）、`CosmMultibody.h/.cpp`（仅新增接触反力账本字段与统计）、`CosmContactSolverTest.cpp`、`CosmMultibodyTest.cpp`、`CosmRigidBodyTest.cpp` | L0 全测通过；Editor 223/223 全量通过；Baseline+Flight 68/68、RenderedGame 3/3、ManualScale 1/1、smoke/Monitor PASS；见 [T1 验证](../Verification/T1_RIGID_BODY_CORE_TESTS_2026-12-24.md) |
| T2（已完成，2026-12-24） | RB-T09/T10、RB-D09..D12 | `CosmRigidBodyGameplayTests.cpp`、`CosmS27FlightTests.cpp`/`CosmHullDamageTests.cpp`/`CosmLandingGuidanceTests.cpp` 新增场景；`AVessel` 只读渲染状态 getter 与 legacy 非零 COM 自由飞行动量一致性校正（API 只增不改） | Baseline+Flight 74/74 全量通过；Editor 223/223、RenderedGame 3/3、ManualScale 1/1、smoke/Monitor PASS；三条回滚线 `FixedStep=0` 2/2、`Solver=0` 2/2、`DamageWindow=0` 4/4；见 [T2 验证](../Verification/T2_RIGID_BODY_GAMEPLAY_2026-12-24.md) |
| T3（已完成，2026-12-24） | `ACosmRigidBodyLab` 九站点/固定相机/HUD/开关、`CosmFoundry.Rendered.RigidBodyLab`、`RunRigidBodyLab.ps1`、截图 | `Source/CosmFoundry/Private/Lab/CosmRigidBodyLab.*`、`CosmRigidBodyLabTests.cpp`、`RunRigidBodyLab.ps1`、验证文档与截图样例 | Lab 九站点 9/9 PASS、9 张截图落盘；`RunRigidBodyLab.ps1` 核心 77/77 + 渲染 1/1；Editor 223/223、Baseline+Flight 74/74、RenderedGame 4/4、ManualScale 1/1、smoke/Monitor PASS；见 [T3 验证](../Verification/T3_RIGID_BODY_LAB_2026-12-24.md) |
| T4（已完成，2026-12-24） | RB-P02 后台 Swarm 无求解断言；统一回滚脚本/矩阵；更新 `TESTS.md`/`STATUS.md` 与性能报告 | `CosmVesselActor.cpp` 活跃 bodies/islands 指标、`CosmPerformanceScenarios.cpp` `PERF-014A/014`、`RunRigidBodyRollback.ps1`、T4 CSV/验证文档 | RB-P02 1/1 PASS（10k 后台记录、bodies/islands=1、contacts/rows/iters=0、p95 0.022702→0.019003 ≤ 0.023837 ms）；回滚矩阵 4/4 行（8+2+2+6 全 PASS）；最终全量回归 Editor 223/223、Baseline+Flight 74/74、RenderedGame 4/4、ManualScale 1/1、Lab、smoke/Monitor PASS；见 [T4 验证](../Verification/T4_RIGID_BODY_PERF_ROLLBACK_2026-12-24.md) |

**每阶段提交要求**：代码、测试、`Docs/Verification/` 新验证记录、对应模块 `STATUS/TESTS` 更新；推送全部活跃分支并更新 `main`（与 S24–S27 流程一致）。

## 8. 风险与防护

1. **测试只证明测试夹具**：优先真实 `AVessel`/存档/世界步骤覆盖接入层；纯核心只验证数学。每层至少一个集成/回滚用例，不允许只靠手调 CVar。
2. **Unity 构建冲突**：新增匿名命名空间 helper 使用唯一前缀（如 `RBTest_`）或集中共享头；避免重名 `MakeSphereBody` 等。
3. **性能测试抖动**：性能断言取多次采样分位数，运行前检查/记录宿主负载；与功能测试分开；Lab 不纳入 `ManualScale`。
4. **渲染实验室不稳定**：固定相机/曝光/时间步/随机种子，截图只作为记录不参与像素断言（或仅做确定性指标断言）；关闭 `-nullrhi` 时跳过渲染部分。
5. **测试污染存档/全局状态**：临时槽位与 CVar 必须 `ON_SCOPE_EXIT` 清理；Lab 不自动保存；读档测试在独立场景步骤完成。
6. **测试改变生产行为**：新接口只读或测试专用，不改变 `AVessel` 公共 API 签名、默认物理路径、存档 schema；回滚 CVar 保持可切换。
7. **新测试拖慢全量回归**：L0 测试毫秒级；L2 每项 ≤10–20 s；Lab/Rendered 仅在 `-RenderedGame` 或脚本运行，不加入 `Baseline+Flight` 过滤。

## 9. 验收清单（测试设计完成时）

- [x] 本文档评审通过并可由 `Docs/README.md` 到达。
- [x] 缺口 G1–G12 均有明确归属阶段、测试名与量化判据（已在上表对应）。
- [x] T1/T2 新增测试可在不改变默认游戏行为的前提下通过 `RunTests.cmd` 运行。
- [x] Rigid Body Lab 站点 1–9 的物理量、解析公式、相机/HUD 文案与截图路径确定。
- [x] 每项测试给出解析/守恒判据与容差，未知/估算参数均有出处或显式标记。
- [x] 回滚矩阵覆盖 `cosm.RigidBody.FixedStep=0`、`Solver=0`、`DamageWindow=0`。
- [x] 所有测试输出可定位、可重跑、确定性与性能口径与既有 S24–S27 验证文档一致。
