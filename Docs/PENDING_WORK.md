# 待完成事项总览（两方统一）

> 历史快照。当前任务以[阶段进度与收尾清单](PROGRESS.md)为准。

> 更新：2026-12-12
> 状态：统一规划，未实施
> 基线：`integrate/pr5-current-dev` @ `fcf7284`（含 `main` PR#5 `5330ec0`）
> 关联：[火箭部件物理重构](Refactor/ROCKET_PART_PHYSICS_PLAN.md) · [世界尺度](WorldScale.md) · [真实尺度方案](WorldScale_Real.md) · [光照诊断](Lighting_System.md) · [整箭力矩操控](Modules/05_PhysicsSimulation/ATTITUDE_CONTROL.md) · [零件清单](Modules/03_PartSystem/ROSTER.md) · [飞船系统](VESSEL_SYSTEMS.md)

## 0. 统一基线（先读这一节）

### 0.1 代码位置

| 项 | 值 |
|---|---|
| 唯一开发基线 | `integrate/pr5-current-dev` @ `fcf7284` |
| 工作树 | `C:\Users\meowb\.codex\worktrees\pr5-current-dev\CosmFoundry`（干净） |
| 已合入 | `main` PR#5 `5330ec0`；控制器拆分；动力学 Phase 1A；姿态 P0/P1 |
| 旧工作树 | `E:\uep\CosmFoundry`（`refactor/pc-phase1-commands-input` @ `356609c`）仍有未提交改动，**不再在其上叠加** |

集成分支已经包含：`CosmAttitude.h/.cpp`、`CosmAttitudeTest.cpp`、`StepAttitudeControl`、`ATTITUDE_CONTROL.md`、`ROSTER.md`、`WorldScale.md`。Codex 还做了 unity 兼容修正（提交 `1882a06`）。

**尚未进入集成分支**：`WorldScale_Real.md`、`Lighting_System.md`、本文件。S0 第一件事就是把它们带过去。

### 0.2 测试口径

Codex 合并验收（2026-12-12）：

```text
编辑器自动化 101/101
玩法基线    27/27
飞行套件    21/22 → PadToDustmoon 修复后完整复跑通过
```

本文件此前写的 "90/22" 已过期；后续统一按集成分支的实际数字更新。

### 0.3 两方文档的对应关系

| 主题 | Codex | DSH |
|---|---|---|
| 动力学/部件 | `Docs/Refactor/ROCKET_PART_PHYSICS_PLAN.md`（Phase 1A 完成、1B 待做） | 姿态 P0/P1 已接入该积分的力矩入口 |
| 供电/损伤/对接 | `Docs/VESSEL_SYSTEMS.md`（含 `bSunlit` 遮挡判定） | 光照模块化必须与它共用太阳状态 |
| 世界尺度 | 已同步 `WorldScale.md` | `WorldScale_Real.md` 待同步 |
| 零件 | `ROSTER.md` 已在集成分支 | 清单设计 |
| 姿态 | 合并时解决过 SAS/动力学冲突 | `ATTITUDE_CONTROL.md` |

## 1. 两方已完成

### 1.1 Codex（来自其会话与集成分支）

| 领域 | 内容 | 证据 |
|---|---|---|
| PR 合并 | PR#2/3（飞行助手、殖民经济、大装配、卫星群）、PR#4（对接控制归属）、PR#5（任务/生涯、供电、局部断裂、多端口对接、上升制导、动力下降、轨道 EVA） | `main` `5330ec0`；PR 审查线程 |
| 地表 EVA | 出舱角色进入共享世界，删除旧 tile 子世界；太空 EVA/舱内仍是设计 | `EVA_Design.md` |
| 部件物理 Phase 1A | 抽出 `FCosmVesselDynamics`；湿质心、偏置推力力矩、当前级推力/Isp、HUD COM、三部件回归 | `ROCKET_PART_PHYSICS_PLAN.md` §7.1；`CosmVesselDynamics.h` |
| 控制器拆分 | `CosmDevCommands`、`CosmInputRouterComponent`、`CosmCameraRigComponent` 从 `ACosmPlayerController` 拆出 | 分支 `refactor/pc-phase1-commands-input` |
| 地图 | 轨道固定屏幕线宽、信号链路按余量绿黄红渐变、飞行器标点优先拾取；10k 星 180 帧 5.18 ms/帧 | 提交 `088ec9d`；`Cosm3DMapPawn.cpp` |
| 基建 | Runner 尝试（AWS 账户 blocked；VirtualBox hardening -104 未解决） | 会话记录 |

