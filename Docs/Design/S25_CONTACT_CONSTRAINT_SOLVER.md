# S25 接触与约束求解器设计（2026-12-23）

> 状态：S25 已完成并通过全量回归，见 [S25 验证](../Verification/S25_CONTACT_CONSTRAINT_SOLVER_2026-12-23.md)；S26–S27 待实施。
> 关联：[刚体物理系统完善方案（S24–S27）](../Refactor/RIGID_BODY_PHYSICS_PLAN_2026-12-23.md) · [耦合程度审计](../Refactor/RIGID_BODY_COUPLING_AUDIT_2026-12-23.md) · [S24 验证](../Verification/S24_FIXED_STEP_RIGID_BODY_CORE_2026-12-23.md)

## 1. 目标与边界

S25 在 S24 的固定步累加器和 `FCosmVesselRigidBodyState` 之上，新增纯核心的接触几何与约束求解层，并把手动飞行的地形接触（着陆腿足端、机腹/发射台支撑）迁移到新求解器；旧 `CosmRecovery::SolveGear` 与腹部弹簧/速度后处理路径保留为 CVar 回滚和参考实现，不删除现有公开 API。

本阶段不做：多刚体岛屿/柔性关节/闭环（S26）、持久损伤时间窗与断裂重构（S27）、箱-箱 SAT/GJK 通用凸体窄相（留待后续接触迁移扩展；S25 覆盖球/盒对平面与球对球/球对盒的解析窄相）。

## 2. 纯核心模块

### 2.1 `CosmContact.h/.cpp`

- `FCosmContactMaterial`：静摩擦 `FrictionStatic`、动摩擦 `FrictionDynamic`、恢复系数 `Restitution`、软接触刚度 `StiffnessNPerM`（N/m）和阻尼 `DampingNsPerM`（N*s/m）；`StiffnessNPerM <= 0` 为硬接触。`CombineMaterials` 使用静/动摩擦几何平均、恢复系数取较小值；软参数由调用方显式给出，避免跨部件隐式放大。
- `FCosmContactPoint`：稳定 `FeatureId`、体 A/B 局部锚点（`PointLocalM` / `PointLocalBM`）、初始分离量；求解器在子步内按局部锚点与当前姿态重算分离量。静态平面接触只使用体 A 局部锚点。
- `FCosmContactManifold`：`BodyA`/`BodyB`（`INDEX_NONE` 表示静态地形/平面）、法线（从 B 指向 A，平面自由空间在 `dot(x,n) >= PlaneOffset` 一侧）、`PlaneOffset`、静态表面角速度（用于地表共转速度 `ω_surf × point`）、材料、点列表（最多 4 点）。
- 解析窄相：
  - `MakeSpherePlaneManifold`：球-平面，1 点；
  - `MakeBoxPlaneManifold`：盒-平面，取最深最多 4 个顶点，保留顶点特征 ID；
  - `MakeSphereSphereManifold`：球-球，法线由 B 指向 A，1 点；
  - `MakeSphereBoxManifold`：球-盒，最近点解析，1 点。
- 平面法线定义与地形适配层一致：地面在 `dot(x,n) < PlaneOffset` 一侧，穿透时分离量为负。

### 2.2 `CosmConstraintSolver.h/.cpp`

- `FCosmConstraintSolverOptions`：
  - `SubstepsPerStep = 2`（默认 2 子步，120 Hz 模拟步对应 240 Hz 等效）；`VelocityIterations = 6`；`PositionIterations = 2`。
  - `PenetrationSlopM = 0.005`；`PositionCorrectionBeta = 0.2`；`MaxPositionCorrectionM = 0.2`。
  - `RestitutionVelocityThresholdMps = 0.5`；`StaticFrictionVelocityThresholdMps = 0.05`。
  - `bWarmStart = true`。
