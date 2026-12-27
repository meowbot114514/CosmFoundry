# 05 · Physics & Simulation — 技术设计

> 状态：Beta  
> 关键代码：  
> `Plugins/CosmOrbital/Source/CosmOrbital/Public/CosmKepler.h`  
> `Plugins/CosmOrbital/Source/CosmOrbital/Private/CosmKepler.cpp`  
> `Plugins/CosmOrbital/Source/CosmOrbital/Public/CosmLambert.h`  
> `Plugins/CosmOrbital/Source/CosmOrbital/Private/CosmOrbitSubsystem.cpp`  
> `Plugins/CosmVessel/Source/CosmVessel/Private/CosmVesselActor.cpp`  
> `Source/CosmFoundry/Public/CosmManeuverNode.h`

## 1. 天体与 SOI

```text
FCosmBodyRecord
  ├── Handle / Parent
  ├── Elements (FOrbitalElements)
  ├── GM / SOIRadiusM / SurfaceRadiusM / VisualRadiusM
  ├── PlanetDef / Actor
  └── CachedUniM / CachedUniVelMps
```

- 每个天体围绕父体做二体解析传播：

```text
SolveState(Elements, ParentGM, UniverseTime) -> PosM, VelMps
Absolute = ParentAbsolute + Relative
```

- `FindSOIBody(UniPosM)`：从根开始找最深包含点的 SOI。
- `CalcGravityMps2`：只取当前 SOI 天体的 `-GM * r / |r|^3`。
- 每 tick 先解析天体位置，把焦点 SOI 天体位置提交给 `UCosmOriginSubsystem`。完成 frame drag 和 rebase 后，再用最终映射更新注册的行星 Actor。

## 2. Kepler

`CosmKepler::StateToElements`：

- 由位置/速度求角动量、偏心率矢量、半长轴、倾角、升交点、近点角、真近点角。
- 支持椭圆 `e < 1`、双曲 `e > 1`。

`SolveState`：

- 椭圆：平近点角 → 偏近点角（Newton）→ 真近点角 → 位置/速度。
- 双曲：双曲平近点角 → 双曲偏近点角 → 位置/速度。
- 失败返回 false；调用方回退 manual/拒绝。

## 3. 飞船双模式

```text
rails:
  Position/Velocity = f(RailsElements, ParentGM, UniverseTime)
  collision off, warp up to 10000x

manual:
  ManualRelPosM / ManualRelVelMps (body-relative, double)
  gravity + thrust + drag + lift + contact
  fixed substeps; warp locked 1x
```

切换：

- 高于大气顶 + `EnterRailsMarginM=10 km` → 进入 rails。
- 低于大气顶 + `LeaveRailsMarginM=5 km` → 离开 rails。
- 滞回带避免阈值抖动。

## 4. SOI 重根

进入新 SOI：

```text
RelPos = AbsPos - NewBodyPos
RelVel = AbsVel - NewBodyVel
StateToElements(RelPos, RelVel, NewBodyGM)
```

如果新 SOI 下是双曲且无法稳定 rails，切 manual 体相对积分。

关键：旧父体的速度/位置不能混入新 SOI 的相对状态；`UCosmOriginSubsystem::SetFrameBody` 也必须在 handle 变化时重置 frame drag。

## 5. 机动节点与有限点火

`FCosmManeuverNode`：

```text
TimeSec
DeltaVProgradeMps / DeltaVNormalMps / DeltaVRadialMps
```

- 规划：基于当前轨道/前一个节点结果，计算预测轨道。
- 执行：按推力、质量流率、Isp 计算点火时长；在节点时间窗口内持续施加推力。
- 节点链：多阶段（出发/中段/捕获/圆轨），每阶段完成后恢复后续节点。

自动转移：

1. LCA 路线拆分（Local/Sibling/ParentReturn）。
2. Lambert/相位窗求出发/到达速度。
3. 生成出发节点、捕获节点、圆轨节点。
4. 有限点火执行；不调用 `SetUniverseTime`，不直接写最终轨道。

## 6. 气动/热/结构/姿态

