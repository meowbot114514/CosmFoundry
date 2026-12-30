# 浮动原点 float→double 与抖动验证（2026-12-29）

> 基线：`E:\uep\CosmFoundry-DocsMain` `main` @ `08162de` 加当前未提交改动（含并行中的气动改动）。
> 范围：把原点/时间链路剩余的 CPU `float` 改为 `double`，并用自动化探针完成原定四步验证。
> 构建与测试在 C: NVMe 镜像（`C:\Users\meowb\AppData\Local\Temp\opencode\cf`）运行：E: 为 exFAT 外置 USB 盘，直接构建时 `cl.exe` 编译 `CosmOriginSubsystem.cpp` 20 分钟仅消耗 ~3 s CPU，无法完成。[构建与测试](../BUILD_AND_TEST.md) 已记录该盘的文件不稳定问题。

## 1. 代码改动

- `Plugins/CosmCore/Source/CosmCore/Public/CosmTimeSubsystem.h`：`FCosmSimulationStep::RealDeltaTimeSec` 与 `AdvanceAndGetDelta` 由 `float` 改为 `double`。
- `Plugins/CosmCore/Source/CosmCore/Private/CosmTimeSubsystem.cpp`：对应签名与去冗余转换。
- `Plugins/CosmCore/Source/CosmCore/Public/CosmOriginSubsystem.h`、`Private/CosmOriginSubsystem.cpp`：`TickAfterOrbit` 改为 `double`；新增 `GetFrameBodyHandle()` 诊断 getter；更正“UE world 是 float 厘米”的过时注释（UE 5.8 的 `FVector`/`FTransform`/`Chaos::FReal` 都是 double）。
- `Plugins/CosmCore/Source/CosmCore/Public/CosmTypes.h`：坐标约定注释同步为 LWC 事实。
- 新增 `Source/CosmFoundry/Private/Tests/CosmOriginVerificationTests.cpp`：三个验证用例，见下。

控制台变量 `cosm.Origin.FrameDrag` / `cosm.Origin.NearGroundThresholdM` 仍为 float，因为 UE 控制台变量系统只支持 float/int/bool/字符串，且它们只用于阈值比较。`CameraBoom->TargetArmLength` 等引擎字段未改类型（被 clamp 在 15–300 m，见前文分析）。

## 2. 验证结果

### 2.1 步骤 1 + 2 · 静止 rebase 计数与逐帧一致性（首轮，修复前默认阈值 3 km）

用例 `CosmFoundry.Origin.StationaryRebaseAudit`，长测参数 `-CosmOriginAudit`：飞船停在自转开启的赤道发射台，等待 4 s 沉降后，按三种配置各记录逐帧数据（60 / 60 / 30 s）。无渲染 `-game -Deterministic -FPS=60 -nullrhi`。本节是后续修复之前的首轮数据；修复后的复测见第 5 节。

| 配置 | 帧数 | rebase | 触发节奏 | 单帧最大步进 cm（rebase 帧 / 普通帧） | 60 s 最大漂移 cm | 飞船映射回读误差 cm | 行星映射回读误差 cm | 原点伸缩残差 cm |
| --- | ---: | ---: | --- | --- | ---: | ---: | ---: | ---: |
| 默认（阈值 3000 m，frame drag 开） | 3600 | 1→3（2 次） | t=18.50 s、40.97 s；每次 Δ=3269.7 m | 0.0003（0.0002 / 0.0003） | 0.6069 | 0.000048 | 0.000092 | 0.0000458 |
| 近地阈值关（阈值 0，frame drag 开） | 3600 | 3→3（0 次） | 无 | 0.0003（0.0000 / 0.0003） | 0.5941 | 0.000048 | 0.000000 | 0.000000003 |
| frame drag 关（阈值 3000 m） | 1800 | 7→30（23 次） | 约每 1.28 s，Δ≈3019.3 m | 0.0007（0.0006 / 0.0007） | 0.4144 | 0.000048 | 0.000000 | 0.0000458 |

结论：

- **rebase 频率假设成立**：自转开启时，即使飞船静止在发射台上，默认 3 km 近地阈值也会每 ~20 s 触发一次约 3.27 km 的全局 rebase（60 s 内 2 次）；把阈值设为 0 后 60 s 内 0 次；关掉 frame drag 后世界固定，原点相对行星以轨道速度漂移，rebase 频率升到每 ~1.28 s 一次（30 s 内 23 次）。触发间隔与 `ω×r ≈ 145 m/s` / 轨道 `≈ 2460 m/s` 的估算一致。
- **但在这组静止探针里没有看到 rebase 帧的台面相对跳变**：rebase 帧与普通帧的单帧最大步进同为微米级（0.0002–0.0007 cm），60 s 累计漂移 ≤ 0.61 cm，且飞船/行星 actor 与权威宇宙状态的映射误差 < 0.001 mm。
- **原点伸缩不变量成立**：`ΔUniverseOriginM = ΔFrameBody + 本次 rebase 增量` 的残差最大 0.0000458 cm（0.46 µm），来自 6e9 m 坐标处 double 加减的舍入，与估算一致；float→double 后映射本身没有引入抖动。
- 说明：该探针读的是每帧结束后飞船/台面 actor 位置，不等价于像素级渲染验证；在 `-nullrhi` 下看不到渲染代理或阴影是否在 rebase 帧闪动。