- `FCosmConstraintSolverCache`：按 `FeatureId` 缓存每个接触点上一固定步/子步的累计法向与切向冲量；每个固定步结束只保留仍活跃的接触缓存，接触清除/拓扑变化由适配层 `Reset()`。
- `FCosmConstraintSolver`：接收 `TArray<FCosmVesselRigidBodyState*>` 与接触流形，`Step(StepSec, Manifolds, ExternalAccel, ExternalTorque, bApplyAeroDamping, Cache)` 在内部执行 `N` 个子步：
  1. 施加外部加速度到参考原点速度；记录子步接触前的事件速度；
  2. 对活跃接触点做 warm start（法向 + 切向世界冲量）；
  3. 顺序冲量迭代求解法向/切向行：
     - 硬接触：`Jv + b >= 0, λ_n >= 0`，恢复系数偏差只在接近速度超过阈值时生效；`b = e * vn0`；累积法向冲量限幅 `λ_n >= 0`；
     - 软接触：`γ = 1/(h d)`、`b = (k/d) C`、`Δλ = -(Jv + b + γ λ)/(K + γ)`（`k = StiffnessNPerM`, `d = DampingNsPerM`, `C` 为当前分离量），隐式阻尼、静/动摩擦锥限幅 `|λ_t| <= μ λ_n`；软接触不启用位置纠偏，以保留悬挂压缩；
     - 有效质量 `K = 1/m + (r × n)·I⁻¹(r × n)`（双体相加，局部惯量计算）；冲量通过 `FCosmVesselRigidBodyState::ApplyImpulseAtPointLocal` 一致地更新参考原点速度与局部角速度。
     - 切向使用法线正交基的两维摩擦冲量，按当前滑移速度选择静/动摩擦系数，累积向量限幅；参考地面/静态表面速度。
  - 6-DOF 硬/软行基础：`FCosmConstraintRow` 支持线性/角向、双边/单边、硬/软标高及 `BlockGroup`；`CosmAddFixedJointRows` 生成锚点 3 平动 + 3 转动硬行，同一 `BlockGroup` 的双边硬行由求解器组装成有效质量块（固定关节为 6×6 块）一次高斯消元求解，消除偏置锚点与惯量耦合导致的标量 PGS 慢收敛；软行与单边行继续逐行 PGS。行冲量跨子步保留在 `AccumulatedImpulseNs`。
  4. 位置积分（参考原点 `x += v_ref * h`），随后 `AdvanceRotation(ExternalTorque, bApplyAeroDamping, h)` 积分外部力矩、陀螺项与姿态；
  5. 硬接触位置纠偏（NGS/split 风格）：按局部锚点重算穿透，对超过 `PenetrationSlopM` 的穿透用与速度冲量相同的有效质量计算位置修正冲量，只改位置/姿态、不改物理速度，迭代 `PositionIterations` 次；不把纠偏量计入载荷/冲量；
  6. 记录每点本子步最终累计冲量、总冲量、最大穿透、活跃接触与首个接触事件（子步、法线、局部锚点、点速度、表面速度、体参考速度），更新 cache。
- 能量/动量：硬接触恢复系数导致的法向速度翻转有解析解；软接触隐式弹簧-阻尼在每个子步数值耗散不增能；求解器内部不依赖 `UWorld`/`AVessel`。

## 3. AVessel 地形接触迁移

- 新增 CVar `cosm.RigidBody.Solver`（默认 `1`，置 `0` 回退 S24 旧接触路径）和 `cosm.RigidBody.Substeps`（默认 `2`）。
- 仅当 `bUseGroundContact && CVarRigidBodySolver != 0 && 最近接触间隙 <= 2.0 m` 时走新求解器；位于 2 m 激活带之外（含真空/轨道手动飞行）保持原有路径并在进入旧路径时清空 warm-start 缓存，避免改变不涉及接触的基线数值。
- 适配层构造地形流形：
  - 所有着陆腿足端（`LegTipLocalM`）组成一个流形，平面法线为当前径向 `Up = Position/|Position|`、平面偏置为 `GroundContactRadiusM`；
  - 机腹/发射台支撑作为原点局部锚点（`FVector::ZeroVector`）的流形，偏置为 `GroundContactRadiusM + (bGear ? BellyClearanceM : GroundContactOffsetM)`；
  - 接触点全部保留在流形中（即使当前分离量为正），由求解器每个子步按局部锚点和姿态判断活跃，避免高速下落跨步漏检；支撑腿和机腹使用不同特征 ID。
