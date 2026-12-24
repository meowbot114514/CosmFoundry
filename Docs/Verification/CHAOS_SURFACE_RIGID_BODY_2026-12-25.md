# 近地 Chaos 刚体复合碰撞与发射台吸附验证（2026-12-25）

> 触发：PQS 显示层与物理层仍有明显差异，船腹支撑效果不佳；落地要求由解析支撑点近似改为**完整刚体系统**（含地面与发射台），并增加固定火箭的吸附起飞架。
> 结论：**通过**。Build 成功；Flight 52/52（含 Landing 12/12、`LaunchPadCoRotation`）、Editor 226/226、Baseline 29/29、Rendered 8/8、VisualizationWindows 1/1、Monitor 3/3、ManualScale 1/1、AutoTransfer smoke PASS；`cosm.Chaos.SurfacePhysics=0` 回退旧求解器 Landing 12/12；实机 `-Scenario drop` 默认 16 部件船坠毁后断裂为 2 个幸存部件，仅 3 次真实接触撞击（首撞 + 幸存体 2 次落地）后稳定，`CosmManualJump` 0 条；`-Scenario normal` 启动并组装默认 16 部件船，窗口保留运行。

## 1. 实现

### 1.1 近地刚体复合体

- 新增 `ACosmChaosVesselBody`（`Plugins/CosmVessel`）：`UBoxComponent` 根为单个动态模拟体，`BuildCompound` 为当前级每个活动部件创建一个碰撞盒 `Shape` 并 `WeldTo(Core)`，由 Chaos 求解器承载整箭（含姿态、旋转惯量、多点接触与摩擦）。
- 着陆腿碰撞盒沿腿轴向下扩展 `CosmRecovery::LegStrokeM`（0.6 m），碰撞底面 `zMin=-1382 cm` 与 `GetGroundContactReachM()` 一致，脚先于发动机/船腹接地；默认飞行器四腿落地时不再掉腿。
- 每个部件 `Shape` 与根绑定 `OnComponentHit`（焊接后事件 owner 是子 Shape），记录接地点、法线、冲量、步前速度和部件索引，供首次接触、损坏、断裂与日志使用。
- `AVessel` 新增 `ShouldUseChaosSurface / EnterChaosSurface / TickChaosSurface / SyncManualStateFromChaos / ExitChaosSurface`：
  - 仅在玩家操控、地表接触有效且对应 PQS 碰撞块已就绪、非 rails/停靠/休眠/发射台吸附、距地 `GapM < 60 m` 时进入；离开地表（`>90 m`）、进入 rails、休眠、结构修改或部件重建时退出回解析路径。
  - `TickChaosSurface` 将重力、主推力/燃料消耗/湿质量更新、气动阻力/升力、降落伞部署、再入热流与热烧蚀、姿态控制力矩逐帧施加到 Chaos 刚体；质量/质心变化通过 `UpdateMassProperties` 同步到刚体。
  - 结构冲击使用步前速度/角速度计算接地点相对旋转地表的速度；超过 `CrashToleranceMps` 时走既有 `ApplyContactDamage → ResolveStructuralFailure` 链条并在断裂后退出重入。

### 1.2 接触与摩擦

- 刚体 `ContactMaterial` 设为**零摩擦、零恢复系数**（Friction/StaticFriction/Restitution = 0，CombineMode = Min）：PQS 碰撞 twin 与旋转地表/运动学地面之间存在传输速度差，若让 Chaos 直接做切向摩擦会把船拖离共转。
- `TickChaosSurface` 逐部件沿当地径向向下做物理探针，得到实际接触点（`LastContactPointCount`、`Gear`/`Contact` 力台账行）；在支撑点上按**经典库仑上限 0.8g** 对相对真实共转地表速度的切向滑移施加 `AddForceAtWorldCm` 补偿力矩与减速。`PadStability` 121 样本最大漂移 0.0384 cm、单次连续接触、多点支撑成立。
- 撞击去抖：Chaos 的 `OnComponentHit` 在残骸滑行/翻滚时很稀疏，不能以 0.25 s 无 hit 就判定脱离接触；改为维护 `ChaosLastSupportTimeSec`（命中或物理探针存在即刷新），只有连续 0.25 s 无任何支撑证据才清除 `bTouchingTerrain` 与接触速度，避免幸存体在坡面滑行时反复重武装坠毁事件。

