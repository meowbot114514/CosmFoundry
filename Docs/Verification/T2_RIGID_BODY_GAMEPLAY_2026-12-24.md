# T2 刚体玩法集成测试验证（2026-12-24）

> 范围：按[刚体物理测试与 Rigid Body Lab 设计](../Design/RIGID_BODY_TEST_DESIGN.md) T2 阶段补齐 L2 玩法/真实 `AVessel` 集成测试——RB-T09 `FixedStepRenderPose`、RB-T10 `LaunchPadCoRotation`、RB-D09 `DamageSustainedWindow`、RB-D10 `RCSImpulsePoint`、RB-D11 `DamagePersistenceOldSave`、RB-D12 `RailsRebase183`，并验证三条回滚线（`FixedStep=0`、`Solver=0`、`DamageWindow=0`）。
> 关联：[刚体物理测试设计](../Design/RIGID_BODY_TEST_DESIGN.md)、[T1 纯核心验证](T1_RIGID_BODY_CORE_TESTS_2026-12-24.md)、[S24 验证](S24_FIXED_STEP_RIGID_BODY_CORE_2026-12-23.md)、[S25 验证](S25_CONTACT_CONSTRAINT_SOLVER_2026-12-23.md)、[S26 验证](S26_MULTIBODY_FLEXIBLE_CLOSED_LOOP_2026-12-23.md)、[S27 验证](S27_DAMAGE_FRACTURE_HANDOFF_PERSISTENCE_2026-12-23.md)。
> 结论：**通过**（编辑器 223/223、玩法 Baseline+Flight 74/74、RenderedGame 3/3、ManualScale 1/1、smoke PASS、Monitor PASS；回滚 `FixedStep=0` 2/2、`Solver=0` 2/2、`DamageWindow=0` 4/4）。

## 1. 实现摘要

### 1.1 `AVessel` 只读接口（仅新增）

- `CosmVesselActor.h` 新增只读渲染状态 getter：`GetManualRenderAlpha()`、`GetManualPreviousRelPosM()`、`GetManualPreviousAttitude()`、`GetManualRelPosM()`、`GetManualAttitude()`，供 L2 测试对照 `ActorLocation`/`ActorRotation` 与固定步渲染外推契约；既有 API 签名未改。

### 1.2 非零 COM 自由飞行动量一致性修复（RB-D10 暴露）

- `AVessel::IntegrateManualFlight` 的 legacy 自由飞行分支在 `AdvanceRotation` 后校正参考原点速度：`v_ref += R_before(ω_before × c) - R_after(ω_after × c)`。原因是 `ManualBodyState.LinearVelocityMps` 为参考原点速度，而平移积分把合力加速度直接加到参考原点；当质心偏移 `c≠0` 且同时有角冲量（RCS/推力力矩）时，`GetCenterOfMassVelocityMps = v_ref + R(ω×c)` 会多出 `Δ(R(ω×c))`，违反 `Δv_com = J_total/m`。校正仅作用于 legacy 自由飞行分支；S25 接触求解分支与默认单刚体快速路径结构未变，既有 Editor/玩法全量回归全部通过。
- S24/S25 纯核心（`ApplyImpulseAtPointLocal` 等）原本已正确包含 `-Δω×c` 项，本次修复使 `AVessel` 自由飞行连续力/力矩路径与纯核心一致。

### 1.3 测试文件

- 新增 `Source/CosmFoundry/Private/Tests/CosmRigidBodyGameplayTests.cpp`：`CosmFoundry.Flight.FixedStepRenderPose`（RB-T09）。
- `CosmLandingGuidanceTests.cpp`：`CosmFoundry.Flight.LaunchPadCoRotation`（RB-T10）。
- `CosmHullDamageTests.cpp`：`CosmFoundry.Flight.DamageSustainedWindow`（RB-D09）。
- `CosmS27FlightTests.cpp`：`CosmFoundry.Flight.RCSImpulsePoint`（RB-D10）、`DamagePersistenceOldSave`（RB-D11）、`RailsRebase183`（RB-D12）。

## 2. 新增测试与判据

日志：`Saved\Logs\GameplayTests-20261224-012108.log`（Baseline+Flight 74 项内，全部 PASS）。