### 1.2 DSH（本轮之前）

| 领域 | 内容 | 证据 |
|---|---|---|
| 姿态 P0/P1 | `CosmAttitude` 纯函数、`StepAttitudeControl`、`bTorqueAttitude` 回退、5 项测试 | 已进入集成分支；编辑器/玩法测试通过 |
| 设计文档 | 零件清单、世界尺度、真实尺度、光照诊断、整箭力矩操控 | `ROSTER.md` 等 |
| 数值方案 | B 方案校准（μ=1e15）、月亮 29 000 km/R137、自转、光照模块化、PQS 材质预留 | 本文件 §3 |

## 2. 交叉点与冲突（先定规则）

| # | 冲突 | 现状 | 统一规则 |
|---|---|---|---|
| 1 | **姿态控制器 vs 动力学 Phase 1B（3×3 惯量）** | 控制器输出力矩，`AdvanceRotation` 用对角惯量积分；Phase 1B 要把积分改成张量 | 控制器**只产出力矩**，不碰积分；`TorqueCommand` 改用 `FCosmVesselMassProperties` 的对角/标量增益；Phase 1B 改 `AdvanceRotation` 签名时同步改 `StepAttitudeControl` 调用点 |
| 2 | **两套太阳/遮挡模型** | 渲染：固定平行光、无日食；电力：`CosmVesselSystems::OccludesStar` 球面遮挡（`bSunlit` 判定见 `CosmVesselSystems.cpp:130-146`） | 抽出 `FCosmSunState { DirectionUni, EclipseFraction }`，光照 Rig 与电力共同消费；禁止各算一套 |
| 3 | **世界尺度 B 方案 vs 飞行基线** | B 方案改 TLI 1 576、月亮 SOI 1 032、SOI transition 等 | W 组单独 PR，先于 Phase 1B；同步改 `PadToDustmoon`/`Flight` 固定数值 |
| 4 | **文档重复/数字过期** | `WorldScale.md` 两方各有一份（已同步）；本文档数字过期 | 以集成分支的 `Docs/` 为唯一入口；新文档进集成分支后删除旧工作树副本 |
| 5 | **旧工作树 vs 集成分支** | `E:\uep\CosmFoundry` 有未提交改动，与集成分支可能分叉 | 停止在旧树提交；新改动一律基于 `integrate/pr5-current-dev` |

## 3. 联合待办

### W 世界与轨道（DSH）

