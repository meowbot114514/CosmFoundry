# 飞行稳定性、刚体残骸与远端进机库修复验证（2026-12-24）

> 范围：修复用户反馈的 5 个运行问题：光照/阴影周期性闪烁；部件分离后无刚体、飞行器可穿透；飞行器触地被吸附/挂在原地（含从远端进机库后发射在地下）；F2 打开可视化窗口后光照与材质渲染异常；飞远后按 B 回机库时 PQS 显示层大幅浮动。
> 结论：**通过**。Editor **226/226**、Baseline **29/29**、Flight **51/51**、`CosmFoundry.Rendered` **8/8**、RenderedGame `VisualizationWindows` **1/1**、Monitor **3/3**、ManualScale **1/1**、AutoTransfer smoke **PASS**；当前构建实机复测 F2（无 `Set new viewmode`）、远端（125 km 轨道）B 进机库（`sampleR=focusR=2004922.4` 稳定、1107 块地形）、LAUNCH 落地（`alt=4.92 km ground=4926 agl=-2.5 m`）与 W 起飞（`agl=4.6 m landed=0 thr=1.00`）。
> 边界：不改 `FCosmPartPhysicsSpec`、`UVesselDefinition` 物理字段、存档主 schema、默认飞行/分级/碰撞分级逻辑；`AVessel` 只新增 public API，不改既有签名；新增 `ACosmPlanetActor::SetVisualRotationFrozen`、`UCosmOriginSubsystem::RebaseWorldToUniverseOrigin` 与 `UCosmRigidBodyCollisionSubsystem`。

## 1. 根因与修复

### 1.1 光照/阴影周期性闪烁

**根因**：`ACosmPlayerController::UpdateAtmosphereForAltitude` 按 ~1 Hz / 800 m 节流，但每次触发都无条件重写 `SkyAtmosphere` 全部散射参数、`SkyLight` 强度与 `PostProcessVolume` 的曝光/泛光/饱和度；轨道段 `H` 已钳制为 1 仍每秒触发，重设大气组件导致实时天空捕获重启和 3 帧环境光闪烁。`ACosmosLightingRig` 也在每次 `Apply`/`SetSkyIntensity` 重写相同强度值。

**修复**：
- `CosmPlayerController.cpp`：只在星球切换、是否有大气变化、或 `|H - LastH| >= 0.02` 时重写大气；PostProcess 仅在目标 bias/bloom/saturation 与现值差超过阈值时写入；`CosmPlayerController.h` 增加 `LastAtmosphereH`、`bLastAtmosphereAir`。
- `CosmosLightingRig.h/.cpp`：`SetSkyIntensity` 与 `Apply` 比较当前 `Intensity`，相同则跳过；`SetSkyIntensity` 增加实际写入计数 `SkyIntensitySetCount` / `GetSkyIntensitySetCount()`。

**回归**：`CosmFoundry.Flight.LightingNoPeriodicReset`（`CosmAtmosphereStabilityTest.cpp`）：300 km 轨道上写入 `SkyAtmosphere->MultiScatteringFactor = 0.421` 哨兵并记录 `GetSkyIntensitySetCount()`，3.2 秒后断言 `skySetDelta=0`、哨兵仍为 `0.421`、曝光 bias 仍为 `-0.950`。

### 1.2 部件分离后无刚体、飞行器可穿过

**根因**：`ACosmDebris` 只沿轨道积分位置，是运动学视觉件；没有姿态、惯量、冲量响应，也没有与飞船或彼此碰撞的窄相/解算。

