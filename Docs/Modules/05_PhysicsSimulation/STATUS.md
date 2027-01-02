# 05 · Physics & Simulation — 当前进度

平移与姿态请求由同一组有限推力喷口执行。喷口在安装点施力，控制力矩只补飞轮份额。 [RCS 验证](../../Verification/RCS_ATTITUDE_2027-01-02.md)

共转参考系的支撑摩擦已补回原点速度，复合刚体在焊接与燃料更新后设置整体湿质心。 [接管回归](../../Verification/INTEGRATION_HANDOFF_2027-01-01.md)

> [阶段核对 · 2027-01-01](../../PROGRESS.md)　轨道传播、局部来流、热传导与烧蚀已接入。F/A-18D 高迎角失速和力矩记录有专项回归。 [详细依据](../../Verification/FA18D_REAL_AERO_OPTIMIZATION_2026-12-31.md)
>
> **下一步**　近地接管、四腿支撑、甲板稳定和再起飞已过无渲染回归，待多帧率实机复验。
>
> **2027-01-01 收尾第 2 轮**　移入 contact-1226 的分级保留同级部件重建、共转面库仑摩擦（`CosmSurfaceContact`）与多发动机尾焰；新增 `Part.StageRebuild`、`Contact.MovingSurface`、`Vessel.EngineBatch`、`Flight.EnginePlumes` 用例，编辑器 331/331，详见 [收尾整合验证](../../Verification/WRAPUP_CONTACT_STAGING_PLUME_2027-01-01.md)。

下方保留各轮开发记录，日期和估算仅适用于对应阶段。

**2026-12-28**　[气动一致性修复](../../Design/AERO_CONSISTENCY_PLAN.md)统一局部来流和静稳定探针，分离积分限幅与非撞击结构载荷，调整逆行 SAS 制动与补偿。

**2026-12-26**　[部件气动](../../Design/VESSEL_AERO.md)在常规飞行和近地刚体施加局部载荷。防热盾遮挡、传热、失效与质量守恒见[热模型](../../Design/VESSEL_HEAT.md)。

**2026-12-28**　逐件气动与热流共用局部速度。热网络接入日照、遮食、蒙皮与内部换热、长步传导和后台轨道。多盾投影保留同格全部候选，对接烧蚀更新宿主惯量。

> 更新于 2026-12-28
> 成熟度：Beta  
> 完成度：70%

## 1. 已完成