- [ ] W1 `Config/CosmSystem.json`：恒星 `gm` 3.75e16→**1.0e15**；Dustmoon `a` 2.9e7、`radius` 1.37e5、`gravity` 0.5、`rotation` 156 643；Vesper `a` 5.2e6、`rotation` 23 390；Ember `radius` 1.2e6、`gravity` 6.0；Cinder `e` 0.45、删除 150 000 km SOI 覆盖。**（数据已验证可加载、SOI 间距通过，但暂缓启用：见 W7）**
- [x] W7a **节点时间范围**（已落地）：`BuildManeuverNode` 在 `MapArc` 下把节点时间夹到 `Now + 1.5×停泊周期`；本地转移现在按需改用 `ScheduledEvent`，超出约 2 h 的出发窗口不再被静默挪走。
- [x] W7b **相位扫描**（已落地，条件生效）：目标周期 > 15×停泊周期时，`DesignLocalLambertNode` 的出发扫描扩到目标周期的一半（24 步）；短周期目标保持旧扫描。B 数据 dV 从 **3 921 → 1 672 m/s**，旧数据 dV **1 072 m/s** 但只在长周期分支触发，旧基线不变（`PadToDustmoon` 已回归通过）。
- [ ] W7c **长等待的节点执行（已修 rails 分步，剩余进入 rails 时速度跳变）**：B 数据下规划器给出 dep **+19 625 s**、tof 58 708 s。
  - 第一层（等待）：warp 申请不生效（`index 0 / eff 1`）。用 `SetWarpRate(Remaining*0.25)` 几何逼近后，19 625 s 等待 **12 s** 完成（验证过，暂未保留）。
  - 第二层（点火）：燃烧**正常**——`begin dV=1673 burn=71.2 mass=4329`，点火 `v=3228 a=2168 km e=0.02`，结束 `a=11704 km e=0.81 mass=2708`。
  - 第三层（rails 大步长）：已修。`AdvanceRails` 现在按 **≤60 s** 分步推进，每步重新判 SOI。旧基线 `PadToDustmoon` 通过。
  - 子步追踪结果：48 196 s 那一步的**第一个子步**就已经是 `v=671 066, a≈0, e=1.00039`；按实例探测器记录到 `prev=1 024 → now=669 597`，跳变发生在**一次 48 196 s 的 rails 步内**。
  - 已加**全局单帧宇宙时间上限 60 s**（`CosmTimeSubsystem::AdvanceAndGetDelta`），旧基线通过；但 B 数据仍然爆炸——说明 48 196 s 不是单帧 delta，而是**手动段 `LastStateUniverseTimeSec` 落后于宇宙时钟导致的状态时间滞后**。
  - 守护尝试（拒绝退化共轭）会变成静默冻结，已回滚。
  - 推荐下一步：在手动→rails 交接时把**手动状态外推到当前宇宙时**（位置加上天体在该区间的位移，而不是只改 epoch），再把 `LastStateUniverseTimeSec` 对齐；直接改 epoch 会引入位置跳变（本轮试过，上升段 `travel 88.3 m` 断言失败，已回滚）。
  - 附带发现：燃烧 `progress` 比 `total` 少 **91 m/s（≈19° 偏轴）**，归入 A6 调参。
  - 验收：B 数据下 `PadToDustmoon` 通过。
- [ ] W2 更新 `NodeOnlyLunarMission.md`：TLI 1 415→**1 576**、SOI transition 1 478→**1 032** km。
- [ ] W3 更新 `Tests/Stage0Baseline.md` 与飞行套件固定数值（`PadToDustmoon` 等）；**被 W8 阻塞**。
- [ ] W4 新增 `CosmWorld.SoiSpacing`：任意两天体 SOI 不相交；卫星余量 ≥2.0。
- [ ] W8 **自转开启的轨道语义**：开启 `cosm.PlanetRotation=1` 后行星倾斜，卫星轨道元素仍按惯性 Z 参考系定义，赤道面与轨道面出现约 12° 平面差，`PadToDustmoon` 的 `SOI transition` 从 1 720 变成 2 463 m/s、捕获失败。需要把卫星轨道倾角改成相对行星赤道（或用行星极轴做元素→状态转换），再重录 W3。
- [ ] W5 旧档策略：轨道参数变化后，船在天体 SOI 内则重定位到该天体 LEO，否则拒绝并提示。
- [ ] W6 把 `WorldScale_Real.md` 同步进集成分支，并在 `WorldScale.md` 只留指针。

### R 自转（DSH）