**修复**：
- `Plugins/CosmVessel/Source/CosmVessel/Public/CosmRigidBodyCollision.h` / `Private/CosmRigidBodyCollision.cpp`：新增 `FCosmCollisionCapsule`、`FCosmCollisionContact`、`CosmLSSegmentSegmentClosest`、`CosmCollideCapsules`（双精度胶囊–胶囊最近点、穿透深度、法线）。
- `Public/CosmDebris.h` / `Private/CosmDebris.cpp`：`ACosmDebris` 增加 `UniAttitude`、角速度积分（世界系 `dq/dt = 0.5·ω·q`）、按可视包围盒初始化胶囊半径/半长、转动惯量、`ApplyCollisionImpulse`、`TranslateUniverse`、`CollisionCount`、`GetAgeSec`、`IsDebrisActive`、`EndPlay` 停用。
- `AVessel` 新增 public：`BuildCollisionCapsuleLocal`、`ApplyCollisionImpulseAtRelativePointWorld`、`TranslateManualRelative`、`WakeForRigidBodyCollision`（不改既有签名）。
- `Public/CosmRigidBodyCollisionSubsystem.h` / `Private/CosmRigidBodyCollisionSubsystem.cpp`：新增 `UCosmRigidBodyCollisionSubsystem`（`UWorldSubsystem`，`OnWorldPostActorTick`）统一解算同 SOI、非 docked、非 rails、非隐藏的船–船、船–残骸、残骸–残骸：法向恢复（硬碰 0.12 恢复系数）、库仑摩擦（0.55）、位置分离（0.004 m slop、0.85 修正）并唤醒 landed-sleep 船体；残骸出生 0.25 s 内跳过碰撞；导出 `GetTotalImpulseCount/GetLastContactCount/GetLastImpulseNs` 供测试。
- 残骸推进仍走 `ACosmDebris::Tick` 原宇宙坐标双精度路径；`FBodyView` 把船体双精度体相对状态与残骸宇宙状态统一到 SOI 体相对系。

**回归**：
- `CosmFoundry.Vessel.DebrisCollisionCapsule`（`CosmRigidBodyCollisionTest.cpp`，Editor）：同轴重叠、平行分离、垂直交叉、退化点胶囊。
- `CosmFoundry.Flight.DetachedPartRigidBody`（`CosmDebrisCollisionGameplayTest.cpp`，Game）：真实 `AVessel` + 生成的 `ACosmDebris` 以 6 m/s 撞向船体，断言碰撞子系统至少施加 1 次冲量（记录 `lastJ=401.35 N·s`）、debris `CollisionCount=1`、接触被解算、法向沿接近方向速度反号（`alongApproach=88.24 m/s`）、动量作用后速度有限。

### 1.3 飞行器触地后像被吸附/挂在原地；1.5 飞远进机库 PQS 浮动

**根因（用实际会话日志 `Launch-demo-20261224-121311.log` 交叉定位）**：
- 在 1074 km 轨道（自动转移中）按 B 进机库时，`EnterVab` 的 `ComputeSiteTransform` 失败后回退到飞船自身位置/姿态（`CosmVab: rot=P=-17.08 Y=-45.26 R=-108.23 up=(-0.74,-0.60,-0.30)`，明显不是赤道基地站址），机库与原点落在错误位置；随后 PQS 地形块在错误站点重建，`CosmVis Foundry-1 sampleR` 从 `2001458.3` 在 20 秒内漂到 `2002011.9`（`focusR` 固定 `2001458.3`），即显示层大幅浮动。
- 用户在该机库点 LAUNCH 后（04:44:02）新船在 `alt=1.46 km` 生成，而当地地形 `ground=6711 m`，即 `agl=-5251 m` **生成在地表以下 5 km**；之后按住 W 只能从地下缓慢爬升（`alt 1.46→5.70 km` 用了 30 秒），视觉上就是“被吸附/挂在原地”。这正是问题 3 与问题 5 的同源后果。

