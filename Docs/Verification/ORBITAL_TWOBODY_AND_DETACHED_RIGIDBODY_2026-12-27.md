# 分离部件刚体、二体引力与轨道预测审计验证（2026-12-27）

> 分支：`feat/lighting-pbr-20261226`（基线 `origin/main` `179bdea`）
> 关联：[飞行控制状态](../Modules/07_FlightControl/STATUS.md)、[飞行控制测试](../Modules/07_FlightControl/TESTS.md)、[物理仿真状态](../Modules/05_PhysicsSimulation/STATUS.md)、[行星地形状态](../Modules/02_PlanetTerrain/STATUS.md)

本次处理演示反馈的两个问题：

1. 分离后的部件看起来没有构建刚体。
2. 完整检查二体引力系统（Kepler、要素互转、轨道/ rails 积分、SOI 切换）与轨道预测（地图轨道、机动节点、飞掠/逃逸预测、自动转移）的正确性。

未改动 `FCosmVesselSteeringState`、`FCosmManeuverNode`、`FCosmBodyInfo`、`FCosmLandingSite` 等存档 schema 布局。

## 1. 分离部件没有刚体

### 1.1 根因

- `AVessel::InputStage` 的正常分级（带 decoupler 或未超过 128 部件的级）会生成完整的子 `AVessel` 并继承分离冲量、自旋和燃料；但子级不被玩家操控，`AVessel::UpdateModes` 在 `!bManualControlOverride` 时于第一个 Tick 就把它转成解析 rails（只要高度 ≥ 大气顶 + `EnterRailsMarginM`）。于是刚体状态（线速度以外的角速度/姿态、碰撞、引力数值积分）立即被丢弃，看起来只是沿圆锥曲线滑行的“幽灵”。演示日志中 17:51:08 在 Foundry-1 约 514 km 分离出的 `Vessel_1`（12 部件）即如此。
- 近地 `ACosmChaosVesselBody` 只在 `ShouldUseChaosSurface()` 中 `IsPlayerControlled()` 为真时才会构建；非玩家分离件永远不会进入 Chaos 复合刚体。
- 非玩家手动 `AVessel` 接近地面时没有 `SetGroundContact` 的数据来源（玩家控制器只给自己的主控飞船喂地面采样），会直接穿过地表。
- `ACosmDebris`（>128 部件且无 decoupler 的巨型级）保持轻量点+胶囊解析碎片设计，不是本问题来源。

### 1.2 修复

- **`AVessel` 分离刚体状态**（`bDetachedRigidBody`，`IsDetachedRigidBody()`）：`InputStage` 在父级处于手动（真实物理）模式时给生成的子级调用 `ActivateDetachedRigidBody()`。受控于 `cosm.Vessel.DetachedRigidBody`（默认 `1`；`0` 回退旧的“首 Tick 即 rails”行为）。
- **物理窗口内保持手动刚体**：`UpdateModes` 不再把带该标志的非玩家子级转 rails；仅在离开玩家/焦点 5 km（`DetachedPhysicsRangeM`）或有效变速 > 4x 时清除标志并走原有的 `GetBodyRelativeState` + `StateToElements` 无损转 rails。`Tick` 中如果 `AdvanceRails` 因非圆锥切换把飞船甩回手动，则重置 `LastTickUniverseTimeSec` 以让手动时钟补齐。
- **近地 Chaos 复合刚体**：`ShouldUseChaosSurface()` 允许 `bDetachedRigidBody` 的非玩家飞船在同一个 60 m 碰撞气泡内构建；新增 `RefreshBackgroundGroundContact()` 让近地（< 30 km）的后台手动飞船采样 PQS 地表（< 2.5 km 每帧采样，较高处 4 Hz，缺失行星 Actor 时在 2.5 km 内回退基准球面），从而获得 `GroundContact` 并触发 Chaos 入口。
- **落地废骸休眠**：分离件在 `bTouchingTerrain` 且对地速度 < 1.5 m/s、角速度 < 0.25 rad/s 连续 2.5 s 后置 `bLandedSleep` 并清除标志，进入既有的体固锚定休眠，不再持续做 120 Hz 积分或重复触发碰撞事件。
- **玩家接管**：`PossessedBy` 清除分离标志，被夺舍的飞船恢复“Z 切 rails”的正常规则；`ForceRailsState*` 也清除标志。
- 未改存档：`bDetachedRigidBody` 为运行期标志，读档后分离件按既有行为成为解析轨道飞船。

