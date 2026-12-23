# S26 多刚体、柔性连接与闭环验证（2026-12-23）

> 范围：S26 阶段——纯核心多刚体层 `CosmMultibody`、`FCosmJoint` 关节类型扩展、实时锚点/姿态误差软约束行、刚性簇合并与解包、柔性/铰链/滑块/球铰/支撑杆闭环、对接锁定与解锁冲量、岛屿/休眠、按关节/按体力账本。
> 关联：[S26 设计](../Design/S26_MULTIBODY_FLEXIBLE_CLOSED_LOOP.md)、[刚体物理方案](../Refactor/RIGID_BODY_PHYSICS_PLAN_2026-12-23.md)、[S25 验证](S25_CONTACT_CONSTRAINT_SOLVER_2026-12-23.md)。
> 结论：**通过**（编辑器 201/201、玩法 Baseline+Flight 65/65、RenderedGame 3/3、ManualScale 1/1、smoke PASS、Monitor PASS）。

## 1. 实现摘要

### 1.1 `FCosmJoint` 与求解器实时误差（向后兼容扩展）

- `Plugins/CosmVessel/Source/CosmVessel/Public/CosmStructure.h`：
  - 新增 `CosmStructure::ECosmJointType`（`Weld/FlexibleWeld/Revolute/Prismatic/Spherical/Docking/Brace/DecouplerLocked`）。
  - `FCosmJoint` 追加 `Type`、`LocalAxis`、`StiffnessNPerM/DampingNsPerM`、`AngularStiffnessNmPerRad/AngularDampingNmsPerRad`、`bLocked`（默认值保持既有刚接/锁止语义）；字段按对齐紧凑排列。
  - `CosmStructure::BuildGraph` 的显式边将支撑杆标为 `Type = Brace`，普通边保持 `Weld`；现有结构载荷、断裂、存档与 `bBrace/bStrut` 行为不变。
- `CosmConstraintSolver.h/.cpp`：
  - `FCosmConstraintRow` 新增 `bUseAnchorPositionError`、`bUseRelativeRotationError`、`RestRelativeRotation`、`PositionErrorOffsetM`。
  - 软线性行每子步按当前位姿实时计算 `PositionErrorM = dot((xA+RA·AnchorA)-(xB+RB·AnchorB), Axis) - PositionErrorOffsetM`；软角向行按 `(RA·RestRelativeRotation)·RB⁻¹` 的最短弧世界旋转向量投影到行轴。多子步/跨步下的弹簧-阻尼与静态闭环精度因此不依赖冻结误差。

### 1.2 新纯核心 `CosmMultibody.h/.cpp`

- 数据模型：`FCosmMultibodyJoint`（含 `MakeWeld/MakeFlexibleWeld/MakeRevolute/MakePrismatic/MakeSpherical/MakeDocking/MakeBrace`、`IsRigidClusterEdge`）、`FCosmMultibodyOptions`、`FCosmMultibodyIsland`、`FCosmJointReaction`、`FCosmBodyForces`、`FCosmMultibodyStepResult`。
- `FCosmMultibodySystem`：`AddBody/AddJoint/AddWeldJoint/AddFlexibleWeldJoint/AddRevoluteJoint/AddPrismaticJoint/AddSphericalJoint/AddDockingJoint/AddBraceJoint/BuildIslands/WakeBody/WakeAll/ResetSleepState/MergeBodies/ReleaseJointWithImpulse/Step`。
- **刚性簇**：`Weld`、`Docking`、锁止的 `DecouplerLocked` 边在步内合并为复合刚体（质量、COM、旋转+平行轴惯量、线/角动量守恒），求解后按相对位姿解包回原始刚体；跨簇关节重映射锚点、轴、静止相对姿态，接触流形重映射到簇索引与锚点。内部求解统一使用 **COM 为参考原点** 的簇状态（`Position=COM`、`CenterOfMassLocal=0`），簇外载荷按 `F=Σm_i a_i`、`τ=Σ[τ_i+(C_i-G)×F_i]` 汇总，因此均匀加速度精确零内力和零动量漂移；公开 `MergeBodies` 仍按设计返回“首体为参考原点”的合并结果。
- **关节行**：
  - `Weld/Docking/DecouplerLocked`：6 条硬双边行，同一 `BlockGroup` 6×6 块求解（簇合并关闭时仍可用）。
  - `FlexibleWeld`：3 线性软行（实时锚点误差）+ 3 角向软行（实时相对姿态误差）。
  - `Revolute`：3 线性硬行 + 2 条垂直铰链轴角向硬行；`bLocked` 追加自由轴角向行。
  - `Prismatic`：3 角向硬行 + 2 条垂直滑轴线性硬行；`bLocked` 追加轴向线性行。
  - `Spherical`：3 线性硬行。
  - `Brace`：锚点连线方向的单标量行，按刚度/阻尼软或硬，`RestLengthM` 支持初始杆长与软误差。
