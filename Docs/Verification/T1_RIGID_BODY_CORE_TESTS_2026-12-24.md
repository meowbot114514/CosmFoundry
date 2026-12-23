# T1 纯核心刚体测试补洞验证（2026-12-24）

> 范围：按[刚体物理测试与 Rigid Body Lab 设计](../Design/RIGID_BODY_TEST_DESIGN.md) T1 阶段补齐 L0 纯核心测试缺口——固定步位姿插值纯函数（RB-T08）、接触补充（RB-C08/C09/C10）、多体补充（RB-M15..M20）及测试暴露出的多体接触反力账本缺口（`FCosmBodyForces` 接触反力字段）。
> 关联：[刚体物理测试设计](../Design/RIGID_BODY_TEST_DESIGN.md)、[S24 验证](S24_FIXED_STEP_RIGID_BODY_CORE_2026-12-23.md)、[S25 验证](S25_CONTACT_CONSTRAINT_SOLVER_2026-12-23.md)、[S26 验证](S26_MULTIBODY_FLEXIBLE_CLOSED_LOOP_2026-12-23.md)、[S27 验证](S27_DAMAGE_FRACTURE_HANDOFF_PERSISTENCE_2026-12-23.md)。
> 结论：**通过**（编辑器 223/223、玩法 Baseline+Flight 68/68、RenderedGame 3/3、ManualScale 1/1、smoke PASS、Monitor PASS）。

## 1. 实现摘要

### 1.1 `CosmRigidBody.h/.cpp`（纯核心，仅新增）

- 新增 `FCosmVesselPose`（`PositionM` + `Attitude`）与 `CosmInterpolatePose(Previous, Current, Alpha)`：
  - 位置为线性插值 `lerp`；姿态为归一化后 `FQuat::Slerp`，天然取最短弧（覆盖 >180° 旋转）。
  - `Alpha` 钳制到 `[0,1]`；非有限 `Alpha` 回退 `0`；非有限位置/零长四元数安全净化，输出始终有限且四元数归一化。
- 未修改既有刚体状态/积分/固定步时钟路径或默认游戏行为。

### 1.2 `CosmMultibody.h/.cpp`（接触反力账本补全，仅新增字段）

- `FCosmBodyForces` 新增 `ContactForceWorldN`、`ContactTorqueWorldNm`（默认零）；`TotalForceWorldN`/`TotalTorqueWorldNm` 现为外部 + 关节 + 接触反力之和。
- 多体 `ExecuteStep` 在调用约束求解器前记录重映射后的工作接触点世界位置；求解后由 `FCosmContactStepResult::PointResults` 的整步法向/摩擦冲量除以 `StepSec` 得到接触反力，按簇 COM 力臂生成接触力矩，并按质量份额与成员力臂分配到 `BodyForces`（与关节力账本同一分发约定）。无接触路径（普通单刚体、纯关节多体、休眠岛）该字段保持零，不改变既有结果。
- 其他多体/接触/损伤核心实现未改动；`AVessel` 与存档 schema 未改动。

### 1.3 测试文件

- `Plugins/CosmVessel/Source/CosmVessel/Private/Tests/CosmRigidBodyTest.cpp`：新增 `CosmFoundry.Vessel.FixedStepInterpolation`。
- `Plugins/CosmVessel/Source/CosmVessel/Private/Tests/CosmContactSolverTest.cpp`：新增 `CosmFoundry.Contact.RotatingSurface`、`CacheReset`、`EnergyAudit`。
- `Plugins/CosmVessel/Source/CosmVessel/Private/Tests/CosmMultibodyTest.cpp`：新增 `CosmFoundry.Multibody.SphericalJoint`、`Cantilever`、`ReactionLedger`、`ClusterContact`、`SleepIslandContact`、`BreakSplitContinue`，并扩展 `ReactionLedger`（角动量账本、刚性簇成员质量份额分配）与 `ClusterContact`（旋转/偏移 COM、非代表体接触重映射、接触反力账本）。

## 2. 新增测试与判据

日志：`Saved\Logs\Tests-20261224-001647.log`（编辑器全量 223 项内，全部 PASS）。

