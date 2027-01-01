# 02 · Planet & Terrain — 当前进度

> [阶段核对 · 2027-01-01](../../PROGRESS.md)　PQS 地形、Planet Painter 导入、生态水文场与按星球种子选样的植被已接入。 [详细依据](../../Verification/ECOLOGY_HYDROLOGY_FIELD_2026-12-30.md)
>
> **下一步**　复查跨种子植被分布和旋转地表着陆。

2027-01-01 已移入[碰撞块自转与支撑查询修复](../../Verification/PQS_INTEGRATION_2027-01-01.md)，保留异步地形构建与现有 PBR 材质路径。

下方保留各轮开发记录，日期和估算仅适用于对应阶段。

> 更新：2026-12-26
> 成熟度：Beta  
> 完成度：87%

## 月面形态与星球 PBR 材质（2026-12-26）

- **Dustmoon 月球形态**：新增 `ECosmNoiseType::LunarCrater`（`lunar_crater`），替换旧单频筒形坑：高地起伏 + 约 20% 面积暗色月海平原（坑强度 24%）、40 个 13–94 km 确定性大坑、16 km 简单→复杂过渡（深度比 `0.18 → 0.18·(16 km/D)^0.8`、缘高比 `0.045 → 0.026`）、复杂坑平底/台阶内壁/中央峰/溅射毯、三档对数网格简单坑（N∝D^-2）；`regolith` 不再叠加旧默认 Crater 细节；Dustmoon 烘焙缓存已重建（gitignore 本地缓存，旧缓存启动自动失配重建）。
- **星球 PBR 材质（默认开启）**：生成 `/Game/Cosm/Materials/Planet/M_Cosm_Terrain_Blend`、`M_Cosm_Ocean` 与单面顶点色回退 `M_Cosm_Terrain_VertexColor`；地形块/远景壳/海洋球支持 UV1–UV3 星体固定细节坐标，`CosmPlanetVisual::ResolveSurfaceMaterial` 增加 `OutGeometryDetail` 与 `ResolveOceanMaterial`；`cosm.Planet.PbrMaterial` 默认 **1**，置 0 回退单面顶点色材质。修复 lit 地形在大气下的纯红/近黑：太阳平行光启用 per-pixel 大气透射率（全局透射率按世界 +Z 极点假设会在地球位于世界 X/Y 平面时把太阳染红）、远景壳/海洋球改为仅外表面顺时针绕序（不再双绕序，避免内侧壳遮住天空）、HLSL 对远景壳过大/非有限 footprint 直接回退顶点色；地面大气 look 校准为更低 Rayleigh 密度（0.085）、中性 Mie 雾（0.30,0.29,0.27）、SkyLuminanceFactor×3.2、曝光 bias −2.1。已知：细节噪声 256 m 周期在 2 km 级垂直俯视下可见重复网格，Ceria/Ember/Vesper 尚未做 PBR 截图验收。
- **天空过渡与太阳视觉（2026-12-27）**：银河穹顶改为项目加法材质 `M_Cosm_GalaxyDome`（`Texture × Brightness`），按 `max(AtmosphereSpaceVisibility(90→190 km), SmoothStep(0.35,0.85,NightFactor))` 平滑淡入，不再在约 92 km 用不透明穹顶盖住天空；1280×720 观测下 85→250 km 全图均值连续上升。太阳圆盘统一为 `CosmLighting::SunVisualDiameterDeg = 1.6°`（`SunLight->SetLightSourceAngle` + `AtmosphereSunDiskColorScale ×16` 白热 HDR 与 Mie 光晕），恒星光球 `M_Cosm_StarPhotosphere`（HDR `Intensity=8`、向白热色混合并每帧按相机距离缩放到同一视角直径）。高倍率变速下 `UCosmosLightingSubsystem` 每帧 `Apply(State)` 同步太阳方向，`UpdateAtmosphereForAltitude` 在 `ExposureBias` 变化 ≥0.05 时重新提交夜间曝光 look。见 [验证](../../Verification/SKY_AND_MANUAL_CONTROL_2026-12-27.md)。
- **验证**：`CosmFoundry.Planetary.LunarMorphology`、`CosmFoundry.Planetary.PbrMaterial` 与 `CosmFoundry.Rendered.SkyAudit` 通过（Editor 239/239、Baseline 29/29、Flight 67/67、Rendered 11/11）；见 [光照与月面验证](../../Verification/LIGHTING_AND_LUNAR_MORPHOLOGY_2026-12-26.md) 与 [天空与手动操控验证](../../Verification/SKY_AND_MANUAL_CONTROL_2026-12-27.md)。