- [ ] R1 `CosmBodyRotation::Evaluate(PeriodSec, AxialTiltDeg, UniverseTimeSec)` 纯函数 + 3 项测试（整周期 360°、倾角极值、时间可逆）。
- [x] R2 `ACosmPlanetActor::SetUniverseRotation`（已落地）：旋转 `SceneRoot`，由 `UCosmPlanetSceneSubsystem::SyncPlanetPositions` 用 `FCosmBodyRotation::Evaluate` 驱动；默认由 `cosm.PlanetRotation=0` 关闭（自转改变起飞几何，需 W3 重录基线后再开）。
- [x] R3 轴倾角语义（已确认）：本地 +Z 极轴、绕 +X 倾斜；`CosmBodyRotation` 有整周期/半周期/倾角极点/时间反演测试。
- [x] R4 消费方（已接线）：自转改为旋转 Actor，VAB 选址与殖民地放置读 `GetActorQuat` 即可看到自转；地表太阳走着陆记录的 `SunDirectionLocal`。
- [x] R5 着陆记录带太阳方向（已落地）：`FCosmLandingSite::SunDirectionLocal` 在创建站点时由「恒星方向 × 行星自转逆变换」算出；存档结构新增字段，旧档取默认值。
- [x] R6 PQS 不受自转影响（已确认）：`CosmPlanetary` 内无组件读 Actor 旋转，地形顶点在行星本地空间，旋转 Actor 不会触发重建。

### L 光照模块化（DSH）

- [ ] L1 `FCosmLightingState` + `BuildLightingState()` 纯函数 + 单测（昼夜因子、大气参数插值、日食）。
- [x] L2 `ACosmosLightingRig`（已落地）：Sun + Fill 两个方向光组件，`Apply(FCosmLightingState)` 设置方向、食分和夜间强度。
- [x] L3 `UCosmLightingSubsystem`（已落地）：10 Hz 取相机 SOI 天体，`CosmLighting::BuildState` 后推给 Rig；默认关闭，太空场景构建时 `SetEnabled(true)`。
- [x] L4 光照全部由 Rig 承载（已落地）：太空的太阳/补光/SkyLight/大气/雾，地表的太阳/SkyLight；地表的 SkyAtmosphere/Fog 因 `PlanetTopAtComponentTransform` 与雾参数仍留在本地场景。
- [x] L5 地表太阳（已落地）：地表太阳的高度角/方位角由 `Site.Direction` 与 `Site.SunDirectionLocal` 计算，替换了写死的 `(-48°, 35°, 0)`；天空光/大气/雾仍在本地场景内。
- [x] L6 与电力统一（已落地）：`CosmVesselSystems::OccludesStar` 改为调用 `CosmSun::EclipseFraction`（>0.5 判定），渲染与电力共用同一套日食；vessel 测试 3/3 通过。
- [x] L7 测试（已落地）：`Lighting.SunFollowsOrbit`（8 个轨道采样点的高度角）、`Lighting.SceneContinuity`（240 步，步进 <5°）；Eclipse/Night 由 `Lighting.State` 覆盖。

### M PQS 材质预留（DSH）

- [ ] M1 `UPlanetDefinition` 新增 `TerrainRoughness`、`TerrainMetallic`、`TerrainNormalStrength`、`TerrainNormalTexture`、`TerrainDetailTiling`。
- [ ] M2 `CosmPlanetVisual::MakeTerrainMaterial(Planet, Outer)`：有材质时建 MID 写参数，否则回退调试材质。
- [ ] M3 PQS chunk / FarShell / OceanSphere 统一走 M2。
- [ ] M4 `FCosmTerrainSurfaceParams` 作为 RVT/MPC 的替换缝。
- [ ] M5 测试：参数写入、fallback、空星球。

### A 姿态 P2/P3（DSH，依赖 D1）

- [ ] A1 `UPartDefinition` 加 `GimbalRangeDeg` / `GimbalRateDegPerSec` / `ControlTorqueNm`。
- [ ] A2 `BuildAuthority` 取代合成常量；摆角 → CMG → RCS 逐轴分配。
- [ ] A3 `CosmRcs::AllocateTorque` 纯力矩分配（零净力）。
- [ ] A4 摇杆改速率指令，删除 `AddActorLocalRotation` 分支。
- [ ] A5 HUD 权限条、摆角视觉、`FCosmVesselSteeringState` 字段。
- [ ] A6 调参与基线重录；与上升制导（`CosmAscentGuidance`）联调——它通过 Node SAS 下指令，P2 后对准会变慢，需要确认 5° 门限仍能等到。