| 测试 | 场景与断言 | 关键实测 | 结果 |
|---|---|---|---|
| `CosmFoundry.Vessel.FixedStepInterpolation` | 位置 lerp 与 quaternion slerp 覆盖 alpha=0/0.5/1、>180° 最短弧、未归一输入、越界/NaN alpha 钳制、非有限位置净化 | `midPos=(12,4,-2)`、`midAngle=0.600`、`longHalfErr=0`、`alphaClampErr=0` | PASS |
| `CosmFoundry.Contact.RotatingSurface` | 静态 vs 旋转平面（`StaticSurfaceAngularVelocity=+Z`）：摩擦带动球沿 +Y、滚动自旋 +X、法向支撑保持、无异常侧漂与能量非物理暴增 | 静态：pos=(2,0,0.5) v=0 normalNs=4.903；旋转：pos=(1.9657,0.4767,0.4983) v_y=1.121 ω_x=1.6884 normalNs=4.897 KE=0.8023 maxPen=0.0016 | PASS |
| `CosmFoundry.Contact.CacheReset` | 暖启动缓存 `Reset()` 与冷启动一致；旧 `FeatureId` 缓存不串用到新特征 | `normalNs=0.0409`、`resetColdPosErr=0`、`resetColdVelErr=0`、`staleFeatureVelErr=0` | PASS |
| `CosmFoundry.Contact.EnergyAudit` | e=0 硬接触（含自由下落与 0g 冲击）机械能/动能不增；e=0.5 反弹动能保留 25% | 下落 max=49.3942（初始 49.0332，NGS 位置纠偏有界抬高势能）final=0；restitution05 ratio=0.250000 | PASS |
| `CosmFoundry.Multibody.SphericalJoint` | 球形铰 3 线性硬行 + 3 转动自由：相对线速度闭合、相对 ω 保持、锚点重合、总 P/L 守恒、0.5 s 自由转角与刚接对比 | joint：relLinear=2.22e-16、relOmega=(0.3,0.4,0.5)、dL=0、residual=2.22e-16；rotation angle=0.35355/expected=0.35355、anchorErr=3.89e-16；锁定焊接近零相对转动 | PASS |
| `CosmFoundry.Multibody.Cantilever` | 固定大质量根 + 软 `FlexibleWeld` + 偏心 COM/端点等效载荷：解析静挠度/转角、根反力、卸载 120 步能量单调衰减 | anchorY=0.000985(期望 0.001)、θ=0.020052(期望 0.02)、tipY=0.041087(期望 0.040997)、reaction=99.999 N、vel=4.75e-7、unload energy 2.058971→0.025527(1.24%) | PASS |
| `CosmFoundry.Multibody.ReactionLedger` | 3 体柔性链非均匀外力+扭矩：关节反力抵消、外部力账本、`Σ TotalForce=ΔP/Δt`、角动量账本、簇内成员力/力矩按质量份额分配 | jointSum=0、dP/dtErr=9.9e-16、extErr=0、dL/dtErr=5.33e-7（torqueScale=12.79）、wrench=8.4e-7；clusterShare forceErr=0、share0Err=0、wrenchErr=5.6e-17 | PASS |
| `CosmFoundry.Multibody.ClusterContact` | 两 Weld 两体簇、旋转姿态+偏移 COM、接触挂在非代表体 1/2；重映射后线/角动量守恒、无自增能、接触反力进入 `BodyForces` 且簇间抵消、成员等质量均分 | clusters=2、active=1、dP=1.94e-15、dL=9.68e-16、KE=13.4944→2.1816；contactLedger forceScale=3401.19、forceSum=0、wrenchSum=1.14e-13/scale=3802.64、splitErr=0 | PASS |
| `CosmFoundry.Multibody.SleepIslandContact` | 休眠岛被清醒体接触唤醒；静止平面接触不唤醒；唤醒后重新休眠；两次独立运行轨迹确定性 | wake sleeping=0、body0_x=-0.50927；resleep sleeping=2；staticPlane sleeping=1 frozen=1；determinism maxDiff=0 | PASS |
| `CosmFoundry.Multibody.BreakSplitContinue` | 连续两次 `BreakJointsAndSplit` 后继续 `Step`：分量/关节数、活动行数递减、自由运动动量守恒、`bRemoveJoints=false` 保留关节表并继续求解 | first components=2 joints=2 activeRows=12 dP=1.99e-15；second components=3 joints=1 activeRows=6 dP=8.88e-16；dry components=2 jointsKept=3 activeRows=18 | PASS |

## 3. 全量回归矩阵（最终代码）

