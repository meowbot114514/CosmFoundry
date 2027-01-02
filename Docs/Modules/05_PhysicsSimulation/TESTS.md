# 05 · Physics & Simulation — 测试用例

PHYS-RCS-ROT · `CosmFoundry.Vessel.RcsRotation` 覆盖三轴纯力偶、混合输入、逆向不可达和空箱。 [RCS 验证](../../Verification/RCS_ATTITUDE_2027-01-02.md)

PHYS-CHAOS-02 · `CosmFoundry.Flight.Landing.CoastForecast` 保留撞击伤害、撞击位置及预测与实际时差 0.7 秒的检查。结合 FourLegSupport、PadStability 和 TouchdownTakeoff 复查接管后的支撑连续性。

PHYS-CHAOS-01 · `CosmFoundry.Flight.ChaosStageTransfer` 检查近地分级前后的刚体质量、质心和反冲。`CosmFoundry.Baseline.PartMassAndThrust` 检查不同燃料量的一阶矩，`CosmFoundry.Flight.Landing.HullContactMaterial` 核对凸包支撑方向和材质。 [接管回归](../../Verification/INTEGRATION_HANDOFF_2027-01-01.md)

**2027-01-01**　收尾第 2 轮：编辑器 `CosmFoundry.Part.StageRebuild`（单环分离保留同级副箱、燃料/质量守恒、重心/惯量/关节随重定心更新）、`CosmFoundry.Contact.MovingSurface`（旋转面速度、静/滑摩擦、滚动/自旋、四点支撑漂移抑制）与 `CosmFoundry.Vessel.EngineBatch`（大船批处理发动机实例绑定），玩法 `CosmFoundry.Flight.EnginePlumes`（三台助推发动机尾焰跟随摆角、分级和收油门清零）。详见[收尾整合验证](../../Verification/WRAPUP_CONTACT_STAGING_PLUME_2027-01-01.md)。

**2026-12-28**　`CosmFoundry.Part.Aero.FrameAndLimits` 验证局部速度、马赫数与载荷比例。`CosmFoundry.AeroLab.Loads` 对照 VAB 两轴裕度。`CosmFoundry.Flight.AeroIntegration` 校验自由自旋和等质量双舱接头力。逆行回归与完整命令见[气动一致性方案](../../Design/AERO_CONSISTENCY_PLAN.md)。

**2026-12-26**　编辑器运行 `CosmFoundry.Part.Aero` 和 `CosmFoundry.Vessel`，游戏运行 `CosmFoundry.Flight.Thermal`、`CosmFoundry.Flight.LocalFracture` 和 `CosmFoundry.Flight.CommandOverheat`。对照反向、侧飞、正常防护、热态分离和高温故障。

> 轨道数值在编辑器自动化中验证，飞行路径在游戏世界内验收。

## 部件热网络

编辑器运行 `CosmFoundry.Vessel.Thermal`、`CosmFoundry.Vessel.CoreHeat`、`CosmFoundry.Vessel.DockedAblation` 和 `CosmFoundry.Part.AeroThermalScale`。检查 600 秒真空滑行下 120 Hz、2 秒步、单次长步与乱序后台记录的温差小于 1 K，同时覆盖旋转、层顶背景、日照平衡、遮食、多层防护、对接质量和核心热容。重启读档按 [基线](../../../Tests/Stage0Baseline.md) 顺序运行 SaveSurfaceFlight 与 ResumeSurfaceFlight。

## 地形更换后的发射台接触

运行 `./Scripts/Test/RunTests.cmd -Game -TestFilter CosmFoundry.Flight.Landing`。`PadStability` 从台面上方 4 cm 释放飞船，要求接触只触发一次、稳定后保留初次触地速度且漂移小于 1 cm。`RepeatImpact` 另行验证真正离地后再次碰撞可以触发新事件。

## 1. 自动化