### 1.3 验证

- `CosmFoundry.Flight.DetachedStageRigidBody`：手动 200 km 级轨道分离后，子级 `IsDetachedRigidBody()=true`、非 rails、有质量（约 13,890 kg）；连续 50 帧保持手动积分且状态钟前进、相对母船分开 > 0.5 m；把母船移到 50 km 外后下一帧无损切换回 rails：分离前状态纪元的圆锥反算位置/速度与原手动状态误差 < 0.01 m / 1e-4 m/s，当前位置与圆锥一致 < 1 m。
- `CosmFoundry.Flight.DetachedStageGroundChaos`：在赤道发射台上方 2 m 分离后，子级在第 5 帧构建 Chaos 复合刚体，日志 `CosmChaos: Vessel_1 surface rigid body entered parts=12 shapes=12 mass=13890 kg`；`IsChaosSurfaceActive()` 与 `GetChaosSurfaceShapeCount()=12` 均成立。
- 既有 `Flight.DetachedPartRigidBody`、`Flight.SeparationCollisionGrace`、`Part.LargeVesselRelease` 等回归通过。

## 2. 二体引力与轨道预测审计

### 2.1 发现并修复的问题

| 编号 | 位置 | 问题 | 修复 |
|---|---|---|---|
| K1 | `CosmKepler::SolveState` 椭圆分支 | 旧 Newton 从 `E=M` 出发、最多 32 次且无护栏，高偏心率（e ≥ ~0.99）时发散：返回的点仍在同一椭圆上且能量/角动量都“守恒”，但轨道相位完全错误（预测时间全错）。实测 e=0.99、M=0.09 残差高达 1e14 rad。 | 奇对称把 M 折到 [0, π]，在单调区间上做带护栏 Newton（越界回退二分），Danby 初值，e=0 直接返回 M。 |
| K2 | `CosmKepler::SolveState` 双曲分支 | 近抛物线双曲轨道（如 e=1.0001）在 M<0 且 |M| 较小时旧 Newton 64 次迭代不收敛（残差 > 1000）。 | `asinh(M/e)` 远场初值 + 近抛物线二次/三次估计 + 括号 Newton/二分，奇对称处理 M<0。 |
| K3 | `CosmKepler::StateToElements` 赤道分支 | 倾角恰为 0°/180° 时 `NodeMag=0`（或旧阈值 1e-9 被浮点噪声穿过）。逆行赤道偏心轨道的近地点方向用了 `atan2(e.y, e.x)`（缺 `Rx(π)` 对 Y 的镜像），返回的仍是同一平面但近地点关于 X 轴镜像的椭圆：精确构造的逆行赤道状态反算再正算位置误差约 9,000 km。 | 赤道分支按 H.Z 符号选择 `atan2(±e.y, e.x)`；节点阈值改为相对 `1e-9 * |H|`，避免噪声方向被当作节点线。 |
| K4 | `CosmKepler::StateToElements` 可表示性 | 近抛物/径向退化状态可能在浮点下返回 `a>0, e==1`（或 `a<0, e==1`），而 `SolveState` 对这两类都返回 false；rails 会卡在无法传播的“圆锥”上。 | 反算完成后仅接受 `(a>0, e<1)` 或 `(a<0, e>1)`；否则返回 false，由调用方（节点/轨道切换/手动回退）走失败路径。 |
| R1 | `AVessel::AdvanceRails` SOI 切换 | 大步长时钟跳转（如自动转移 11,983,995 s 的跳跃被夹到 4096 个 ~2926 s 切片）在到达新 SOI 的切片端点才重根，切换时刻最多晚一整片，实际飞掠/逃逸轨迹与地图按精确 SOI 交点给出的预测不一致。 | `AdvanceSegment` 在探测到端点跨 SOI 时对旧圆锥二分 36 次定位精确边界时刻 `Hi`，在该点用旧圆锥状态 + 绝对速度连续重根到新中心，再递归推进剩余段；支持一片内多次切换（深度上限 8）。仍保持 `≤4096` 切片上限。 |
| R2 | `AVessel::AdvanceRails` 手动回退 | 跨 SOI 时若相对新天体为径向/近抛物线（无法构造圆锥），旧代码在切片端点同步手动帧后循环继续用旧 rails 覆盖位置/时间，导致手动状态与 `LastStateUniverseTimeSec` 错位。 | 在精确交点处按旧父系状态 + 新 SOI 帧转换速度后同步手动帧、退出 rails 并立即返回；`Tick` 的 rails 分支随后把 `LastTickUniverseTimeSec` 置为交点纪元，由手动固定步时钟补齐差额。 |
| N1 | `CosmTransferPlanner::BuildManeuverNode` | `StateToElements` 失败时 `Node.ResultElements` 保留上一次的旧圆锥（例如先建双曲节点再拖成径向退化节点），地图会继续画旧的逃逸轨道并显示旧 `Pe`。 | 每次重建先重置 `ResultElements`，失败时显式置 `SemiMajorAxisM=0, Eccentricity=0`，地图不再画旧圆锥，后续节点链重建也会在该级停止。 |
| N2 | `ACosmPlayerController::StartNodeBurnNode` + `CosmBurnAlign` | 地图里点击 `AUTO BURN` 时 `CloseMapMode → Possess → PossessedBy` 先把飞船从 rails 拉回手动，随后 `bForceAutoWarp && IsOnRails()` 失败，首次点击被当成“不能进 rails，立即 1x 对准”而放弃等待/加速（演示日志 17:58:14/18:08:30/18:27:02 均如此，第二次点击才生效）。另外对准/点火期间 SAS 可被误切到 AntiNode（日志 17:58:14.8 `sas=9`），导致对齐值从 +0.33 甩到 −1.0 再绕回。 | 关闭地图后若 `bNodeBurnWaiting && bForceAutoWarp && !IsOnRails()` 先 `ToggleManual()` 恢复 rails 再走 warp 判定；`AdvanceBurn` 在等待结束后每步强制 `SasMode=Node`。 |
| A1 | `CosmAutoTransfer::EngageCoastWarp` | 兄弟行星（Foundry-1 → Ceria）自动转移在逃逸点火后仍位于出发 SOI 内时，`EngageCoastWarp` 直接跳到计划的 `ArrivalTimeSec - LeadSec`，跳过“离开出发 SOI → 在中心天体 SOI 内建立中心帧 Lambert 节点”这一关卡。以前旧 Kepler 求解器把逃逸段算错、飞船误落回 Foundry 恒星 SOI，这条跳转反而触发了中心节点；K1/K2 修复后飞船真正按设计飞出，因有限点火偏差到达 Ceria 提前约 29 天，跳转落在 Ceria SOI 已穿过的位置，捕获失败。 | 新增 `TimeToRadiusExitSec()`：对同中心兄弟任务且尚未完成中心节点、仍在出发 SOI 时，把跳跃目标限制到“离开出发 SOI 前 8 s”，之后由普通 coast warp 与 `AdvanceRails` 精确跨过边界；下一帧 `Soi == CenterBody` 时中心分支立即建立 Lambert 节点。 |

