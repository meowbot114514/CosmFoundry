# S24 定步长与刚体核心验证（2026-12-23）

> 范围：S24 阶段——固定步累加器、渲染位姿发布、`FCosmRigidBodyState` 纯核心、单刚体委托、物理姿态权威化与旧路径回滚开关。
> 方案与审计：[刚体物理系统完善方案](../Refactor/RIGID_BODY_PHYSICS_PLAN_2026-12-23.md)、[耦合程度审计](../Refactor/RIGID_BODY_COUPLING_AUDIT_2026-12-23.md)。
> 结论：**通过**（编辑器 184/184、玩法 Baseline+Flight 65/65、RenderedGame 3/3、ManualScale 1/1、smoke PASS、Monitor PASS、回滚开关抽测 PASS）。

## 1. 实现摘要

### 1.1 纯物理核心（不依赖 UWorld / Actor / Camera / GEngine）

- 新增 `Plugins/CosmVessel/Source/CosmVessel/Public/CosmRigidBody.h` 与 `Private/CosmRigidBody.cpp`：
  - `FCosmVesselFixedStepClock`：默认 `StepSec = 1/120 s`、`MaxFrameSec = 0.5 s`、`MaxCatchupSteps = 60`；`Advance(FrameDeltaSec)` 只返回完整固定步数，剩余量留在 `AccumulatorSec`（`GetAlpha()` 给出 `[0,1)` 的渲染余量），超大帧/积压计入 `DroppedSec`。单步计算带 `1e-9` 浮点容差，避免 `1/60 s` 少算一步。
  - `FCosmVesselRigidBodyState`：体参考原点位置/线速度（父天体惯性系）、姿态四元数、局部分角速度、质心偏移、质量、惯量张量及过滤逆；提供质心/点速度、姿态归一化、半隐式欧拉平动 `AdvanceTranslationSymplectic`、复用 `FCosmVesselDynamics::AdvanceRotation` 的 RK4 陀螺转动 `AdvanceRotation`、按局部点施加冲量的 `ApplyImpulseAtPointLocal`。
- 核心头文件不包含 `GameFramework/`、`Camera/`、`Components/`、`Materials/`、`Engine/Engine.h`、`CosmPlanetActor.h`，也不调用 `GetWorld()` / `GetActorQuat()` / `SetActorLocation()` / `GEngine`。

### 1.2 `AVessel` 适配层

- `AVessel` 新增 `FCosmVesselRigidBodyState ManualBodyState` 作为手动飞行单一权威状态，替换分散的 `ManualRelPosM` / `ManualRelVelMps` / `ManualAngularVelocityLocalRad`；`CenterOfMassLocalM`、`InertiaTensorLocalKgM2`、`InverseInertiaTensorLocalKgM2` 保留为公开兼容缓存，并在 `UpdatePhysicsMass()` 同步到核心状态。
- 新增公共只读接口（既有 `AVessel` API 均未删除或改签名）：`GetPhysicsAttitude()`、`GetPhysicsUpVector()`。手动飞行物理/制导/结构/对接/RCS/遥测/EVA 读取物理姿态；Actor 四元数只作渲染视图。外部直接 `SetActorRotation`（脚本、存档恢复、测试）通过在 Tick 与关键入口比对 `LastPublishedAttitude` 被接纳为物理姿态；`AlignToLaunchPad`、`ApplyRuntimeState`、`SetBodyRelativeState`、`FollowDockHost` 等显式同步。
- `AVessel::Tick` 手动分支：
  - 使用 `LastTickUniverseTimeSec` 计算每帧宇宙时间增量（首次回退到 `DeltaTime * clamp(warp, 1, 4)`，均钳制 `[0,1]`），喂给 `ManualStepClock.Advance()`，只运行完整固定步，不再立即积分余数。
  - 每步调用 `IntegrateManualFlight(1/120)`；`IntegrateManualFlight` 记录步前 `PrevManualRelPosM/PrevManualAttitude`，平动调用 `ManualBodyState.AdvanceTranslationSymplectic`，转动临时切回本步质量/惯量快照后调用 `ManualBodyState.AdvanceRotation`，再恢复质量流更新后的最新缓存。
  - 渲染发布：`ManualRenderAlpha = clock.GetAlpha()`；按剩余 alpha 对上一/当前固定步的体相对位姿差分做一阶外推，并在 `LastStateUniverseTimeSec + alpha * StepSec` 重新求父天体中心后发布 Actor 位置；姿态用上一/当前步四元数轴向角外推。这样既保持固定步余量不进入物理，又不会让停泊/着陆船体因父天体轨道速度（约 21 m/固定步）落后发射台一整步。休眠、rails、对接从船分支保持原有/专用同步逻辑。
  - CVar `cosm.RigidBody.FixedStep` 默认 `1`；置 `0` 时保留旧尾步立即积分 + 当前位发布的回滚路径。