**修复**：
- `ACosmPlanetActor::SetVisualRotationFrozen(bool, const FQuat&)` 及 `bVisualRotationFrozen/FrozenVisualRotation`：VAB 内冻结星球视觉自转（保持真实轨道位置），使基地/PQS 在机库下静止；`CosmPlanetSceneSubsystem.cpp::SyncPlanetPositions` 冻结时使用冻结四元数。
- `UCosmOriginSubsystem::RebaseWorldToUniverseOrigin`（新增）与 `ApplyRebase` 返回 bool：通过引擎 `SetNewWorldOrigin` 把世界原点整体移到 VAB 站址，所有 Actor/PQS/灯光一起平移；rebase 后显式刷新 `USkyLightComponent`/`USkyAtmosphereComponent` 渲染代理（引擎只平移 `ULightComponent` 代理）。
- `UCosmVabSubsystem` 新增 `VabPinBody/VabSiteBodyFixedM/VabSiteBodyFixedRot/bVabBodyFramePinned`、`ClearVabBodyFramePin`、`ResolveVabPadAtEpoch`：进入机库记录站点 body-fixed 位置/朝向并冻结视觉自转；`EnterVab` 先 rebase 再生成机库；`FinishLaunch` 用当前真实 epoch 的 `BodyNow` 解析 body-fixed 发射台位置与朝向（不再使用冻结画面里的旧位置）；`ExitVab` 清除 pin、`SyncNow(false)` 恢复星球真实姿态并保留基线“发射后同帧体相对速度为零”的契约（不把自转速度提前灌入刚生成飞船），保留机库按真实时刻重定位并 `SetBodyAnchor`。
- **落点与起飞回归**：
  - `CosmFoundry.Flight.VabSitePinAndLaunch`：机库停留 30 分钟模拟时间后星球位置移动 0 cm、机库移动 0 cm、站点高度 1374→1374 m、发射点误差 0 m、落地间隙 0 m。
  - `CosmFoundry.Flight.VabFarEntryAndLaunch`：从 1000 km 远侧圆轨道（`ForceRailsState`）进机库，机库竖直对上站点（`upDot=1.00000`）、位于世界原点（0.6 cm）、`siteHeight=1374.0 m`；模拟 840 秒建造后 `planetMoveCm=0.00`、`siteHeight=1374.0`、方向点积 1.0；LAUNCH 后 `padErrorM=0.00`、`gap=0.00 m`、`ground=1375.0 m`、`HasGroundContact()=true`。
  - `CosmFoundry.Flight.Landing.TouchdownTakeoff`：非发射台地形软触地（接触 1 次、径向 -0.76 m/s）→ 静止可回收（`recover=1`、`sleep=0`）→ 按住 W 后 1.77 秒上升 25.71 m、油门 1.00、无损伤。
  - `CosmFoundry.Flight.Landing.GuidedTouchdownTakeoff`：L 动力下降（`miss=6.54 m`、垂直 -0.36 m/s、水平 0.07 m/s）→ `Landed` 阶段自动收油 → W 后 1.48 秒上升 20.23 m。
  - 实机（当前构建，`-Scenario normal`）：轨道按 B 进机库后 `sampleR=2004922.4 focusR=2004922.4` 恒定、地形块 1107/1107；点 LAUNCH 后 `alt=4.92 km agl=-2.5 m ground=4926`、`landed=1`、`settled=1`；按住 W 后 `CosmPqs alt=4.93 km agl=4.6 m ground=4926 thr=1.00 landed=0`、`CosmSurfaceDiag height=5.1 surfV=10.6`。

### 1.4 F2 打开 vis 后光照和材质渲染异常

**根因**：引擎 `Engine/Config/BaseInput.ini` 的 `[/Script/Engine.PlayerInput]` 默认带 `DebugExecBindings`：`F2 → viewmode unlit`（另有 F3→lit、F4→lit_detaillighting、F9→shot showui）。`-game` 下 `UPlayerInput` 同样执行这些调试绑定；按 F2 打开可视化 Hub 的同时把 `UGameViewportClient::ViewModeIndex` 切到 `VMI_Unlit`，整场景变成无光照/无阴影/无后处理的纯底色（实测日志 `Set new viewmode: Unlit`，FPS 从 ~290 跳 ~650，地面颜色与材质完全改变）。

**修复**：`ACosmPlayerController::InitInputSystem()` 覆盖，在 `Super::InitInputSystem()` 之后遍历 `PlayerInput->DebugExecBindings`，移除保留给玩法的 F2/F3/F4/F9 且命令含 `viewmode` 或 `shot` 的条目（`F2=vis hub`、`F3=transfer planner`、`F4=monitor`、`F9=jettison fairing`）；保留 F1/F5/F11 等开发快捷键。日志：`CosmInput: removed engine debug binding F2 -> viewmode unlit (key reserved for gameplay)` 等 4 行。