- 发射台首次触地若发生在等待碰撞体就绪的解析步中，进入 Chaos 时保留该次接触的速度与状态。后续仍由支撑探针判断离地。
- 天体注册、父级、SOI、二体引力、rails 解析传播。
- Kepler 椭圆/双曲状态↔根数→传播。
- `CosmKepler::SampleEllipseOutline` 在偏近点角上均匀采样闭合椭圆，输出父天体参考系中的米制坐标。近拱点作为首尾点，倾角、升交点经度和近拱点幅角决定轮廓朝向。
- 通用变量 Lambert。
- 飞船 rails/manual 双模式、体相对双精度积分、10 km/5 km 滞回。
- SOI 重根：绝对→新天体相对，双曲回退 manual。
- 机动节点/节点链、有限点火、自动转移（Lambert/相位窗/捕获/圆轨）。
- 自动转移 smoke：Dustmoon，出发节点，`PASS`。
- 气动阻力/升力/压心、再入热、结构载荷近似、PQS 地面接触弹簧。
- 当前装配的轴向上、下两面和 X、Y 侧面分别保存总阻力面积系数与位置矩。手动飞行可直接由四组系数计算瞬时阻力和压心。燃料变化按级合并湿质心和完整 3×3 惯量张量，分级或对接后用剩余结构重建；积分使用张量逆。数值对照见[万件部件回归](../03_PartSystem/TESTS.md)。
- 落地抖动定位：`-CosmLandingLog` 记录触地前后 body-relative/相机/origin 状态；30 FPS 下落地后 `vessel step=0.0000 cm`、相机步进 < 0.05 cm。
- 行星 Actor 在 `FeedFrameAnchor`、frame drag 和 rebase 之后更新。PQS 视觉和碰撞层同步继承本帧变换。近地 10 km 内抑制 rebase，远处用本次位移量累加原点。
- 状态时间戳：`UniPosM`/`UniVelMps` 记录所属 universe time，rails 根数用该时间戳打 epoch；离开 rails 前先 `AdvanceRails` 到当前时刻，manual 积分用 universe time delta。分离子船继承母船状态时间，避免切模式/生成子级时相对位置跳一帧。
- 接地高度改为由模型最低点计算（`GroundContactClearanceM`），不再固定 40 m；离地 500 m 内用 PQS 碰撞块 line trace 作为接触面，Foundry-1 root agl 39.8 m → 13.6 m。
- **高 warp 物理策略**：地面接触面 ±5 m、速度 <2 m/s、油门 0 时视为 settled，允许按星球 ground cap（默认 1000x）推进；行星推进期间 manual 积分冻结在 body frame。
- **自动 rails**：安全高度以上请求 >4x 时，受控 manual 船转 analytical rails；warp 回 ≤4x 自动恢复 manual。近地点低于安全高度时保持 4x，防止一帧跳过再入。
- **再入判定用 conic 近地点**：高 warp 时天体缓存与 rail 状态可能差一帧，`UpdateModes` 不再只按瞬时高度判定 reentry；periapsis 高于大气顶的轨道保持 rails。
- 其他天体安全区：即使当前 SOI 不是该天体，进入任一 surface body 的安全高度也会降 cap，避免穿过卫星/行星。