- 姿态由力矩驱动（摆角/CMG/RCS/气动），SAS 只产出目标姿态；方案见 [整箭力矩操控](ATTITUDE_CONTROL.md)。
- `CosmVesselAero::Solve`：零件气动盒、遮挡、攻角、升力/阻力、压心、接头载荷。
- [再入热](../../Design/VESSEL_HEAT.md)按部件计算，仪表报告本步最高入射热流及利用率最高部件的温度和耐温。
- 结构：`bStructuralFailure`、`LastStructuralWarningTime`；接头强度近似。
- 地面接触：`SetGroundContact(GroundRadiusM, RootClearanceM)`，S25 顺序冲量接触求解器（固定子步）。**S28 P0**：无着陆腿时由当前级部件碰撞代理盒角点生成最多 4 个船底支撑点，逐点经 `FootSampler` 采样 PQS/甲板高度与真实地形法线，总刚度/阻尼分摊到支撑点；摩擦与中心法向由 root 高度单锚点承担（避免细长箭体四无滑动接触点在单遍法向/摩擦顺序冲量下的横向指数不稳定）；着陆腿仍逐腿采样真实地形高度/法线。`FCosmPartPhysicsSpec` 新增可选 `ContactFrictionStatic/Dynamic/ContactRestitution`（默认 0.8/0.8/0.0），与默认地形材质按几何平均组合；`cosm.Contact.MultiPointHull` 默认 1，设 0 回退旧单点径向平面。默认飞行器（`CreateDemoRocket`）在助推级装有四个原版着陆腿；腿法向逐脚采样，腿摩擦集中在箭体原点的 `LegAnchor` 单点（与腿共享 `1/(N+1)` 刚度，避免四腿软接触横向指数漂移）；`GetGroundContactReachM()` 给出含脚尖的实际接地点距离，着陆制导与 `PredictCoast` 使用它并计入随星球自转的大气速度修正。坠毁/滑行时用 `LowestSurfaceGapM`（按实际姿态与地面采样计算根平面/船腹支撑点/腿尖的最小间隙）判断脱离，超过容差的撞击伤害按 0.5 s 模拟时间去抖，HUD 警告使用固定 key 替换显示。完整设计见 [S28 地形接触材质与多点船底接触](../../Design/S28_TERRAIN_CONTACT_MATERIALS.md)，四腿默认船验证见 [默认飞行器四着陆腿回归](../Verification/DEFAULT_VESSEL_LEGS_2026-12-24.md)，坠毁去抖验证见 [坠毁/滑行接触重复触发修复验证](../Verification/CRASH_CONTACT_DEBOUNCE_2026-12-24.md)。
- **近地 Chaos 刚体（2026-12-25）**：距地 60 m 内且玩家操控、对应 PQS 碰撞块已就绪时，`AVessel` 切换到 `ACosmChaosVesselBody`：单根动态 `UBoxComponent` + 当前级每活动部件一个焊接碰撞盒（着陆腿沿轴向下扩展 `LegStrokeM=0.6 m`），由 Chaos 求解器计算多点法向接触与刚体姿态。PQS 碰撞 twin（`UProceduralMeshComponent`，`bUseAsyncCooking=false`，运动学目标携带自转表面速度，新块 `Prev→Cur` 种子）与星球根解耦，由 `SyncCollisionTransforms` 在星球位置/旋转更新后驱动；位移 >100 m 的 rebase/映射跳变使用 `TeleportPhysics` 防止 100 km 级运动学扫掠。刚体接触材质零摩擦/零恢复，切向摩擦在逐部件向下的物理探针支撑点上按 ≤0.8g 库仑上限相对真实共转地表速度施加；`LastContactPointCount`、Gear/Contact 力台账、重力/推力/燃料/质量/气动/伞/热/姿态与结构断裂链均与解析路径对齐。发射台 `LaunchPad` 启用 `BlockAll` 碰撞体并每帧 `TeleportPhysics` 同步，`bLaunchClampReleased` 门控推力 >1.02×重量前保持吸附。脚本重锚/自动 rebase 通过映射修正保持刚体连续；`SetBodyRelativeState` 等外部状态写入前先退出 Chaos。`cosm.Chaos.SurfacePhysics=0` 回退解析求解器。验证见 [近地 Chaos 刚体复合碰撞验证](../Verification/CHAOS_SURFACE_RIGID_BODY_2026-12-25.md)。
- **矢量喷口/动量轮与分离修正（2026-12-25）**：`UpdateEngineGimbal` 把摇杆方向输入映射为喷口偏转（X/Y 横向、Z 偏置切向），无输入/无燃料/损坏回中；SAS/制导无摇杆输入时 `ComputeEngineTrimDeflectionLocal` 用摆角把推力线配平到湿质心，防止横向质心偏置令反作用轮长期积动量饱和；解析与 Chaos 推力均按各发动机安装点的实际喷口方向 `DirLocal` 施加（Chaos 用安装点力 `AddForceAtWorldCm`），`TorqueCommandTensor` 用完整 3×3 惯量张量 + 陀螺补偿求轮控需求并扣除 `ThrustTorqueLocalNm`；`RebuildActuatorCache` 在 `UpdatePhysicsMass` 随湿质量分布刷新轮能力/摆角缓存。`ACosmChaosVesselBody` 用每部件密度（`RaiseMassToPower=1.0`）携带部件真实质量，根盒仅 1 g，`UpdateMassProperties` 随燃料刷新密度并用 COMNudge 对齐解析 COM，修正刚体实际质量/惯量；进入 Chaos 前 `bChaosEntryArmed` 待入一帧使 PQS 运动学 twin 速度先建立。`CosmConstraintSolver` 在纯力矩/气动阻尼改变角速度后补偿参考原点速度，使旋转绕真实 COM；分级时母船保留参考原点（并扣除角冲量在参考原点上的速度偏移以守恒线动量）、新释放完整子船 `RecenterReferenceOriginToCenterOfMass` 移到自身湿质心；无 decoupler 的 ≤128 部件小级合成单个完整子 `AVessel`（>128 部件保留残骸批路径）；分离父子/残骸兄弟 2 s 碰撞豁免，残骸碰撞后立即同步视觉位姿、接触点取表面点中点并仅在 `NormalSpeed ≤ 0.05` 时做 55% 温和位置修正。转向/分离设计与验证见 [整箭力矩操控](ATTITUDE_CONTROL.md) 与 [矢量喷口/动量轮与分离修正验证](../Verification/VECTOR_ENGINE_WHEEL_SEPARATION_2026-12-25.md)。

