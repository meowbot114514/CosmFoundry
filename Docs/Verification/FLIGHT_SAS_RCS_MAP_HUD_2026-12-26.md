# 飞行控制修复验证：SAS RET、RCS 平移、地图姿态与 HUD 双速度（2026-12-26）

> 范围：修复实机测试反馈的 4 项问题——SAS `RET` 规律来回摆动、RCS 平移操作不可感知、打开系统地图后姿态失控、HUD 仅显示单一项速度。  
> 基线：`main` `61dac13`（合并 `feat/fairing-kit-1225` 与 RCS 操作方案 `8312302` 之后）。  
> 关联：[飞行控制设计](../Modules/07_FlightControl/DESIGN.md)、[飞行控制状态](../Modules/07_FlightControl/STATUS.md)、[飞行控制测试](../Modules/07_FlightControl/TESTS.md)、[飞行操作](../FlightOperations.md)、[RCS 操作方案验证](RCS_CONTROLS_2026-12-25.md)、[CF25R Pathfinder 验证](CF25R_PATHFINDER_2026-12-25.md)

## 1. 问题与根因

| 实机反馈 | 根因 | 修复 |
|---|---|---|
| SAS `RET` 规律来回摆动，轨道数值跟着摆动 | `BuildAttitudeDemand` 的 `PRO`/`RET` 用固定径向滚转基准 `MakeFromZX(Forward, SurfaceUp)`：接近垂直飞行路径时 `|Forward·UpRef| > 0.98` 会突然切到 `Cross(Forward, Right)` 滚转基准（约 90° 跳变），轨迹在阈值附近来回穿越时 SAS 反复滚转；速度接近零时 `UniVelMps.GetSafeNormal()` 方向抖动会让 `RET` 目标在正反方向间 180° 翻转。`Node` 模式与自动节点点火沿用同一滚转参考但只在轨道平面内工作，不触发该阈值。 | `PRO`/`RET` 改为从当前姿态以最短旋转 `FQuat::FindBetweenNormals(CurrentNose, Target)` 对齐箭体 +Z 到速度/反速度方向，保留当前滚转；速度大小 ≤1 m/s 时保持上一次非零速度方向（`SasLastProgradeDirection`，装配/读档时清空），不再在零速附近翻转目标。其余 SAS 模式（`RADIAL`/`NORMAL`/`NODE`/`TARGET` 等）保持原有行为。 |
| 打开地图后朝向偶尔改变，切回飞行器视角又恢复 | `StepAttitudeControl` 与 legacy `ApplySas` 的门控只看 `IsPlayerControlled()` / 自动化指令；打开地图后 `Possess(MapPawn)` 使手动飞行器不再被玩家控制器占有，SAS 与远程姿态输入被提前返回，残余角速度让船体翻滚/漂移；切回飞行器视角重新占有后 SAS 把姿态拉回。 | 姿态门控加入 `bRemoteControlActive`：地图远程控制期间 `StepAttitudeControl` 继续运行；legacy `ApplySas` 调用条件同样放行 `bRemoteControlActive`。背景机队仍不参与姿态控制。 |
| RCS 模式操作无效 | CF25R Pathfinder 着陆级湿质量 38,112 kg，`cfp-000049` 四喷口 RCS 每喷口 220 N、外倾 35°，4 块共 16 喷口；横向 `GetRcsAuthority(RightVector)` 仅约 **0.0077 m/s²**（纵向约 0.019 m/s²），0.25 s 脉冲 Δv 仅约 0.002–0.005 m/s，按住 1 s 也仅约 0.01–0.02 m/s，肉眼和 HUD 都几乎不可见：操作实际上在生效，但推力权限过小。 | 将 `cfp-000049` 游戏目录 `RcsThrustN` 由 220 N 调为 **3000 N/喷口**（`CosmVesselPartCatalog.cpp`；质量、方向、比冲、模型资产与 `4 x 220 N` 铭牌不变）。CF25R 着陆级横向 RCS 权限提升到 **0.1054 m/s²**，纵向约 0.26 m/s²，按住 1 s 约 0.11–0.26 m/s，配合新 HUD 的 0.1 m/s 速度精度可明显看到平移。关闭 RCS、断电、对接、损坏门控不变；`cosm.ActuatorAuthority=0` 回退仍按同一推力分配。 |
| HUD 速度需要同时显示地面速度与轨道速度 | 顶部调试 HUD 只显示 `UniVelMps.Size()`（带自转的体相对惯性速度）；`SCosmFlightInstruments` 只显示 `Orbital speed`；地图 HUD 只显示 `v`，着陆/再入时无法区分共转地面速度。 | 新增 `AVessel::GetOrbitalSpeedMps()` 与 `AVessel::GetSurfaceSpeedMps()`（`surface = |v_rel − ω_body × r_rel|`，使用 `BodyAngularVelocity`）。顶部 HUD 改为 `orbital: %.1f m/s  surface: %.1f m/s`；飞行面板改为 `Orbital / surface speed   X / Y m/s`（标签同步更新）；系统地图 HUD 改为 `orb X m/s  surf Y m/s`。 |

