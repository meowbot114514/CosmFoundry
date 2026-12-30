# 时间变速精度与自动变速倍率优化（2026-12-30）

## 1. 问题

1. **亚轨道/低近心点轨道被锁在 4x**：`CosmWarpPolicy::ComputeCap` 对
   `PeriapsisAltitudeM < SafeAltitudeM` 的有界轨道整圈返回
   `MaxAtmosphereWarpRate`（默认 4x）。亚轨道跳跃在远地点可能离大气层
   仍有数百公里、且轨迹是解析 rails，但仍被整段限制在 4x。
2. **手动到 rails 的交接帧存在精度缝隙**：旧策略在手动状态、安全高度以上
   就直接给出 `MaxSpaceWarpRate`，而 `AVessel` 要到同帧 Tick 才把飞船切到
   rails；这个手动帧可能消耗一个 rails 级宇宙时步。
3. **自动变速 cap 变化突兀**：接近边界/目标的 cap 用固定 `20x` 剩余时间，
   降速窗口只有约 0.05 s 真实时间，且没有把目标时刻注册为共享时钟事件，
   长帧可能越过目标或再入边界。
4. **时钟事件截断的浮点重构**：`End = Start + UniDelta` 在事件截断时可能
   因 `Start + (Event - Start)` 舍入出现极小的过冲/欠冲；帧时间也未做
   有限性/非负清洗。
5. **目标 warp 缺少时钟事件**：机动节点点火有事件保护，但地图事件、转移
   窗口等目标 warp 只靠逐帧 `Remaining` cap，帧时间突增时可能越过目标。

## 2. 改动

### 2.1 二体入轨方向边界预测

- `Plugins/CosmOrbital/Source/CosmOrbital/Public/CosmKepler.h`
- `Plugins/CosmOrbital/Source/CosmOrbital/Private/CosmKepler.cpp`

新增 `CosmKepler::TimeToInboundRadius(Elements, GM, FromTimeSec, TargetRadiusM, OutTimeSec)`：

- 椭圆：由 \(r=a(1-e\cos E)\) 求目标半径的入轨偏近点角
  \(E_t=2\pi-\arccos((1-r_t/a)/e)\)，再按平近点角差计算剩余时间；
- 双曲线：只对入轨分支计算，外向逃逸返回 false；
- 目标低于近心点、圆轨道高于目标、状态已在目标半径以内时返回明确结果。

### 2.2 自动变速 cap

- `Source/CosmFoundry/Public/CosmWarpPolicy.h`
- `Source/CosmFoundry/Private/CosmWarpPolicy.cpp`
- `Source/CosmFoundry/Private/CosmPlayerController.cpp`

1. `ComputeApproachCap(SecondsToBoundary, MinRate, MaxRate)` 使用
   `RampSec = 0.5 s` 的线性时间常数：`clamp(T/0.5, MinRate, MaxRate)`。
2. `ComputeSafetyWarpCap` 对“在轨、近心点低于安全高度、当前高于安全高度”的
   椭圆/双曲线入轨段，不再固定返回 4x，而是用
   `TimeToInboundRadius` 求下一个安全高度边界并套用 `ComputeApproachCap`。
   外向逃逸双曲线仍直接使用空间上限。
3. `ComputeCap` 中手动状态高于安全高度时只返回
   `min(MaxAtmosphereRate, MaxSpaceRate)`，直到飞船真正切到 rails；
   `AVessel::UpdateModes` 改用**请求倍率**决定是否自动切 rails，避免
   “cap=4 导致永远切不过去”的死锁。
4. 目标 warp（`ACosmPlayerController::BeginTargetWarp`）同步注册/更新共享
   时钟事件到 `WarpTargetSec`，节点、地图事件、转移窗口都精确停在目标时刻。

### 2.3 轨道器大气边界时钟事件

- `Plugins/CosmVessel/Source/CosmVessel/Public/CosmVesselActor.h`
- `Plugins/CosmVessel/Source/CosmVessel/Private/CosmVesselActor.cpp`
- `Plugins/CosmVessel/Source/CosmVessel/Private/CosmVesselDocking.cpp`

每艘在轨飞船维护一个共享时钟事件（`WarpBoundaryEventHandle`）：

- 事件时刻为下一次入轨穿过
  `R_surf + max(AtmosphereTopM, 0) + LeaveRailsMarginM - 10 m`；
- `AdvanceRails` 引入后、`UpdateModes`（使用上一帧状态）来不及响应时，
  在轨道 Tick 中直接检查推进后的新鲜状态并切回手动、调用
  `SetWarpIndex(0)`；
