# S27 损伤时间窗、断裂重构、托管交接与持久化验证（2026-12-23）

> 范围：S27 阶段——`CosmDamage` 持续载荷时间窗/冲量损伤核心、连接边容量覆盖、`AVessel` 损伤 tracker 接入与 `cosm.RigidBody.DamageWindow` 回滚开关、`CosmMultibody` 断裂拆分守恒与 rails 交接核心、`FCosmVesselSystemsState`/`FCosmFlightCheckpoint` 可选关节损伤持久化、20/100/500 部件性能场景与 100 次手动↔rails 交接/183 天滑行验证。
> 关联：[S27 设计](../Design/S27_DAMAGE_FRACTURE_HANDOFF_PERSISTENCE.md)、[刚体物理方案](../Refactor/RIGID_BODY_PHYSICS_PLAN_2026-12-23.md)、[S26 验证](S26_MULTIBODY_FLEXIBLE_CLOSED_LOOP_2026-12-23.md)。
> 结论：**通过**（编辑器 213/213、玩法 Baseline+Flight 68/68、RenderedGame 3/3、ManualScale 1/1、smoke PASS、Monitor PASS、`DamageWindow 0` 回滚 4/4 PASS）。

## 1. 实现摘要

### 1.1 `CosmDamage.h/.cpp`（纯核心）

- `FCosmDamageOptions` 默认：`WindowSec=0.15`、`OverloadTimeSec=0.20`、`InstantBreakUtilization=2.0`、`ImpulseDamageGain=0.5`、`bEnabled=true`。
- `FCosmJointDamageState`：`Damage`（0..1 不愈合）、`Envelope`（峰值保持包络）、`LastUtilization`、`bFailed`。
- `FCosmDamageTracker`：`Update(Dt, EdgeLoads, CapacityByJoint, bImpulse)`：
  - 持续步：`Envelope = max(U_raw, Envelope * exp(-dt/WindowSec))`；`U_raw >= InstantBreakUtilization` 立即 `D=1`；否则 `Envelope > 1` 时 `D += (Envelope - 1) * dt / OverloadTimeSec`。
  - 冲量步：`Envelope = max(Envelope, U_raw)`；`U_raw >= InstantBreakUtilization` 立即失败；否则 `D += max(0, U_raw - 1) * ImpulseDamageGain`。
  - 返回 `NewlyFailedJoints`（升序）、`OverloadedJoints`、最大利用率/包络/损伤与计数；已失败关节不重复报告。
  - `ApplyImpulseDamage`、`SetJointCount`（数量变化重置）、`Reset`、`CaptureStates/RestoreStates`（数量、有限性、`Damage∈[0,1]`、`Envelope>=0`、`bFailed` 一致性全部校验）。
- `CosmStructure::FCosmJoint` 追加 `ShearStrengthN/BendingStrengthNm/TorsionStrengthNm`（<=0 沿用 `StrengthN` 推导）；新增 `JointCapacityForEdge`，`FindOverloadedJoints`、`ResolveStructuralFailure` 日志与 `AVessel::BuildJointCapacityByEdge` 统一使用。

### 1.2 `AVessel` 集成

- 新增 CVar `cosm.RigidBody.DamageWindow`（默认 `1`；`0` 回到旧的单步 `FindOverloadedJoints(...,1.0)` 立即断裂路径）。
- `AVessel` 持有 `FCosmDamageTracker JointDamageTracker`、缓存容量数组与最近一步结果 `LastJointDamageStep`；拓扑/级数/支撑杆状态变化或组装重建时按 FNV 哈希重置 tracker/容量，正常步只做缓存容量计算与 tracker 更新，不逐子步分配。
- 固定步末（无冲击）由力账本截面载荷/边容量驱动 `Update(SimSeconds, ..., bImpulse=false)`；`NewlyFailedJoints` 非空才调用 `ResolveStructuralFailure`。硬接触冲击路径用 `bImpulse=true` 更新同一 tracker，极端冲击仍由 `InstantBreakUtilization` 立即断裂。热损伤路径保持原有 `ResolveStructuralFailure(true)` 语义。
- 新增公开只读/持久化 API（仅新增）：`GetJointDamage/GetJointDamageEnvelope/IsJointDamageFailed/GetDamagedJointCount/GetLastJointDamageStep/BuildJointCapacityByEdge/CaptureJointDamageState/RestoreJointDamageState/CaptureJointDamageArray/CaptureJointDamageEnvelopeArray/RestoreJointDamageArrays`。