| 测试 | 场景与断言 | 关键实测 | 结果 |
|---|---|---|---|
| `CosmFoundry.Flight.FixedStepRenderPose` | 真实 `AVessel` 220 km 以上高空手动；10×1/60 s 帧应走 20 个 1/120 s 固定步；alpha 0/0.5/0.99 时 `ActorLocation`/`ActorRotation` 与 `CosmInterpolatePose(Current, PredictedNext, alpha)`（`Next = Current + ΔPos`、`R*ΔR`，即 S24 渲染外推契约）一致；30/60/144/240 FPS 同时长 2 s 轨迹一致 | 10 帧 stateDt=0.166667 s（20 步）；alpha 0/0.5/0.99 位置误差 4.7e-10/4.3e-11/4.0e-11 m、姿态误差 0 rad；4 帧率 `stateDt=2.000000`，`maxPosDiff=0`、`maxAttDiff=0`、`maxVelDiff=0` | PASS |
| `CosmFoundry.Flight.LaunchPadCoRotation` | 自转天体赤道发射台，`cosm.PlanetRotation` 开/关两相：落台后静止 4 s，采样 2 s 漂移与帧步，期间触发一次真实 origin rebase；核对台面相对速度、接触唯一性、无重复支撑、无结构失败/recoverable | 旋转开：drift=0.0002 cm、maxStep=0.0001 cm、rebase 1→2（恰好 +1）、contacts=1、supportRows=1、surfaceRel=0.00002 m/s、resting=1、impact=0、struct=0；旋转关：drift=0.0001 cm、maxStep=0.0001 cm、rebase 4→5（恰好 +1）、contacts=1、supportRows=1、surfaceRel=0.00000 m/s、resting=1、impact=0、struct=0 | PASS |
| `CosmFoundry.Flight.DamageSustainedWindow` | 3 部件堆叠使用测试临时高推力拷贝：单步过载（<InstantBreak）应增加损伤但不破裂；卸载后损伤不愈合；持续过载超过时间窗后 `bStructuralFailure` 且拆分守恒 `≤1e-8`；`cosm.RigidBody.DamageWindow 0` 同场景首步立即断裂 | 单步脉冲 thrust=49.14 MN、util=1.2387、maxDamage=0.00994、envMax=1.2387、damaged=1、failed=0、struct=0；卸载后 maxDamage=0.02364、单调不降、struct=0；持续过载 failStep=101（约 0.84 s）、splitErr=1（≤1e-8）、damageFinite=1；回滚 `DamageWindow=0` fail=1（首步）、splitErr=1、finite=1 | PASS |
| `CosmFoundry.Flight.RCSImpulsePoint` | 真实 `AVessel` 信号卫星（非零 COM、偏置 RCS）：1e-4 s 小脉冲检验 S25 紧阈值不吞冲量；COM 速度增量与 `I⁻¹(r×J)` 对照 `RcsOutput`/`ForceLedger` RCS 行；0.1 s 脉冲后关闭 RCS 自由滑行/转动 60 步，角动量/转动动能守恒且无残留 RCS 行 | 小脉冲：2 条 RCS 行，`dv=(-3.554e-5,1.149e-4,2.438e-5)` 与解析完全一致，`dw=(-2.925e-5,0,0)` 与 `I⁻¹r×J` 一致，rowErr=0、torqueRowErr=6.9e-18；自由滑行 60 步：omega=0.02925 rad/s，`LErr=6.16e-16`、`EErr=0`、`rcsRows=0`、finite=1 | PASS |
| `CosmFoundry.Flight.DamagePersistenceOldSave` | 同场景存档槽写入旧式空 `JointDamage/JointDamageEnvelope`（缺字段）应可读档并清空 tracker；NaN/越界关节损伤在 `FCosmVesselSystemsState::IsValid`、`RestoreSystemsState`、真实 `SaveGameToSlot`→`LoadSlot` 校验路径被拒绝且不破坏当前 tracker；`FCosmFlightCheckpoint` 旧字段空数组合法、损坏数组拒绝 | 旧式读档：joints=2、damaged=0、d0=0、envelope0=0；NaN 读档拒绝并报 `Invalid flight state`；内存 NaN/>1/负包络均无效且 tracker 不变；真实坏档（NaN、>1）`LoadSlot` 均返回 false；Checkpoint 空/合法数组通过，NaN/>1/负包络/长度不匹配拒绝 | PASS |
| `CosmFoundry.Flight.RailsRebase183` | 100 次手动↔rails 交接后触发一次真实 origin rebase，再 183 天解析 rails 滑行；核对 `GetUniversePosMeters` 与 `Origin->ToUniverseM(ActorLocation)`、质量/速度连续、轨道相位推进、无结构损伤 | 100 次交接 drift=0；rebase 0→1、mapErr=0、posErr/velErr/massErr=0；183 天 coast 在 1 次 bounded tick 内到达 15,811,200/15,811,200 s，r=2,200,000 m、v=4223.31 m/s、mapErr=0、phaseDelta=3,014,202.9 m、massErr=0、无损伤 | PASS |

## 3. 全量回归与回滚矩阵（最终代码）

