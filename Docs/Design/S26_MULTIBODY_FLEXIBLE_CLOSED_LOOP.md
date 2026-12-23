# S26 多刚体、柔性连接与闭环设计（2026-12-23）

> 状态：已完成并通过全量回归，见 [S26 验证](../Verification/S26_MULTIBODY_FLEXIBLE_CLOSED_LOOP_2026-12-23.md)；S27 待实施。
> 关联：[刚体物理方案](../Refactor/RIGID_BODY_PHYSICS_PLAN_2026-12-23.md) · [耦合审计](../Refactor/RIGID_BODY_COUPLING_AUDIT_2026-12-23.md) · [S25 设计](S25_CONTACT_CONSTRAINT_SOLVER.md) · [S25 验证](../Verification/S25_CONTACT_CONSTRAINT_SOLVER_2026-12-23.md)

## 1. 目标与边界

S26 在 S24 刚体状态和 S25 接触/约束求解器之上，新增纯核心多刚体层 `CosmMultibody.h/.cpp`，把单刚体手动飞行扩展为可组合的刚体簇、柔性关节、铰链/滑块/球铰、支撑杆闭环、对接/解锁约束、岛屿与休眠，以及按体/按关节归集的力账本和反力估计。

本阶段不做多船全量游戏级多体迁移与存档格式扩展（S27 继续）：`AVessel` 的普通焊接整船默认仍走 S24/S25 的单刚体快速路径（符合“仅含非刚性关节/分离器/支撑杆闭环/对接口时才启用多体”的路由原则）；S26 先把多体核心、约束行生成、静态闭环对照、对接/解锁冲量与休眠行为做成可测试、可复用的纯核心，并在 `FCosmJoint` 与对接代码中预留转换/接入入口。

## 2. 数据模型

### 2.1 `FCosmJoint` 扩展（`CosmStructure.h`）

在既有 `CosmStructure::FCosmJoint` 末尾追加向后兼容字段（默认保持既有刚接语义）：

- `ECosmJointType Type`：`Weld`（默认）、`FlexibleWeld`、`Revolute`、`Prismatic`、`Spherical`、`Docking`、`Brace`、`DecouplerLocked`。
- `FVector LocalAxis = FVector::UpVector`：铰链/滑块自由轴（部件局部系）。
- `double StiffnessNPerM = 0`、`DampingNsPerM = 0`、`AngularStiffnessNmPerRad = 0`、`AngularDampingNmsPerRad = 0`：柔性关节估算参数；0 表示刚接/未配置。
- `bool bLocked = true`：铰链/滑块锁定开关（锁定后按刚接处理），也用于分离器锁止。
- `bool bBrace = false`（既有）与 `bStrut = false`（既有）继续由 `BuildGraph` 填充；`Type = Brace` 标记闭环支撑杆边。

既有结构载荷、断裂和存档路径只读原有字段，新字段不改变默认行为。

### 2.2 `FCosmMultibodyJoint`（多体运行时关节）

- `Id`、`BodyA`/`BodyB`（`Bodies` 索引）。
- `Type`、`AnchorLocalAM/BM`（体局部锚点，米）、`AxisLocalA/B`（局部自由轴）。
- `StiffnessNPerM/DampingNsPerM`、`AngularStiffnessNmPerRad/AngularDampingNmsPerRad`（软约束参数）。
- `bLocked`、`bClosedLoop`（Brace 闭环边）、`RestRelativeRotation`（A 局部下的 B 静止相对姿态，用于柔性角向弹簧）。
- 构造辅助：`MakeWeld/MakeFlexibleWeld/MakeRevolute/MakePrismatic/MakeSpherical/MakeDocking/MakeBrace`；`Add*Joint` 自动填充 `Id` 与初始 `RestRelativeRotation`。

### 2.3 岛屿与休眠

- `FCosmMultibodyIsland`：`Bodies`、`Joints`、`Contacts`（索引）、`bSleeping`、`LowMotionSec`、`MaxLinearSpeedMps`、`MaxAngularSpeedRadPerSec`。
- `BuildIslands(Manifolds)` 用并查集按关节与接触流形合并刚体；顺序由最小 Body 索引决定（不依赖 `TMap` 遍历），保证确定性。
- 休眠：岛屿内所有刚体线速度/角速度低于阈值并持续 `SleepDelaySec`（默认 0.5 s）后整岛休眠；休眠岛跳过外部载荷与约束求解并清零速度；外部加速度/力矩、接触或 `WakeBody/WakeAll` 唤醒。`bEnableSleeping` 可关闭（静态/测试场景可显式禁用）。

## 3. 刚性簇合并

- 由 `Weld`、`Docking`、`DecouplerLocked`（且 `bLocked=true`）连接的一组刚体在固定步前合并为一个 `FCosmVesselRigidBodyState` 簇，求解后按刚体相对位姿解包回原刚体：
  - `m = Σ m_i`，`c = Σ m_i c_i / m`（体局部，选簇内首体为参考原点）；
  - `I_C = Σ(R_rel_i I_i R_rel_iᵀ + m_i[(d_i·d_i)E − d_i d_iᵀ])`，`I⁻¹` 过滤奇异；
  - 线动量与关于簇质心的角动量守恒：复合参考原点速度由总动量与复合角速度恢复 `v_ref = v_com − ω × R c`。