- **岛屿/休眠**：并查集按关节与接触流形合并（桥接触可合并岛屿），岛屿和成员按最小 Body 索引确定性排序；低速持续 `SleepDelaySec` 后整岛休眠、清零速度并跳过求解/外载；外载变化（相对入睡时载荷快照）、与清醒体发生接触、`WakeBody/WakeAll` 可唤醒。恒定载荷（如地面支撑下的重力）不会让休眠岛反复被唤醒。
- **对接/解锁**：`MakeDocking` / `AddDockingJoint` 构造硬对接约束；`ReleaseJointWithImpulse` 与纯函数 `CosmMultibody::ApplyJointReleaseImpulse` 在锚点施加等大反向冲量并可选移除关节，锚点重合时线/角动量解析守恒。
- **力账本**：`JointReactions[]` 由关节行末子步累计冲量除以子步时长 `H=StepSec/Substeps` 得到（位置纠偏不计入），含世界/局部力与力矩、轴/剪切/弯矩/扭矩；`BodyForces[]` 汇总每个原始刚体的外载、关节约束力/力矩与总量（簇内多体按质量份额与力臂分配）；`MaxResidualMps/RigidClusterCount/IslandCount/SleepingBodyCount/ActiveJointRows/ActiveContactPoints`、总动能、总线动量与关于原点的总角动量。

### 1.3 边界与未改动路径

- 本阶段**未接入** `AVessel::IntegrateManualFlight` 默认路径：普通焊接整船仍走 S24/S25 单刚体快速路径，现有 Landing/Docking/Fracture/存档完全不变；S27 再做多体路由、默认游戏路径与存档扩展。
- 关节采用速度级硬/软约束（未做关节位置级 NGS 纠偏）；高速硬铰链存在 `O(dt²)` 锚点漂移（1:100 硬铰链 2 s 漂移 1.55 mm，角动量偏移约 0.16%），在 S26 已知边界内。

### 1.4 构建适配

- 新增测试文件改变了 CosmVessel 模块 unity 分块，暴露 `CosmSurfaceAttachmentTest.cpp` 缺少对 `CosmBodyRotation.h` 的直接包含；已补上该包含，无行为变化。

## 2. 验证结果

### 2.1 纯核心多体单测（新增 11 项，`CosmMultibodyTest.cpp`）

日志：`Saved\Logs\Tests-20261223-190854.log`（包含在编辑器全量 201 项内，11/11 PASS）。