### 2.2 审计确认正确的部分（未改动）

- `SolveState` 椭圆/双曲位置与速度公式、`OrbitPlaneRotation = Rz(Ω)·Rx(i)·Rz(ω)`、圆轨道分支（e ≤ 1e-7）用纬度幅角保相位（含赤道顺/逆行）。
- `SampleEllipseOutline` 与 `OrbitPlaneRotation` 一致；`CosmMapOrbit::DescribeApsides`、`SampleHyperbola`、`EscapeToRadius` 公式与 `SolveState` 约定一致。
- `UCosmOrbitSubsystem::ResolveBodyState` 递归父链叠加、SOI 取“包含点的最小子 SOI”、`RegisterBody` 的 `a·(μ/μ_parent)^0.4`（Dustmoon 实算 1478 km，与日志一致）。
- `NextTrueAnomalyTime` / `NextDirectionTime` 与 `SolveState` 的位置方向一致；`CosmOrbitOperation` 的升/降交点平面变更与远拱点圆化依赖的 `ν = -ω`/`π-ω` 关系正确。
- 轨道帧切换（`GetBodyRelativeState`、`SyncManualFrameFromUniverse`、`SetUniverseState`、`ForceRailsState*`）的父系速度转换、`GetOrbitElements` 手动/rails 双路径、地图/遥测对 `EpochTimeSec`/目标 SOI 的使用。
- `CosmLambert`、`CosmEncounterWindow` 与 `CosmMapOrbitTests` 的既有断言全部保持通过。

