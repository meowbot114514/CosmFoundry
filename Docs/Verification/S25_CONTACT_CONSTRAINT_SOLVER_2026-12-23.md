# S25 接触与约束求解器验证（2026-12-23）

> 范围：S25 阶段——纯核心解析接触窄相、软/硬约束顺序冲量求解器、warm start、NGS/split 位置纠偏、6-DOF 硬块行、手动地形接触（着陆腿/机腹/发射台）迁移、旧接触回滚开关与回归。
> 关联：[S25 设计](../Design/S25_CONTACT_CONSTRAINT_SOLVER.md)、[刚体物理方案](../Refactor/RIGID_BODY_PHYSICS_PLAN_2026-12-23.md)、[S24 验证](S24_FIXED_STEP_RIGID_BODY_CORE_2026-12-23.md)。
> 结论：**通过**（编辑器 190/190、玩法 Baseline+Flight 65/65、RenderedGame 3/3、ManualScale 1/1、smoke PASS、Monitor PASS、旧接触回滚 2/2 PASS）。

## 1. 实现摘要

### 1.1 纯核心接触模块

- 新增 `Plugins/CosmVessel/Source/CosmVessel/Public/CosmContact.h` 与 `Private/CosmContact.cpp`：
  - `FCosmContactMaterial`：静/动摩擦、恢复系数、软接触刚度 `StiffnessNPerM` 与阻尼 `DampingNsPerM`；`CombineMaterials` 使用静/动摩擦几何平均、恢复系数取小、软参数仅双方均为软时取小。
  - `FCosmContactManifold`/`FCosmContactPoint`：稳定 `FeatureId`、体 A/B 局部锚点、初始分离量、静态表面角速度（地表共转 `ω_surf × point`）、流形最多 4 点。
  - 解析窄相：`MakeSpherePlaneManifold`、`MakeBoxPlaneManifold`（最多 4 个最深顶点并保留顶点特征 ID）、`MakeSphereSphereManifold`、`MakeSphereBoxManifold`（球心在盒内/外的最短面解析）。法线统一由 B 指向 A，静态平面自由空间为 `dot(x, Normal) >= PlaneOffset`。

### 1.2 纯核心约束求解器

- 新增 `Plugins/CosmVessel/Source/CosmVessel/Public/CosmConstraintSolver.h` 与 `Private/CosmConstraintSolver.cpp`：
  - `FCosmConstraintSolverOptions`：默认 `SubstepsPerStep = 2`（120 Hz 模拟步对应 240 Hz 等效）、`VelocityIterations = 6`、`PositionIterations = 2`、`PenetrationSlopM = 0.005`、`PositionCorrectionBeta = 0.2`、`MaxPositionCorrectionM = 0.2`、恢复速度阈值 0.5 m/s、静摩擦速度阈值 0.05 m/s、`bWarmStart = true`。
  - 每个子步流程：外部加速度预测速度 → 通用约束行/接触流形构建与事件记录 → warm start（按 `FeatureId` 缓存法向/切向总量）→ 顺序冲量迭代（硬接触速度投影 + 恢复偏置阈值；软接触隐式弹簧-阻尼 `γ = 1/(h d)`、`b = (k/d) C`；2D 切向摩擦按静/动摩擦系数与圆锥限幅）→ 参考原点位置积分 + `AdvanceRotation`（外力矩/陀螺/气动阻尼）→ 硬接触 NGS/split 位置纠偏（只改位置/姿态，不改速度）→ 更新仅保留末子步活跃点的接触缓存。
  - 通用约束行 `FCosmConstraintRow` 提供线性/角向、双边/单边、硬/软标高与 `BlockGroup`；`CosmAddFixedJointRows` 生成锚点 3 平动 + 3 转动硬行。同一 `BlockGroup` 的双边硬行组装有效质量块（固定关节为 6×6）并做部分主元高斯消元求解，消除偏置锚点/惯量耦合的标量 PGS 慢收敛；软行与单边行继续逐行 PGS。
  - 修复 `FCosmVesselRigidBodyState::ApplyImpulseAtPointLocal` 及求解器小冲量阈值：改用紧容差（`<=1e-24` 量级），避免小于 `FVector::IsNearlyZero()` 默认 1e-4 阈值的静止接触/块修正冲量被丢弃，`SoftEquilibriumAndNgs` 与块行残差验证通过。

### 1.3 `AVessel` 地形接触迁移

