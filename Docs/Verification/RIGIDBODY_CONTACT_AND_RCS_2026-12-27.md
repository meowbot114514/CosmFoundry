# 分离部件刚体接触、落地回弹与 RCS 响应修复验证（2026-12-27）

> 分支：`feat/lighting-pbr-20261226`（已变基到 `origin/main` `03e0a88`）
> 关联：[轨道二体与分离部件刚体审计](ORBITAL_TWOBODY_AND_DETACHED_RIGIDBODY_2026-12-27.md)、[飞行控制状态](../Modules/07_FlightControl/STATUS.md)、[飞行控制测试](../Modules/07_FlightControl/TESTS.md)

本次修复玩家反馈的三个现象：

1. 分离后的部件刚体接触时剧烈抖动，部分情况直接弹飞/碎裂。
2. 落地时水平速度与惯性表现异常，部件在地面反复弹跳/打转，停不下来。
3. RCS 按键没有反应（尤其出生在发射台上和 CF25R 这类高重心多级船）。

未改存档 schema；`cosm.Vessel.DetachedRigidBody` 回退开关保留。

## 1. 根因

### 1.1 刚体接触爆炸/抖动

- **Chaos 根形状是隐形碰撞体**：`ACosmChaosVesselBody` 的 2 cm `Core` 根盒为了承载复合体保留了 `QueryAndPhysics` 碰撞，且正好位于飞船参考原点。发射台上（以及分级后父级仍保留旧栈底原点的船上）该根盒会插进发射台/地形，Chaos 去穿透冲量把整艘船弹飞。修复：只禁用 `Core` 自身的形状碰撞（`SetShapeCollisionEnabled(0, NoCollision)`），焊接的各部件碰撞盒仍按各自物理材质参与碰撞。
- **发射台初始嵌入**：`FinishLaunch` 直接把根原点放在发射台甲板上，最低部件会按 clearance 嵌入甲板 0.4 m（默认三级火箭 2.28 m）；分级子级继承该位置后一进入 Chaos 就以 0.4 m 重叠开始求解。修复：新增 `GetGroundContactSeatReachM()`（按实际最低碰撞体、含着陆腿行程），出场时把根沿台面法线抬到精确贴台位置。
- **新生成飞船首帧没有自转速度**：`BodyAngularVelocity` 只由 `PlanetSceneSubsystem` 每帧推送给已存在的船，且 `TickChaosSurface` 才写一次。分级当帧生成的新子级首帧 `BodyAngularVelocity=0`，解析接触把整颗行星自转速度 145 m/s 误判为切向撞击，直接触发 `ApplyContactDamage` 碎裂。修复：每帧 `Tick` 开头由当前 SOI 天体和 `cosm.PlanetRotation` 刷新 `BodyAngularVelocity`，并在 `InputStage` 给新子级立即写入。
- **父级参考原点在旧栈底导致的接触几何错位**：分级后父级为不打断遥测保留旧原点（现有测试明确要求），其活动部件最低点在原点上方约 19.65 m，但：
  - `ComputeGroundContactClearanceM` 被 `max(..., 0.5)` 钳成正数，实际应为 `-19.15`；
  - `BellyClearanceM` 初值 0.0 且取 max，永远无法表示负偏移，导致 `RestDist = GroundRadius + 0`，把空原点当成 19 m 深的地面碰撞体；
  - 腿摩擦锚点 `LegReachDownM` 初值 0.0，`PlaneOffset = GroundRadius + 0` 同理在原点平面产生假接触；
  - 解析接触把尚未落地的着陆器向上弹飞 7.4 m/s，随后从 13 m 高摔下、超过损伤阈值。
  修复：允许 clearance / belly / leg anchor 偏移为合法的负值（无对应部件时才回退 0），并在 `RecenterReferenceOriginToCenterOfMass` 重建船体支撑点缓存。
- **发射台夹持时被分离子级撞醒**：分级 2 s 分离豁免过期后，标签胶囊碰撞子系统把重叠的上下级分开，推醒处于发射夹持的父级；父级因参考原点在旧栈底且活动部件悬在 20 m 高处，会下坠 20 m 拍在台上碎裂。修复：
  - 胶囊碰撞对跳过任一 `IsLaunchClamped()` 的飞船；
  - Chaos 部件碰撞对 `ECC_PhysicsBody` 通道互相忽略（飞船-飞船交由解析胶囊子系统处理并享受分离豁免），避免上下级在整流罩/级间段重叠被 Chaos 双重求解炸开；
  - 夹持释放的瞬间刷新分离豁免 2 s，保证起飞离台时上下级不互撞。