### 2.2 步骤 4 · float32 顶点边界实测

用例 `CosmFoundry.Origin.VertexFloatAudit`（实际游戏世界，读取 ProceduralMesh 的 CPU double 顶点并计算 `double(float(v)) - v`）：

| 网格 | 组件数 | 顶点数 | 最大局部坐标 | 最大 float32 截断误差 | 角误差（相对半径 2000 km） |
| --- | ---: | ---: | ---: | ---: | ---: |
| PQS 视觉块（块中心相对） | 356 | 387,684 | 22,097.6 m | 0.0871 cm（0.871 mm） | 4.36e-10 rad |
| 远景壳（行星本地） | 1 | 1,321,897 | 2,008,207.7 m | 11.3329 cm（113.3 mm） | 5.67e-8 rad |
| 海面球（本次未启用） | 0 | 0 | — | — | — |

结论：PQS 块中心相对方案在 float32 下最大误差不到 1 mm；远景壳如预测存在 11–16 cm 量级的 float32 量化，但对应角误差仅 5.7e-8 rad，在行星距离下是亚像素级。海面球在 Foundry-1 上未启用（PQS 水面接管）。远景壳/海面球可改成单位球+double 缩放来消除该量化，但对当前可见抖动不是优先项。

### 2.3 步骤 3 · SOI 边界与高 warp 合成审计

用例 `CosmFoundry.Core.OriginSoiWarpAudit`（合成行星 SOI 20,000 km，焦点以 5 km/s 径向穿出）：

| 场景 | 帧数/帧长 | 锚点滞后帧 | 切换帧世界步进 | 最大世界坐标 | 截断 rebase 帧 | 切换帧 drag |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| 正常节奏 | 240 × 0.25 s | 1 | 1,250 m（等于该帧焦点位移，无天体间距跳变） | 52,263 m | 0 | 250 m（行星位移） |
| 超长帧 | 6 × 4000 s | 0（直接选中恒星） | 20,317 km（含被丢弃的本帧锚点 drag） | 67,247,177 m | 5 | 0 |

- 正常节奏下：切换帧连续，最大世界坐标停在 50 km rebase 阈值附近；`FeedFrameAnchor` 用上一帧世界位置选 SOI，最多滞后 1 帧。
- 超长帧（对应极端 warp 下单帧数千秒）：切换帧丢弃旧锚点的 frame drag；之后每次 rebase 仍被 `ShiftAxis` 的 ±10,000 km 截断，而焦点每帧位移超过 10,000 km，导致原点**永远追不上**：世界坐标 20.3M → 29.9M → 39.5M → 48.9M → 58.1M → 67.2M m 逐帧增长。这是高 warp 帧长 > ~2000 s 时真实存在的设计缺口；即使世界坐标是 double，所有 float/世界相对系统都会受影响。
- 对先前判断的修正：此前猜测 SOI 切换会把焦点世界坐标直接跳出“新旧天体间距”并靠多帧 rebase 追赶，这在正常节奏下不成立——原点始终在焦点 50 km 内，切到恒星系后焦点世界坐标只按本帧自身位移变化。真正的问题是切换帧丢弃 drag、锚点滞后一帧，以及超长帧下 10,000 km/次限幅追不上。

## 3. 回归

- 构建：`CosmFoundryEditor Win64 Development` 成功（C: 镜像，含并行未提交的气动改动）。
- 编辑器全量：**290/290 通过**（`Tests-20261229-021325.log`，含新增 `OriginSoiWarpAudit`、既有 `PlanetFrameAlignment`、`Warp.HighRateTimeAccounting`）。
- 游戏专项：`StationaryRebaseAudit`（短测）、`VertexFloatAudit`、`Flight.LaunchPadCoRotation`、`Baseline.EphemerisAndRebase` 全部通过（`GameplayTests-20261229-020848.log`、`GameplayTests-20261229-021218.log`）。`LaunchPadCoRotation`：rotation=1 drift=0.0252 cm / maxStep=0.0004 cm，rotation=0 drift=0.0270 cm / maxStep=0.0002 cm。
- `Baseline+Flight` 全量：**115/115 通过**（`GameplayTests-20261229-021429.log`）。
- 证据日志已复制到 `Saved/Logs/OriginAudit-20261229-*.log`（长测 `-long`、编辑器全量 `-editor-full`、游戏专项 `-game-targeted`、基线专项 `-game-baseline`、编辑器专项 `-editor-targeted`）。这些日志来自 C: 镜像运行；`E:\uep\CosmFoundry-DocsMain` 中保留了源码、测试与文档改动，但没有在 E: 上重新构建二进制。