- 恒星与行星参考系均支持点火后切回轨道滑行。双端转移窗口包含两端推进代价和近心点约束。两船对接和分离由飞船模块执行，实飞覆盖见[飞控验收](../07_FlightControl/TESTS.md)。
- **整箭力矩操控 P0/P1**：`CosmAttitude` 纯函数（误差四元数/轴角/速率指令/力矩/积分）+ 5 项测试；SAS 目标姿态经控制器转成力矩，在 1/120 s 子步内与刚体一起积分。P1 用合成权限（100 rad/s²）保持原 35°/s 手感，`bTorqueAttitude` 可回退运动学路径；关 SAS 后不再残留角速度。[方案与状态](ATTITUDE_CONTROL.md)
- **执行机构权限 P2（完成）**：`CosmActuators` 给出摆角/RCS/反作用轮逐轴上限、电力与推进剂门槛、轮动量饱和；发动机与指令舱带摆角/轮数据，HUD 显示 `AUTH`/`RW sat`。反作用轮按船体惯量定级（6 rad/s²、1 rad/s），角速度指令限制在轮可保持值的一半。`cosm.ActuatorAuthority` **默认 1（严格权限）**，`0` 是旧合成助力的回退开关；编辑器 150/150、玩法 50/50、渲染 4/4（[S3c 验证记录](../Verification/S3C_ACTUATOR_ROOT_CAUSE_2026-12-15.md)）。
- **S28 地形接触 P0（多点船底 + 接触材质）**：`FCosmPartPhysicsSpec` 新增可选 `ContactFrictionStatic/ContactFrictionDynamic/ContactRestitution`（默认 0.8/0.8/0.0）；`AVessel` 按当前级非腿部件代理盒角点生成 4 个船底支撑点（`GetHullContactPointsLocalM`），S25 求解器逐点经 `FootSampler` 采样 PQS/甲板高度与真实地形法线并分摊总刚度/阻尼；摩擦与中心法向由 root 高度单锚点承担（避免细长箭体四无滑动接触点在同一流形内的横向指数不稳定）；着陆腿逐腿采样真实地形并使用腿部平均接触材质；`cosm.Contact.MultiPointHull` 默认 1，设 0 回退旧单点径向平面。PadStability 激活 5 个接触点、漂移 0.0018 cm；Landing 12/12（含 `HullContactMaterial` 材质代理测试）、Baseline 29/29、Editor 226/226、Flight 52/52、Rendered 8/8、VisualizationWindows 1/1、Monitor 3/3、ManualScale 1/1 与 AutoTransfer smoke 通过（含首轮全量 Flight 暴露的船腹 Contact 力台账合并修复）。设计/推进路线见 [S28 设计](../../Design/S28_TERRAIN_CONTACT_MATERIALS.md)，验证见 [S28 P0 验证](../Verification/TERRAIN_CONTACT_P0_2026-12-24.md)。
- **默认飞行器四着陆腿（2026-12-24）**：默认 `Vessel_0`（`CreateDemoRocket`）增加 4 个原版 `landing_leg`（Stage 0，半径 1.44 m 对角布置，脚比发动机底低 0.62 m，16 部件/1 根/15 接头，湿质量 18 690 kg）。腿法向逐脚采样、摩擦集中在箭体原点的 `LegAnchor` 单点（共享 `1/(N+1)` 刚度，压缩量 0.3627 m vs 0.3629 m 不变），解决旋转甲板横向指数漂移（PadStability 漂移 0.1376 cm）；`GetGroundContactReachM()` 用于制导/预测实际接地点，`PredictCoast` 修正星球自转大气相对速度（预测/实际接触历元 6.683 s 一致），着陆末段油门按指令向量模长计算（Dustmoon 动力下降 miss 3.31 m / 垂直 -0.99 m/s）。详见 [四着陆腿回归](../Verification/DEFAULT_VESSEL_LEGS_2026-12-24.md)。
- **坠毁/滑行接触去抖（2026-12-24）**：修复幸存体（如 `command_pod`+`nose_cone`，角点全在根原点上方）`LowestCornerZ` 初值错误导致 `HullContactMarginM` 偏小、翻转滑行时每步误判脱离接触、`ObserveContact`/`ApplyContactDamage` 以 120 Hz 重复触发的问题。`RebuildRecoveryCache` 正确取最小角点；`IntegrateManualFlight` 新增 `LowestSurfaceGapM`（按实际姿态、采样地面与旋转后船腹支撑点/腿尖计算最小间隙）并用于激活与脱离判断；撞击伤害/结构冲击按模拟时间 0.5 s 去抖，HUD 撞击警告使用固定 key 防止堆叠；`CosmManualJump` 仅限近地（<5 km）输出。`CoastForecast` 增加撞击后 3 s 接触事件 `<=4` 断言（修复前 133）；详见 [坠毁接触去抖验证](../Verification/CRASH_CONTACT_DEBOUNCE_2026-12-24.md)。
- **近地 Chaos 刚体复合碰撞与发射台吸附（2026-12-25）**：新增 `ACosmChaosVesselBody` 单根动态体 + 每活动部件一个焊接碰撞盒（着陆腿沿轴向下扩展 `LegStrokeM=0.6 m`，与 `GetGroundContactReachM()` 一致）；PQS 碰撞 twin 解耦为独立运动学 `UProceduralMeshComponent`（反转三角形索引匹配 PMC 法线约定、`bUseAsyncCooking=false`、`SetNotifyRigidBodyCollision(true)`、`UpdateKinematicFromSimulation(true)`，新块以 `Prev→Cur` 种子带入地表速度，在 `SetUniversePosMeters/Rotation` 后 `SyncCollisionTransforms`，超过 100 m 不连续时 `TeleportPhysics` 防 5000 km/s 扫飞）。`AVessel::TickChaosSurface` 接管近地重力/推力/燃料/质量/气动/伞/热/姿态/结构断裂链；接触材质零摩擦，按物理探针找到的支撑点以 ≤0.8g 库仑上限对真实共转地表速度补偿切向摩擦，`LastContactPointCount` 与 Gear/Contact 力台账保持完整；支撑探针维持接触迟滞，避免稀疏 hit 导致的二次坠毁刷屏。发射台 `LaunchPad` 启用 `BlockAll` 碰撞并每帧 `TeleportPhysics` 同步；`bLaunchClampReleased` 门控吸附，推力 >1.02×重量才解锁起飞；`SetBodyRelativeState`/`SetCircularOrbit`/`ForceRailsStateAround` 写状态前先退出 Chaos，`TickChaosSurface` 用映射修正 `-(Δ(O-Info))*100 - EngineShift` 处理脚本重锚与自动 rebase。保留 `cosm.Chaos.SurfacePhysics=0` 回退旧求解器。验证：Flight 52/52（含 Landing 12/12、`LaunchPadCoRotation` 两次旋转漂移 0.0480/0.0208 cm、`supportRows=4`、`surfaceRel=0.0223/0.0001 m/s`，`PadStability` 121 样本 / 0.0384 cm）、Editor 226/226、Baseline 29/29、Rendered 8/8、VisualizationWindows 1/1、Monitor 3/3、ManualScale 1/1、smoke PASS；回退 Landing 12/12；实机 drop 16→2 部件断裂后 3 次真实撞击即稳定、`CosmManualJump` 0，normal 启动 16 部件默认船；详见 [近地 Chaos 刚体复合碰撞验证](../Verification/CHAOS_SURFACE_RIGID_BODY_2026-12-25.md)。