### 1.3 多体拆分与 rails 交接（`CosmMultibody`）

- `FCosmMultibodySystem::BreakJointsAndSplit(JointIndices, bRemoveJoints)`：先记录全体体质量/线动量/关于原点角动量及归一化尺度；将指定关节作为失效边（可选移除），按剩余关节确定性分组，每分量用 COM 参考帧合并；返回 `FCosmMultibodySplitResult`（`Components[]`、`RemovedJoints`、`MassError/LinearMomentumError/AngularMomentumError`、`bConserved`），重置岛屿/休眠和 rails 快照。
- `PrepareRailsHandoff(MaxRelativeSpeedMps, MaxRelativeAngularSpeedRadPerSec)`：以合并复合刚体状态为共同 COM 状态，按刚体共同运动（`V_com + Ω×(C_i - G)`、`Ω`）测量相对速度/角速度并判定稳定；保存相对布局快照；把各体速度投影为共同刚体运动（位置/姿态不变，总 P/L 守恒）。
- `ResumeRailsHandoff(CommonComPositionM, CommonComVelocityMps, CommonAttitude, CommonAngularVelocityLocalRadPerSec)`：按快照与新共同状态重建各体位置/姿态/速度，内部相对速度为零；`PositionCorrectionM` 记录相对上次交接位置的最大位移；`Cycles` 在每次成功 Resume 后递增（100 对交接后为 100）。

### 1.4 持久化与检查点

- `FCosmVesselSystemsState` 追加 `TArray<double> JointDamage`、`JointDamageEnvelope`（缺省空，旧档兼容）；`IsValid` 校验长度一致、有限性与范围。`AVessel::CaptureSystemsState` 写入 tracker 数组；`RestoreSystemsState` 仅在数组数量匹配当前 `StructureGraph.Joints.Num()` 且合法时恢复，否则清空 tracker（旧档/拓扑变化/损坏数据安全回退），并记录告警。
- `FCosmFlightCheckpoint` 追加 `JointDamage/JointDamageEnvelope` 与 `ValidJointDamage` 校验；`Resolve` 拒绝不匹配/NaN/越界数据，旧档空数组合法；`UCosmFlightControlSubsystem::CaptureProgram` 采集，`RestoreProgram` 新增可选数组重载并在 `CosmSaveSubsystem` 载入路径传入；旧签名保留。
- 未改变 `UCosmSaveGame::CurrentSchema`（仍为 6）。

## 2. 验证结果

### 2.1 新增纯核心单测（8 项，Editor）

日志：`Saved\Logs\Tests-20261223-231421.log`（包含在编辑器全量 213 项内，全部 PASS）。