## 4. 后续建议（按优先级）

1. **体固连 frame drag**：原点跟随 `BodyCenter(t) + R_body(t)·C_body` 而不是只跟随 `BodyCenter(t)`；这样静止/共转物体世界坐标恒定，近地 3 km rebase 的周期性触发会自然消失（当前静止在自转行星上每 ~20 s 一次 rebase 已实测确认）。——**已尝试并回退，原因见第 5 节**。
2. **高 warp rebase 限幅**：不要用每次调用 ±10,000 km 截断去追赶高 warp 位移；按目标 `UniverseOriginM` 一次算出完整 int32 环绕目标，或引入帧快照并在高 warp 时跳过中间帧的逐帧 rebase。同步修正 `FeedFrameAnchor` 的上一帧位置滞后（用权威状态 + SOI 滞回）。——**限幅与多轮 rebase 已实现，见第 5 节；锚点滞后仍在**。
3. 远景壳/海面球改单位球或分块局部顶点（消除 11–16 cm 量化；当前亚像素，优先级低）。
4. 若继续排查“像素级闪动”，需要在带渲染的窗口/离屏环境做固定机位逐帧截图差分；本轮数值探针只覆盖 actor 映射、台面相对步进和顶点量化。

## 5. 后续修复与复测（2026-12-29 晚）

### 5.1 高 warp rebase 限幅（已实施）

- `CosmOriginSubsystem.cpp` 新增 `ComputeRebaseShift`：单次引擎原点平移上限从每轴 10,000 km 提高到 int32 厘米可表示的完整范围（每轴 ±21,474 km，保留 1 cm 余量避免引擎 int32 相减溢出）。`RebaseWorldToUniverseOrigin` 与自动 rebase 共用。
- `TickAfterOrbit` 的自动 rebase 改为每帧最多 8 轮：每轮按当前剩余焦点世界坐标计算可表示的位移并调用 `ApplyRebase`，再用实际生效的 `LastRebaseDeltaM` 扣减剩余量，直到回到阈值内。这样高 warp 单帧超过 21,474 km 的位移可在同一帧用 2–4 轮追平，而不是逐帧落后。
- 复测（`OriginSoiWarpAudit` 超长帧 4000 s）：修复前世界坐标 20.3M → 29.9M → 39.5M → 48.9M → 58.1M → 67.2M m 逐帧发散；修复后每帧位移约 (19.2–19.9M, 3.95–4.0M) m 在一次 rebase 内完成，世界坐标 20.32M → 20.16M → 20.00M → 19.84M → 19.68M → 19.52M m，保持有界并缓慢下降。正常节奏慢速场景不变：锚点滞后 1 帧、最大世界坐标 52,263 m、切换帧步进 1,250 m（无天体间距跳变）。

### 5.2 近地默认 rebase 阈值（已实施）

- `cosm.Origin.NearGroundThresholdM` 默认值从 3000 m 改为 50000 m（与空间阈值相同）；`0` 仍表示关闭近地 rebase（只保留 200 km runaway 上限）。原 3 km 阈值的依据（float32 地形块坐标在公里级世界坐标下不一致）在 UE 5.8 LWC 下不成立：PQS 块顶点是块中心相对 float、中心/actor 是 double，裂缝真因是相对旋转不一致（见 `PQS_IMPACT_2026-12-18.md`）。在自转平均 145 m/s 的地表上，3 km 阈值让静止飞船每 ~20 s 就触发一次全局 rebase；50 km 阈值下 60 s 漂移约 8.7 km，不触发 rebase。
- 复测（`StationaryRebaseAudit -CosmOriginAudit`，修复后）：

| 配置 | 帧数 | rebase | 单帧最大步进 cm（rebase 帧 / 普通帧） | 60 s 最大漂移 cm | 原点伸缩残差 cm |
| --- | ---: | ---: | --- | ---: | ---: |
| 默认（阈值 50000 m，frame drag 开） | 3600 | 1→1（0 次） | 0.0003 | 0.6071 | 0.000000000 |
| 阈值 0，frame drag 开 | 3600 | 1→1（0 次） | 0.0003 | 0.5951 | 0.000000000 |
| 阈值 3000 m，frame drag 关 | 1800 | 5→28（23 次） | 0.0007（0.0007 / 0.0007） | 0.4097 | 0.000045776 |

- 结论：默认配置下 60 s 内静止飞船 0 次 rebase（修复前 2 次），映射残差仍为 0；`frame drag` 关闭时仍每 ~1.28 s 一次 rebase（23 次/30 s），且 rebase 帧无相对跳变。CVar 仍可覆盖回 3000 验证旧行为。