- **矢量喷口/动量轮、分离参考原点与残骸去抖（2026-12-25）**：`UpdateEngineGimbal` 把摇杆方向输入映射为喷口偏转（X/Y 横向、Z 偏置切向，限幅限速；无输入/无燃料/损坏回中），SAS/制导无摇杆输入时 `ComputeEngineTrimDeflectionLocal` 用发动机摆角把推力线配平到湿质心（避免横向质心偏置令反作用轮持续积动量饱和）；解析与 Chaos 推力均按各活动发动机安装点和实际喷口方向 `DirLocal` 施加，`TorqueCommandTensor` 用完整 3×3 惯量 + 陀螺补偿求轮控需求并扣除 `ThrustTorqueLocalNm`；`RebuildActuatorCache` 随 `UpdatePhysicsMass` 刷新轮能力/摆角缓存。`ACosmChaosVesselBody` 改为每个部件碰撞盒按部件当前质量（干重+燃料）设置密度（`RaiseMassToPower=1.0`、根盒仅 1 g），`UpdateMassProperties` 随燃烧刷新密度并用 COMNudge 对齐解析湿质心，修正刚体实际质量/惯量；`AVessel` 进入 Chaos 前保留 1 tick 待入，使 PQS 运动学碰撞 twin 的速度先建立。`CosmConstraintSolver` 在纯力矩/气动阻尼改变角速度后补偿参考原点速度，旋转绕真实质心；分级时母船保留参考原点（并补偿角冲量对参考原点速度的影响以保持线动量/质心速度）、新完整子船 `RecenterReferenceOriginToCenterOfMass` 移到自身湿质心；无 decoupler 的 ≤128 部件小级合成单个完整子 `AVessel` 释放（大级保留残骸批路径）；分离父子/残骸兄弟 2 s 碰撞豁免，残骸碰撞后立即同步视觉位姿、接触点取两表面点中点且仅在 `NormalSpeed ≤ 0.05` 时做 55% 温和位置修正；`FCosmVesselSteeringState` 追加 `GimbalDeflectionRad`/`WheelMomentumNms`（旧档零值兼容）。验证：Flight 54/54（含 Landing 12/12、`InterplanetaryWindow`、`VectorEngineWheel`、`SeparationCollisionGrace`）、Editor 228/228、Baseline 29/29、Rendered 8/8、VisualizationWindows 1/1、Landing 回退 12/12、AutoTransfer smoke PASS；详见 [矢量喷口/动量轮与分离修正验证](../Verification/VECTOR_ENGINE_WHEEL_SEPARATION_2026-12-25.md)。