### D 动力学与部件物理（Codex）

- [ ] D1 Phase 1B：`FCosmVesselMassProperties` 完整 3×3 惯量 + 逆惯量；`AdvanceRotation` 改用张量；不对称组合体验证。
- [ ] D2 Phase 2：交接状态完整化（角速度、SAS、RCS、部件状态）。
- [ ] D3 Phase 3：`ACosmSurfaceRocket` 接入共享动力学 + 发射台夹持。
- [ ] D4 Phase 4：部件图、多 edge 关节、局部断裂。
- [ ] D5 Phase 5：RCS 逐喷口、接触、部件热。
  - [x] RCS 逐喷口、接触力：S12.1/S12.3 已落地（逐脚接触、逐喷口施力、逐部件力记录）。
  - [x] 部件热**设计**：见 [AEROTHERMAL_MODEL_S13](Refactor/AEROTHERMAL_MODEL_S13.md)；热损伤暂关闭。
  - [ ] 部件热**实现**：逐部件热状态 + 辐射平衡 + 逐件失效判据，通过 S13 六条验收后恢复损伤。
- [ ] D6 Phase 6：清理旧积分/调试路径。
- [ ] D7 太空 EVA 与舱内移动（EVA 设计文档）。

### P 零件清单（DSH）

- [ ] P1 内容 schema v2（分类/尺寸/颜色/旗帜全字段）。
- [ ] P2 W1 结构闭环 21 件（69 件）。
- [ ] P3 W2 回收链 8 件 + 伞/腿/隔热消费方。
- [ ] P4 W3 电源 2 件 + 06 模块接入。

### I 基建（Codex）

- [ ] I1 Runner：AWS 账户 `Blocked` 解除后重试；VirtualBox hardening `-104` 待修。
- [ ] I2 GitHub Actions 排队与 cooked package 验收补齐。
- [ ] I3 模块文档校验范围随新文档更新（当前 9 模块 45 文档）。

## 4. 联合排期

| 阶段 | DSH | Codex | 合并门禁 |
|---|---|---|---|
| **S0** | W1–W6、R1、L1、M1/M4；把新文档带进集成分支 | 继续 PR#5 收尾/CI | 构建通过；新纯函数测试；飞行基线按 W3 更新 |
| **S1** | R2–R6、L2–L5（自转 + 光照接线） | 审阅 SunState 接口；暂不动供电 | `Lighting.*` 通过；空间/地表太阳夹角 <3° |
| **S2** | 适配 Phase 1B 接口（A2 的增益/权限） | **D1 Phase 1B 3×3 惯量** | `Part.ManualDynamicsParity`；姿态测试重跑 |
| **S3** | M2–M3 PQS 材质参数化 | — | 参数写入、fallback、视觉不变 |
| **S4** | A1–A6 姿态 P2/P3 | 审阅接口 | R1–R3 参考箭、上升制导联调 |
| **S5** | P1–P4 零件清单 | — | 目录/覆盖矩阵测试 |
| **S6** | — | D2–D6 动力学后续阶段 | 按 `ROCKET_PART_PHYSICS_PLAN.md` 验收 |

**纪律**：一次一个领域；S0/S1 与 S2 不要同一 PR；世界尺度改动不夹带动力学改动。

## 5. 解耦检查表