**回归**：`CosmFoundry.Flight.VisualizationWindows` 增加 F2 注入步骤：断言 `PlayerInput->DebugExecBindings` 中已无 F2；模拟 `F2 IE_Pressed/IE_Released` 后断言可视化 Hub 打开、`GEngine->GameViewport->ViewModeIndex` 保持不变（`ViewBefore`）；`-RenderedGame` 通过（日志 `RenderedGameplayTests-20261224-143411.log`、最终 `-153831.log`）。实机按 F2 后日志 `Set new viewmode` 计数为 0，截图确认 Hub 出现且飞船/大气仍为正常光照（未变 unlit）。

## 2. 全量回归记录

| 套件 | 命令 | 结果 | 日志 |
|---|---|---|---|
| Editor 全量 | `Scripts\Test\RunTests.cmd` | **226/226 PASS** | `Saved\Logs\Tests-20261224-153752.log` |
| 玩法基线 | `Scripts\Test\RunTests.cmd -Game -TestFilter CosmFoundry.Baseline` | **29/29 PASS** | `Saved\Logs\GameplayTests-20261224-152709.log` |
| 玩法飞行 | `Scripts\Test\RunTests.cmd -Game -TestFilter CosmFoundry.Flight` | **51/51 PASS** | `Saved\Logs\GameplayTests-20261224-152848.log` |
| 渲染场景 | `Scripts\Test\RunTests.cmd -RenderedGame -TestFilter CosmFoundry.Rendered` | **8/8 PASS**（含 VabEditor、RigidBodyLab、Surface*、RotatingTerrain） | `Saved\Logs\RenderedGameplayTests-20261224-152303.log` |
| 渲染可视化 | `Scripts\Test\RunTests.cmd -RenderedGame -TestFilter CosmFoundry.Flight.VisualizationWindows` | **1/1 PASS** | `Saved\Logs\RenderedGameplayTests-20261224-153831.log` |
| 监测面板 | `Scripts\Test\RunTests.cmd -Game -TestFilter CosmFoundry.Monitor` | **3/3 PASS** | `Saved\Logs\GameplayTests-20261224-152453.log` |
| 手动比例 | `Scripts\Test\RunTests.cmd -Game -TestFilter CosmFoundry.Performance.ManualScale` | **1/1 PASS** | `Saved\Logs\GameplayTests-20261224-152527.log` |
| 自动转移 smoke | `Scripts\Test\RunAutoTransferSmoke.cmd` | **PASS**（`CosmSmoke: AutoTransfer PASS`） | `Saved\Logs\AutoTransferSmoke-20261224-152605.log` |
| 新专项 | `-TestFilter CosmFoundry.Vessel.DebrisCollisionCapsule` / `CosmFoundry.Flight.DetachedPartRigidBody` / `...VabFarEntryAndLaunch` / `...TouchdownTakeoff` / `...GuidedTouchdownTakeoff` / `...LightingNoPeriodicReset` | 全部 **PASS** | `Tests-20261224-140344.log`、`GameplayTests-20261224-141107.log`、`-150137.log`、`-143856.log`、`-144714.log`、`-150454.log` |

## 3. 复现与兼容性说明

- `Baseline.CareerFirstFlight` 曾因 `ExitVab` 立即 `SyncNow()` 把自转速度灌入刚生成的船体而在同帧 `StartAscent → CanRecover` 判为滑动；改为 `SyncNow(false)`（只恢复星球姿态/位置，不提前推自转速度），保持既有基线“Pad has zero body-relative speed”断言与 `CareerFirstFlight` 通过。
- `ACosmDebris` 仍是分离后宇宙双精度自由刚体；未接入地形碰撞（残骸可穿过地面），也不替代 `CosmStructure` 联合载荷求解；这是本轮范围边界。
- 残骸碰撞对所有可见手动 `AVessel` 生效；轨道（rails）、隐藏、docked 船体不参与，避免干扰背景群与 VAB 内部预览。
- 临时诊断日志 `CosmSkyDiag`/`CosmLightDiag`/`CosmExposureDiag` 已全部移除；`CosmosLightingSubsystem.cpp` 与 `CosmSpaceSky.cpp` 仅保留原有代码与修复所需 include。