| 检查 | 结果 | 日志/报告 |
|---|---|---|
| Editor 构建 | BUILD SUCCEEDED | `Saved\Logs\Build-CosmFoundryEditor-Development-20261224-001604.log` |
| 编辑器全量 `CosmFoundry` | **223/223 PASS**（原 213 + 新增 10） | `Saved\Logs\Tests-20261224-001647.log` |
| 玩法 `CosmFoundry.Baseline+CosmFoundry.Flight` | **68/68 PASS** | `Saved\Logs\GameplayTests-20261224-001733.log` |
| RenderedGame `VisualizationWindows+TransferPlannerWindow+PorkchopPlot` | **3/3 PASS** | `Saved\Logs\RenderedGameplayTests-20261224-002702.log` |
| 玩法性能 `CosmFoundry.Performance.ManualScale` | **1/1 PASS** | `Saved\Logs\GameplayTests-20261224-002837.log`；报告 `PERF-004-20261223-162856-001` |
| 自动转移 smoke | **PASS** | `Saved\Logs\AutoTransferSmoke-20261224-002955.log` |
| 桌面监测器 `Tools\FlightMonitor\Test.ps1` | **PASS** | `Saved\Tools\Test-569572b43629491ca4407470390ea81b` |

## 4. 性能

**20/100/500 部件纯核心性能场景**（`CosmFoundry.Multibody.ScalePerformance`，CSV：`Saved\TestReports\Performance\S27_MultibodyScale_20261224-001717.csv`，60 步，120 Hz、2 子步、6 速度迭代）：

| 部件 | mean ms | p50 ms | p95 ms | p99 ms | max ms | p99 预算 | 结果 |
|---:|---:|---:|---:|---:|---:|---:|---|
| 20 | 0.0486 | 0.0467 | 0.0495 | 0.0589 | 0.1216 | 0.50 | PASS |
| 100 | 0.2652 | 0.2433 | 0.3661 | 0.4389 | 0.4802 | 2.00 | PASS |
| 500 | 1.3047 | 1.2623 | 1.5007 | 1.5421 | 1.6217 | 8.00 | PASS |

**`ManualScale`（PERF-004，整机手动积分，默认单刚体快速路径）**：

| 指标 | S27 `PERF-004-20261223-152553-001` | T1 `PERF-004-20261223-162856-001` |
|---|---:|---:|
| `manual_integration_ms` mean | 0.008132 | 0.008895 |
| median | 0.008401 | 0.010200 |
| p95 | 0.011802 | 0.013500 |
| p99 | 0.025801 | 0.026401 |
| max | 1.529500 | 1.118198 |

T1 仅改动纯核心多体接触账本与测试，未改变默认单刚体/玩法路径；ManualScale 均值/p95 变化处于宿主机负载波动范围（轨道场景接触/多体行仍为 0），p99 与峰值保持同量级且 1/1 PASS。

## 5. 已知边界与后续

1. 本阶段为 T1（L0 纯核心补洞）；`T2` Actor/玩法集成（RB-T09/T10、RB-D09..D12）、`T3` Rigid Body Lab 场景/HUD/渲染测试/脚本、`T4` 后台 10k 性能与统一回滚矩阵尚未实施。
2. `ContactForceWorldN`/`ContactTorqueWorldNm` 为整步法向+摩擦冲量除以 `StepSec` 的等效力/力矩，并采用求解前重映射接触点计算力臂；NGS 位置纠偏只改位置/姿态、不进入冲量账本（与关节反力口径一致）。对静接触/单步碰撞测试与动量账本一致；连续接触位置修正后的瞬时力臂不单独审计。
3. `EnergyAudit` 的下落 e=0 场景中，NGS split-impulse 位置纠偏可在不增加动能的前提下将球抬出穿透，最多抬高重力势能 `m*g*穿透深度`（测试以 5 cm 上界校验）；0g e=0 冲击、e=0.5 反弹和阻尼软接触保持严格能量不增/解析能量比。
4. 多体接触账本没有改变求解器物理与默认游戏行为，仅补充 `FCosmBodyForces` 字段及 `TotalForce/TotalTorque` 汇总。

## 6. 结论

T1 计划的 RB-T08、RB-C08/C09/C10、RB-M15..M20 共 10 项纯核心测试全部实现并通过；补齐的多体接触反力账本通过 `RB-M18` 账本校验；编辑器 223/223、玩法 68/68、RenderedGame 3/3、ManualScale 1/1、smoke 与 Monitor 均通过。T1 阶段完成。