| ID | 测试 | 覆盖 | 状态 |
|---|---|---|---|
| SIM-A01 | `CosmFoundry.Orbital.KeplerRoundTrip` | 圆/椭圆状态→根数→传播 | PASS |
| SIM-A02 | `CosmFoundry.Orbital.HyperbolicRoundTrip` | 双曲状态→根数→传播 | PASS |
| SIM-A03 | `CosmFoundry.Orbital.LambertTransfer` | 四分之一轨道 Lambert 到达 | PASS |
| SIM-A04 | `CosmFoundry.Orbital.SoiRerootMath` | 绝对→新 SOI 相对状态/双曲判定 | PASS |
| SIM-A05 | `CosmFoundry.Sim.RailsManualHysteresis` | 模式切换阈值/滞回 | TODO |
| SIM-A06 | `CosmFoundry.Sim.FiniteBurnDv` | 有限点火 Δv/时长/质量流率 | TODO |
| SIM-A07 | `CosmFoundry.Sim.GroundContact` | 弹簧接触稳定/不穿地 | 已被 S28 P0 的 `CosmFoundry.Flight.Landing.{PadStability,FourLegSupport,TouchdownTakeoff,GuidedTouchdownTakeoff,SlopeSupport,CoastForecast,RepeatImpact,HardContact}` 覆盖 |
| SIM-A08 | `CosmFoundry.Sim.Determinism` | 固定步长可重放 | TODO |
| SIM-A09 | `CosmFoundry.Core.PlanetFrameAlignment` | 天体位置、SOI 锚点与行星 Actor 的同帧映射 | PASS |
| SIM-A10 | `CosmFoundry.Performance.SOITransition` | 120/240/480 m/s 进入 Dustmoon SOI，重根与有限状态 | PASS |
| SIM-A11 | `CosmFoundry.Performance.BackgroundTransfer` | 真实自动转移至 Dustmoon 捕获，燃料消耗 | PASS |
| SIM-A12 | `CosmFoundry.Performance.TimeWarpSweep` / `OriginRebase` | 1/10/100/1000/100000× warp；10/50/200 次 rebase | PASS |
| SIM-A13 | `CosmFoundry.Orbital.EllipseOutline` | 在三个朝向角都非零的逆行轨道上，分别取偏心率 0 和 0.91，校验近远拱点和闭合。32 个顶点分别与对应时刻的 `SolveState` 位置比较，误差小于 0.002 m | PASS（2026-12-10，Win64 Editor） |
| SIM-A14 | `CosmFoundry.Orbital.InvalidEllipseOutline` | 至少需要三段，拒绝无效半长轴、负偏心率、非闭合轨道和非有限几何参数 | PASS（2026-12-10，Win64 Editor） |
| SIM-A15 | `CosmFoundry.Orbital.EncounterWindow` | 比较固定机会与优化后的双端速度增量，独立传播交点，拒绝穿越排除半径的轨道。停泊轨道逃逸还检查渐近速度与能量 | PASS（2026-12-10，Win64 Editor） |
| SIM-A16 | 刚体纯核心补洞（T1：`CosmFoundry.Vessel.FixedStepInterpolation`、`CosmFoundry.Contact.*`、`CosmFoundry.Multibody.*` 新增 10 项） | 固定步位姿插值、旋转表面接触/缓存重置/能量审计、球形铰/悬臂/反力账本/簇接触/休眠岛/断裂续步；详见 [T1 验证](../../Verification/T1_RIGID_BODY_CORE_TESTS_2026-12-24.md) | PASS（2026-12-24，编辑器 223/223） |
| SIM-A17 | 刚体玩法集成（T2：`CosmFoundry.Flight.FixedStepRenderPose/LaunchPadCoRotation/DamageSustainedWindow/RCSImpulsePoint/DamagePersistenceOldSave/RailsRebase183` 新增 6 项） | 真实 `AVessel` 固定步渲染外推与帧率无关、旋转发射台共转/rebase、损伤时间窗、RCS 点冲量、旧档/坏档校验、100 次交接+rebase+183 天滑行；含 legacy 非零 COM 自由飞行速度校正；详见 [T2 验证](../../Verification/T2_RIGID_BODY_GAMEPLAY_2026-12-24.md) | PASS（2026-12-24，Baseline+Flight 74/74、编辑器 223/223、三条回滚线） |
| SIM-A18 | S28 P0 多点船底接触与接触材质：`PadStability` 断言 `GetHullContactPointsLocalM().Num() >= 4` 与 `GetLastContactPointCount() >= 4`（实际 5 点激活），`HullContactMaterial` 验证部件静/动摩擦与恢复系数平均、代理盒角点（4 点）与地形材质几何平均组合，`FourLegSupport` 验证腿/腹接触材质不抢载，`LaunchPadCoRotation` 验证多点接触仍只记一条 `Contact` 台账；全 Landing 12 项 + Editor 226 + Baseline 29 + Flight 52 全量回归 | 部件接触材质（`ContactFrictionStatic/Dynamic/ContactRestitution`）+ 多点代理角点支撑/真实地形法线/中心摩擦锚点 + 船腹接触力台账按步合并 + `cosm.Contact.MultiPointHull` 回退；详见 [S28 P0 验证](../../Verification/TERRAIN_CONTACT_P0_2026-12-24.md) | PASS（2026-12-24，Win64 Editor + `-Game` + `-RenderedGame`） |
| SIM-A19 | 默认飞行器四着陆腿与着陆物理回归：`StructureDemoRocket` 断言 4 个 Stage 0 `landing_leg` 与 16 部件；Landing 12 项（`PadStability` 默认船 4 脚尖 / 5 接触点 / 0.1376 cm 漂移；`CoastForecast` 预测=实际 6.683 s；`Vacuum` 3.31 m / -0.99 m/s）；`LaunchPadCoRotation` 4 脚 + 锚点 `supportRows=5`；全 Landing 12 + Editor 226 + Baseline 29 + Flight 52 + Rendered 8 + VisualizationWindows 1 + Monitor 3 + ManualScale 1 + smoke | 默认 `Vessel_0`（`CreateDemoRocket`）助推级四着陆腿（Stage 0，半径 1.44 m 对角，脚尖比发动机底低 0.62 m，湿质量 18 690 kg）；腿法向逐脚采样 + 原点 `LegAnchor` 单点摩擦（共享 `1/(N+1)` 刚度）；`GetGroundContactReachM()`；`PredictCoast` 自转大气速度修正；着陆末段油门按指令向量模长；详见 [四着陆腿回归](../../Verification/DEFAULT_VESSEL_LEGS_2026-12-24.md) | PASS（2026-12-24，Win64 Editor + `-Game` + `-RenderedGame`） |
| SIM-A20 | 坠毁/滑行接触去抖与幸存体接触几何：`CoastForecast` 撞击后 3 s 内 `OnTerrainContact` 事件 `<=4`（修复前 133），回调校核预阻尼速度；Landing 12/12、Editor 226/226、Baseline 29/29、Flight 52/52、Rendered 8/8、VisualizationWindows 1/1、Monitor 3/3、ManualScale 1/1、smoke PASS | `LowestCornerZ` 最小角点修复；`LowestSurfaceGapM` 姿态/地面采样间隙用于求解器激活与脱离判断；`LastImpactDamageTimeSec` 0.5 s 撞击去抖；固定 HUD 警告 key；`CosmManualJump` 近地门限；详见 [坠毁接触去抖验证](../../Verification/CRASH_CONTACT_DEBOUNCE_2026-12-24.md) | PASS（2026-12-24，Win64 Editor + `-Game` + `-RenderedGame`） |
| SIM-A21 | 近地 Chaos 刚体复合碰撞与发射台吸附：Landing 12 项（`FourLegSupport` 刚体腿足压缩 ≈0、四脚独立载荷；`PadStability` 121 样本 / 0.0384 cm 漂移 / 1 接触；`SlopeSupport` 2 s 内上下坡均有 `Gear` 行；`CoastForecast`/`RepeatImpact`/`HardContact` 去抖与冲击断言通过）；`LaunchPadCoRotation` 两次相位 `drift=0.0480/0.0208 cm`、`supportRows=4`、`surfaceRel=0.02232/0.00010 m/s`；`VabFarEntryAndLaunch`/`VabSitePinAndLaunch` 通过；Editor `ChunkPlacementWhilePlanetMoves` 按世界坐标核对解耦碰撞 twin；`cosm.Chaos.SurfacePhysics=0` Landing 12/12；Flight 52/52、Editor 226/226、Baseline 29/29、Rendered 8/8、VisualizationWindows 1/1、Monitor 3/3、ManualScale 1/1、smoke PASS；实机 drop 16→2 断裂后 3 次真实撞击即稳定、`CosmManualJump` 0 | `ACosmChaosVesselBody` 单动态体 + 焊接代理盒（着陆腿向下扩展 0.6 m）；PQS 碰撞 twin 解耦/反转 winding/异步关闭/`NotifyRigidBodyCollision`/运动学 `Prev→Cur` 种子/100 m 跳变 `TeleportPhysics`/`SyncCollisionTransforms`/`HasReadyCollisionNear`；`TickChaosSurface` 零物理摩擦 + 探针支撑点 ≤0.8g 库仑补偿、接触探针迟滞、重力/推力/燃料/质量/气动/伞/热/姿态/断裂链；`LaunchPad` `BlockAll` + 每帧显式 `TeleportPhysics` + `bLaunchClampReleased` 推力 >1.02×重量门控；`SetBodyRelativeState`/`SetCircularOrbit`/`ForceRailsStateAround` 先退出 Chaos；映射修正 `-(Δ(O-Info))*100 - EngineShift` 处理重锚与 rebase；详见 [近地 Chaos 刚体验证](../../Verification/CHAOS_SURFACE_RIGID_BODY_2026-12-25.md) | PASS（2026-12-25，Win64 Editor + `-Game` + `-RenderedGame` + 实机 normal/drop） |
| SIM-A22 | 矢量喷口/动量轮、分离参考原点与残骸去抖：`Attitude.TorqueCommandTensor`（非对角惯量/陀螺/限幅）；`Part.StageWithoutDecouplerKeepsHull`（完整子船/母船保留参考/2 s 豁免）；`Flight.VectorEngineWheel`（方向输入→喷口偏转/推力方向/速率/轮动量/回中）；`Flight.SeparationCollisionGrace`（豁免期内零接触→过期恢复接触+视觉同步）；`Part.SeparationConservation`（质心系线动量/角动量守恒）；`InterplanetaryWindow` 逃逸/捕获烧完（3367.8/418.8 m/s）；Landing 12/12（`PadStability` 0.0122 cm 漂移） | `UpdateEngineGimbal`/`ComputeEngineTrimDeflectionLocal` 摇杆映射与自动推力线配平；`ComputeEngineThrustDirectionLocal`/`GetEngineNozzleDirectionLocal`/`UpdateEngineVisuals`；解析/Chaos 安装点实际喷口方向施力与 `TorqueCommandTensor` 全惯量轮控+`ThrustTorqueLocalNm` 残差；`RebuildActuatorCache` 随 `UpdatePhysicsMass` 刷新；`ACosmChaosVesselBody` 按部件质量密度（`RaiseMassToPower=1.0`）+根盒 1 g 与 `UpdateMassProperties` 刷新质量/质心；`bChaosEntryArmed` 一帧入场等待运动学 twin 速度；`CosmConstraintSolver` 参考原点速度补偿；母船参考原点保留+角冲量参考速度补偿，子船 `RecenterReferenceOriginToCenterOfMass`；≤128 部件无 decoupler 完整子船释放、>128 保留残骸批；2 s 分离豁免、表面中点接触、`NormalSpeed≤0.05` 温和修正、碰撞后即时 `SyncVisualTransform`；`FCosmVesselSteeringState` 追加 `GimbalDeflectionRad`/`WheelMomentumNms`；详见 [矢量喷口/动量轮与分离修正验证](../../Verification/VECTOR_ENGINE_WHEEL_SEPARATION_2026-12-25.md) | PASS（2026-12-25，Win64 Editor + `-Game` + `-RenderedGame` + 回退/冒烟） |
| SIM-A23 | CF25R 模型接入、四向 RCS 与 ATL-1 整机：`Part.CF25`/`CF25R`（11 件网格/材质/单网格/ATL-1 撞限 22 m/s 与枢轴/四向 4×220 N）、`Vessel.CF25RQuadRcs`（35° 外倾 +Z/-Z/+Y/-Y，四块 16 喷口六向平移 >200 N 与三轴力矩满秩）、`Flight.CF25RPathfinder`（VAB 24 件/2 级、4 腿 16 喷口、分离后 13 件着陆级、六向 RCS 权限与 +Z 脉冲）、`Flight.CF25RAscentToOrbit`（自动上升入轨 Pe 145.1 km / e 0.0115 / 剩油 5,085 kg）；Editor 231/231、Baseline 29/29、Flight 56/56、Rendered 8/8、Landing 回退 12/12、smoke PASS | `/Game/CF25` 31 资产、`cosm.Parts.CF25` 默认 1 与 Cook 清单；`BindCF25Visual` 槽 0 `M_MB_*` 映射；VAB `MaterialOverride` 保留多材质槽 0；ATL-1 `Visual.PivotOffsetM.Z=-0.6`；`cfp-000049` 模型铭牌 4×220 N、四向倾角，游戏目录自 2026-12-26 起 `RcsThrustN = 3000 N/喷口`（CF25R 着陆级横向 RCS 权限 0.1054 m/s²，见 [飞行控制修复验证](../../Verification/FLIGHT_SAS_RCS_MAP_HUD_2026-12-26.md)）；`decoupler_m` 0.45 m；`Content/StockCrafts/cf25_pathfinder.json`（24 件、湿 134,292 kg、TWR 1.82、Δv 6,993 m/s）与 VAB `CF25R` 按钮 / `-CosmStockCraft=`；详见 [CF25R Pathfinder 验证](../../Verification/CF25R_PATHFINDER_2026-12-25.md) | PASS（2026-12-25，Win64 Editor + `-Game` + `-RenderedGame` + 实机 VAB 入口） |
| SIM-A24 | RCS 总开关与按住平移：`Flight.RcsControls`（`R`/`ToggleRCS` 门控权限/脉冲/平移，关闭清空并保持 rails，`H`/`K` 持续平移与松开清零，脉冲计时不占用，耗油，`bRcsEnabled` 存读档与默认值）；`Flight.RcsChaosSurface`（近地 Chaos 刚体内按住 `J` 平移记录 RCS 施力并产生横向速度变化）；`Rendered.RcsHud`（SAS 右侧相邻 `RCS` 面板、6 个平移按钮、`RCS ON/OFF` 点击切换与标签刷新）；Editor 231/231、Baseline 29/29、Flight 58/58、Rendered 9/9、Landing 回退 12/12 | `AVessel` `bRcsEnabled`（默认开）与 `SetRcsTranslationInput`/`SetRcsEnabled`；`FCosmVesselSteeringState` 追加 `bRcsEnabled` 并纳入检查点持久判据；`IntegrateRcs` 手动持续输入优先且按步长缩放；`BuildActuatorAuthority` 关闭时不传喷口；`TickChaosSurface` 调用 `IntegrateRcs` 并按喷口安装点 `AddForceAtWorldCm`；`CosmInputRouterComponent` `ToggleRCS=R`、`LandOnSurface=G`、调试键改 `Ctrl` 组合；`CosmPlayerController` `OnToggleRcs`/HUD `RcsPanelBox`/物理键轮询与虚拟按住输入/清理；键位 `H/N`（+X/−X）、`K/I`（+Z/−Z）、`J/L`（−Y/+Y）；详见 [RCS 操作方案验证](../../Verification/RCS_CONTROLS_2026-12-25.md) | PASS（2026-12-25，Win64 Editor + `-Game` + `-RenderedGame` + 回退） |