- `LeaveRailsNow`、SOI 径向退化切换、`SetBodyRelativeState`、`EndPlay`
  都会注销事件，避免残留事件卡住时钟；
- `AdvanceRails` 最后一个子步直接取 `TargetEpochSec`，消除
  `Start + TotalDelta * Step / Steps` 的 ulp 误差。

### 2.4 时间子系统精度

- `Plugins/CosmCore/Source/CosmCore/Private/CosmTimeSubsystem.cpp`

1. `RealDeltaTime` 做有限性与非负清洗；
2. 事件截断时直接写 `LastStep.EndUniverseTimeSec = NextEventSec`，并按
   精确差值扣减 `PendingUniverseSec`；
3. `SetUniverseTime` 同步重置 `LastEffectiveRate`；
4. 性能指标使用清洗后的帧时间。

## 3. 验证

构建与测试在 C: NVMe 镜像
`C:\Users\meowb\AppData\Local\Temp\opencode\cf` 完成，
`CosmFoundryEditor Win64 Development` 构建通过（日志
`Saved/Logs/Build-warp-20261230-135858.log`、`Build-warp3-20261230-142542.log`）。
测试前已通过 `Scripts/Test/StartTestMonitors.ps1 -SavedDir <mirror>\Saved`
打开并确认 Aero Monitor / Flight Monitor 实时窗口指向本次镜像 Saved 目录。

| 测试 | 结果 | 日志 |
|---|---|---|
| `CosmFoundry.Warp` 10 项 + `CosmFoundry.Orbital.TimeToInboundRadius` | 11/11 通过，含新增 `ManualHandoffStaysBehindCap`、`EventExactTimeAndSanitizedDelta`、`TimeToInboundRadius` | `Saved/Logs/Tests-warp-20261230-142019.log` |
| `CosmFoundry.Core.OriginSoiWarpAudit` + `CosmFoundry.Orbital.TransitionContinuity` | 2/2 通过 | `Saved/Logs/Tests-origin-20261230-142410.log` |
| `CosmFoundry.Flight.SuborbitalAutoWarp`（新增） | 1/1 通过：300 km 远地点亚轨道 cap > 4x 且不超过天体空间上限；入轨前 1 s 回落到大气带 | `Saved/Logs/GameplayTests-suborbit-20261230-143010.log` |
| `CosmFoundry.Flight.MapAutoBurn`、`LaunchPadCoRotation`、`Landing.PadStability` | 3/3 通过 | `Saved/Logs/GameplayTests-warp-20261230-142106.log` |
| `CosmFoundry.Baseline.FiniteNodeBurn`、`Flight.AutoTransferToDustmoon`、`Flight.Deorbit` | 3/3 通过 | `Saved/Logs/GameplayTests-warp2-20261230-142142.log` |
| `CosmFoundry.Baseline`（游戏基线全量） | 32/32 通过 | `Saved/Logs/GameplayTests-baseline-20261230-142221.log` |

### 自动化断言覆盖点

- `CosmFoundry.Orbital.TimeToInboundRadius`：椭圆远地点、椭圆外向段、目标低于近心点、圆轨道、双曲线入轨/逃逸。
- `CosmFoundry.Warp.ManualHandoffStaysBehindCap`：手动高于安全高度仍返回 4x；切 rails 后返回空间 cap；`ComputeApproachCap` 的线性、上限、下限与非法输入行为。
- `CosmFoundry.Warp.EventExactTimeAndSanitizedDelta`：事件时间精确落点（bit-exact）、广播步结束时间一致、余量保留；负/NaN 帧时间不推进且不污染积压。
- `CosmFoundry.Flight.SuborbitalAutoWarp`：真实游戏世界中 300 km 远地点 / 50 km 近心点亚轨道 rails 的 `ComputeSafetyWarpCap` > 4x、`UpdateWarpSafety` 生效后共享 cap 与有效倍率 > 4x；入轨边界前 1 s 回落至 4x 大气带。

## 4. 说明

- 地面静止 cap 未改动，仍为 `min(MaxSettledGroundWarpRate, max(MaxAtmosphereWarpRate, 1))`，维持地表 PQS 显示安全。
- 大气内/安全高度内的切换仍回落到手动实时段；本次只放开远地点/远边界段的解析 rails 高速，并通过时钟事件保证不会越过再入边界。
- 本轮没有提交或推送；E: 工作树中并行会话的其他改动保持原样。