- 簇外载荷汇总：每个原始刚体的 `m_i a_i` 平移力与 `Torque_i` 汇总到簇质心，产生簇的质心加速度与关于质心的力矩；均匀重力自动给出零内力/零力矩。
- 合并后跨簇的柔性/铰链/滑块/球铰/闭环关节重新映射锚点、轴与静止相对姿态；簇内刚性边不生成约束行（按 S12 P1 账本继续负责内部载荷）；`RigidClusterCount` 记录归约后刚体数。

## 4. 关节约束行生成与多体求解

`FCosmMultibodySystem::BuildJointRows` 把运行时关节转成 S25 `FCosmConstraintRow`：

| 类型 | 约束行 |
|---|---|
| `Weld` / `Docking` / `DecouplerLocked` | 6 条硬双边行（3 线性 + 3 角向，同一 `BlockGroup` 6×6 块求解，未合并时使用） |
| `FlexibleWeld` | 3 条线性软行 + 3 条角向软行；线性软行用锚点实时分离量（`bUseAnchorPositionError`），角向软行由相对静止姿态误差驱动 |
| `Revolute` | 3 条线性硬行（锚点）+ 2 条角向硬行（垂直于世界系铰链轴）；`bLocked` 时追加自由轴角向硬行（轴向锁定） |
| `Prismatic` | 3 条角向硬行（相对姿态锁定）+ 2 条线性硬行（垂直世界系滑轴）；`bLocked` 时追加滑轴线性硬行（轴向锁定） |
| `Spherical` | 3 条线性硬行（锚点）；转动自由 |
| `Brace`（闭环） | 锚点连线方向的 1 条标量行；`StiffnessNPerM > 0` 为软行，否则硬行，支持与主关节/其他支撑杆闭环共同迭代 |

- 硬行按关节分配 `BlockGroup`，同类硬行（3/5/6 行）由 S25 求解器的有效质量块高斯消元求解；软行逐行 PGS。
- 线性软行使用实时锚点分离量：`PositionErrorM` 在求解器每个子步按 `A.Att*(AnchorA) - B.Att*(AnchorB)` 投影到行轴计算（`FCosmConstraintRow::bUseAnchorPositionError`），避免跨子步冻结误差。角向软行误差由 `RestRelativeRotation` 与当前相对姿态计算为世界旋转向量并向行轴投影（符号约定：A 相对 B 沿 +Axis 正误差时给 A 负向弹簧冲量）。
- 每个模拟步使用 S25 `FCosmConstraintSolver` 的 `SubstepsPerStep = 2`（可配 1..4）、速度迭代与 NGS 位置纠偏；刚性簇/多体行/接触流形共享同一子步循环。

## 5. 对接、解锁与分离

- 对接：`MakeDockingJoint` 用端口局部位置与相对姿态构造 `Docking` 硬关节（跨簇时 6×6 块行）；`AVessel` 的 `FCosmDockingJoint` 仍保持当前权威状态与存读档格式，S26 在核心层提供显式 Docking 约束模型和从端口Offset/Rotation 转换的辅助函数，供 S27 合并与多体存档使用。
- 解锁：`ReleaseJointWithImpulse(JointIndex, ImpulseLocalA, bRemoveJoint)` 在关节锚点对 A 施加 `+J`、对 B 施加 `-J`（世界同一点等大反向），随后移除关节；线动量与关于任意固定点的角动量在锚点重合时解析守恒（误差 ≤1e-8）。`ApplyJointReleaseImpulse` 提供不依赖系统的纯函数形式，供对接/分离和测试复用。
- 分离/断裂的现有 `AVessel` 路径保持不变；S27 再把多体拆分、时间窗载荷与存档接入默认游戏路径。

## 6. 按体/按关节力账本

`FCosmMultibodyStepResult` 输出：

- `JointReactions[]`：每个关节的 `ForceOnAWorldN`、`TorqueOnAWorldNm`、`ForceOnALocalN`、`TorqueOnALocalNm`、`AxialN`、`ShearN`、`BendingNm`、`TorsionNm`、`PointWorldM`、`bActive`；由关节行末子步累计冲量除以子步时长 `h = StepSec / Substeps` 得到（位置纠偏不计入）。
- `BodyForces[]`：每个原始刚体的外部力/力矩、关节约束力/力矩、总力/力矩（世界系）；约束力矩按锚点相对质心的力臂与角向行纯力偶合成。
- `MaxResidualMps`、`RigidClusterCount`、`IslandCount`、`SleepingBodyCount`、总动能、总线动量/角动量。