用 `.\Scripts\Test\RunTests.cmd -TestFilter CosmFoundry.Orbital` 复跑轨道数值。飞行求解使用的分块质量、惯量、阻力和压心另有逐件对照与万件场景。[部件系统自动化](../03_PartSystem/TESTS.md)

游戏用例 `CosmFoundry.Flight.InterplanetaryWindow` 从 Foundry-1 停泊轨道实飞至 Ceria，核对逃逸点火代价及抵达后的束缚轨道。[飞控验收](../07_FlightControl/TESTS.md) 另记录 Dustmoon 捕获、轨道降落和双船交会。编辑器和打包版的 104 km 投放记录见 [Planet & Terrain 验收](../02_PlanetTerrain/TESTS.md)。

## 2. 无渲染 smoke

```powershell
.\Scripts\Test\RunAutoTransferSmoke.cmd
```

通过条件：

```text
CosmSmoke: AutoTransfer PASS target=Dustmoon phase=1
```

覆盖：

- 启动路径（无 `-ExecCmds`，控制器 timer）。
- 目标选择/路线步骤。
- 本地 Lambert 出发节点。
- 阶段 1 出发。

未覆盖：

- 日心滑行、捕获椭圆、圆轨的完整往返。
- 有限点火在真实帧率下的超调/闭环。