### 5.3 体固连（含自转）frame drag + Chaos 桥旋转世界系换算（已实施）

- **第一次尝试（仅改原点）已回退**：只把原点改成 `O = P + R(t)·C_body` 时，`StationaryRebaseAudit` 出现 `HARD LANDING: vertical -7.1 m/s`、台面相对漂移 8.7 km、单帧步进 242.6 cm。原因是近地 Chaos 桥在世界空间模拟并假设世界速度等于天体相对惯性速度；世界系随自转后，静止飞船的世界速度应为 0 而不是 145 m/s。该次尝试已回退并在 `SetFrameBody` 注释留存记录。
- **最终实现**：
  - `UCosmOriginSubsystem`：`O = BodyUniM + R(t)·C_rot + C_inert`。`C_rot` 为体固连偏移，长度限制在近地杠杆臂 `SurfaceRadius + max(AtmosphereTop, 50 km) + 25 km` 内，超出部分进入惯性偏移 `C_inert`；高轨/SOI 边界/恒星自动退化为平移拖拽。新增 `SetFrameBody(Handle, Pos, BodyQuat, LeverCapM)`、`SetFrameRotationEnabled/IsFrameRotationEnabled`、`GetFrameCoRotOffsetUniverseM()`（`A = R·C_rot`，仅在本帧 frame drag 实际生效且旋转启用时非零）、`GetFrameDragQuat()`；`InitializeOriginAt`、`ApplyRebase`、换锚、旋转输入跳变（>5°/帧）都会重捕获偏移，当帧不产生拖拽跳变。
  - `UCosmOrbitSubsystem::FeedFrameAnchor`：按 `cosm.PlanetRotation` 与天体 `RotationPeriodSec/AxialTiltDeg` 用 `FCosmBodyRotation::Evaluate` 算四元数，连同杠杆臂上限传给原点子系统。
  - `UCosmVabSubsystem`：进入 VAB 冻结星球视觉自转时 `SetFrameRotationEnabled(false)`（保持平移拖拽），`ClearVabBodyFramePin` 解冻时恢复 true 并重捕获偏移。
  - `AVessel` 近地 Chaos 桥（`CosmVesselActor.cpp`），仅当原点锚定天体 == 飞船 `ManualBody` 时应用：
    - `EnterChaosSurface`：世界初速 `= 质心体相对惯性速度 − ω×A`。
    - `SyncManualStateFromChaos`：体相对惯性速度 `= 世界速度 + ω×A − ω_ship×R·c`。
    - `TickChaosSurface`：重力之外追加虚构加速度 `+ω²·A_perp = −ω×(ω×A)`；命中速度、摩擦补偿速度先 `+ω×A` 还原体相对惯性系再与地表速度比较。
    - 映射修正：用 `QuatStep·A_prev − A_prev` 扣除每帧正常旋转增量，剩余为真实重锚位移；当 `A` 因重锚/rebase 显式变化时，世界速度同步加 `ω×(A_expected − A_now)`，避免保留旧世界速度造成的瞬时速度误差（`InitializeOriginAt` 80 km 强制平移测试曾因此出现 5.82 m/s = `ω×80 km` 的偏差与 9.5 cm 漂移，修正后归零）。
- **复测**：
  - `StationaryRebaseAudit -CosmOriginAudit`：默认（阈值 50000，frame drag 开）60 s 内 **0 次 rebase**，`maxFocusWorldM=2.574 m`（捕获后的固定残差，不再以 145 m/s 漂移），单帧最大步进 0.0004 cm，60 s 漂移 0.633 cm，原点伸缩残差 0.000094 cm（<1 µm）；阈值 0 同样 0 次、`maxFocusWorldM=2.574 m`；`FrameDrag=0`（阈值 3000 测试值）仍 23 次/30 s，最大步进 0.0007 cm，残差 0.0000458 cm。
  - `CosmFoundry.Flight.LaunchPadCoRotation`：rotation=1 `drift=0.0263 cm, maxStep=0.0043 cm, surfaceRel=0.00231 m/s, rebase=1->2`；rotation=0 `drift=0.0270 cm, maxStep=0.0002 cm`（与修复前一致）。
  - Landing 全组 12/12、`VabSitePinAndLaunch`、`VabFarEntryAndLaunch`、`Baseline.EphemerisAndRebase`、`Origin.VertexFloatAudit` 共 17/17 通过。
  - 编辑器全量：除另一会话并行开发中的 `CosmFoundry.AeroLab.F35A`（其新气动测试 `Cl(AoA)` 断言失败，与原点/坐标无关）外其余用例通过。`Baseline+Flight` 全量：见 §5.5 追加结果。

### 5.4 首轮修复回归（阈值与限幅版本）