### 1.3 PQS 碰撞 twin 与运动学同步

- `UCosmTerrainLODComponent::BuildCollisionChunk` 生成独立碰撞三角网 twin：
  - 关闭异步烹饪（`bUseAsyncCooking=false`），`SetNotifyRigidBodyCollision(true)` 以产生 Chaos 接触通知；启用 `BodyInstance.SetUpdateKinematicFromSimulation(true)`，使其按运动学目标移动并向接触提供真实地表速度。
  - 反转三角形索引后再交给 `ProceduralMeshComponent`（PMC 的 `GetPhysicsTriMeshData` 内部 `bFlipNormals=true`，与 PQS 网格原有 winding 相反，不反转会导致 trimesh 法线/接触无效）。
  - 与星球根解耦（不再 `AttachToComponent`）：由 `UCosmTerrainLODComponent::SyncCollisionTransforms()` 在 `ACosmPlanetActor::SetUniversePosMeters / SetUniverseRotation` 后按 `PlanetTM` 更新世界位姿；正常旋转走运动学目标，单帧位移超过 100 m（rebase、脚本重锚）时改用 `TeleportPhysics` 同步移动位姿与目标，避免把 80 km 位移当作 1 帧运动学速度（~5000 km/s）扫飞贴地船体。
  - 新块首次目标设为 `WorldCenter - SurfaceVel*dt → WorldCenter`（先 `TeleportPhysics` 再 `None` 种子），使新块第一步就带正确的星球自转表面速度。
- `HasReadyCollisionNear`：把焦点投影到候选块中心切平面并检其 `Bounds`（外扩 250 cm），要求焦点确实位于已构建碰撞 twin 的块内，修复切向过滤误选邻块；`CosmPlanetSceneSubsystem` 注入 `CollisionReady`（先把 `RelPosM` 反旋到星球体固连轴）。
- 发射台 `LaunchPad` 由视觉网格升级为真实 `BlockAll` 碰撞体；`ACosmVabHangar::Tick` 每帧把发射台当前世界位姿用 `TeleportPhysics` 推入 Chaos，避免 `ApplyWorldOffset` 对运动学组件只改目标不挪位姿导致的“原地面板目标”与船体相撞；`HoldDownClamp` 位置/尺寸贴近箭体。

### 1.4 发射台吸附与起飞

- `AVessel::IntegrateManualFlight` 在 `bHasLaunchPadSupport` 下引入吸附门：只有指令推力 `MaxThrustN * Throttle > 湿质量 * 当地重力 * 1.02` 时才置 `bLaunchClampReleased=true` 并唤醒休眠；否则保持解析固定锚点休眠（不进入 Chaos，避免星球自转把休眠船甩离）。
- 扣动油门但未超过重量时仅消耗推力指令，不解除吸附；`SetLaunchPadContact` 重置释放标志；`ReleaseLaunchClamp`/`IsLaunchClamped` 供测试与系统调用。

### 1.5 平移/重锚与状态覆盖

- 世界映射变化处理：`TickChaosSurface` 用
  `Correction = -[(O_now - Info_now) - (O_prev - Info_prev)]*100 - EngineShift`，
  其中 `O = Origin->GetUniverseOriginM()`，`Info = 当前行星体信息`，`EngineShift = -(World->OriginLocation_now - prev)`。这样：
  - 帧拖（frame drag）同时移动原点与行星，修正量为 0；
  - 脚本重锚（`InitializeOriginAt`）改变映射而不移动物理体时，把刚体按新映射平移（并保留速度）；
  - 引擎自动 rebase（`SetNewWorldOrigin`）已经平移过刚体，减去 `EngineShift` 后不重复平移。
- 外部直接改写手动状态（测试摆位、VAB、存档恢复、脚本传送、轨道切换）在写入前先 `ClearGroundContact()` 退出 Chaos，避免 `ExitChaosSurface` 的同步把旧刚体位姿/速度覆盖回新状态；已修正 `SetBodyRelativeState`、`SetCircularOrbit`、`ForceRailsStateAround` 的顺序。
- `BuildModularAssembly` 置 `bChaosAssemblyDirty`，下次 Tick 立刻退出混沌并重建；保存 schema 与 `AVessel` 既有 public API 签名保持兼容，仅新增接口。