## 星球生成 v2 与实验室

P6/P7 沿用地形和海岸，以周期水汽输送、地形降水和干湿度更新生态。母星配置包含 14 种陆地环境、海洋及海冰。球壳和 PQS 共用群系窗口与连续混色。近地默认材质按局部位置补充土壤、岩屑和沙纹。测绘界面按实际位置查询群系，存档内的旧落点记录保留。详见 [气候与地表](../../Design/PLANET_LAB.md#气候与地表)。

PQS 邻居查询排除未知级别 255，避免所有边误加水平裙边。同级边和更细邻块共享边界，较粗邻块按相应级别折叠顶点。加载过程中以可见祖先为准，尚无显示网格才预取待建邻块级别。未找到邻居时暂用裙边，确认邻居后移除。跨面和同面查询由 `ChunkPlacementWhilePlanetMoves` 覆盖，近地斜缝检查见 [测试说明](TESTS.md#星球生成与调参)。

原版 Foundry-1 和 Dustmoon 启用分层生成。板块、海岸与分区塑形共用海陆基准，月海与三档陨石坑单独生成。游戏和实验室共用采样器，旧配置保留原路径。入口和兼容说明见 [Planet Lab](../../Design/PLANET_LAB.md)。

## 殖民地区块网格（P0）

- `BuildGeodesicDual` 提升为公共 `UCosmHexGrid`（`CosmHexGrid.h/.cpp`）：正二十面体细分取对偶、5/6 边形、邻接、方向查询、球面面积与跨度。`UCosmGlobalSurfaceMap` 改为复用，不再保留第二份生成代码。
- 行星地图频率改由 `UPlanetDefinition::ColonyTileSpanM` 推导（默认 38 km：Foundry-1 64、Ceria 42、Ember 29、Dustmoon 19、Vesper 11），地图与殖民地共用一套单元 ID。
- 新增 `FCosmTileTerrainSample` + `CosmSampleTileTerrain`：中心与角点采样高度、平面拟合坡度、水陆/海岸/冰盖、气候与生物群系；只读采样，不触碰 PQS/碰撞/材质。
- 新增 3 项 `CosmFoundry.Colony.HexGrid.*` 自动化：重建确定性、12 个五边形、邻接对称、面积守恒、查询与暴力最近中心一致。全量 47 项通过（2026-12-07）。

## PQS 异步块定位

- 视觉块、碰撞块和缓存中心使用双精度体相对米。上传时按同一参考系挂到行星根组件，近焦点的碰撞距离判断也使用体相对米。
- `PLAN-A11` 在实际流式构建路径依次复现首次上传和重建。旧实现中，共享边分别错开约 131.5 m 和 199.5 m，视觉与碰撞组件中心同时偏离。
- 修复后两条路径的接缝误差均低于 5 cm，视觉和碰撞中心对齐。Win64 Development 的 Editor、Game 目标编译成功，全量 29 项自动化通过，其中 Planetary 9 项。验证命令与结果记录在 [TESTS.md](TESTS.md)。
- 新 Win64 Development 包通过启动和 22 km 投放。HUD、地面和银河有原生截图，IoStore 中确认两个目标材质。落定后队列清空且无缺块或失败网格。
- 上一轮 22 km 编辑器投放测得行星 Actor 与原点映射相差约 400–580 m，误差随单帧 frame drag 变化。本轮将行星 Actor 更新移到 frame drag 和 rebase 之后。

## 可见地形与球壳交接

- 球壳根据当前可见覆盖和每颗行星的高度窗口交接。默认 110 km 开始流式加载、95 km 以下满足覆盖时接管、上升到 100 km 恢复球壳。
- 流式兜底只显示一层祖先，避免嵌套父子块的视觉与碰撞重叠。地平线判断包含块角，可见范围外的缺块不触发近地球壳回退。
- 编辑器和本轮 Win64 Development 验证包均在约 95 km 完成交接，从 104 km 投放至着陆。跨过 30 km 时球壳保持退出，落定后 `planetMapErrM=0.0000` 且碰撞探针命中。全量自动化 31 项通过。

## 1. 本次完成

- 飞行、着陆、EVA 和测绘共用 PQS。远景由球壳显示，接触采样不依赖网格 LOD。
- 共享世界的 EVA 以 PQS 提供地面与相机高度，流式观察焦点随玩家角色切换。
- 飞行和步行角色始终处于同一世界。旧地表存档进入统一舰队恢复流程。
- **LOD 滞回修复**：`PrevSplitNodes` 保存上一帧分裂集合，`SplitHysteresis` 真正生效。
- **显示叶集合**：`DisplayLeaves` 区分“期望叶”和“实际显示叶”，邻居查询不再 fan 到未显示的同级块。
- **邻居拓扑重建**：`MaybeRebuildNeighborEdges` 在邻居变粗/跨面变化时按预算异步重建；重建复用视觉组件并同步碰撞。
- **视觉/物理统一**：`CollisionGridRes=0` 默认使用与视觉相同的 `GridRes`、邻居层级和 fanning；新增 `CosmBuildChunkCollisionMesh`。
- **固定 LOD 排查模式**：关闭距离细分/horizon cull/2:1 约束，强制六个面到同一级别；用于隔离邻接、边界索引和更新时序问题。
- **fallback 碰撞覆盖**：`MaybeBuildCollision` 对焦点 50 km 内显示的块生成碰撞，不再只按 `CollisionLODLevel`，流式前沿的粗祖先也有物理孪生。
- **8 项本模块自动化测试**：同 LOD 接缝、2×2 网格、粗/细接缝、跨面同 LOD/粗/细接缝、立方体面高度连续、滞回、碰撞一致。
- 测试总数从 5 增至 **13**，全部通过。
- **固定 LOD QA**：`-CosmFixedLOD=5` / `CosmFixedLOD <Level>`；Foundry-1 六个面 6144 个同级 chunk 达到稳定，无 split/merge 抖动。
- **按星球 warp 安全区**：`UPlanetDefinition` 新增 `MaxSettledGroundWarpRate` / `MaxAtmosphereWarpRate` / `MaxSpaceWarpRate` / `SafeWarpAltitudeM`；`CosmSystem.json` 每颗星球可配不同区间（Foundry-1 110 km、Ceria 70 km、无大气天体 15–30 km），并透传到 `FCosmBodyInfo` 供飞行/物理层使用。
- **日面赤道基地选点**：`PlaceSunlitEquatorBase()` 用星球 local frame 的恒星方向计算 subsolar 经度，沿赤道扫描最近的 `GetHeightAtDirMeters > SeaLevel + 25 m` 陆地，并用 ~500 m 环带高差排除陡坡；初始基地不再落在海洋或固定 0,0 点。

- **系统地图行星细节预览（2026-12-26）**：`ACosmPlanetActor::SetMapPreview` 将真实 `FarShell` 全球网格/材质按地图比例和位置显示，暂停真实位置覆盖并保留自转；地图关闭后恢复真实比例、位置、FarShell/PQS 状态与碰撞同步；无真实行星 Actor/材质时回退纯色球。见 [地图展示升级](../../Design/MAP_ORBIT_AND_PLANET_PRESENTATION.md)、[验证](../../Verification/MAP_ORBIT_UI_2026-12-26.md)。

## 2. 当前架构

```text
远景：UCosmPlanetShellComponent（全球图/球壳）
近景：UCosmTerrainLODComponent（PQS 四叉树，直到地面）
物理：AVessel 高度场弹簧接触 + 每块精确碰撞孪生
EVA ：ACosmEvaCharacter 通过 ACosmPlanetActor::SampleSurface 采样高度
```

旧地块世界与 `-CosmTileSurface` 切换已移除。测绘时保留无渲染、无碰撞的局部坐标系。

## 3. 实机多星球测试记录（2026-12-01）

使用新 QA 入口：

```text
-CosmPlanetTour
-CosmStartBody=Vesper -CosmStartAlt=80
CosmOrbitBody <BodyName> <AltitudeKm>
```

| 天体 | 测试 | 结果 |
|---|---|---|
| Foundry-1 | 120 km 轨道 → 20 km 投放 → 着陆 | 轨道 shell 正常；20 km 后 PQS 接管（chunks 360→2000+）；4.1 km 着陆；截图中低空颜色偏暗，需继续查光照/材质 |
| Dustmoon | 90 km 轨道 → 1 km 投放 → 着陆 | PQS 1411+ chunks；近地截图出现明显矩形 LOD/接缝网格，需专项排查 |
| Ceria | 80 km 轨道 → 20 km 投放 | 投放点为海洋，PQS 海洋为均匀平面；未覆盖陆地样点 |
| Vesper | 80 km 轨道 → 2 km 投放 | **发现并修复**：仲裁错误保持 Ceria 详细，Vesper 只剩六边形 shell；改为按 SOI/飞船父体仲裁后 Vesper pqs=1、shell=0 |

本轮同时修复：

- PQS 仲裁改为优先使用飞船 `GetOrbitElements` 的父体，再回退 `FindSOIBody`；避免 actor 世界位置落后一帧时把详细星球判给错误天体。
- shell 覆盖阈值从固定 2000 块改为按星球半径平方缩放（128–2000）；小卫星不会永远停留在低分辨率 hex shell。
- `CosmVis` 增加 `arbiter/above/pqsStart` 诊断字段。

## 4. 固定 LOD / 网格完整性排查（2026-12-01 第二阶段）

新增运行时诊断：

- `bValidateChunkMesh`：创建 Mesh Section 前校验顶点数量、属性数量、索引范围、NaN；失败拒绝替换旧网格。
- `CosmTerrainStats`：`chunks / vis / queue / pending / failed / verts / tris / updates/frame / minL / maxL / levels`。
- HUD `TERRAIN` 行：显示 chunks、vis、fail、verts、tris、updates/frame、fixed、level。
- `-CosmFlatTerrain`、`-CosmUnlitTerrain`、`-CosmFlatColor`、`-CosmNoOcean` 隔离开关。
- `-CosmFixedLOD=5`：六个面 6144 个同级 chunk。

实测：

| 测试 | 结果 |
|---|---|
| Foundry-1 固定 level 5（80 km） | 6144/6144 chunks；failed=0；达到满额后 updates/frame=0 |
| Foundry-1 地面动态 PQS（4.9 km AGL） | 2001/2001 chunks；minL=2 maxL=16；failed=0；updates/frame=0；queue/pending=0 |
| Dustmoon 20 km 动态 | 1073 chunks；maxL=8；failed=0；unlit 后表面连续 |
| Dustmoon 固定 level 0（实验 B） | 6 chunks；2166 verts / 3840 tris；failed=0 |
| Dustmoon 纯球面（实验 A） | 256 chunks；failed=0；表面连续 |
| Foundry-1 20 km 动态 | 512 chunks 起，streaming 时 gaps 存在；稳定后 2001/2001 |

结论（P0）：

1. **网格索引/顶点本身没有越界或空数组**：所有测试 `failed=0`，`tris/verts` 与 `GridRes` 预期一致。
2. **静止时没有持续重建**：稳定后 `updates/frame=0`，`queue=0`，`pending=0`。
3. **动态 LOD 在地面确实达到 level 16**；固定 level 5 只有 196 km 块，视觉粗是预期，不是 LOD 失效。
4. **Dustmoon unlit/flat 测试表面连续**，没有“缺块”证据；Foundry-1 的蓝/暗块更像水面/陆地/壳层颜色与低 LOD 采样边界。
5. 固定 level 5 的 FPS 低于动态近地，是因为 6144 个块全部保留且全部可见；不代表动态 LOD 更新仍在进行。

剩余待查：

- 水下/海面与 PQS 陆地边界在低 LOD 的矩形色块（重点，`PLAN-T28/T33`）。
- 真正缺失三角形若仍出现，优先用 `-CosmFlatColor -CosmUnlitTerrain` + `-CosmNoOcean` 对照；目前未复现 failed mesh。
- 高 LOD 固定等级（6/7）成本较高，需单独测试。

## 5. 近地性能优化（2026-12-01）

默认参数改为：

```text
GridRes = 32
MaxLODLevel = 15
SplitDistanceFactor = 2.25
```

三者的关系：

- GridRes 翻倍 → 每个 Chunk 边长翻倍；
- MaxLODLevel 减 1 → 世界采样密度不变；
- SplitDistanceFactor 减半 → 近地高细节覆盖半径不变；
- 结果：三角形数量基本不变，Chunk 组件/draw call 数约降到 1/4。

同时：

- `ComputeQuadCenterUniM` 缓存每个 Quad 的高度，避免每帧为 Quadtree 节点采样噪声。
- shell 覆盖阈值同时按星球半径和 `GridRes` 缩放；Foundry-1 540 块即可隐藏 shell。
- 未降低地平线剔除阈值：在 5 km 高度启用会把根面全部误剔除，需先修 focus 坐标一致性。

Foundry-1 4.9 km AGL 实测：

```text
chunks=540
vis=540
verts=661500
tris=1244160
maxL=15
noSection=0
boundsBad=0
failed=0
updates/frame=0
FPS 187–205 @1600×900
```

对比优化前：

```text
chunks≈2001
tris≈1.28M
FPS≈35
```

优化主要来自：draw call/组件数下降、LOD 高度采样缓存、shell 更早隐藏。

## 6. 落地抖动与浮动原点（2026-12-01）

新增诊断：

```text
-CosmLandingLog   记录触地前后 8 s 的 body-relative 位置/速度、
                  相机世界位置、planet actor 位置、origin/rebase 统计
-CosmOriginLog    每秒记录 world origin、universe origin、frame drag
```

结论：

1. **Frame drag 正常**：着陆后 `vesselWorld` 与 `camWorld` 保持不变，
   `stepCm=0.0000`，相机步进 < 0.05 cm；PQS `updates/frame=0`。
2. **世界原点 rebase 在地面不应触发**：触地时如果 world origin 正好跨过
   阈值，`SetNewWorldOrigin` 会在同一帧移动所有 actor；近地相机对任何
   actor/mapping 偏差都非常敏感。现在 `SurfaceClearanceM < 10 km` 时禁止
   rebase，阈值提高到 50 km，触地前不再移动世界原点。
3. **PQS 不再通过 `ToUniverseM(FocusWorld)` 取焦点**：原写法会把 SOI 天体
   本帧的轨道位移（30–100 m/帧）叠加到焦点上；在地面这已经接近 L2 split
   阈值，会随帧率产生 LOD 翻转。现在用
   `PlanetUniM + (FocusWorld - PlanetWorld)`，两者共享同一 origin，差值
   是稳定的 body-relative 位置。
4. **Origin 由 Orbit tick 驱动**：`UCosmOrbitSubsystem::Tick` 在
   `PushToActors` / `FeedFrameAnchor` 之后调用
   `UCosmOriginSubsystem::TickAfterOrbit`，避免 Core 子系统先 tick 时用
   上一帧天体位移做 frame drag。
5. **PQS 组件改到 `TG_PostUpdateWork`**：四叉树在 Orbit/Origin 之后运行，
   看到的 planet/focus 变换属于同一帧状态。
6. **Chunk 上传改用 planet-relative 定位**：`SetRelativeLocation((CenterUniM -
   PlanetUniM)*100)`，不再在 frame drag 之后用 `ToWorldCm`；否则新流进来的
   块会比已有地形偏移一帧行星位移，形成流式前沿 pop。

30 FPS 实测（Foundry-1 2 km 投放，`t.MaxFPS 30`）：

```text
落地后 chunks=584 vis=546
updates/frame=0
vessel step=0.0000 cm
camera step=0.000–0.044 cm
rebase 只发生在进入近地前的初始化阶段
```

## 7. 低空接缝与物理接触层（2026-12-01）

### 7.1 22 km 以下接缝

两个独立原因：

1. **shell 在低空仍然显示**。`CosmVis` 日志显示 24.4 km 时
   `shell=1`，直到约 8 km、PQS 达到 500 块才隐藏。shell 本身内缩
   30 km，但它的低分辨率表面会从 PQS 前沿的缝隙中露出，形成大块
   不匹配区域；隐藏时又会在约 8 km 产生一次 pop。
   现在 `AltitudeM < 30 km` 时，PQS 达到 64 块即隐藏 shell；
   Foundry-1 实测 24.4 km 已经 `shell=0`。

2. **垂直 skirt 形成亮色斜墙**。已知的 2:1 邻居由 `FanEdge` 密封；
   旧逻辑仍在粗/未知边加 2–6 m 竖直裙边，近地相机把它看成亮色斜墙。
   现在仅对未知边使用 **0.75 m 水平 flange**（抬高 2 cm，属性与
   上边缘一致），不再生成竖直墙；`-CosmNoSkirts` 可完全关闭。
   碰撞块不加任何 flange。
   `SplitHysteresis` 同时从 1.35 提高到 1.8，减少贴地移动时的
   split/merge 翻动。

### 7.2 物理层与显示层

原来的落地接触点固定为 `GroundRadius + 40 m`，而火箭模型最低点
在 root 下方约 13 m，所以模型实际悬浮约 27 m。

现在：

```text
GroundContactClearanceM = -LowestPartZ + 0.5 m
```

接触仍使用解析高度场；`-CosmLandingLog` 里的 line trace 只用于
诊断（`traceDelta` 是碰撞网格与高度场的差），不再驱动接触半径。
曾试过用 trace 命中点作为接触面，但贴地时命中会在不同 chunk 之间
跳变，反而把飞船弹到 148 m，已回退。

实测 Foundry-1：

```text
旧：agl = 39.8 m（root），模型悬浮约 27 m
新：agl = 13.5 m（root），模型底部约 0.5 m
traceDelta ≈ -0.31 m（仅诊断）
```

QA 入口：

```text
-CosmHoldAlt=<km>   把飞船悬停在离地指定高度
-CosmLookDown       初始相机俯视
-Scenario hold8     8 km AGL，隐藏 shell
-Scenario hold22    22 km AGL，隐藏 shell
```

## 7.1 性能回归（2026-12-09）

- PQS 已接入 tick/quadtree/build queue/chunk build/upload/collision/neighbor/evict 指标。
- `CosmFoundry.Performance.PQSSmoke` 在 10 km 动态 LOD 通过。
- PERF-007：dynamic + 固定 LOD 4/6 通过；LOD 8+ 在 10 km 下 chunk 数过大，暂不作为门禁。
- PERF-008：100/50/10 km 动态下降 3/3 通过。
- 全量编辑器 62/62、玩法基线 17/17；场景详见 [性能测试计划](../../../Tests/PerformancePlan.md)。

## 8. PQS 问题清单（A–D）

| 问题 | 根因 | 状态 | 证据 |
|---|---|---|---|
| A. 相邻块 LOD 不一致 | 期望叶 vs 显示叶不一致；缓存块 fanning 过期 | 部分修复 | `DisplayLeaves` + `MaybeRebuildNeighborEdges`；同面测试通过 |
| B. 浮点精度不足 | 地心大坐标直接进 float | 已解决 | 块中心相对 float 顶点；double 中心 |
| C. 高度函数不连续 | 块局部坐标/噪声输入不一致 | 已解决 | 高度只依赖全局单位方向；面边测试通过 |
| D. LOD 切换不稳定 | 滞回集合每帧重置，分支不可达 | 已修复 | `PrevSplitNodes` + `SplitHysteresis` 测试 |

## 9. 仍存在的风险

1. **跨面未对齐层级**：差 1 级且 `GridRes` 为偶数时已 fan；fallback 层级差超过 `GridRes` 覆盖范围或奇数分辨率时回退 skirt。
2. **EVA 地表交互**：角色通过高度采样步行，障碍物碰撞和水下移动待实现。
3. **fallback 碰撞范围**：只覆盖焦点 50 km 内；极远 fallback 仍无碰撞，依赖高度场/远处不需要。
4. **水面/水文**：PQS 海洋球与地形水、local tile 水文尚未统一。
5. **精确碰撞成本**：高 LOD 可见块多时，碰撞 cook 成本需测量。
6. **实际飞行未回归**：几何测试通过，但尚未在 C481 上完成 100 km→地面全程目视验收。
7. **大 teleport 后的首次 rebase**：焦点刚切换/传送时 `SetNewWorldOrigin` 可能有一帧没有移动新焦点；近地已禁止 rebase，轨道 teleport 仍需处理。
8. **默认无 skirt**：已知邻居由 fanning 密封，但极端流式前沿若邻居完全未知，可能出现细裂缝；`-CosmSkirts` 可回滚。

## 10. 验证基线

| 项 | 结果 |
|---|---|
| 构建 | Succeeded（C: 镜像，`CosmFoundryEditor`） |
| 自动化 | 13/13 passed |
| 本模块测试 | 8/8 passed |
| 实际飞行 | 待做（PLAN-M01/M02/M05） |

## 11. 下一里程碑

**M2：PQS 地表可用**

1. 统一 PQS 水面（PLAN-T15）。
2. 实测 100 km→地面→低空巡航，记录裂缝/抖动（PLAN-T16）。
3. 复跑 PQS 地表 EVA 的视角和坡面验收（PLAN-T17）。
4. 跨面 fanning 已覆盖 2:1/偶数 GridRes；继续观察未对齐层级回退 skirt 的实际表现。

验收：

```text
- 立方体面边界（含差 1 级）无可见裂缝
- 近地 LOD 切换无闪烁
- 着陆/低空飞行无整体抖动
- 视觉与碰撞在同一位置给出同一高度
```

## 12. 相关文档

- [需求](REQUIREMENTS.md)
- [技术设计](DESIGN.md)
- [开发任务](TASKS.md)
- [测试用例](TESTS.md)
- [模块索引](../README.md)
- [架构总览](../../ARCHITECTURE.md)