- **着陆缓冲行程未计入最低点/损伤容限**：`BuildModularAssembly` 选最低部件时未计 `LegStrokeM`，CF25R 着陆器被算成 Forge 发动机底（容限 8 m/s）而不是展开后的 ATL-1 脚垫（15 m/s），9 m/s 软着陆也被判损伤。修复：最低点计算计入着陆腿行程。
- **解析接触 → Chaos 交接重复记一次接触**：发射台碰撞块尚未流式就绪时会先由解析接触着台，随后 Chaos 入场又把 `bTouchingTerrain` 清零，同一段停放被 `OnTerrainContact` 记成两次（全量回归偶发 `PadStability`/`LaunchPadCoRotation` 的 “One continuous contact” 失败）。修复：入场时若仍处于接触且间隙 < 1 m，则延续接触状态与最近接触速度，不重复广播或重复施加冲击伤害。

### 1.2 落地水平速度与反复弹跳/打转

- **Chaos 与飞船状态的速度定义不一致**：Chaos `GetPhysicsLinearVelocity`/`SetPhysicsLinearVelocity` 是**质心速度**，而 `FCosmVesselRigidBodyState::LinearVelocityMps` 是**参考原点速度**（`v_com = v_ref + ω × c`）。旧 `EnterChaosSurface`/`SyncManualStateFromChaos` 直接搬运，带自转且质心偏移大的船（CF25R 着陆器质心在参考原点上方 25.7 m）速度错一个 `ω×c`。修复：进入时写 `GetCenterOfMassVelocityMps()`，同步时减去 `ω × (Attitude·CenterOfMassLocalM)`。
- **地面摩擦只用质心速度、没有角速度**：旧实现统一用质心速度算切向摩擦，纯自旋/偏航的接触点滑移完全不受阻尼，落地后的四足舱会绕竖轴以约 0.47 rad/s 一直打转；0.8 g 的恒定动摩擦又容易把高重心舱绊倒；逐足同时施加 1/dt 级硬摩擦会在发射台上过约束、产生厘米级漂移（实测 PadStability 漂移 4.2 cm）。修复：线性库仑摩擦改为在湿质心施加单一阻尼力（上限 0.55 g、速率上限 20 /s），另在存在物理支撑探针时对质心角速度施加接触角阻尼（6 /s、上限 2.5 rad/s²），既阻止打转又不在发射台注入漂移。
- **背景部件接触采样忽略发射台甲板**：`RefreshBackgroundGroundContact` 直接采样行星高度场，看不到基地甲板；现优先使用 `FootSampler`（`CosmFlightSurface::SampleFloor`，含甲板和地形），失败再回退行星高度场。
- 进入 Chaos 前增加 5 cm 最低形状净空保护，避免新生成/已压紧的船以穿透状态进入求解器。

### 1.3 RCS 按键无反应

- **发射夹持下休眠体根本不执行积分**：`IntegrateManualFlight` 的唤醒逻辑把 RCS 输入也交给发射夹持判断，推力未超过重量时 `bWake=false`，即使 `RcsTranslationInput` 已写入，`IntegrateRcs` 从未运行、HUD 也不显示 FIRING，按下 K/H 完全无反应。修复：RCS 输入/定时脉冲始终唤醒；姿态输入在非夹持状态也会唤醒休眠体。
- **平衡分配器在细长火箭上把横向翻译抵消了 93%+**：`CosmRcs::Allocate(..., bBalance=true)` 对 RCS 块距湿质心 >10 m 的 CF25R 全栈，为消除力矩把横向净推力压到：X 方向 **0.00475 m/s²**、Y 方向 0.012 m/s²、Z 方向 0.048 m/s²（实测 `GetRcsAuthority`）。按键 H/N/J/L 对应的横向几乎不可见。修复：
  - 玩家**持续按键/屏幕方向键的平移**改用原始（不自动配平力矩）分配：所有朝请求方向有正投影的喷口都点火；按钮脉冲与 `SCosmRcsControls` 的 “Balance about wet mass center” 仍保留配平。
  - `GetRcsAuthority` 改为上报与按键一致的原始平移能力（全栈三轴约 **0.059–0.060 m/s²**，横向约 12.5 倍提升；着陆器 H 指令 7974 N、0.6 s Δv 0.129 m/s）。
  - 原有 `CosmFoundry.Vessel.RcsBalance`、`CosmFoundry.Vessel.CF25RQuadRcs` 仍覆盖配平路径并通过。

## 2. 新增刚体物理测试场景