- 构建：`CosmFoundryEditor Win64 Development` 成功（C: 镜像）。
- 编辑器全量：**290/290 通过**（`Tests-20261229-030629.log`）。
- 游戏专项（`GameplayTests-20261229-030543.log`）：`Origin.VertexFloatAudit`、`Baseline.EphemerisAndRebase`、`Flight.LaunchPadCoRotation`、`Flight.VabSitePinAndLaunch`、`Flight.VabFarEntryAndLaunch` 5/5 通过；`LaunchPadCoRotation`：rotation=1 drift=0.0252 cm / maxStep=0.0004 cm，rotation=0 drift=0.0270 cm / maxStep=0.0002 cm（与修复前一致）。
- `Baseline+Flight` 全量：**115/115 通过**（`GameplayTests-20261229-030729.log`）。
- 本轮证据日志已复制到 `Saved/Logs/OriginAudit-20261229-*-postfix.log`（长测 `-long-postfix`、编辑器全量 `-editor-full-postfix`、游戏专项 `-game-targeted-postfix`、编辑器专项 `-editor-targeted-postfix`）以及 `OriginAudit-20261229-game-baseline-flight-postfix.log`。

### 5.5 本轮回归（体固连 + Chaos 桥版本）

- 构建：`CosmFoundryEditor Win64 Development` 成功（C: 镜像；镜像同步了 `E:\uep\CosmFoundry-DocsMain` 当前 `Source/Plugins/Config` 快照，另一会话并行中的 `CosmF35AGameplayTest.cpp` 因引用未公开接口在镜像中临时置空）。
- 游戏专项 17/17 通过（`GameplayTests-20261229-052449.log`：Landing 12 项 + `LaunchPadCoRotation` + `VabSitePinAndLaunch` + `VabFarEntryAndLaunch` + `Baseline.EphemerisAndRebase` + `Origin.VertexFloatAudit`）。
- `StationaryRebaseAudit -CosmOriginAudit`：通过（`OriginAudit-long7.log`）。
- 编辑器全量（`Tests-20261229-053146.log`）：288 项成功（含 `OriginSoiWarpAudit`、`PlanetFrameAlignment`、`Warp.HighRateTimeAccounting`）；唯一失败为并行会话新加的气动测试 `CosmFoundry.AeroLab.F35A`，与本轮改动无关。
- `Baseline+Flight` 全量：**115/115 通过**（`GameplayTests-20261229-053348.log`）。

### 5.6 仍存在的问题（本轮结束时）

1. 原点更新仍使用上一帧焦点 actor 的世界位置（`TickAfterOrbit` 的 rebase 判定与 `FeedFrameAnchor` 的 SOI 选择都在焦点 tick 之前），高 warp 单帧位移大于阈值时世界坐标仍停留在“上一帧位移”量级（合成测试约 20,000 km，不再增长但不归零）。要彻底解决需要给原点子系统提供权威焦点宇宙状态（而非从 actor 位置反推）。——**§6 已解决**。
2. Chaos 桥的旋转世界系换算只在“原点锚定天体 == 飞船参考天体”时启用；背景分离残骸在别的天体为焦点时落地会回退到无旋转项（与平移拖拽时代同一限制）。跨 SOI / VAB 等重锚已由映射修正和速度修正覆盖。——**§6 已推广**。
3. 像素级渲染验证仍缺（`-nullrhi` 数值探针）。——**§6 补跑渲染套件**。
4. 并行开发冲突注意：`E:\uep\CosmFoundry-DocsMain` 同时被另一会话修改（气动 `bAirBreathing`、`CosmF35AGameplayTest` 等），且其 UBT 在 E: USB 盘上构建会挂起并锁住源码文件；本轮构建始终在 C: 镜像进行。

## 6. 边界推进（2026-12-29 续）

### 6.1 权威焦点宇宙状态（高 warp 归零）

- `UCosmOriginSubsystem` 新增 `FFocUniverseProvider`、`SetFocusUniverseProvider`、`ResolveFocusUniverseAt(EpochSec)`；`TickAfterOrbit(DeltaTime, EpochSec = -1.0)` 与 `UCosmOrbitSubsystem::FeedFrameAnchor(EndUniverseTimeSec)` 改为优先使用 provider 给出的**当前历元**焦点宇宙位置，provider 缺失或 EpochSec<0 时回退到 actor 世界位置（保持编辑器测试兼容）。
- `ACosmFoundryGameMode::BeginPlay` 在 `SetupSpaceWorld()` 前注册 provider：
  - 轨道上的飞船（含停靠时的宿主）：`GetOrbitElements` + `GetBodyInfoAtTime(Parent, EpochSec)` + `CosmKepler::SolveState` 精确求解当前历元位置；
  - 手动/Chaos/着陆飞船：`GetBodyRelativeState(ManualBody)` + 体心 `UniPosM(EpochSec)` + `RelVel × clamp(EpochSec − StateSec, 0, 2s)` 短间隔外推。