- `AVessel` 新增 `FCosmConstraintSolverCache ManualContactCache`；在 `ClearGroundContact`、`BuildModularAssembly` 以及进入旧接触路径时清空，避免拓扑/地面变化后 warm start 污染。
- 新增 CVar：
  - `cosm.RigidBody.Solver`（默认 `1`，置 `0` 回退 S24 旧弹簧/阻尼 + 速度后处理路径）；
  - `cosm.RigidBody.Substeps`（默认 `2`，钳制 1..4）。
- 仅当 `bUseGroundContact && Solver != 0 && 最近接触间隙 <= 2.0 m` 时走新求解器；轨道/真空/离地 2 m 之外保持旧路径以保证不涉及接触的基线数值不变。
- 新路径将着陆腿足端映射为一个软接触流形（法线为当前径向 `Up`、平面偏置 `GroundContactRadiusM`、按脚数分摊 `SpringK * LegSpringScale / N` 与 `SpringC * LegDampingScale / N`），机腹/发射台映射为原点锚点软流形（`RestDist`）；均注入地形自转角速度 `BodyAngularVelocity` 与摩擦系数 0.8。
- 固定步外力账本（重力/发动机/RCS/气动）与提前采样的街机转向/SAS 控制力矩在同一固定步边界进入求解器；求解结果接触冲量回写 `Gear`/`Contact` 力账本行（力 = 冲量 / SimSeconds），并更新 `LoadedLegs`、`NormalImpulseNs`、`ContactTorqueImpulse`、`LastTerrainContactMps`/`LastSurfaceContactMps`、`OnTerrainContact`、`ApplyContactDamage`、`ImpactAccelLocalMps2` 与 `bTouchingTerrain` 的既有事件/损伤契约；首次接触事件按脚优先、最大接近速度取点。
- 新增性能指标：`cosm.physics.contacts`、`cosm.physics.constraint_rows`、`cosm.physics.solver_iterations`、`cosm.physics.solver_residual`、`cosm.physics.max_penetration_m`。

## 2. 验证结果

### 2.1 纯核心单测（新增 6 项）

专项日志：`Saved\Logs\Tests-20261223-163853.log`（6/6 PASS，已包含在最终编辑器全量 190 项中）。

| 测试 | 覆盖 | 关键实测 | 结果 |
|---|---|---|---|
| `CosmFoundry.Contact.NarrowPhase` | 球-平面/盒-平面/球-球/球-盒分离量、法线、最多 4 点、特征 ID、无接触空流形、倾斜盒最深排序 | 见测试断言 | PASS |
| `CosmFoundry.Contact.Restitution` | `e=0.5` 对 -10 m/s 入射反弹 +5 m/s；`e=0` 吸收；低于阈值不反弹；能量不增 | 解析误差 <1e-9 | PASS |
| `CosmFoundry.Contact.InclineFriction` | 20° 斜面静摩擦保持（`tan20° < μs`）；35° 滑动满足 `g(sinθ - μd cosθ)`，不穿透/不倾覆 | 120 步误差门槛内 | PASS |
| `CosmFoundry.Contact.SphereStack` | 双球堆叠 10 s（球-球 + 球-平面、warm start、NGS） | bottom Z=0.500，top Z=1.500，v≈0.0000/0.0001，maxPen=0.0000 | PASS |
| `CosmFoundry.Contact.SoftPodConvergence` | 四足软接触 120 Hz（1 子步）vs 240 Hz（2 子步）峰值压缩/总法向冲量 <2%，平衡压缩 `g/(60*0.45)`，不倾覆 | 120 Hz peak 0.36370 m / impulse 40225.5 Ns / final 0.3616 m；240 Hz peak 0.36361 m / impulse 40225.5 Ns / final 0.3614 m；expected 0.3632 m | PASS |
| `CosmFoundry.Contact.SoftEquilibriumAndNgs` | 软单自由度静平衡 `mg/k`；硬接触 NGS 穿透不超限且不改线/角速度；6-DOF 固定关节块行残差与角速度闭合 | SDOF z=-0.16344 m（expected -0.16344），v≈0；NGS z=-0.00507 m，vel=0，residual=0；固定关节 residual=2.22e-16 | PASS |

### 2.2 全量回归矩阵（最终代码）