1. **数据只进定义**：天体参数、材质参数、光照参数只从 `CosmSystem.json` / `UPartDefinition` / `UPlanetDefinition` 读，代码不写死（现有 `-48°,35°`、`6.0/12.0` 要清）。
2. **纯函数边界**：旋转 `(周期, 倾角, 时间) → FQuat`；光照 `(星, 行星, 相机/站点, 时间) → State`；太阳状态 `(船, 星, 天体) → 方向 + 食分`；材质 `(Definition, 参数) → MID`。
3. **状态单一 owner**：积分归 `FCosmVesselDynamics`；姿态控制器只产出力矩；供电只消费 `FCosmSunState`。
4. **场景无关**：空间与地表共用 `BuildLightingState`，差异只在输入。
5. **单向依赖**：插件不依赖游戏层；游戏层只做接线与输入采集。
6. **测试边界**：纯函数单测；场景只测接线（组件存在、State 被应用）。

## 5.1 S0 执行记录（2026-12-12）

已完成并验证：

- `CosmBodyRotation`（周期 + 倾角纯函数）+ 1 项测试（整周期、半周期、倾角极点、时间反演）。
- `CosmSun`（星方向 + 天体遮挡）+ `CosmLighting`（太阳高度、昼夜因子、大气高度、食分）纯函数 + 2 项测试。
- `UPlanetDefinition` 新增 `TerrainRoughness/Metallic/NormalStrength/NormalTexture/DetailTiling`、`FCosmTerrainSurfaceParams`、`GetTerrainSurfaceParams()`（M1/M4，尚未接线）。
- `CosmWorld.SoiSpacing`：直接解析 `Config/CosmSystem.json`，校验 SOI 覆盖自身半径、卫星余量 ≥2.0、同父天体 SOI 不重叠。
- 文档已同步到集成分支：`WorldScale_Real.md`、`Lighting_System.md`、`PENDING_WORK.md`。

验证结果：

- 构建：`CosmFoundryEditor` Win64 Development 通过。
- 编辑器自动化：**125/125**（累计新增 12 项）。
- B 数据试跑：`CosmWorld.SoiSpacing` 通过，SOI 间距/卫星余量满足约束。
- `CosmFoundry.Flight.PadToDustmoon`：**失败**（W7）。数据与临时规划器补丁已回滚，集成分支保持绿。

未做（留给后续阶段）：W2/W3 飞行数值重录、W5 存档迁移、R2+ 自转接线、L2+ 光照 Rig、M2/M3 材质接线。

W7 进展：

- **W7a/W7b 已落地**：本地转移节点按需用 `ScheduledEvent`；目标周期 > 15×停泊周期时，出发扫描扩到目标周期的一半。B 数据 dV **3 921 → 1 672 m/s**；短周期目标保持旧扫描。
- 回归：旧数据 `PadToDustmoon` 通过（`SOI transition ... at 1477 km`）。
- **W7c 已修 rails 分步 + 全局步长上限，剩余“状态时间滞后”**：等待已解决（19 625 s → 12 s）；燃烧正常（Δv 1 673、a=11 704 km、e=0.81）；rails 按 ≤60 s 分步、宇宙时间单帧 ≤60 s，旧基线通过；B 数据仍爆炸。直接对齐 epoch 会破坏上升段连续性（已回滚），正解是把手动状态外推到当前宇宙时（含天体位移）再交接。

## 5.2 S1 执行记录（2026-12-12）

- **R2 已落地**：`ACosmPlanetActor::SetUniverseRotation` 旋转 `SceneRoot`，`UCosmPlanetSceneSubsystem::SyncPlanetPositions` 用 `FCosmBodyRotation::Evaluate` 驱动；由 `cosm.PlanetRotation` 控制，默认 **0**（自转改变起飞几何，等 W3 重录后再开）。
- **L2/L3 已落地**：`ACosmosLightingRig`（Sun + Fill）+ `UCosmosLightingSubsystem`（10 Hz，`CosmLighting::BuildState` → `Apply`）；太空场景的太阳/补光改由 Rig 承载，子系统在场景构建时启用。
- 验证：构建通过；编辑器自动化 **125/125**（新增 `Lighting.SunFollowsOrbit`、`Lighting.SceneContinuity`）；`PadToDustmoon` 冒烟通过。
- **R5/L5/L6 已落地**：着陆记录带 `SunDirectionLocal`；地表太阳由站点方向与该向量计算；电力遮挡统一走 `CosmSun::EclipseFraction`。
- 验证补充：`Baseline.LandingAndEva` 通过；vessel 测试 3/3。
- 注意：打开 `cosm.PlanetRotation=1` 后 `PadToDustmoon` 的 SOI 速度从 1 720 变成 2 463 m/s，捕获失败——这是基线未按自转重录，不是功能错误。