- 复测（`OriginSoiWarpAudit`，合成 provider 提供精确焦点位置）：
  - 慢速穿越（0.25 s/帧）：锚点滞后从 1 帧降为 **0 帧**，最大世界坐标 50,988.7 m（阈值 50 km），切换帧步进 1,253.1 m（仅焦点位移）；
  - 超长帧（4000 s/帧）：每帧 rebase 直接以当前焦点位置重定心，`worldAfterM = 0.0`（修复前 20.3M→67.2M m 发散；上一轮无 provider 时为 19.5–20.3M m 有界但不归零）。
  - 长测 `StationaryRebaseAudit -CosmOriginAudit`：默认配置 0 次 rebase，`maxFocusWorldM = 2.435 m`（provider 外推略降），单帧步进 0.0004 cm，漂移 0.633 cm，原点伸缩残差 0.000094 cm；`FrameDrag=0` 对照仍 23 次/30 s。

### 6.2 Chaos 桥跨锚定天体推广

- 新增 `AVessel::ComputeChaosFrameTerms(Info, EpochSec, ...)`：统一给出世界原点相对本船 `ManualBody` 惯性系的速度 `FrameVel = (v_anchorBody − v_manualBody) + ω_anchor×A`、虚构加速度 `−ω_anchor×(ω_anchor×A)`、锚定天体自转 `ω_anchor`、共转偏移 `A = R·C_rot`。`EnterChaosSurface`/`SyncManualStateFromChaos`/`TickChaosSurface`（重力虚构项、命中速度、摩擦补偿）全部改用该组量；映射修正同时扣除跨天体中心速度差的正常平移 `(v_anchor − v_manual)·Δt`，重锚速度修正用 `ω_anchor×(A_expected − A_now)`。
- 效果：当原点锚定天体不是飞船参考天体（例如玩家在另一天体附近、背景分离残骸在别处落地）时，Chaos 桥不再静默回退到零旋转/零平移项，而是按锚定天体速度与自转正确换算。

### 6.3 回归

- 编辑器专项 `OriginSoiWarpAudit + PlanetFrameAlignment`：2/2 通过（`Tests-20261229-133847.log`）。
- 游戏专项 17 项（Landing 12 + LaunchPadCoRotation + VAB 2 + EphemerisAndRebase + VertexFloatAudit）：**17/17 通过**（`GameplayTests-20261229-134523.log`）。
- 长测 `StationaryRebaseAudit -CosmOriginAudit`（含 6.2 推广后的 Chaos 桥）：通过（`OriginAudit-long9.log`）。默认/阈值 0 两相 0 次 rebase，`maxFocusWorldM=2.4348 m`，最大步进 0.0004/0.0005 cm，60 s 漂移 0.633 cm，原点伸缩残差 0.000094 cm；`FrameDrag=0` 对照 23 次/30 s、最大步进 0.0007 cm、残差 0.0000458 cm。
- 渲染套件 `CosmFoundry.Rendered`（`-RenderedGame`，含 `RotatingTerrain`、`SurfaceHandoff`、`SkyAudit`、`ObserverAnchor`、`VabEditor`、`RigidBodyLab`、`MapOrbitControls` 等）：默认运行 12/13 通过（`RenderedGameplayTests-20261229-135328.log`）。唯一失败 `Rendered.SurfaceAudit` 是并行会话 PBR 默认开启后的过期测试期望：`cosm.Planet.PbrMaterial=1` 时 `ResolveSurfaceMaterial` 返回 `M_Cosm_Terrain_Blend` 并设 `bGeometryDetail=true`，不再走 `M_SurfaceDetail` 分支，测试仍断言 `M_SurfaceDetail` 可见段数 >0；加 `-Cvar "cosm.Planet.PbrMaterial 0"` 单跑 SurfaceAudit 通过（`RenderedGameplayTests-20261229-135901.log`），与原点/坐标改动无关。旋转原点下 `RotatingTerrain`、`SurfaceHandoff`、`SkyAudit` 等渲染/覆盖一致性用例均通过。
- 仍缺：固定机位在强制 rebase 帧前后的逐帧像素差分（本轮渲染套件只复用既有渲染用例，未新增专用差分）；`SurfaceAudit` 的 PBR 期望需要由气动/美术线更新测试或改用材质类判定。

## 7. 地表 PQS 显示与局部精密物理层（2026-12-29 续）

> 重点从“原点/坐标映射是否抖动”收敛到用户指定的两个可见问题：近地 PQS 网格/材质是否在旋转与流式加载中抖动，以及 PQS 碰撞 twin + 近地 Chaos 刚体组成的局部精密物理层是否与显示、解析高度一致。

### 7.1 PQS 焦点改为当前历元权威状态