静态闭环对照：用 3 刚体（pod 900 kg / tank 400 kg / engine 200 kg）、2 条柔性主关节 + 1 条闭环支撑杆，刚度按 P1 `ComputeSectionLoadsWithBraces` 的 `Kt = StrengthN / LengthM`、`Kr = StrengthN` 设置，根节点固定、非根节点施加 10 m/s² 需求；阻尼取过阻尼使系统快速静定。平衡后关节反力应满足：pod-tank + brace ≈ 6000 N，tank-engine + brace ≈ 2000 N，并与 P1 刚度解对照。

## 7. 测试与验收

纯核心新增 `CosmMultibodyTest.cpp`：

1. 刚性簇合并：质量/COM/惯量平行轴解析、线/角动量守恒解包一致。
2. 自由落体零内力：柔性连接双体同加速度自由落体，关节反力相对误差 `< 1e-6`。
3. 偏心推力力矩：对称双体刚簇对单体质心施加偏置加速度，复合角加速度满足 `α = I⁻¹(r×F)`，线加速度满足 `a = F/m`。
4. 双体弹簧-阻尼：自由双体相对坐标对 `ζ, ω_n` 解析解匹配与振幅单调衰减。
5. 闭环支撑杆静力：上述 3 体闭环与 P1 `BraceLoadSharing` 6000 N 静力对照。
6. 闭环无自增能：3 体硬闭环（3 条硬 Brace）零外载扰动下动能不增、残差收敛。
7. 铰链/滑块：锚点/轴向/姿态约束误差有界，自由 DOF 正确运动；锁定开关锁定后等同刚接。
8. 对接/解锁冲量：Docking 硬关节锁定 + `ReleaseJointWithImpulse` 前后线/角动量误差 ≤1e-8，相对速度增量解析一致。
9. 1:100 质量比：重/轻双体弹簧阻尼与硬铰链稳定、有界、无 NaN，动量守恒。
10. 岛屿/休眠与确定性：多岛分组、低速休眠、外部加速度唤醒；相同输入两次运行位姿/结果一致。

回归门槛：Editor 全量（新增测试）、玩法 `Baseline+Flight` 65/65、RenderedGame 3/3、ManualScale、smoke、FlightMonitor；所有既有 Landing/Docking/Fracture 测试保持通过。

## 8. 已知边界

- 本阶段多体核心不替换 `AVessel::IntegrateManualFlight` 默认单刚体路径；完整部件级多体岛屿接入/多船托管/存档字段在 S27 继续。
- 关节位置级 NGS 纠偏当前只对接触执行；关节采用速度级硬约束/软约束（硬关节高速长时间可能有 O(dt²) 漂移，后续可复用 NGS 扩展到关节行）。
- 柔性关节参数使用显式刚度/阻尼（无部件材料表自动估计）；UI/调参面板留待后续。

## 9. 实施记录（2026-12-23）

落地结果见 [S26 验证](../Verification/S26_MULTIBODY_FLEXIBLE_CLOSED_LOOP_2026-12-23.md)，相对设计的实现约定：

- **刚性簇内部求解帧**：步内每个簇（含单刚体簇）统一以 COM 为参考原点（`Position=COM`、`CenterOfMassLocal=0`）交给 S25 求解器，外部载荷按 `F=Σm_i a_i`、`τ=Σ[τ_i+(C_i-G)×F_i]` 汇总，解包按成员相对 COM 的位姿还原；公开 `MergeBodies` 仍返回首体参考系的合并结果。这样均匀加速度无偏移运动学修正，线/角动量与刚体能量精确守恒。
- **求解器实时误差**：`FCosmConstraintRow` 除 `bUseAnchorPositionError` 外增加 `bUseRelativeRotationError` + `RestRelativeRotation`（软角向行实时姿态误差）与 `PositionErrorOffsetM`（支撑杆静止长度）；软线性行每子步实时计算锚点分离量。
- **柔性角参数回退**：`MakeFlexibleWeld` 的角向刚度/阻尼 <=0 时退回线性参数，避免意外把角向行变成硬约束。
- **休眠唤醒**：外载唤醒以“相对入睡时载荷快照发生变化”判定，保证地面支撑等恒定载荷下整岛保持休眠；清醒体接触/关节连接或 `WakeBody/WakeAll` 可唤醒整岛。静态平面接触不唤醒休眠岛。
- **测试**：新增 11 项 `CosmFoundry.Multibody.*`（设计 10 组 + `JointDefaults`），全量编辑器测试 201/201；玩法 65/65、RenderedGame 3/3、ManualScale 1/1、smoke、Monitor 全部通过。
- **构建适配**：新增测试文件触发 unity 分块变化，为 `CosmSurfaceAttachmentTest.cpp` 补充缺失的 `CosmBodyRotation.h` 直接包含（无行为变化）。
- **性能**：S26 未改动默认单刚体路径；`ManualScale` 报告 `PERF-004-20261223-111953-001` 的 mean/p95 约 0.00835/0.0130 ms，受宿主机约 75% 背景负载影响较 S25 高约 10%，绝对增量约 1 µs/积分（详见验证文档 §2.3）。