## 2. 代码改动清单

- `Plugins/CosmVessel/Source/CosmVessel/Private/CosmVesselActor.cpp`
  - `BuildAttitudeDemand`：`Prograde`/`Retrograde` 最短旋转对齐 + 零速方向锁存；`StepAttitudeControl` 与 legacy `ApplySas` 条件放行 `bRemoteControlActive`；新增 `GetOrbitalSpeedMps()` / `GetSurfaceSpeedMps()`；`UpdateDebugHud` 显示双速度；`ApplyCraftDefinition` / `RestoreSteeringState` 清空锁存方向。
- `Plugins/CosmVessel/Source/CosmVessel/Public/CosmVesselActor.h`
  - 新增 `SasLastProgradeDirection` 与两个速度 getter 声明。
- `Plugins/CosmVessel/Source/CosmVessel/Private/CosmVesselPartCatalog.cpp`
  - `cfp-000049` 的 `RcsThrustN` 220 → 3000 N（注释注明模型铭牌仍为 4×220 N）。
- `Source/CosmFoundry/Private/SCosmFlightInstruments.cpp`
  - 标签 `Orbital / surface speed`，读数 `Orbital / surface speed   X / Y m/s`（历史回放使用样本位置/速度）。
- `Source/CosmFoundry/Private/CosmSystemMapHUD.cpp`
  - 地图信息面板 `orb X m/s  surf Y m/s`。
- 测试
  - `Source/CosmFoundry/Private/Tests/CosmCF25CraftTests.cpp`：扩展 `CosmFoundry.Flight.SasRetrogradeHold`（`PRO → RET`、动力 `RET` 点火、零速 ±0.2 m/s 抖动目标锁存、近垂直 8°/15° 阈值穿越滚转率、大气再入段 `RET`；并断言 CF25R 着陆级横向 RCS 权限 >0.08 m/s²、`cfp-000049` 目录推力 3000 N）。
  - `Source/CosmFoundry/Private/Tests/CosmFlightAssistantTests.cpp`：扩展 `CosmFoundry.Flight.MapRemoteAttitude`（同时断言 `GetOrbitalSpeedMps` / `GetSurfaceSpeedMps` 与自转修正公式）。
  - `Source/CosmFoundry/Private/Tests/CosmGameplayBaselineTests.cpp`：扩展 `CosmFoundry.Rendered.FlightInstruments`（断言 `Orbital / surface speed` 字段与 `X / Y m/s` 双速度读数）。
  - `Plugins/CosmVessel/Source/CosmVessel/Private/Tests/CosmCF25RPartTest.cpp`：四向 RCS 块额定值断言更新为 3000 N/喷口、总计 12000 N。

## 3. 构建与自动化验证

最终构建：`Scripts/Build/Build.cmd` → `Result: Succeeded`  
`Saved/Logs/Build-CosmFoundryEditor-Development-20261226-044609.log`