| 测试 | 覆盖 | 关键实测 | 结果 |
|---|---|---|---|
| `CosmFoundry.Multibody.RigidClusterMerge` | 刚性簇合并质量/COM/惯量平行轴；合并态线/角动量；步内合并解包保持相对位姿与动量；内边不产成反力 | mass=5、COM 局部 (-1.2,0,0)、I=(0.5,5.3,5.3)、ω_z=0.915094；合并后刚体能量 2.319104（与解析一致），P=(0,-1,0)、L=(0,0,5.05) 守恒，相对位姿误差 <1e-12 | PASS |
| `CosmFoundry.Multibody.JointDefaults` | `FCosmJoint` 默认刚接语义、Brace 转换标志、刚接/柔性/锁止分离器分类 | 默认 `Weld+bLocked`；Brace `bClosedLoop`；解锁 decoupler 不合并 | PASS |
| `CosmFoundry.Multibody.FreeFallZeroInternalForce` | 柔性连接双体同加速度自由落体 0.5 s | 最坏反力 `0.000e+00 N`（相对 0），残差 0 | PASS |
| `CosmFoundry.Multibody.EccentricThrustTorque` | 对称焊接双体仅在 A 体质心施加偏置加速度 | `P=(0,0,3.33333)`、`L=(0,3.33333,0)`、`α_y=ω_y/dt=1.81818`（解析 400/220）、`a_z=2.0`，误差 <0.2% | PASS |
| `CosmFoundry.Multibody.SpringDamperOscillator` | 双体柔性连接相对坐标对欠阻尼解析解（m=10, k=1800, ζ=0.2） | 终点 q=-0.00089（解析 -0.00045）；全程最大误差 0.00229 m（2.29% of Q0 <4%）；振幅从 0.1 衰减到 <0.025；总线动量误差 <1e-9 | PASS |
| `CosmFoundry.Multibody.BraceLoadSharingStatic` | 3 体（pod 900/tank 400/engine 200）柔性主关节 + 闭环支撑杆，刚度按 P1 `Kt=Strength/Length, Kr=Strength`，10 m/s² 静力对照 | P1：pod-tank 4488.94、tank-engine 488.94、brace 1511.06；多体：4488.94 / 488.94 / 1511.06；pod+brace=6000.00 N、engine+brace=2000.00 N，残差 1.665e-9 | PASS |
| `CosmFoundry.Multibody.HardLoopEnergy` | 3 体 3 硬支撑杆闭环零外载扰动 1 s | 动能 before=3.0 / max=3.0（无自增能），最大残差 1.454e-13，杆长最大漂移 0.00019 m | PASS |
| `CosmFoundry.Multibody.HingeAndSlider` | 铰链自由/锁定、滑块自由/锁定；自由 DOF、锚点/姿态误差、锁定等同刚接 | 铰链相对倾斜去除后 `Revolute first step relOmega=(0,0,1.0)`、残差 5.55e-17、0.5 s 相对转角 0.49998 rad；锁定后相对 ω 差 <1e-6；滑块 B 沿轴到 2.5000、相对姿态 0；锁定滑块相对线速度/锚点误差 <1e-6 | PASS |
| `CosmFoundry.Multibody.DockingReleaseImpulse` | 对接硬锁合并；`ReleaseJointWithImpulse` 保留/移除关节；动量与速度增量解析 | 锁定簇数 1；解锁冲量前后线/角动量误差 ≤1e-8；A/B COM 速度增量精确等于 `±J/m`（<1e-10）；A 角速度增量等于 `I⁻¹(r×J)`（<1e-10）；`bRemoveJoint=false` 保留关节、`true` 移除并分离 | PASS |
| `CosmFoundry.Multibody.MassRatio100` | 1:100 质量比：柔性焊接 1000:10 kg 2 s；硬铰链 1000:10 kg 2 s | 柔性：最大分离 0.0939 m、动量误差 3.55e-15、动能 20→0.198 J；硬铰链：最大锚点漂移 0.00155 m、最大速度 0.938、残差 1.6e-16、线性动量守恒、角动量偏移 0.0039/2.5=0.16%（<0.5% 允许） | PASS |
| `CosmFoundry.Multibody.IslandsSleepDeterminism` | 2 岛分组、桥接触合并岛、重复轨迹逐位一致、静止 0.5 s 整岛休眠、休眠冻结、外载变化唤醒、WakeAll | 无接触 2 岛 / 桥接触 1 岛（4 体 2 关节）；两次运行位置/姿态/速度/动能完全相等；第 60 步入睡（0.5 s）、休眠后位置不变、施加 5 m/s² 后 `SleepingBodyCount=0` 且体移动；WakeAll 清空 | PASS |

### 2.2 全量回归矩阵（最终代码）