| 检查 | 结果 | 日志/报告 |
|---|---|---|
| Editor 构建 | BUILD SUCCEEDED | `Saved\Logs\Build-CosmFoundryEditor-Development-20261224-011921.log` |
| 编辑器全量 `CosmFoundry` | **223/223 PASS** | `Saved\Logs\Tests-20261224-013139.log` |
| 玩法 `CosmFoundry.Baseline+CosmFoundry.Flight` | **74/74 PASS**（原 68 + T2 新增 6） | `Saved\Logs\GameplayTests-20261224-012108.log` |
| RenderedGame `VisualizationWindows+TransferPlannerWindow+PorkchopPlot` | **3/3 PASS** | `Saved\Logs\RenderedGameplayTests-20261224-013315.log` |
| 玩法性能 `CosmFoundry.Performance.ManualScale` | **1/1 PASS** | `Saved\Logs\GameplayTests-20261224-013505.log`；报告 `PERF-004-20261223-173523-001` |
| 自动转移 smoke | **PASS** | `Saved\Logs\AutoTransferSmoke-20261224-013538.log` |
| 桌面监测器 `Tools\FlightMonitor\Test.ps1` | **PASS** | `Saved\Tools\Test-2576036196364155ab8358207f9ec4a4` |
| 回滚 `cosm.RigidBody.FixedStep 0` + `Landing.PadStability+FourLegSupport` | **2/2 PASS** | `Saved\Logs\GameplayTests-20261224-013633.log` |
| 回滚 `cosm.RigidBody.Solver 0` + `Landing.PadStability+FourLegSupport` | **2/2 PASS** | `Saved\Logs\GameplayTests-20261224-013703.log` |
| 回滚 `cosm.RigidBody.DamageWindow 0` + `HardContact+RepeatImpact+LocalFracture+StructuralLoads` | **4/4 PASS** | `Saved\Logs\GameplayTests-20261224-013731.log` |

## 4. 性能

**20/100/500 部件纯核心性能场景**（`CosmFoundry.Multibody.ScalePerformance`，CSV：`Saved\TestReports\Performance\S27_MultibodyScale_20261224-013259.csv`，60 步，120 Hz、2 子步、6 速度迭代）：

| 部件 | mean ms | p50 ms | p95 ms | p99 ms | max ms | p99 预算 | 结果 |
|---:|---:|---:|---:|---:|---:|---:|---|
| 20 | 0.0505 | 0.0467 | 0.0662 | 0.0848 | 0.1413 | 0.50 | PASS |
| 100 | 0.2718 | 0.2411 | 0.3800 | 0.4734 | 0.4908 | 2.00 | PASS |
| 500 | 1.3073 | 1.2749 | 1.4785 | 1.4894 | 1.6322 | 8.00 | PASS |

**`ManualScale`（PERF-004，整机手动积分，默认单刚体快速路径）**：

| 指标 | T1 `PERF-004-20261223-162856-001` | T2 `PERF-004-20261223-173523-001` |
|---|---:|---:|
| `manual_integration_ms` mean | 0.008895 | 0.008729 |
| median | 0.010200 | 0.010200 |
| p95 | 0.013500 | 0.013400 |
| p99 | 0.026401 | 0.029497 |
| max | 1.118198 | 1.004599 |

T2 的 `AVessel` 修复只在 `AdvanceRotation` 后对非零 COM 做一次向量校正（参考原点速度与旋转偏移速度对齐）；ManualScale 默认轨道场景 p95 与 T1/历史基线同量级且 ManualScale 1/1 PASS；20/100/500 纯核心性能保持在预算内。

## 5. 已知边界

1. T3（`ACosmRigidBodyLab` 场景/站点/HUD/渲染测试/截图脚本）与 T4（10k 后台 Swarm 性能、统一回滚脚本矩阵）尚未实施。
2. RB-T09 对照的固定步渲染契约是 S24 实现的“以当前固定步状态加最后一步增量外推到渲染时刻”（`Next = Current + Δ`），并用 `CosmInterpolatePose(Current, Next, Alpha)` 计算；这与纯核心插值函数语义一致，但严格说是外推而非“上一固定步→当前固定步”的滞后插值。
3. RB-T10 为在同一场景内覆盖旋转开/关两相，测试临时改写 `cosm.PlanetRotation` 与 `cosm.Origin.NearGroundThresholdM` 并在 `Scenario->SetCleanup` 与步骤内恢复；切换旋转前将船停放于大气层外 100 km 以上，避免旧共转速度在关转刷新帧中产生气动过载。两相均通过真实 `Origin->InitializeOriginAt` 偏移 + `TickAfterOrbit` 触发一次真实 rebase；日志中的 `rebase` 计数为各相触发前后的本地计数。
4. RB-D09 的高推力来自测试内临时创建的部件副本（`CreatePart` 返回的 transient 定义），不修改内容资源或默认部件参数；该测试同时覆盖 `DamageWindow=1` 时间窗与 `DamageWindow=0` 回滚，并在结束时恢复 CVar。
5. RB-D10 的自由滑行段只检查转动角动量/转动动能与无 RCS 残留行（轨道平动仍受中心引力）；小冲量测试通过同起点的一次无 RCS 对照步扣除重力影响，以隔离 RCS 冲量。
6. RB-D11 的旧式/损坏存档是通过读取真实 `UCosmSaveGame` 二进制、修改 `Vessels[0].Systems` 关节损伤字段后写回同一加速槽位再走 `UCosmSaveSubsystem::LoadSlot` 验证的；槽位在测试结束删除。

## 6. 结论

T2 计划的 RB-T09、RB-T10、RB-D09–RB-D12 共 6 项玩法/真实 `AVessel` 测试全部实现并通过；RB-D10 暴露并修复了非零 COM 下 legacy 自由飞行参考原点速度与角冲量不一致的问题；三条回滚线与 Editor/Baseline+Flight/RenderedGame/ManualScale/smoke/Monitor 全量回归全部通过。T2 阶段完成。