- **W01–W06 已修复（2026-12-12）**：时钟账本、太阳方向、连续发电、姿态统一、大气跟随；新增 `Warp.HighRateTimeAccounting`、`Lighting.SunDirectionAtStarSOI`、`Vessel.PartialSunGeneration`；编辑器 125/125，LandingAndEva/PadToDustmoon 2/2。详见 `Docs/WORLD_SIMULATION_FIX_PLAN.md`。
- **第二轮（W01、W03-A/B、W04、W05、W06）已完成**：降速取消积压、多天体遮挡聚合、分段结算发电、地表太阳切平面基底、每帧大气跟随；编辑器 **125/125**、Baseline **27/27**、Flight **22/22**。详见 `Docs/WORLD_SIMULATION_FIX_ROUND2.md`。
- **第三轮（W03-B、W04、W05、W01、W06）已完成**：按分段求解飞船位置、地表光线传播方向、切天体首帧刷新大气、同倍率测试修正；编辑器 **125/125**、Baseline **27/27**、Flight **22/22**。W03-C 已测量（100 艘 5.3×、1000 艘 5.9× 提速）并加帧内星历缓存；W01 事件级截断已加（点火注册 + 单帧不跨事件）；渲染截图仍待窗口化会话。详见 `Docs/WORLD_SIMULATION_FIX_ROUND3.md`。
- **第四轮（W03-B、W01、W03-D、W04、W03-C、W06）已完成**：后台按轨道采样日食、按句柄的多船点火事件、手动区间插值、自转开关归一、精确时间缓存；编辑器 **125/125**、Baseline **27/27**、Flight **22/22**、专项 **3/3**。渲染截图仍待窗口化会话。详见 `Docs/WORLD_SIMULATION_FIX_ROUND4.md`。

## 6. 风险

1. **Phase 1B 与姿态耦合**：3×3 惯量会改变角响应，`CosmAttitude` 的增益按对角惯量设计，S2 必须同步调整并重录基线。
2. **世界尺度改飞行数值**：TLI/SOI/转移窗口全变，`PadToDustmoon`、飞行套件、自动转移 smoke 都要重跑；这是 S0 的主要成本。
3. **两套太阳模型**：不统一就会出现"电力算日食、渲染不算"的分叉；L6 必须先于电力扩展。
4. **旧存档**：轨道、自转、姿态基准都变；W5 的迁移策略要在 S0 定稿。
5. **分支分叉**：旧树 `E:\uep\CosmFoundry` 还有未提交改动；继续双树开发会重演 PR#5 的冲突（控制器拆分 9 处文本冲突）。
6. **CI 不可用**：Runner 未上线，所有验收依赖本机构建；S0 的测试必须能在本机跑完。

## 7. 来源（Codex 会话）

| 线程 | 内容 |
|---|---|
| `01a245b1` | 火箭分部件精细物理：问题清单、Phase 1A 实现、三部件验收 |
| `01a2631e` | PR#2/#4/#5 审查与合并、地图高密度显示、集成分支与冲突处理 |
| `01a242cc` | 地表 EVA 统一世界；太空 EVA 设计 |
| `01a23c80` | 主开发线程（控制器拆分、飞行助手、殖民等，2056 items） |
| `01a23b8f` | 项目总规范（AGENTS.md 的来源） |

> 本文件只做规划；改代码前先确认集成分支仍为 `fcf7284` 或更新，并复跑 §0.2 的测试口径。