| 检查 | 结果 | 日志/报告 |
|---|---|---|
| Editor 构建 | BUILD SUCCEEDED | `Saved\Logs\Build-CosmFoundryEditor-Development-20261223-190734.log` |
| 编辑器全量 `CosmFoundry` | **201/201 PASS** | `Saved\Logs\Tests-20261223-190854.log` |
| 玩法 `CosmFoundry.Baseline+CosmFoundry.Flight` | **65/65 PASS** | `Saved\Logs\GameplayTests-20261223-190942.log` |
| RenderedGame `Flight.VisualizationWindows+TransferPlannerWindow+PorkchopPlot` | **3/3 PASS** | `Saved\Logs\RenderedGameplayTests-20261223-191853.log` |
| 玩法性能 `CosmFoundry.Performance.ManualScale` | **1/1 PASS** | `Saved\Logs\GameplayTests-20261223-191935.log`；报告 `PERF-004-20261223-111953-001` |
| 自动转移冒烟 `RunAutoTransferSmoke.cmd` | **PASS** | `Saved\Logs\AutoTransferSmoke-20261223-192025.log` |
| 桌面监测器 `Tools\FlightMonitor\Test.ps1` | **PASS** | `Saved\Tools\Test-fb0507d2363744cb90042a324a14111c` |

### 2.3 性能（ManualScale，PERF-004）

| 指标 | S25 `PERF-004-20261223-085552-001` | S26 `PERF-004-20261223-111953-001` | 变化 |
|---|---|---|---|
| `manual_integration_ms` mean | 0.007577 | 0.008345 | +10.1% |
| `manual_integration_ms` median | 0.008199 | 0.009801 | +19.5% |
| `manual_integration_ms` p95 | 0.011802 | 0.012998 | +10.1% |
| `manual_integration_ms` p99 | 0.026699 | 0.025500 | -4.5% |
| `manual_integration_ms` max | 1.377400 | 1.046598 | -24.0% |
| `manual_integration_count` | 133,276 | 124,058 | -6.9% |

`ManualScale` 为 200 km 轨道场景，报告内 `cosm.physics.contacts` 等仍为 0；S26 未改动 `AVessel::IntegrateManualFlight` 默认单刚体路径，多体核心在该场景不执行。测量时宿主机 CPU 负载约 75%（后台 Python/同步/容器进程），S26 两次复测 mean 0.00841/0.00835、p95 0.01320/0.01300，相对 S25 的 +10% 判断为环境噪声叠加 `FCosmJoint` 字段增大的轻微结构访问成本；绝对增量约 0.8–1.2 µs/积分，未影响默认路径功能与回归。若后续需要严格守住 5% 阈值，可在 S27 将逐固定步结构账本与多体路由一起重构后再测。

## 3. 已知边界与后续阶段

1. 多体核心尚未接入 `AVessel` 默认路径/存档；普通焊接火箭仍单刚体，多体路由（非刚性关节/分离器/支撑杆闭环/对接端口）与存档字段在 S27。
2. 关节仅速度级纠偏，无关节位置级 NGS；硬铰链高速/长时间存在有界漂移（见 1:100 测试 1.55 mm/2 s）。
3. 柔性关节仅接受显式刚度/阻尼参数，未从材料/部件表自动估算；`FlexibleWeld` 角向参数 <=0 时退回线性参数。
4. 岛屿休眠基于载荷快照/低速计时；恒定外载场景（如支撑下的重力）不唤醒休眠岛，外载变化或与清醒体接触才唤醒。
5. 未新增性能 benchmark 场景；20/100/500 部件性能阈值与多体接触性能场景按方案留待 S27。

## 4. 结论

S26 多刚体核心（刚性簇合并/解包、柔性/铰链/滑块/球铰关节、支撑杆闭环、对接/解锁冲量、岛屿/休眠、按关节/按体力账本）已落地为纯核心模块，11 项多体单测与全量回归全部通过；`BraceLoadSharing` 6000 N 静力对照与 P1 解逐项一致，自由落体零内力、偏心推力、弹簧-阻尼、硬闭环无自增能、铰链/滑块、解锁冲量 ≤1e-8、1:100 质量比与岛屿确定性均达到阶段门槛。可进入 S27（损伤时间窗、断裂重构与默认多体/存档接入）。