- `UCosmTerrainLODComponent::UpdateQuadtree` 不再用焦点 actor 的上一帧/外推变换计算四叉树与碰撞距离，而是通过 `UCosmOriginSubsystem::ResolveFocusUniverseAt(EpochSec, FocusUniWorldM)` 取得当前历元焦点宇宙位置，再用 `R⁻¹(FocusUni − PlanetUni)` 转回体固连轴。无 provider 或 `EpochSec<0` 时仍回退 actor 位置，编辑器/合成测试兼容。
- `ACosmPlanetActor::UpdateVisualState` 的壳/PQS 切换高度、PQS 预热/抑制、诊断日志的 `sampleR`，以及 `UpdateVegetation` 的植被中心，全部改用同一权威焦点位置；避免高速/高 warp 下壳层与 PQS 交接滞后一帧。
- 新增 `ACosmObserverPawn::GetUniversePositionAt(EpochSec, OutUniM)`，按天体历元状态与当前自转（或 VAB 冻结自转）求解体固连锚点；`ACosmFoundryGameMode` 注册的焦点 provider 现在同时覆盖 `AVessel` 与 `ACosmObserverPawn`，观察者模式下 PQS/原点也使用当前历元位置。
- 新增诊断接口 `UCosmTerrainLODComponent::GetFocusBodyFixedM()`、`GetMeshUpdatesTotal()`，供自动化测试读取四叉树焦点和累计网格上传次数。

### 7.2 新增验证用例

1. **编辑器 `CosmFoundry.Planetary.PqsFocusProvider`**（`Plugins/CosmPlanetary/.../CosmPqsChunkPlacementTest.cpp`）
   - 行星在宇宙坐标 `(1e8,-2e8,3e7)`、旋转四元数非单位；焦点 actor 放在行星另一侧，provider 返回当前历元 `123.5 s` 的北极附近焦点。断言四叉树实际收到的历元为 `123.5`，体固连焦点与 provider 期望误差 `<1e-6 m`。
   - 移除 provider 后断言回退 actor 位置误差 `<1e-6 m`。与既有 `ChunkPlacementWhilePlanetMoves` 同跑 2/2 通过。

2. **游戏 `CosmFoundry.Origin.SurfacePqsPhysicsAudit`**（`Source/CosmFoundry/Private/Tests/CosmOriginVerificationTests.cpp`）
   - 在 Foundry-1 自然地表（非发射台）选取向阳、干燥、近水平站点（固定方向 `(-0.6934,-0.5238,0.4948)`，高度 1271.837 m），用默认 16 部件四腿飞行器在 `Chaos` 局部层落地；等待流式加载和落稳后，连续 240 帧（4 s 宇宙时）测量。
   - 结果：
     - 240/240 帧处于 `IsChaosSurfaceActive()`；接触事件 1 次。
     - 体固连位置相对首帧漂移 `0.2716 cm`，单帧最大步进 `0.0017 cm`；相对共转地表速度 `0.00096 m/s`。
     - 飞船 actor 世界坐标与 `Origin->ToWorldCm(UniPos)` 映射误差 `0.0000 cm`；行星 actor 映射误差 `0.00000 cm`。
     - 视觉 PQS 与解析高度差 `0.000000 m`；烹饪碰撞 twin 与解析高度差 `0.000007 m`；视觉 vs 碰撞差 `0.000007 m`（7 µm）。
     - 4 条着陆腿逐帧采样 960 次，脚点到可见 PQS 三角面的最大径向间隙 `0.0100 cm`（0.1 mm）；全程 4 个支撑探针点、4 条 Gear/Contact 力台账行。
     - 显示层：可见 chunk `1317..1317`、DisplayLeaves `1317..1317` 全程恒定；流式完成后 0 次网格上传/重建、0 pending/queue、0 可见洞；每个可见 PQS 网格世界位置与行星变换误差 `0.00000 cm`，旋转误差 `7.3e-8 rad`。

3. **渲染 `CosmFoundry.Rendered.PqsGroundStability`**（同文件）
   - 用 `ACosmObserverPawn` 把固定观察点放在同一类向阳陆地站点上方 2 m，朝向水平略俯视，等待 PQS 稳定覆盖（12 帧无上传且叶节点数不变）后连续抓取 12 帧 `PqsGround_Foundry-1_00..11.png`。
   - 结果：相机单帧步进/累计漂移均 `0.00000 cm`；体固连站点方向误差 `1.49e-8 rad`；PQS 网格变换误差 `0.00000 cm`；视觉/碰撞差 `9 µm`；0 洞、0 网格重建；可见 chunk 与叶节点均 `1317..1317` 恒定。
   - `Scripts/Test/MeasureSurfaceFrames.py` 扩展为同时统计 `PqsGround_<body>_00..11.png`，结果：
     - `PqsGround:Foundry-1`：平均亮度 `70.1470`，最大均值步进 `0.00102`，最大相邻帧平均绝对差 `0.15106 / 255`，差值 `>8` 的像素占比最大 `0.001953%`（极少数孤立像素，时间 AA 噪声量级）。
     - 既有 90 m 连续帧 `G4`：Foundry-1 最大帧 MAE `0.15096`、`>8` 像素 `0%`；Dustmoon `0.13579`、`0.000651%`；2 m 地面单帧直线边缘覆盖率 `32.64%`（低于 50% 接缝告警阈值）。
     - 结论：在当前确定性 60 Hz 渲染捕获中，旋转/流式加载下的地表 PQS 没有出现成片几何位移、接缝或叶节点闪动；残余帧差为亚像素时间 AA/材质噪声量级。