| 检查 | 结果 | 日志/报告 |
|---|---|---|
| Editor 构建 | BUILD SUCCEEDED | `Saved\Logs\Build-CosmFoundryEditor-Development-20261223-164433.log` |
| 编辑器全量 `CosmFoundry` | **190/190 PASS** | `Saved\Logs\Tests-20261223-164448.log` |
| 玩法 `CosmFoundry.Baseline+CosmFoundry.Flight` | **65/65 PASS**（含 Landing/PadStability/FourLegSupport/HardContact/RepeatImpact/CoastForecast） | `Saved\Logs\GameplayTests-20261223-164530.log` |
| RenderedGame `Flight.VisualizationWindows+TransferPlannerWindow+PorkchopPlot` | **3/3 PASS** | `Saved\Logs\RenderedGameplayTests-20261223-165417.log` |
| 玩法性能 `CosmFoundry.Performance.ManualScale` | **1/1 PASS** | `Saved\Logs\GameplayTests-20261223-165520.log`；报告 `PERF-004-20261223-085552-001` |
| 自动转移冒烟 `RunAutoTransferSmoke.cmd` | **PASS** | `Saved\Logs\AutoTransferSmoke-20261223-165607.log` |
| 桌面监测器 `Tools\FlightMonitor\Test.ps1` | **PASS** | `Saved\Tools\Test-0fe53909fe934bf8a4659c33f904e403` |
| 旧接触回滚 `cosm.RigidBody.Solver 0` + `PadStability`/`FourLegSupport` | **2/2 PASS** | `Saved\Logs\GameplayTests-20261223-165648.log` |

### 2.3 性能对比（ManualScale，PERF-004）

| 指标 | S24 `PERF-004-20261223-060740-001` | S25 `PERF-004-20261223-085552-001` | 变化 |
|---|---|---|---|
| `manual_integration_ms` mean | 0.007493 ms | 0.007577 ms | +1.1% |
| `manual_integration_ms` median | 0.008199 ms | 0.008199 ms | 持平 |
| `manual_integration_ms` p95 | 0.012401 ms | 0.011802 ms | **-4.8%** |
| `manual_integration_ms` p99 | 0.025101 ms | 0.026699 ms | +6.4% |
| `manual_integration_ms` max | 1.400203 ms | 1.377400 ms | -1.6% |
| `manual_integration_count` | 132,660 | 133,276 | +0.5% |
| `max_joint_utilization` max | 0.021024 | 0.021024 | 持平 |

`ManualScale` 是 200 km 轨道场景，报告内 `cosm.physics.contacts` / `solver_iterations` / `solver_residual` / `max_penetration_m` 均为 0（未触发地形接触激活带）；默认刚性整船轨道手动积分 p95 无回归并小幅改善。接触求解器本身的峰值/冲量收敛由 `SoftPodConvergence` 的 120/240 Hz 对照与 Landing 回归覆盖；多体/接触性能场景与 20/100/500 部件阈值按方案留待 S27。

## 3. 已知边界与后续阶段

1. **窄相范围**：S25 覆盖解析球/盒-平面、球-球与球-盒；胶囊/圆柱/盒-盒 SAT、GJK/EPA 通用凸体、连续/推测碰撞按方案留待后续接触扩展阶段。
2. **地形几何**：沿用现有接触模型（径向 `Up` 平面 + 控制器/PQS 采样半径与 `BodyAngularVelocity` 共转），尚未用局部 PQS 地形法线/逐部件碰撞代理替换；`S26` 多刚体/闭环与 `S27` 损伤/接触扩展继续迁移。
3. **支撑与岛屿**：S25 的求解器作用于单个 `AVessel` 刚体；多体岛屿、柔性/铰链/滑块约束、对接硬约束合并与休眠岛调度在 S26/S27。
4. **块求解范围**：双边硬行支持 `BlockGroup` 有效质量块（固定关节 6×6）；软行与单边行当前逐行 PGS，S26 柔性关节可按需扩展软块行。
5. **`IntegrateManualFlight` 拆分**：接触/结构阶段仍保留在同一函数体内以先对齐行为；阶段函数拆分与接触/断裂边界命令化继续在后续阶段完成。
6. **性能场景**：ManualScale 不触发地形接触，接触求解器独立性能基准与 20/100/500 部件场景待 S27 建立。

## 4. 结论

S25 的解析接触窄相、软/硬顺序冲量求解器、warm start、NGS 纠偏、6-DOF 硬块行与 `AVessel` 地形接触迁移已落地；6 项纯核心测试与全量回归全部通过，旧接触回滚开关有效，ManualScale p95 无回归。可进入 S26（多刚体、柔性连接与闭环）。