## 3. 手工验收

| ID | 场景 | 步骤 | 期望 |
|---|---|---|---|
| SIM-M01 | 圆轨稳定 | 160 km 圆轨 rails 1000× | 高度/速度不漂移 |
| SIM-M02 | SOI 交班 | 月球转移跨 SOI | 轨道连续；无瞬移 |
| SIM-M03 | 再入 | 从轨道再入 | 热/过载可观测；不解体异常 |
| SIM-M04 | 着陆 | PQS 山坡着陆 | 接触稳定；不穿地/不弹飞 |
| SIM-M05 | 节点 | 创建/执行节点 | 预测轨道与实际接近 |
| SIM-M06 | 自动转移 | 7 键自动转移 | 有限点火；到达目标 SOI |
| SIM-M07 | 高倍速安全 | 近地加速 | warp cap 生效；不穿大气 |

## 4. 日志断言

| 关键字 | 用途 |
|---|---|
| `CosmAuto: start` | 自动转移开始/路线 |
| `CosmAuto: local lambert node dV=` | 出发节点 |
| `CosmSmoke: AutoTransfer PASS` | smoke 通过 |
| `CosmTouchdown: PQS landing` | 着陆 |
| `CosmVis` | 高度/块数/层状态 |

## 5. 缺口

1. 没有 rails/manual 切换的自动化测试。
2. 没有有限点火时长/Δv 的数学测试。
3. 没有地面接触/穿地回归。
4. 没有完整 Foundry-1 → Ceria → Foundry-1 的端到端自动转移测试。
5. 没有确定性/回放测试。