- **CF25R 建模资产接入与 CF25R Pathfinder（2026-12-25）**：合并 `art/cf25-real-1224`（`Art/CF25R` 源模型与构建工具）与 `design/part-identity-1224`（身份注册表/规范），接入 `/Game/CF25` 11 个 `SM_*` + 20 个 `M_MB_*` 材质与 `Content/StockCrafts/cf25_pathfinder.json` 整机。目录新增 PAF、级间适配器、尾段罩、栅格舵、ATL-1 着陆腿（`bLandingLeg`、22 m/s、`Visual.PivotOffsetM.Z=-0.6` 对齐 0.6 m 腿行程）与四喷口 RCS 块（模型铭牌 4×220 N、+Z/-Z/+Y/-Y 外倾 35°、`RcsJetDirections` 四向；游戏目录 2026-12-26 起 `RcsThrustN` 调为 3000 N/喷口以让 38 t 着陆级 RCS 平移可用，见 [飞行控制修复验证](../../Verification/FLIGHT_SAS_RCS_MAP_HUD_2026-12-26.md)）；`decoupler_m` 高度收矮为 0.45 m，VAB 预览保留 CF25R 多材质槽 0 导入材质。`CF25R Pathfinder` 为 24 件两级整机（23 件 CF25R 模型；4 ATL-1 腿 + 4 组四向 RCS；湿 134,292 kg、TWR 1.82、Δv 6,993 m/s），VAB 顶栏 `CF25R` 按钮 / `cosmfoundry.base:cf25_pathfinder` / `-CosmStockCraft=` 可直接取用。验证：Editor 231/231、Baseline 29/29、Flight 56/56（含新增 `CF25RPathfinder` 与 `CF25RAscentToOrbit`：自动上升入轨 Pe 145.1 km / e 0.0115 / 剩油 5,085 kg）、Rendered 8/8、Landing 回退 12/12、AutoTransfer smoke PASS；详见 [CF25R Pathfinder 验证](../../Verification/CF25R_PATHFINDER_2026-12-25.md)。

- **RCS 总开关与按住平移（2026-12-25）**：`FCosmVesselSteeringState` 末尾追加 `bRcsEnabled = true`（旧档缺字段默认开启），`HasPersistentSteering` 在关闭时也保存检查点；`AVessel::SetRcsEnabled(false)` 立即 `StopRcs()` 清空定时脉冲与按住输入，`BuildActuatorAuthority`/`GetRcsAuthority`/`RequestRcsPulse`/`SetRcsTranslationInput`/`IntegrateRcs` 同步门控。`SetRcsTranslationInput` 本地轴限幅 1、首次激活退出 rails/时间加速，`IntegrateRcs` 手动持续输入优先且不占脉冲计时；`TickChaosSurface` 调用同一 `IntegrateRcs` 并按喷口安装点 `AddForceAtWorldCm` 施力。飞行 HUD 在 SAS 右侧新增 `RCS` 面板（`RCS ON/OFF` 启动按钮、状态行、六个按住平移按钮），`R` 切换总开关，`H/N`（+X/−X）、`K/I`（+Z/−Z）、`J/L`（−Y/+Y）按住平移；着陆键改为 `G`，冲突调试键移至 `Ctrl` 组合。验证：Flight 58/58（含新增 `RcsControls`、`RcsChaosSurface`）、Editor 231/231、Baseline 29/29、Rendered 9/9（含新增 `Rendered.RcsHud`）、Landing 回退 12/12；详见 [RCS 操作方案验证](../Verification/RCS_CONTROLS_2026-12-25.md)。

## 2. 进行中

- 完整 Foundry-1 → Ceria → Foundry-1 端到端有限点火往返未复测。
- 自动转移闭环修正、多船连接和固定步长确定性仍可扩展。

## 3. 验证基线