- 状态重置/模式切换（`SyncManualFrameFromUniverse`、`SetBodyRelativeState`、`SetUniverseState`、`ApplyRuntimeState`、`FollowDockHost`、`AdvanceRails`、`ForceRailsState*`、`UndockPort`、`AlignToLaunchPad`）会重置累加器/插值、同步 `ManualBodyState.Attitude` 与 `LastTickUniverseTimeSec`；`bManualAttitudeValid` 在 rails 状态清除、在手动初始化时重建。

### 1.3 接触、断裂与单刚体边界

- S24 保持既有接触弹簧/阻尼/子步、力账本、结构载荷与断裂/分离行为不变；`IntegrateManualFlight` 内仍按原顺序调用这些既有逻辑，只把平动/转动数学交给核心并读取物理姿态。
- 分离/断裂/整流罩喷出的子船与碎片生成变换使用物理姿态；对接跟随以主船物理状态算运动学、以主船渲染变换挂接从船视觉；`UndockPort` 同步重置从船时钟并修正分离冲量方向姿态。
- 接触/断裂步骤后切入点保持在 `IntegrateManualFlight` 步尾，供 S25/S26 将接触/约束求解器迁移为固定步求解岛。

## 2. 验证结果

### 2.1 纯核心自动化（新增）

| 测试 | 覆盖 | 结果 |
|---|---|---|
| `CosmFoundry.Vessel.FixedStepClock` | 1/60 两步、1/240 跨帧余量/alpha、144 Hz 累计步数、超大帧丢弃、MaxCatchupSteps、负值/NaN/非法 StepSec | PASS |
| `CosmFoundry.Vessel.RigidBodyState` | 半隐式欧拉平动、COM/点速度、无力矩非对称体 L/E 守恒、局部点冲量及零冲量无操作 | PASS |
| `CosmFoundry.Vessel.FixedStepFrameRateIndependence` | 30/60/144/240 FPS 下 2 s 同一模拟时间均恰好 240 个固定步，位置/速度/角速度/姿态一致（1e-9） | PASS |
| `CosmFoundry.Vessel.RigidBodyLegacyParity` | 新核心与 `FCosmVesselDynamics` 旧平动/转动 API 在含/不含气动阻尼的 240 步后一致（1e-10） | PASS |

专项运行日志：`Saved\Logs\Tests-20261223-135404.log`（4/4 PASS）；已包含在最终编辑器全量中。

### 2.2 全量回归矩阵（最终代码）