`Source/CosmFoundry/Private/Tests/CosmRigidBodyPhysicsTests.cpp`（`CosmFoundry.Flight.RigidBody.*`，共 4 项）：

> 数值取自最终代码的定向复跑 `GameplayTests-20261227-073855.log`（含 PadStability、LaunchPadCoRotation 与全部 4 项刚体/RCS 测试，6/6 通过，连续两次一致）。

| 测试 | 场景 | 验证结果（`GameplayTests-20261227-073855.log`） |
|---|---|---|
| `RcsKeysCF25R` | 发射 CF25R 停台（夹持休眠）→ 按住 K → 220 km 全栈切向机动 K → 入轨分级为 13 部件着陆器 → 按住 H | 台上 K：`input=1 firing=1 force=8052 N sleeping=0 parts=24 dmg=0`；全栈 K：`dv=0.0340 m/s`；着陆器 H：`force=7974 N dvX=0.1290 m/s`；三轴原始能力 0.0594–0.0600 m/s² |
| `PadStageStability` | 赤道基地发射台停放并确认携带自转速度 → 静止分级 → 监测 8 s → 模拟按住 W 起飞 | 8 s 内：父级高度范围 `[-0.00..0.00] m`、13 部件、无损伤、休眠；子级相对高度 `[-0.02..0.05] m`、11 部件、最大表面相对速度 1.20 m/s、无损伤、2.5 s 后休眠；按住 W 2.22 s 爬升 **25.43 m**、13 部件无损伤，台上下级仍休眠、11 部件 |
| `RotatingLandingSettle` | 赤道平坦旱地（坡度 0.02）上空 4 m 释放四足舱，带共转速度 + 4 m/s 地表横向速度 | 1 次接触；接触后最大上弹 0.254 m/s、最高 0.051 m；横向 4.009 → **0.013 m/s**；终态角速度 **0.000 rad/s**；4 s 后高度步进 0.0000 m；无损伤 |
| `CF25RLanderLanding` | 赤道基地分级出 13 部件 CF25R 着陆器，赤道平坦旱地上空约 4.5 m 竖直共转释放 | 1 次接触；最大上弹 0.889 m/s、方向反转 2 次；4 s 后高度步进 0.0000 m；终态表面相对速度 0.013 m/s、角速度 0.000 rad/s；无损伤、13 部件 |

## 3. 回归结果

| 检查 | 结果 | 日志 |
|---|---|---|
| Editor 全量 | **244/244 通过**（含新合入主干 docking 测试） | `Saved/Logs/Tests-20261227-075901.log` |
| 飞行全量（含 4 项新刚体/RCS 测试及 docking 测试） | **78/78 通过** | `Saved/Logs/GameplayTests-20261227-074116.log` |
| 刚体/RCS + 发射台稳定性定向复跑（连续 2 次） | **6/6 + 6/6 通过**（`PadStability` 漂移 0.0199 cm/1 次接触；`LaunchPadCoRotation` 漂移 0.0243 cm、帧步进 0.0005 cm、表面相对速度 0.0227 m/s） | `Saved/Logs/GameplayTests-20261227-073855.log`、`Saved/Logs/GameplayTests-20261227-074002.log` |
| 玩法基线全量 | **29/29 通过** | `Saved/Logs/GameplayTests-20261227-075437.log` |
| 渲染全量 | **11/11 通过** | `Saved/Logs/RenderedGameplayTests-20261227-075625.log` |

最终构建日志：`Saved/Logs/Build-CosmFoundryEditor-Development-20261227-073813.log`（`Result: Succeeded`）。

## 4. 已知行为与边界

- 持续按键 RCS 平移不再自动配平力矩；细长构型横向点火会有反作用力矩（SAS/反作用轮或屏幕脉冲配平可补偿）。这是为了保留真实平移能力，避免 RCS 在长船上被配平压成近乎零。
- 发射夹持下分级：上级保持夹持休眠（保留旧栈底参考原点），下级落在台上休眠；按住油门离台时夹持解除并刷新 2 s 分离豁免，随后正常进入 Chaos 近地刚体并升空。
- 极度陡峭/崎岖地形上落地仍可能翻倒；测试覆盖的是平坦旱地与游戏内正常着陆。
- Chaos 表面刚体仍只在近地 60 m 气泡内启用，离开气泡 90 m 交回解析积分；读档后分离件按既有行为成为解析轨道飞船。
- `cosm.Vessel.DetachedRigidBody=0` 仍可回退分离部件刚体；`cosm.Chaos.SurfacePhysics=0` 可回退近地 Chaos 路径。