### 2.3 审计验证（自动化）

- `CosmFoundry.Orbital.KeplerEccentricityRobustness`：椭圆 378 组（e ∈ {0, 0.3, 0.9, 0.99, 0.999, 0.9999, 0.99999} × 9 个 M0 × 6 个时间分数）：反算平近点角误差 < 2e-5 rad、活力公式残差 < 1e-6·GM/r、往返位置误差 < 1e-7·a（+1 cm）；双曲 180 组（e ∈ {1.0001, 1.01, 1.2, 2, 5} × M0 ∈ [−30, 30] × 4 个分数）：反算相对 M 误差 < 2e-5、活力公式与往返一致。
- `CosmFoundry.Orbital.RetrogradeEquatorial`：精确逆行赤道 e=0.3 状态反算：i=180°、ω=40°（非 −40°），重建后位置误差 < 1e-3 m、速度 < 1e-6 m/s，近地点标记方向吻合；顺行赤道及圆轨道逆行仍正确。
- `CosmFoundry.Orbital.PredictionConsistency`：`NextTrueAnomalyTime` 落点真近点角误差 < 1e-5 rad 且在下一周期内；`NextDirectionTime` 与投影方向点积 > 1−1e-9；远拱点时刻与解析式一致；`EscapeToRadius` 出口时刻与独立二分差 < 1e-3 s，出口状态与 `SolveState` 一致且保持双曲超速能量，逃逸后再根到行星轨道 1 h 后仍有限。
- `CosmFoundry.Orbital.DegenerateManeuverNode`：小质量合成天体（GM 1e12、半径 1 km、100 km 圆轨道 v=3.16 km/s）上 +5 km/s 节点得到双曲结果 `a<0, e>1`；再改成 `-v_circ`（径向退化）后 `ResultElements` 被清零（`a=0, e=0`）、`bResultBound=false`、状态文案为 `escape/unbound`。
- `CosmFoundry.Flight.SoiFlybyPrediction`：在 Foundry-1 rails 上放置一条入射 Dustmoon 的双曲飞掠（rp = 表面+120 km, v∞ = 550 m/s），把时钟一次性跳过 1300+ s / 2600+ s：进入 Dustmoon SOI、SOI 内中点、离开 SOI 后 600 s 三个时刻与独立解析 patched-conic 参考对比，日志：`SOI flyby mid-pass error: pos 0.000 m, vel 0.0000 m/s`、`post-exit error: pos 0.000 m, vel 0.0000 m/s`；出/入 SOI 日志与精确交点一致（`Foundry-1 -> Dustmoon at 1478 km`、`Dustmoon -> Foundry-1 at 6727 km, v 2034 m/s`）。
- `CosmFoundry.Flight.MapAutoBurn`：200 km 轨道创建 150 m/s 节点后从地图调用 `CosmNodeAutoBurn`（AUTO WARP 开）：首次点击即 `bNodeBurnWaiting=1, rails=1, bWarpToTargetActive=1`，日志 `CosmBurnArm ... rails=1` + `CosmNodeBurn: warp engaged ignition T-12 s ... rails=1`；点火后人为 `SetSasMode(9)`，下一物理步被强制回 8，燃尽消耗推进剂并清节点。
- `CosmFoundry.Flight.InterplanetaryWindow`：修复后流程 `escape burn → 跳到出发 SOI 出口(678,266 s) 精确跨 SOI → 中心帧 Lambert 节点 dV=55 m/s → 跳到到达 → Ceria SOI 入口 416,832 km → 捕获/圆化 → complete`，数秒内通过。