### 7.3 回归与构建

- 构建：`CosmFoundryEditor Win64 Development` 成功（C: 镜像）。因并行会话的 `UnrealEditor.exe -game` 窗口持有 Live Coding 互斥量，本轮 UBT 以 `-NoHotReloadFromIDE` 直接调用 `Build.bat`；同步 E: 的 `CosmPlanetary` 头文件后必须删除镜像的 `Plugins/CosmPlanetary/Intermediate/Build/Win64/UnrealEditor/Inc/CosmPlanetary/UHT` 强制重新生成（否则旧反射头导致 `ACosmPlanetActor` 构造后 `Terrain` 为空并崩溃）。日志：`Build-CosmFoundryEditor-Development-20261229-1710-manual.log`（完整重建）与 `...-1718-manual.log`（测试修正增量）。
- 编辑器：`CosmFoundry.Planetary + CosmFoundry.Core.OriginSoiWarpAudit` **21/21 通过**（`Tests-20261229-171858.log`，含新增 `PqsFocusProvider`、`ChunkPlacementWhilePlanetMoves`、`PqsShellAltitudeHandoff`、`CollisionMatchesVisual` 等）。
- 游戏：`Flight.Landing` 12 项 + `LaunchPadCoRotation` + `Origin.VertexFloatAudit` + `Origin.SurfacePqsPhysicsAudit` **15/15 通过**（`GameplayTests-20261229-171858.log`）。`LaunchPadCoRotation`：rotation=1 `drift=0.0266 cm, maxStep=0.0006 cm, rebase=1->2, contacts=1, supportRows=4, surfaceRel=0.00035 m/s, resting=1`；rotation=0 `drift=0.0269 cm, maxStep=0.0003 cm, surfaceRel=0.00014 m/s, resting=1`。
- 渲染：`Rendered.ObserverAnchor + RotatingTerrain + PqsGroundStability` **3/3 通过**（`RenderedGameplayTests-20261229-172508.log`）；`RotatingTerrain` 两帧 PQS 探针 `deltaM=-0.00031/-0.00030 m`、`collision=ready`。
- 补充回归：`Rendered.SurfaceHandoff + SurfaceAudit`（`-Cvar "cosm.Planet.PbrMaterial 0"`）**2/2 通过**（`RenderedGameplayTests-20261229-172729.log`），G4 地面足迹仍为 Foundry-1 visual/collision/pair 最大 `0.000001/0.000010/0.000009 m`，Dustmoon `0.000203/0.000203/0.000000 m`；`Origin.StationaryRebaseAudit` 短测通过（`GameplayTests-20261229-172729.log`），默认/阈值 0 两相 0 rebase、最大步进 0.0004 cm、`maxFocusWorldM=2.4291 m`。
- 证据日志已复制到 `Saved/Logs/OriginAudit-20261229-*pqs*.log` 与 `OriginAudit-20261229-game-stationary-short-pqs.log`、`OriginAudit-20261229-rendered-surfaceaudit-pbr0-pqs.log`，地面捕获截图复制到 `Saved/Screenshots/WindowsEditor/PqsGround_Foundry-1_*.png`。

### 7.4 仍存在的边界

1. 地面像素捕获只做了 12 帧亮度差分（未做 HDR/颜色通道差分、未覆盖强制 rebase 帧前后的地面逐帧像素差分，也未做分钟级长时捕获）；当前证据支持“无可见几何抖动/接缝”，但不能排除更长周期或 TAA 参数变化后的亚像素闪烁。
2. 局部精密物理层仍是“完整 PQS 网格碰撞 twin + 代理盒复合刚体 + 半解析库仑摩擦”：尚未替换为逐部件凸包/高度场窄相与逐点生物群系材质；PQS 碰撞 twin 仍与视觉同分辨率（`CollisionGridRes=0`）。
3. 跨锚定天体（锚定天体≠飞船参考天体）的 Chaos 桥代码已推广，但尚无独立自动化场景专门覆盖“玩家在 A 天体、残骸在 B 天体落地”的数值回归。
4. 高 warp 一帧内跨天体/超长帧的焦点定位依赖 provider 的解析外推（手动/Chaos 状态最多外推 2 s），极端 warp 下手动状态并非精确解析解；本次 PQS 地表测试均在 1× 手动/Chaos 局部层下进行。