| 项 | 结果 |
|---|---|
| 构建 | 通过 |
| 轨道自动化 | 7/7 PASS，含转移窗口、停泊逃逸及轨道轮廓 |
| 刚体纯核心（T1） | 新增 10 项 PASS；编辑器 223/223、Baseline+Flight 68/68、RenderedGame 3/3、ManualScale 1/1、smoke/Monitor PASS（[T1 验证](../Verification/T1_RIGID_BODY_CORE_TESTS_2026-12-24.md)） |
| 刚体玩法集成（T2） | 新增 6 项 PASS（真实 `AVessel` 固定步渲染/发射台共转/损伤时间窗/RCS 点冲量/旧档与坏档/交接+rebase+183 天滑行）；编辑器 223/223、Baseline+Flight 74/74、RenderedGame 3/3、ManualScale 1/1、三条回滚线 PASS（[T2 验证](../Verification/T2_RIGID_BODY_GAMEPLAY_2026-12-24.md)） |
| Warp policy 自动化 | 4/4 PASS（地面/大气/太空/再入保护） |
| 自动转移 smoke | PASS（Dustmoon，phase 1） |
| S28 地形接触 P0 | Landing 12/12（含 `HullContactMaterial` 材质代理测试）、Editor 226/226、Baseline 29/29、Flight 52/52、Rendered 8/8、VisualizationWindows 1/1、Monitor 3/3、ManualScale 1/1、smoke PASS；PadStability 5 个接触点 / 0.0018 cm 漂移；`LaunchPadCoRotation` `supportRows=1`；详见 [S28 P0 验证](../Verification/TERRAIN_CONTACT_P0_2026-12-24.md) |
| 默认飞行器四着陆腿 | 默认 `Vessel_0` 16 部件（4 个 Stage 0 着陆腿）；Landing 12/12（PadStability 120 样本 / 0.1376 cm 漂移，Vacuum 3.31 m / -0.99 m/s）、Editor 226/226、Baseline 29/29、Flight 52/52、Rendered 8/8、VisualizationWindows 1/1、Monitor 3/3、ManualScale 1/1、smoke PASS；`LaunchPadCoRotation` `supportRows=5`；详见 [四着陆腿回归](../Verification/DEFAULT_VESSEL_LEGS_2026-12-24.md) |
| 近地 Chaos 刚体复合碰撞 | Flight 52/52（Landing 12/12；`PadStability` 121 样本 / 0.0384 cm；`LaunchPadCoRotation` 0.0480/0.0208 cm、`supportRows=4`、`surfaceRel` 0.0223/0.0001 m/s）、Editor 226/226、Baseline 29/29、Rendered 8/8、VisualizationWindows 1/1、Monitor 3/3、ManualScale 1/1、smoke PASS；`cosm.Chaos.SurfacePhysics=0` Landing 12/12；实机 drop 3 次真实撞击后稳定、`CosmManualJump` 0；详见 [近地 Chaos 刚体验证](../Verification/CHAOS_SURFACE_RIGID_BODY_2026-12-25.md) |
| 矢量喷口/动量轮与分离修正 | Flight 54/54（含 Landing 12/12：`Atmosphere` 8.69 m / -0.36 m/s、`Vacuum` 1.94 m / -0.35 m/s、`PadStability` 121 样本 / 0.0122 cm、`SlopeSupport`；`InterplanetaryWindow` 逃逸 3367.8 / 捕获 418.8 m/s；`VectorEngineWheel`、`SeparationCollisionGrace`）、Editor 228/228、Baseline 29/29、Rendered 8/8、VisualizationWindows 1/1、`cosm.Chaos.SurfacePhysics=0` Landing 12/12、smoke PASS；详见 [矢量喷口/动量轮与分离修正验证](../Verification/VECTOR_ENGINE_WHEEL_SEPARATION_2026-12-25.md) |
| CF25R 整机（4 腿 + 四向 RCS） | Editor 231/231、Baseline 29/29、Flight 56/56（含 `CF25RPathfinder`：24 件、4 腿、16 喷口、分离后 4 腿/Forge/RCS 完整；`CF25RAscentToOrbit` 自动入轨 Pe 145.1 km / e 0.0115 / 剩油 5,085 kg）、Rendered 8/8、`cosm.Chaos.SurfacePhysics=0` Landing 12/12、AutoTransfer smoke PASS；`decoupler_m` 0.45 m 后基线湿质心 10.067472 m / 分离后 16.838802 m；详见 [CF25R Pathfinder 验证](../../Verification/CF25R_PATHFINDER_2026-12-25.md) |
| 手工再入/着陆 | 可用；未做完整回归 |