### 1.6 测试调整

- `Flight.Landing.FourLegSupport`：改为验证刚体腿足在接触下探平面附近承载（压缩 ≈ 0，容许 < 0.08 m），四脚独立受力。
- `Flight.Landing.PadStability`：默认四腿船在旋转甲板上等一帧运动学目标提前量（`FrameLeadCm = 自转 × 接触半径 / 60`）内仍算在甲板上方；保留 < 1 cm 漂移、单次接触与多点断言。
- `Flight.Landing.SlopeSupport`：刚体四腿舱可在一步内压到坡面两侧；取消“初始仅上坡脚受力”强断言，要求 2 s 内结算状态同时出现上坡与下坡 `Gear` 力台账。
- `Flight.Landing.CoastForecast`、`RepeatImpact`、`HardContact` 等既有去抖/冲击断言保持不变并全部通过。
- `CosmFoundry.Planetary.ChunkPlacementWhilePlanetMoves`（Editor）：碰撞 twin 已与星球根解耦，改为比较视觉网格中心的世界坐标与碰撞 twin 的世界坐标一致（不再比较相对位置），并保留共转四元数与接缝误差断言。

## 2. 自动化与实机结果

| 套件 | 命令 | 结果 | 日志 |
|---|---|---|---|
| 构建 | `Scripts\Build\Build.cmd` | **BUILD SUCCEEDED** | `Saved\Logs\Build-CosmFoundryEditor-Development-20261225-064840.log` |
| Flight 全量（含 Landing 12 项、LaunchPadCoRotation、VAB 两项） | `Scripts\Test\RunTests.cmd -Game -TestFilter CosmFoundry.Flight` | **52/52 PASS** | `Saved\Logs\GameplayTests-20261225-065706.log` |
| Landing 回退旧求解器 | `Scripts\Test\RunTests.cmd -Game -TestFilter CosmFoundry.Flight.Landing -Cvar "cosm.Chaos.SurfacePhysics=0"` | **12/12 PASS** | `Saved\Logs\GameplayTests-20261225-071247.log` |
| Editor 全量 | `Scripts\Test\RunTests.cmd` | **226/226 PASS** | `Saved\Logs\Tests-20261225-070508.log` |
| Baseline 全量 | `Scripts\Test\RunTests.cmd -Game -TestFilter CosmFoundry.Baseline` | **29/29 PASS** | `Saved\Logs\GameplayTests-20261225-070550.log` |
| Rendered 全量 | `Scripts\Test\RunTests.cmd -RenderedGame -TestFilter CosmFoundry.Rendered` | **8/8 PASS** | `Saved\Logs\RenderedGameplayTests-20261225-070717.log` |
| VisualizationWindows | `Scripts\Test\RunTests.cmd -RenderedGame -TestFilter CosmFoundry.Flight.VisualizationWindows` | **1/1 PASS** | `Saved\Logs\RenderedGameplayTests-20261225-070851.log` |
| Monitor | `Scripts\Test\RunTests.cmd -Game -TestFilter CosmFoundry.Monitor` | **3/3 PASS** | `Saved\Logs\GameplayTests-20261225-070927.log` |
| ManualScale | `Scripts\Test\RunTests.cmd -Game -TestFilter CosmFoundry.Performance.ManualScale` | **1/1 PASS** | `Saved\Logs\GameplayTests-20261225-070958.log` |
| AutoTransfer smoke | `Scripts\Test\RunAutoTransferSmoke.cmd` | **PASS**（`CosmSmoke: AutoTransfer PASS target=Dustmoon phase=1`） | `Saved\Logs\AutoTransferSmoke-20261225-071027.log` |

关键观测：