| 测试 | 覆盖 | 关键实测 | 结果 |
|---|---|---|---|
| `CosmFoundry.Damage.TimeWindow` | 低于额定无损伤；单步 1.6x 峰值衰减；持续 1.3x 失效；2.0x 瞬断且排序；禁用模式 | spike damage=0.025、envelope=1.6；sustained failed step=80/expected=80、damage=1.0、envelope=1.3；瞬断 2 个关节升序返回 | PASS |
| `CosmFoundry.Damage.ImpulseAccumulation` | 1.4x 单次冲量、低于额定冲量、5 次累计失效、2.5x 瞬断、`ApplyImpulseDamage`、卸载不愈合 | 单次 0.4*0.5=0.2 damage；第 5 次累计到 1.0 失效；extreme 立即失败；非法输入被拒绝 | PASS |
| `CosmFoundry.Damage.CapacityAndSnapshot` | 四种模式容量与剪切/弯曲/扭转覆盖、回退强度；快照合法/非法恢复；数量变更重置 | 覆盖后 axial=1000/shear=400/bend=250/torsion=600；fallback 800（bending 1600）；NaN/越界/负包络/不一致失败标记/长度不匹配均拒绝且原状态不变 | PASS |
| `CosmFoundry.Multibody.BreakJointsAndSplit` | 链式多体断一边后的 3 分量、质量/线动量/角动量守恒、原体保留、断后继续 Step | components=3、massErr=0、linearErr=0、angularErr=5.660e-17、jointsLeft=1、conserved=1；后续 Step 有限、4 个独立簇 | PASS |
| `CosmFoundry.Multibody.RailsHandoffCycles` | 100 次交接、快照/恢复、稳定判据、原点平移纠偏、动量守恒 | 首次 relV=0.942/relW=0.093 判不稳定；100 次循环 stable=1/finite=1/correction=0；原点平移 1237.750 m 报告一致 | PASS |
| `CosmFoundry.Multibody.ScalePerformance` | 20/100/500 部件柔性链+支撑杆 120 Hz 60 步纯核心耗时与预算 | 20: p50 0.0464 / p95 0.0474 / p99 0.0493 / max 0.0507 ms（预算 0.50）；100: 0.2400/0.2705/0.3009/0.3579（预算 2.00）；500: 1.3459/1.6806/1.7777/1.8977（预算 8.00）；CSV 见 §2.3 | PASS |
| `CosmFoundry.FlightData.CheckpointJointDamage` | 检查点可选损伤数组合法/旧档空/非法拒绝 | 合法 3 项往返；空数组旧档通过；长度不匹配、NaN、>1、负包络均拒绝 | PASS |
| `CosmFoundry.FlightData.LongCoast183Days` | 183 天（15,811,200 s）Kepler 二体滑行 | 周期 163241.9 s、96.9 圈、energyErr=0、hErr=0、perimeter=24,613,359.7 m；周期后状态复现，半径有界 | PASS |

### 2.2 新增玩法/编辑器回归（2 项）

| 测试 | 覆盖 | 关键实测 | 结果 |
|---|---|---|---|
| `CosmFoundry.Flight.DamagePersistence` | 3 部件堆叠关节损伤种子、空数组/长度不匹配回退、保存/读档往返、`CaptureSystemsState` 持久化 | 读档后 joints=2、d0=0.250、d1=0.550、e0=1.000、e1=1.400；空旧档与不匹配数组清空 tracker | PASS |
| `CosmFoundry.Flight.RailsHandoff100` | 真实 `AVessel` 100 次手动↔rails、质量守恒、183 天 rails 滑行与轨道相位推进 | leaveFailed=0、returnFailed=0、maxDrift=0.0 m、finite=1、mass=18290.0 kg；183 天：reached=15,811,200.0 s、r=2,200,000 m、v=4223.31 m/s、finite=1 | PASS |

### 2.3 全量回归矩阵（最终代码）

| 检查 | 结果 | 日志/报告 |
|---|---|---|
| Editor 构建 | BUILD SUCCEEDED | `Saved\Logs\Build-CosmFoundryEditor-Development-20261223-231351.log` |
| 编辑器全量 `CosmFoundry` | **213/213 PASS** | `Saved\Logs\Tests-20261223-231421.log` |
| 玩法 `CosmFoundry.Baseline+CosmFoundry.Flight` | **68/68 PASS**（含 HardContact/RepeatImpact/LocalFracture/BraceRetainsBranch/FractureFleetRoundTrip/StructuralLoads/DamagedRestart/CommandOverheat、DamagePersistence、RailsHandoff100、Baseline.EphemerisAndRebase、LegacySaveRestore） | `Saved\Logs\GameplayTests-20261223-231510.log` |
| RenderedGame `Flight.VisualizationWindows+TransferPlannerWindow+PorkchopPlot` | **3/3 PASS** | `Saved\Logs\RenderedGameplayTests-20261223-232448.log` |
| 玩法性能 `CosmFoundry.Performance.ManualScale` | **1/1 PASS** | `Saved\Logs\GameplayTests-20261223-232535.log`；报告 `PERF-004-20261223-152553-001` |
| 自动转移冒烟 `RunAutoTransferSmoke.cmd` | **PASS** | `Saved\Logs\AutoTransferSmoke-20261223-232613.log` |
| 桌面监测器 `Tools\FlightMonitor\Test.ps1` | **PASS** | `Saved\Tools\Test-33079529ab6c430f84a292eaf0997b1f` |
| 回滚 `cosm.RigidBody.DamageWindow 0` + HardContact/RepeatImpact/LocalFracture/StructuralLoads | **4/4 PASS** | `Saved\Logs\GameplayTests-20261223-232613.log` |