| 检查 | 命令 | 结果 | 日志 |
|---|---|---|---|
| 修复专项（`SasRetrogradeHold`、`MapRemoteAttitude`、`Rcs`） | `RunTests.cmd -Game -TestFilter "CosmFoundry.Flight.SasRetrogradeHold+CosmFoundry.Flight.MapRemoteAttitude+CosmFoundry.Flight.Rcs+CosmFoundry.Flight.FlightInstruments"` | **6/6 通过** | `Saved/Logs/GameplayTests-20261226-045650.log` |
| 飞行全量 | `RunTests.cmd -Game -TestFilter "CosmFoundry.Flight"` | **60/60 通过**（既有 56 + `SasRetrogradeHold` + `MapRemoteAttitude`；RCS 4 项含于其中） | `Saved/Logs/GameplayTests-20261226-042827.log` |
| 玩法基线 | `RunTests.cmd -Game -TestFilter "CosmFoundry.Baseline"` | **29/29 通过** | `Saved/Logs/GameplayTests-20261226-042654.log` |
| Editor 全量 | `RunTests.cmd` | **235/235 通过** | `Saved/Logs/Tests-20261226-045515.log` |
| 渲染全量（含 `FlightInstruments` 双速度读数、`RcsHud`、`MapVesselMenu`） | `RunTests.cmd -RenderedGame -TestFilter "CosmFoundry.Rendered"` | **9/9 通过** | `Saved/Logs/RenderedGameplayTests-20261226-045334.log` |
| Landing 解析回退（`cosm.Chaos.SurfacePhysics=0`） | `RunTests.cmd -Game -Cvar cosm.Chaos.SurfacePhysics=0 -TestFilter "CosmFoundry.Flight.Landing"` | **12/12 通过** | `Saved/Logs/GameplayTests-20261226-044102.log` |
| 姿态执行器回退（`cosm.ActuatorAuthority=0`） | `RunTests.cmd -Game -Cvar cosm.ActuatorAuthority=0 -TestFilter "CosmFoundry.Flight.Rcs"` | **4/4 通过** | `Saved/Logs/GameplayTests-20261226-044502.log` |

### 3.1 定向回归要点（来自测试日志）

- HUD 双速度：`HUD speed check: orbital=4204.24 surface=3982.24 expectedSurface=3982.24 m/s`（自转 `ω=(0,0,0.0001)` rad/s 对赤道 220 km 轨道位置的修正），`GetOrbitalSpeedMps()` 与体相对惯性速度一致，`GetSurfaceSpeedMps()` 与 `|v − ω×r|` 一致；渲染测试在真实控制面板中读到 `Orbital / surface speed   X / Y m/s`。
- RCS 权限：`CF25R lander lateral RCS authority 0.1054 m/s2 (mass 38112 kg)`（>0.08 m/s² 断言通过；220 N 时约 0.0077 m/s²）。
- SAS `RET` 零速锁存：速度在 ±0.2 m/s 间以 0.125 s 周期翻转 2 s，`maxError=0.00 deg maxOmega=0.0011 rad/s`（旧代码会在每次速度变号时把 180° 外的目标翻过来）。
- SAS `RET` 近垂直阈值：飞行路径在 8°/15°（跨越 11.5° 的 0.98 阈值）间交替 4 s，`maxError=7.15 deg maxRollRate=0.0000 rad/s`（旧代码会反复翻转约 90° 滚转参考）。
- SAS `RET` 再入段：`maxError=0.09 deg maxOmega=0.0595 rad/s`；`PRO → RET` 切换、动力 `RET` 点火（0.2 油门 5 s）均保持跟踪且无控制轴符号翻转（`signChanges=0`）。
- 地图远程姿态：打开系统地图并给船体施加 `0.25 rad/s` 残余角速度后，地图仍打开期间由 `StepAttitudeControl` 阻尼到 `<0.05 rad/s`，关闭地图正常恢复；测试同时确认无需切回飞行器视角即可保持 SAS。

## 4. 兼容性与已知限制

- 未改 `FCosmVesselSteeringState`、`UCosmSaveGame::CurrentSchema`、VAB craft schema 或 `FCosmFlightSample` 布局；`SasLastProgradeDirection` 为运行时成员，读档/装配时重置，不写入存档。
- `cfp-000049` 的 3000 N/喷口是游戏目录数值调校：模型资产与数据铭牌仍为 `4 x 220 N`，不改变真实外观；如后续调整 RCS 分配/规模，应同步 `CosmCF25RPartTest`、`CosmCF25CraftTest` 与本验证文档。
- `UpdateDebugHud` 与地图 HUD 的 surface 速度依赖 `AVessel::BodyAngularVelocity`（`UCosmPlanetSceneSubsystem::PushBodySpinToVessels` 每帧写入，`cosm.PlanetRotation=0` 时为零）；`FLIGHT INSTRUMENTS` 历史回放仍用样本位置/速度与当前船体自转计算 surface 速度（历史样本未单独持久化天体自转）。
- 本轮未重新运行人工实机飞行/鼠标点击验收；自动化覆盖与渲染视口断言如上。建议实机复核：CF25R 入轨/分离后按住 `H/J` 观察顶部 HUD `surface` 速度变化；打开地图观察船体不再自行翻滚；低轨开启 SAS 后按 `Shift+T` 切到 `RET` 观察不再规律摆动。