- 软参数映射（保持现有 `SolveGear` 平衡与接触手感）：
  - 腿：每足 `k_acc = 60 * 0.45 / NLegs`、`c_acc = 15.5 * 1.35 / NLegs`；求解器 `StiffnessNPerM = MassKg * k_acc`、`DampingNsPerM = MassKg * c_acc`，`FrictionStatic = FrictionDynamic = 0.8`，`Restitution = 0`；
  - 机腹/发射台：`k_acc = 60`、`c_acc = 15.5`，`StiffnessNPerM = MassKg * 60`、`DampingNsPerM = MassKg * 15.5`，摩擦 0.8；
  - 地形表面速度：`StaticSurfaceAngularVelocity = BodyAngularVelocity`，求解器对静态平面使用 `ω_surf × PointWorld` 作为地面目标速度，与旧 `OverGround`/`RelativeSpin` 等价。
- 外力/力矩注入：固定步开始时的力账本（重力/发动机/RCS/气动，以及提前采样的 SAS 控制力矩）作为外部加速度/局部力矩传给求解器；接触点输出总冲量用于向 `FCosmForceLedger` 写入 `Gear`/`Contact` 行（力 = 冲量 / SimSeconds），并更新 `OnTerrainContact`、`LastTerrainContactMps`、`LastSurfaceContactMps`、`ApplyContactDamage`、`ImpactAccelLocalMps2` 与 `bTouchingTerrain` 事件契约；结构断裂/子船生成仍在固定步边界执行。
- `FCosmVesselContactCache`（或 `FCosmConstraintSolverCache`）保存在 `AVessel` 上，地面接触清除、装配/分级/断裂、状态重置时清空 warm start。
- 接触损伤/事件发生时机：求解器每子步在施加接触冲量前记录首个活跃点的表面相对速度和体参考速度；首个接触事件按旧路径规则触发一次，多个足端同时接触时优先取接近速度最大的足端，gear 优先于机腹。

## 4. 测试与验收

纯核心单测（新增 `CosmContactSolverTest.cpp`）：

1. 球-平面/盒-平面/球-球/球-盒解析窄相几何（分离量、法线、最多 4 点、特征 ID、无接触返回空流形）。
2. 单点恢复系数：`e=0.5` 对 `-10 m/s` 法向入射反弹速度解析；阈值以下不反弹；`e=0` 停住；能量不增。
3. 斜面静/动摩擦：`tanθ < μ_s` 保持静止；`tanθ > μ_s` 滑动加速度符合 `g(sinθ - μ_d cosθ)`；区分静/动摩擦系数。
4. 双球堆叠静置 10 s（球-球 + 球-平面 + warm start + NGS）：穿透/漂移有界、稳定不爆。
5. 四足软接触落地：120 Hz（1 子步）与 240 Hz（2 子步）峰值压缩与总法向冲量差 <2%；平衡压缩符合 `g / (60*0.45)`；无自增能。
6. 软接触单自由度静平衡：`δ = mg/k`；硬接触 NGS 无穿透超限且不改速度（split impulse 不注入能量）。已实现为 `CosmFoundry.Contact.SoftEquilibriumAndNgs`，并附带 `CosmAddFixedJointRows` 的 6-DOF 块行残差（`<1e-6`）检查。
7. `ApplyImpulseAtPointLocal` 使用紧容差（不再被 `FVector::IsNearlyZero()` 默认 1e-4 阈值吞掉小冲量），保证静止接触平衡与块求解小修正正确生效。

玩法/全量回归（同 S24 门槛）：Editor 全量、`Baseline+Flight` 65 项（含 Landing/PadStability/FourLegSupport/HardContact/RepeatImpact/CoastForecast）、RenderedGame 3 项、ManualScale、AutoTransfer smoke、FlightMonitor；另加 `cosm.RigidBody.Solver=0` 回滚抽测。

## 5. 分阶段实施顺序

1. 纯核心 `CosmContact.*`、`CosmConstraintSolver.*` 与纯核心单测；
2. `AVessel` 新接触路径 + CVar + 事件/账本适配；
3. 校准四足/机腹参数与回归，必要时调整迭代/子步/摩擦阈值；
4. 文档、验证记录、全量回归、提交推送。