## 3.1 性能回归（2026-12-09）

- 轨道/Kepler/SOI/自动转移已接入 Perf 指标；1×/10×/100×/1000×/100000× 请求倍率通过，100000× 被 cap 到 1000×。
- SOI 120/240/480 m/s、10/50/200 次 rebase、真实 Dustmoon 自动转移均通过。
- 全量编辑器 62/62；玩法基线 17/17；场景详见 [性能测试计划](../../../Tests/PerformancePlan.md)。
- GitHub Actions `Performance Smoke` run `48301322485` PASS（含 PERF-003 warp sweep）。

## 4. 已知风险

1. **单 SOI 二体**：无 n-body/拉格朗日点；多体场景是近似。
2. **行星际转移覆盖**：Foundry-1 到 Ceria 的滑行、捕获与圆化已有游戏回归。Ceria 返回 Foundry-1 的连续往返仍待验证。
3. **热/结构是近似**：已实现防热盾烧蚀，未模拟分层材料。
4. **manual 积分确定性未声明**：不同帧率可能产生不同结果。
5. **旧调试命令仍可 teleport**：自动转移主路径已清理，但全项目未完全禁止。
6. **大 teleport 后的首次 rebase 仍可能有一帧不一致**：`SetNewWorldOrigin` 在焦点刚切换/传送的同一帧没有稳定移动新焦点；近地已用 10 km clearance 禁止 rebase，轨道 teleport 仍需继续收敛。
7. **近地接触的混合模型**：Chaos 路径已用“单动态体 + 焊接代理盒复合体”碰撞 PQS 碰撞网格与发射台；切向摩擦已改为实际朝向代理盒 sweep + 逐支撑点累计冲量库仑求解（`CosmSurfaceContact`，含支撑面约束与角向响应，见 [收尾整合验证](../../Verification/WRAPUP_CONTACT_STAGING_PLUME_2027-01-01.md)），此前的射线探针 + ≤0.8g 线性补偿已移除；PQS 碰撞 twin 仍是与视觉网格同分辨率的完整网格（`CollisionGridRes=0`），尚未接入逐部件凸包、逐点/逐生物群系地面材质与恢复系数；解析路径继续保留为 `cosm.Chaos.SurfacePhysics=0` 回退，见 [近地 Chaos 刚体验证](../Verification/CHAOS_SURFACE_RIGID_BODY_2026-12-25.md) 与 [S28 设计](../../Design/S28_TERRAIN_CONTACT_MATERIALS.md) 的 P1/P2 路线。

## 5. 下一里程碑

**M5：端到端有限点火转移**

1. Foundry-1 → Ceria 的出发、日心滑行、捕获和圆化已通过 `Flight.InterplanetaryWindow`。
2. Ceria → Foundry-1：同样的反向流程。
3. 断言全程无 `SetUniverseTime`、无直接最终状态写入。
4. 记录 Δv/时间/到达误差。

验收：

```text
- 两次转移均到达目标 SOI
- 捕获后能圆轨
- 日志包含每阶段节点/Δv
- 无 teleport 关键字
```

## 6. 相关文档

- [需求](REQUIREMENTS.md)
- [技术设计](DESIGN.md)
- [开发任务](TASKS.md)
- [测试用例](TESTS.md)
- [模块索引](../README.md)
- [自动转移与地图修复](../../AutoTransferAndMapFixes.md)