- `PadStability`：`Pad stability: 121 samples, 0.0384 cm maximum drift, 1 contacts`；默认船 4 脚尖、多点接触与可恢复判定通过。
- `FourLegSupport`：`Gear compression -0.0000 m, root above ground 2.2000 m`，四脚独立有载。
- `LaunchPadCoRotation`：`rotation=1 frames=153 drift=0.0480 cm maxStep=0.0005 cm rebase=1->2 contacts=1 supportRows=4 surfaceRel=0.02232 m/s resting=1`；`rotation=0 frames=153 drift=0.0208 cm maxStep=0.0005 cm rebase=4->5 contacts=1 supportRows=4 surfaceRel=0.00010 m/s resting=1`；每次只发生一帧重锚，无结构损伤。
- `Flight` 中 Landing 12 项（Atmosphere、CoastForecast、FourLegSupport、FromParkingOrbit、GuidedTouchdownTakeoff、HardContact、HullContactMaterial、PadStability、RepeatImpact、SlopeSupport、TouchdownTakeoff、Vacuum）全通过。
- `VabFarEntryAndLaunch`、`VabSitePinAndLaunch` 在 Flight 全量中通过；发射台吸附/释放无回归。
- `ChunkPlacementWhilePlanetMoves` 在 Editor 全量中通过（226/226）。

### 2.1 实机场景

| 场景 | 命令 | 结果 | 日志 |
|---|---|---|---|
| 坠毁 + origin/落点日志 | `Scripts\Test\RunGame.ps1 -Scenario drop -Width 1600 -Height 900` | 默认 16 部件船在 Foundry-1 20 km 投放：首撞 `CosmTouchdown: Vessel_0 CRASH: vertical -238.1 m/s, horizontal 23.5 m/s` 并断裂为 2 部件（`1020 kg`）；幸存体随后 2 次真实落地（`-120.9 m/s`、`-19.6 m/s`），之后保持接触稳定；全场景 `CosmTouchdown CRASH` 3 条、`CosmImpact: before fracture` 3 条（非逐帧刷屏）、`CosmManualJump` 0 条；`CosmChaos` 进入 4 次 | `Saved\Logs\Launch-drop-20261225-065422.log` |
| 正常启动 | `Scripts\Test\RunGame.ps1 -Scenario normal -Width 1600 -Height 900` | `CosmSystem: space world ready`；`CosmVessel: assembled 'Vessel_0' stage=0 parts=16 meshes=16`；窗口保留运行（PID 59180） | `Saved\Logs\Launch-normal-20261225-071637.log` |

## 3. 边界与风险

1. **Chaos 仅接管近地手动段**：轨上/停靠/休眠/发射台吸附/碰撞块未就绪时仍走解析路径；`cosm.Chaos.SurfacePhysics=0` 完整回退旧求解器（已回归 Landing 12/12）。
2. **接触几何仍是代理盒**：Chaos 复合体按当前级活动部件的碰撞代理盒建形（着陆腿沿轴向下扩展 0.6 m），未改用每部件精确凸包；PQS 碰撞 twin 默认用与视觉一致的网格分辨率（`CollisionGridRes=0`），后续可在保真度与物理开销间调粗细。
3. **运动学碰撞体对世界原点平移敏感**：引擎 `ApplyWorldOffset` 对运动学/可移动组件只改目标不改位姿，因此发射台每帧显式 `TeleportPhysics`，地形 twin 以 100 m 位移阈值判定不连续并同步位姿与目标；以后若新增其它可移动碰撞体也需同样处理。
4. **地表摩擦是半解析补偿**：Chaos 接触面零摩擦，切向由物理探针得到的支撑点施加 ≤0.8g 库仑补偿；斜坡/高速滑行/强力矩下与真实逐点材料摩擦仍有差异，逐点材质与凸包窄相碰撞属于后续 S28 P1/P2 工作。
5. **残骸二次弹跳**：坠毁断裂后的 2 部件幸存体会因真实弹跳产生额外接触撞击事件（本例共 3 次 CRASH，包含首撞），但不再出现 0.25 s 重新武装式的连续刷屏；HUD/key 去抖与 0.5 s 撞伤冷却仍生效。
6. **无存档格式变更**：保持既有存档 schema 与 `AVessel` 原 public API 签名，仅新增公开查询/控制方法（`IsChaosSurfaceActive`、`GetChaosSurfaceShapeCount`、`ExitChaosSurface`、`ReleaseLaunchClamp`、`IsLaunchClamped` 等）与 `CollisionReady` 采样回调。