### 2.4 性能

**20/100/500 部件纯核心性能场景**（`CosmFoundry.Multibody.ScalePerformance`，CSV：`Saved\TestReports\Performance\S27_MultibodyScale_20261223-231452.csv`，60 步，120 Hz、2 子步、6 速度迭代；纯核心步不含渲染/UWorld）：

| 部件 | mean ms | p50 ms | p95 ms | p99 ms | max ms | p99 预算 | 结果 |
|---:|---:|---:|---:|---:|---:|---:|---|
| 20 | 0.0466 | 0.0464 | 0.0474 | 0.0493 | 0.0507 | 0.50 | PASS |
| 100 | 0.2462 | 0.2400 | 0.2705 | 0.3009 | 0.3579 | 2.00 | PASS |
| 500 | 1.4049 | 1.3459 | 1.6806 | 1.7777 | 1.8977 | 8.00 | PASS |

**`ManualScale`（PERF-004，整机手动积分，纯单刚体快速路径）**：

| 指标 | S25 `PERF-004-20261223-085552-001` | S26 `PERF-004-20261223-111953-001` | S27 `PERF-004-20261223-152553-001` | 相对 S25 |
|---|---|---|---|---|
| `manual_integration_ms` mean | 0.007577 | 0.008345 | 0.008132 | +7.3% |
| median | 0.008199 | 0.009801 | 0.008401 | +2.5% |
| p95 | 0.011802 | 0.012998 | 0.011802 | **0.0%** |
| p99 | 0.026699 | 0.025500 | 0.025801 | -3.4% |
| max | 1.377400 | 1.046598 | 1.529500 | +11.0% |
| `manual_integration_count` | 133,276 | 124,058 | 124,630 | -6.5% |

S27 手动路径每固定步增加损伤 tracker 更新（边数少，容量数组缓存重建仅在拓扑/级数/支撑变化时进行）；p95 与 S25 持平（在方案 ≤5% 目标内），均值绝对增量约 0.55 µs/积分，属可接受范围。轨道场景接触/多体行计数仍为 0。

## 3. 已知边界

1. 损伤参数（0.15 s 窗口、0.20 s 过载时间、2.0 瞬断阈值、0.5 冲量增益）为集中配置的估算原型值，未做真实材料/部件标定；VAB/UI 调参留待后续。
2. 默认 `AVessel` 仍为 D24/S25 单刚体 + 结构账本快速路径；`CosmMultibody` 的多体拆分/交接为纯核心能力与测试覆盖，尚未接入默认游戏多体路由（普通焊接整船、对接权威状态与存档 schema 不变）。
3. 关节损伤在拓扑/级数/支撑变化或 `BuildModularAssembly` 重建时重置（哈希变化）；同拓扑重建保留累计损伤。旧档缺省为空数组，读档时清空 tracker，不做自动修复。
4. 热损伤/断裂路径保持原逐事件语义，不经过损伤时间窗；冲击路径使用单步冲量等效损伤 + 极端阈值，替代旧单步即时判据。
5. `bStrutsEnabled` 兼容保留为调用方容量缩放；`JointCapacityForEdge` 的逐模式覆盖已接入 `FindOverloadedJoints`/`ResolveStructuralFailure`/损伤容量，但尚未新增 VAB 逐边编辑界面。
6. 183 天滑行为二体 Kepler 解析传播 + 真实 rails Tick 推进（单次 4096 个受控步覆盖 183 天并推进轨道相位）；未做 183 天 N 体/受摄动或长时间高倍 warp 压力测试。
7. 20/100/500 部件性能为纯核心物理步报告，不含渲染、碰撞烹饪或 UWorld；整机 `ManualScale` 口径已单独列出。

## 4. 结论

S27 的损伤时间窗/冲量损伤（含极端瞬断与重复冲击累计）、边容量覆盖、`AVessel` 接入与 `DamageWindow` 回滚、多体失效关节移除/拆分守恒（≤1e-8）、100 次手动↔rails 交接与 183 天轨道滑行、可选关节损伤存档/检查点字段、20/100/500 部件性能预算均已完成并通过测试。S24–S27 刚体物理方案四个阶段现已全部实施、验证并推送。