## 7. 失败模式

| 失败 | 现象 | 当前处理 | 后续 |
|---|---|---|---|
| SOI 重根混入旧父速度 | 轨道瞬间改变/逃逸 | 体相对重算 + handle 保护 | 自动化 SOI 测试 |
| rails/manual 阈值抖动 | 模式反复切换 | 10 km/5 km 滞回 | 观察日志/加测试 |
| 高倍速 manual | 积分爆炸 | 强制 1× | 保持 |
| 节点执行超调 | 轨道偏差 | 有限点火 + 进度 Δv | 闭环修正 |
| 接触穿透 | 穿地/弹飞 | 弹簧 + 快速下降 guard | 精确碰撞/子步 |
| 气动/热失控 | 解体/数值溢出 | 阈值/失效 | 更完整模型 |

## 8. 验证方式

自动化：

```text
CosmFoundry.Orbital.KeplerRoundTrip
CosmFoundry.Orbital.HyperbolicRoundTrip
CosmFoundry.Orbital.LambertTransfer
CosmFoundry.Orbital.SoiRerootMath
```

Smoke：

```powershell
.\Scripts\Test\RunAutoTransferSmoke.cmd
```

期望日志：

```text
CosmAuto: start target=Dustmoon routeSteps=1
CosmAuto: local lambert node dV=...
CosmSmoke: AutoTransfer PASS target=Dustmoon phase=1
```

## 9. 已知缺口

1. **n-body**：只有单 SOI 二体；多体扰动/拉格朗日点未支持。
2. **碰撞/关节**：近地手动段已接入单根 Chaos 动态体 + 焊接代理盒复合体（`ACosmChaosVesselBody`），与 PQS 碰撞网格/发射台真实碰撞；尚未接入逐部件凸包–地形高度场窄相、逐点地面材质或 Chaos 关节约束（断裂仍走既有结构图重建），解析路径保留为 `cosm.Chaos.SurfacePhysics=0` 回退，见 [近地 Chaos 刚体验证](../Verification/CHAOS_SURFACE_RIGID_BODY_2026-12-25.md)。
3. **热模型**按件模拟蒙皮与可选内部节点、方向防护和烧蚀。气动载荷与加热共用局部来流，轨道和后台共用导热、日照和辐射积分。详见 [ADR 0009](../../adr/0009-thermal-network.md)。
4. **确定性**：manual 积分未声明固定步长/可重放。
5. **气动**：没有跨音速/激波/真实翼型。
6. **自动转移**：主路径已去除 teleport，但旧调试命令仍可写时间/状态。