## 3. 完整回归结果

最终构建：`Scripts/Build/Build.cmd` → `Result: Succeeded`（`Saved/Logs/Build-CosmFoundryEditor-Development-20261227-043030.log`）。

| 检查 | 命令/filter | 结果 | 日志 |
|---|---|---|---|
| Editor 全量 | `RunTests.cmd` | **243/243 通过** | `Saved/Logs/Tests-20261227-044341.log` |
| 玩法基线全量 | `RunTests.cmd -Game -TestFilter CosmFoundry.Baseline` | **29/29 通过** | `Saved/Logs/GameplayTests-20261227-044529.log` |
| 飞行全量（含 4 个新测试） | `RunTests.cmd -Game -TestFilter CosmFoundry.Flight` | **71/71 通过** | `Saved/Logs/GameplayTests-20261227-043235.log` |
| 二体/预测审计（Editor 过滤） | `RunTests.cmd -TestFilter CosmFoundry.Orbital` | 13/13 通过（最终 Editor 全量亦包含） | `Saved/Logs/Tests-20261227-033401.log` |
| 渲染全量 | `RunTests.cmd -RenderedGame -TestFilter CosmFoundry.Rendered` | **11/11 通过** | `Saved/Logs/RenderedGameplayTests-20261227-044716.log` |

> 说明：首次 Flight 全量（`GameplayTests-20261227-033940.log`）70/71，唯一失败为 `InterplanetaryWindow`，根因见 §2.1 A1（旧 Kepler 求解器 bug 掩盖了自动转移跨 SOI 跳转缺陷）；修复后该测试数秒内通过，最终全量 71/71。`LaunchPadCoRotation` 已知偶发接触计数 flake 在本轮未出现。

## 4. 已知限制

- **patched-conic 模型**：任意时刻只用所在 SOI 天体的二体引力；SOI 切换为瞬间重根（现在在精确边界时刻完成）。SOI 内的第三体摄动按设计忽略。
- **不可表示圆锥**：`|Energy|<1e-9`、角动量 < 1e-6 m²/s 或偏心率舍入到 1 的径向/近抛物线状态无法由 `FOrbitalElements` 表示；`StateToElements` 会返回 false，节点结果按逃逸/无圆锥处理，rails 跨 SOI 时在交点落回手动积分。
- **有限点火 vs 瞬时脉冲**：自动转移的逃逸节点按瞬时脉冲设计，实际 81.5 s 有限点火会把近抛物逃逸能量略拉低（实测逃逸后为 a≈5.84e8 m、e≈0.9964 的仍能出 SOI 的大椭圆），因此到达时刻与标称窗口有偏差；现在由中心帧 Lambert 节点在精确 SOI 出口重新规划修正，不再依赖跳跃恰好落在目标 SOI 内。`InterplanetaryWindow` 的捕获轨道高度（Pe≈256,000 km、Ap≈302,000 km）仍高于名义 200 km 目标，但满足地表/SOI 约束（既有近似瞄准精度问题）。
- **分离件刚体**：仅对 ≤128 部件的完整级子 `AVessel` 生效；>128 部件且无 decoupler 的级仍走 `ACosmDebris` 轻量解析碎片。仅在距离玩家 ≤5 km 且变速 ≤4x 时为真实刚体；超出后无损交回 rails。读档不保留该瞬态模式。`cosm.Vessel.DetachedRigidBody=0` 可回退。
- 近地背景飞船在无行星 Actor 的环境下 2.5 km 内回退到基准球面接触；正常场景使用 PQS 采样高度。