| 检查 | 结果 | 日志/报告 |
|---|---|---|
| Editor 构建 | BUILD SUCCEEDED | `Saved\Logs\Build-CosmFoundryEditor-Development-20261223-135639.log` |
| 编辑器全量 `CosmFoundry` | **184/184 PASS** | `Saved\Logs\Tests-20261223-135651.log` |
| 玩法 `CosmFoundry.Baseline+CosmFoundry.Flight` | **65/65 PASS** | `Saved\Logs\GameplayTests-20261223-135732.log` |
| RenderedGame `Flight.VisualizationWindows+TransferPlannerWindow+PorkchopPlot` | **3/3 PASS** | `Saved\Logs\RenderedGameplayTests-20261223-140638.log` |
| 玩法性能 `CosmFoundry.Performance.ManualScale` | **1/1 PASS** | `Saved\Logs\GameplayTests-20261223-140722.log`；报告 `PERF-004-20261223-060740-001` |
| 自动转移冒烟 `RunAutoTransferSmoke.cmd` | **PASS** | `Saved\Logs\AutoTransferSmoke-20261223-140800.log` |
| 桌面监测器 `Tools\FlightMonitor\Test.ps1` | **PASS** | `Saved\Tools\Test-c01abfa128d545ca868470514d5a8150` |
| 回滚开关 `cosm.RigidBody.FixedStep 0` + `Flight.Landing.PadStability` | **1/1 PASS** | `Saved\Logs\GameplayTests-20261223-135513.log` |

### 2.3 性能对比（ManualScale，PERF-004）

| 指标 | S23 基线 `PERF-004-20261223-042653-001` | S24 `PERF-004-20261223-060740-001` | 变化 |
|---|---|---|---|
| `manual_integration_ms` mean | 0.015056 ms | 0.007493 ms | -50.2% |
| `manual_integration_ms` median | 0.016101 ms | 0.008199 ms | -49.1% |
| `manual_integration_ms` p95 | 0.025600 ms | 0.012401 ms | **-51.6%** |
| `manual_integration_ms` p99 | 0.039700 ms | 0.025101 ms | -36.8% |
| `manual_integration_ms` max | 1.398999 ms | 1.400203 ms | +0.09% |
| `manual_integration_count` | 129,030 | 132,660 | +2.8%（场景窗口变化） |
| `max_joint_utilization` max | 0.021024 | 0.021024 | 持平 |

默认刚性整船手动积分 p95 显著优于基线，满足“不劣化 >5%”的门槛；max 仅高 0.09%。

## 3. 已知边界与后续阶段

1. **`IntegrateManualFlight` 阶段拆分未全部完成**：S24 已抽出固定步时钟、渲染发布、物理态度同步与核心委托，并保持接触/结构/账本行为；但 `IntegrateManualFlight` 仍包含力装配、接触子步与断裂后处理的长函数体。按耦合审计的阶段目标（每阶段 ≤150 行、入口 ≤30 行），该项留待 S25 接触求解器迁移时继续拆分，避免在行为敏感阶段做纯搬移回归。
2. **渲染平滑策略**：固定步余量进入物理（无尾步积分）；渲染用上一固定步差分按余量外推并在渲染时刻重求父天体中心，以保持与 PQS/发射台同帧。若未来需要严格零外推的插值观感，可在 S25 的每子步状态上做标准 prev/current alpha 插值并统一处理天体中心时刻。
3. **存档/检查点**：S24 未改 `FCosmVesselRuntimeState`/`FCosmVesselCheckpoint` 格式，仍保存 Actor 旋转；S27 再扩展物理姿态与多体局部状态字段，旧档继续兼容。
4. **休眠分支**：休眠船体仍在固定步边界直接同步 Actor，不参与手动渲染外推；S27 休眠岛重构时统一处理。
5. **CVar 回滚路径**：仅对 `Flight.Landing.PadStability` 做了抽测；默认走固定步路径，全量回归均在默认开关下完成。

## 4. 结论

S24 的固定步调度、纯刚体核心、单刚体委托、物理姿态权威化和渲染发布均已落地并通过全量回归；性能无回归且手动积分 p95 明显改善。可进入 S25（接触与约束求解器）阶段，并在迁移接触子步时继续完成 `IntegrateManualFlight` 阶段函数拆分。
