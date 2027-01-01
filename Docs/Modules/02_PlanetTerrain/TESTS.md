# 02 · Planet & Terrain — 测试用例

> 自动化命名：`CosmFoundry.Planetary.<Behavior>`（殖民地区块网格 P0 使用 `CosmFoundry.Colony.HexGrid.*`）
> 历史基线：本模块 13 项自动化 + 3 项区块网格测试；全局 47 项通过（2026-12-07）

## 旋转地表与接管条件

- PLAN-COLL-01 · `CosmFoundry.Planetary.CollisionReadiness`。核对 60/240 Hz 下的偏心点自转、冻结与零时间步。在真实烘焙的相邻三角形上检查径向距离、空角、共享边和仅查询网格。见[核对记录](../../Verification/PQS_INTEGRATION_2027-01-01.md)。

## 星球生成与调参

`CosmFoundry.PlanetLab.StockClimate` 对 Foundry-1 和 Ceria 各采样 65,536 点，输出群系数量、生成与采样耗时，检查窗口覆盖、跨经线连续性、固定种子重放、雨影、雪线及材质载入。运行 `./Scripts/Test/RunTests.cmd -RenderedGame -TestFilter CosmFoundry.Rendered.SurfaceAudit` 查看 `G4_Foundry-1_2m.png`、90 m 连续帧和高空对照。检查日志中是否出现 `M_SurfaceDetail` 着色器编译错误。

运行 `python Scripts/Test/MeasureSurfaceFrames.py` 读取渲染测试生成的原图，需要 NumPy 与 Pillow。每颗星各比较 12 个连续帧的平均亮度变化、最大帧间平均绝对误差和亮度变化超过 8 级的像素比例。对母星 2 m 固定视点再查直线暗缝，在横向或纵向相距 3 像素的亮度差超过 12 级时按方向投票，共线点正反票数之差的绝对值超过对应边长的一半时返回非零。此判据仅用于该固定样点，其他位置的正常地物边缘也可能触发。

运行 `./Scripts/Test/RunTests.cmd -TestFilter CosmFoundry.PlanetLab`。LayerIsolation 检查分层控制、海岸和噪声边界。ImpactRelief 检查关坑与坑深。Coverage 比较预览与运行时，抽查海洋比例、候选地块和重着色。Document 检查预设、撤销、导出、备份、外部改动与旧版兼容。完整回归和离屏截图见 [Planet Lab](../../Design/PLANET_LAB.md)。

## 1. 自动化

| ID | 测试 | 覆盖 | 状态 |
|---|---|---|---|
| PLAN-A01 | `CosmFoundry.Planetary.ChunkSeamSameLod` | 同 LOD、同面相邻块的共享边顶点世界坐标 | PASS |
| PLAN-A02 | `CosmFoundry.Planetary.ChunkSeamCoarseFine` | 细块边 fan 到粗块弦 | PASS |
| PLAN-A03 | `CosmFoundry.Planetary.CubeFaceHeightContinuity` | +X/+Y 面共享立方体边的方向与高度 | PASS |
| PLAN-A04 | `CosmFoundry.Planetary.SplitHysteresis` | 未分裂/已分裂的 split/merge 阈值 | PASS |
| PLAN-A05 | `CosmFoundry.Planetary.CollisionMatchesVisual` | 视觉与碰撞顶点/三角形完全一致 | PASS |
| PLAN-A06 | `CosmFoundry.Planetary.CubeFaceSeamCoarseFine` | +X/+Y 面共享边、差 1 级 fine fan | PASS |
| PLAN-A07 | `CosmFoundry.Planetary.CubeFaceSeamSameLod` | 同 LOD 跨面共享边顶点重合 | PASS |
| PLAN-A08 | `CosmFoundry.Planetary.ChunkSeamGrid2x2` | 2×2 同 LOD 网格四向边界 | PASS |
| PLAN-A09 | `CosmFoundry.Planetary.NeighborRebuild` | `DisplayLeaves` 变化触发重建/不重建 | TODO |
| PLAN-A10 | `CosmFoundry.Planetary.VertexPrecision` | 高 LOD 块局部坐标范围与 float 误差 | TODO |
| PLAN-A11 | `CosmFoundry.Planetary.ChunkPlacementWhilePlanetMoves` | 异步构建、新块上传及边重建期间移动行星，比较跨面边和碰撞组件中心 | PASS |
| PLAN-A12 | `CosmFoundry.Planetary.PqsShellAltitudeHandoff` | 预热高度、下降交接、上升滞回、可见覆盖丢失时恢复球壳 | PASS |
| PLAN-A13 | `CosmFoundry.Baseline.LandingAndEva` | 共享世界出舱时保持 PQS，步行高度与行星采样一致 | PASS（2026-12-05，无渲染和离屏渲染） |
| PLAN-A14 | `CosmFoundry.Colony.HexGrid.Stability` | 同频重建确定、单元数、12 个五边形、面积和=球面积 | PASS |
| PLAN-A15 | `CosmFoundry.Colony.HexGrid.Neighbors` | 邻接对称、边数=角点数、无自环 | PASS |
| PLAN-A16 | `CosmFoundry.Colony.HexGrid.Lookup` | 中心/随机方向/角点查询与暴力最近中心一致 | PASS |
| PLAN-A17 | `CosmFoundry.Performance.PQSSmoke` | 10 km 动态 PQS：quadtree/build queue/chunk build/upload/collision/neighbor 指标 | PASS |
| PLAN-A18 | `PERF-007` / `PERF-008` 矩阵 | 固定 LOD 4/6；100/50/10 km 动态下降；均由 runner variants 执行 | PASS |
| PLAN-A19 | `CosmFoundry.Flight.MapFocusAndPresentation` | 地图行星预览复用真实 `FarShell` 全球网格：激活时按地图缩放显示、关闭后恢复 `x1` 比例与真实位置；`TAB` 飞行器焦点与逃逸轨道 Tick | PASS（2026-12-26，`-Game`） |
| PLAN-A20 | `CosmFoundry.Planetary.LunarMorphology` / `CosmFoundry.Planetary.PbrMaterial` | Dustmoon `LunarCrater`：简单/复杂坑 16 km 过渡、深度/缘高比随直径递减、平底/中央峰/阶地剖面、月海/高地场范围与双峰分布；PBR 母材质默认启用（`cosm.Planet.PbrMaterial=1`）加载/UV1–UV3 请求/自定义与缺失回退/cvar 0 回退到单面 `M_Cosm_Terrain_VertexColor` 契约 | PASS（2026-12-26，Editor 239/239、Rendered 10/10（默认 PBR=1）；见 [光照与月面验证](../../Verification/LIGHTING_AND_LUNAR_MORPHOLOGY_2026-12-26.md)） |
| PLAN-A21 | `CosmFoundry.Rendered.SkyAudit` | 银河加法穹顶 90→190 km 平滑淡入（85–250 km 9 档截图）、太阳 1.6° HDR 圆盘/光晕与恒星光球视角同步、100000x 变速期间太阳/光照对齐（≤0.0022°）与白昼/夜间曝光 look（-2.10/-4.10） | PASS（2026-12-27，Editor 239/239、Baseline 29/29、Flight 67/67、Rendered 11/11；见 [天空与手动操控验证](../../Verification/SKY_AND_MANUAL_CONTROL_2026-12-27.md)） |

### PLAN-A01 细节

- 构造 `UPlanetDefinition`（R=2,000 km、无海洋）+ FBM 噪声 sampler。
- 构建 `Face0 / Level6 / X20,Y20` 与 `X21,Y20`，`GridRes=8`，关闭 skirt/backface。
- 对共享边 9 个顶点比较 `Center + Vertex/100`。
- 断言最大误差 < 0.05 m（实际应远小于，阈值覆盖 float 相对误差）。

### PLAN-A02 细节

- 粗块 `Level6 / (20,20)`，细块 `Level7 / (42,40)`（粗块东边的南半）。
- 细块 `WestA=WestB=6`，开启 fanning，关闭 skirt。
- 对细块西边每个顶点，求到粗块东边折线的最短距离。
- 断言 < 0.05 m。

### PLAN-A06 细节

- 粗块 `Face0 / Level5 / (31,16)`，细块 `Face2 / Level6 / (32,63)`。
- `+X` 面东边与 `+Y` 面北边是同一条立方体边；细块 `NorthA/B=5`。
- 对细块北边每个顶点，求到粗块东边折线的最短距离。
- 断言 < 0.05 m。

### PLAN-A05 细节

- 同一 Quad、同 `GridRes=8`、同 `Neighbors`。
- 视觉用 `bMaterialTwoSided=true`、`bAddSkirts=false`。
- 碰撞用 `CosmBuildChunkCollisionMesh`。
- 断言顶点数、三角形数、每个顶点、每个索引完全一致。

### PLAN-A11 细节

- 在临时世界使用实际 PQS worker 和上传路径，先完成 `+X` 东边块，再提交 `+Y` 北边块，并在上传前移动行星。
- 比较 `+Y` 块的视觉与碰撞组件中心，以及两个块的跨面共享边顶点。容差沿用接缝用例的 5 cm。
- 在第二次位移后重建 `+Y` 块，重复同样的空间一致性检查。
- 修复前日志 `Saved/Logs/Tests-20261203-234243.log` 记录首次上传后接缝误差 `13152.946 cm`、重建后 `19949.937 cm`，两次均触发视觉与碰撞中心断言。
- 修复后 `Saved/Logs/Tests-20261203-235244.log` 记录两次接缝误差均低于 5 cm，视觉与碰撞中心通过同一容差检查。全量 29 项通过，其中本用例伴随临时世界初始化的 `CosmVis` 诊断警告。

## 2. 多星球实机巡测（2026-12-01）

启动：

```powershell
& "E:\UE\UE_5.8\Engine\Binaries\Win64\UnrealEditor.exe" `
  "C:\uep\CosmFoundry\CosmFoundry.uproject" `
  -game -windowed -ResX=1280 -ResY=720 -nosplash -NoSound -CosmInfiniteFuel `
  -CosmPlanetTour
```

或单天体快速探针：

```powershell
... -CosmStartBody=Vesper -CosmStartAlt=80
```

控制台/QA 命令：

```text
CosmOrbitBody <BodyName> <AltitudeKm>
```

结果摘要：

| 天体 | 结果 |
|---|---|
| Foundry-1 | 120 km 轨道 shell → 20 km PQS 接管 → 4.1 km 着陆；未做固定样点复测 |
| Dustmoon | 90 km → 1 km 着陆；近地出现矩形 LOD/接缝网格，待查 |
| Ceria | 80 km → 20 km；样点为海洋，只能验证海面 |
| Vesper | 80 km 发现 hex shell + 仲裁错误；修复后 PQS=341、shell=0；2 km 表面平滑 |

已修复的实机问题：

- Vesper 80 km 仍以 Ceria 为详细星球（SOI/飞船父体仲裁）。
- 小半径天体固定 2000 块阈值导致 hex shell 永不隐藏。

## 3. 固定 LOD 排查（2026-12-01）

启动：

```powershell
... -game -windowed -CosmInfiniteFuel `
  -CosmFixedLOD=5 `
  -CosmStartBody=Foundry-1 -CosmStartAlt=80
```

运行时切换：

```text
CosmFixedLOD 5     # 固定 level 5
CosmFixedLOD -1    # 恢复动态
```

检查项与结果：

| 检查项 | 观察 |
|---|---|
| Quadtree 邻接 | 六个面全部展开到 level 5；`chunks=6144 vis=6144`，全部叶节点同级 |
| LOD Split/Merge | 固定模式跳过距离判定/horizon cull/2:1 约束；chunks 到达 6144 后稳定，无 split/merge 震荡 |
| 边界索引生成 | 新增 `CubeFaceSeamSameLod`、`ChunkSeamGrid2x2`；同面/跨面同 LOD 边顶点 < 5 cm |
| Chunk 更新时序 | 从 1296 → 2288 → 3136 → 3920 → 4656 → 6144，达到满额后保持；shell 在 >2000 块后隐藏 |

固定 level 5 截图未看到明显裂缝；但 level 5 本身很粗，不能替代高 LOD 视觉验收。

## 4. 网格完整性诊断（2026-12-01）

新增诊断开关：

```text
-CosmFlatTerrain     纯球面，高度=0
-CosmFixedLOD=0      六个面各一个 chunk
-CosmUnlitTerrain    无光照顶点色
-CosmFlatColor       顶点色全部白色
-CosmNoOcean         隐藏海洋球
```

新增运行时校验：

```text
bValidateChunkMesh
  - 顶点数 >= (GridRes+1)^2
  - 索引数是 3 的倍数且 >= 6*GridRes^2
  - 索引全部在 [0, Vertices.Num())
  - Normals/UVs/Colors/Weights 数量一致
  - 顶点非 NaN/Inf
```

结果：

| 场景 | 数据 |
|---|---|
| Foundry-1 固定 level 5，80 km | 6144/6144 chunks；failed=0；满额后 updates/frame=0 |
| Foundry-1 动态地面，4.9 km AGL | 2001/2001 chunks；minL=2 maxL=16；failed=0；updates/frame=0 |
| Dustmoon 20 km 动态 | 1073 chunks；maxL=8；failed=0；unlit 表面连续 |
| Dustmoon 固定 level 0 | 6 chunks；2166 verts / 3840 tris；failed=0 |
| Dustmoon 纯球面 | 256 chunks；failed=0；表面连续 |

结论：

- 没有发现索引越界、空顶点数组或持续重建。
- 关闭动态 LOD 后仍然“块状”的观感，优先转向：
  1. 海面/陆地顶点色与低 LOD 采样；
  2. 海洋球与 PQS 的交叠；
  3. 壳层在流式早期透出。
- 用 `-CosmNoOcean -CosmUnlitTerrain -CosmFlatColor` 可区分“空洞”与“蓝色水面”。

## 5. 性能与隔离复测（2026-12-01）

优化后 Foundry-1 4.9 km AGL：

```text
GridRes=32 MaxLOD=15 SplitDistanceFactor=2.25
chunks=540 vis=540
verts=661500 tris=1244160
noSection=0 boundsBad=0 failed=0
updates/frame=0
FPS 187–205 @1600×900
```

对比优化前：

```text
chunks≈2001 tris≈1.28M FPS≈35
```

隔离开关验证：

```text
-CosmNoShell             shell 不再参与
-CosmWireframe           引擎 WireframeMaterial，表面连续
-CosmNoOcean             隐藏海洋球
-CosmUnlitTerrain        无光照
-CosmFlatColor           顶点全白
```

Wireframe 结果：540 chunks，`tris=2488320`（单面材质复制背面），表面连续，无缺块。

水面分类检查：`CosmTerrainQuad.cpp` 中 `bWater = H < SeaLevel` 是**逐顶点**判断，不是按 Chunk 中心；低 LOD 的块状海岸线来自顶点色插值/采样密度，不是整块水体翻转。

## 6. 落地抖动/浮动原点复测（2026-12-01）

命令：

```powershell
.\LaunchGame.cmd -Scenario drop
# 或
UnrealEditor.exe <project> -game -windowed \
  -CosmStartBody=Foundry-1 -CosmStartAlt=2 \
  -CosmLandingLog -CosmOriginLog -ExecCmds="t.MaxFPS 30"
```

判定：

```text
触地后 Vessel stepCm = 0.0000
相机 stepCm < 0.05
CosmTerrainStats updates/frame=0
近地无 CosmOrigin: rebase
```

30 FPS 实测：

```text
chunks=584 vis=546 noSection=0 boundsBad=0 failed=0
vessel stepCm=0.0000
camera stepCm=0.000–0.044
```

同时验证：`-CosmOriginLog` 每秒打印 world origin / universe origin /
frameDrag；`-CosmLandingLog` 打印触地前后 8 s 的 body-relative 状态和
planet actor 世界位置。

流式上传统一性：`noSection=0`、`boundsBad=0`、`failed=0`；落定后
`updates/frame=0`。视觉与碰撞块都使用 planet-relative 定位，不再在
frame drag 之后用新 origin 放置。

## 7. 低空接缝/物理层复测（2026-12-01）

```powershell
.\LaunchGame.cmd -Scenario hold8
.\LaunchGame.cmd -Scenario hold22
```

判定：

```text
22 km：shell=0，PQS 单独接管；无 shell/PQS 大块接缝
8 km ：无 shell 隐藏 pop；wireframe 表面连续
视觉块默认无 skirt；-CosmSkirts 可回滚
```

落地接触：

```text
旧的 agl = 39.8 m（root，模型悬浮约 27 m）
新的 agl = 13.6 m（root，模型底部约 0.5 m）
traceHit=1，traceDelta ≈ -0.31 m（碰撞网格 vs 高度场）
```

flat white + wireframe 对照：去掉 skirt 后，原来的亮色斜墙消失；
`noSection=0 boundsBad=0 failed=0`。

## 8. 手工验收

| ID | 场景 | 步骤 | 期望 |
|---|---|---|---|
| PLAN-M01 | 纯 PQS 降落 | `-game -windowed -CosmPqsOnly`，从 100 km 降到地面 | 无 tile 接管；无块状裂缝；无整体抖动 |
| PLAN-M02 | 低空巡航 | 离地 1–10 km 水平飞行 | LOD 切换不闪烁；边界无暗缝 |
| PLAN-M03 | 地表着陆 | 着陆到山坡/海岸 | 船体不穿地；接触弹簧稳定；相机不穿山 |
| PLAN-M04 | 共享地表 | `CosmFoundry.Baseline.CrossWorldFlight` | 进入大气和离开地表时世界、飞船实例与 ID 均不变 |
| PLAN-M05 | 立方体面边界 | 飞到面边界（如赤道/经线切换） | 无可见裂缝/高度跳变 |
| PLAN-M06 | 海洋 | 海岸/海面低空 | 海面平整；水下地形不穿出 |
| PLAN-M07 | 长时间悬停 | 在阈值高度悬停 60 s | 不出现 split/merge 闪烁 |

## 9. 日志断言

```text
CosmVis <planet> dist=... alt=... pqs=1 chunks=... vis=...
CosmPqs: alt=... agl=... ground=... landed=... frozen=... chunks=...
CosmTouchdown: PQS landing ...
```

检查：

- `chunks` 不应在阈值附近持续大幅震荡。
- `frozen=1` 只应出现在着陆静止状态。
- 不应出现 `CosmSeamless: handoff PQS -> local tile`（默认 PQS-only 下）。

## 10. 性能检查

| 指标 | 采集方式 | 目标 |
|---|---|---|
| 单块生成时间 | `CosmBuildChunkMesh` 外部计时/Unreal Insights | GridRes=16 约 0.3 ms |
| 每帧构建数 | `ChunksBuiltPerFrame` / 日志 | 不造成明显卡顿 |
| 可见块数 | `CosmVis` | 近地数百级，随 LOD 收敛 |
| 碰撞 cook 时间 | `bUseAsyncCooking` / Insights | 不阻塞游戏线程 |

## 11. 缺口

1. 没有实际的“飞行接缝”自动化；当前是纯几何测试。
2. 跨面测试覆盖了 2:1/偶数 `GridRes`；未覆盖 fallback 层级差 >4 的回退 skirt 情况。
3. 没有 `DisplayLeaves` 重建路径的单元测试（依赖 world/组件）。
4. 没有性能基线测试；0.3 ms/块是开发机经验值。

## 12. 异步块定位复验

在编辑器 `-game` 和本轮新生成的 Win64 Development 包分别传入以下参数。两边都走默认飞行路径，保留球壳、海洋和材质。先用 2 km 投放检查近地流式加载和触地，再用 `-CosmStartAlt=22` 检查 30 km 以下的 PQS 过渡。

```text
-windowed -ResX=1280 -ResY=720 -NoSplash -NoSound
-CosmStartBody=Foundry-1 -CosmStartAlt=2 -CosmLookDown
-CosmLandingLog -CosmOriginLog -ExecCmds="t.MaxFPS 30"
```

- 观察近摄像机的地形块和地平线，记录是否有整块位移、裂缝或着陆抖动。实飞跨面时使用动态 LOD，观察共享边上的粗细过渡。`PLAN-A11` 单独验证两个上传批次之间的跨面定位。
- 在 `CosmTerrainStats` 中检查收敛后 `holes=0`、`failed=0`、`noSection=0`、`boundsBad=0`，对照 `CosmLanding` 的 `stepCm`、`camStepCm` 和 `traceDelta`。`traceDelta` 仍用于比较碰撞网格和解析高度场。
- 新包从 `Windows/CosmFoundry.exe` 启动 Demo，检查窗口标题、HUD、地面和银河天空。核对 Pak/IoStore 中的 `VertexColorMaterial` 与 `EmissiveTexturedMaterial`，搜索烘焙日志和运行日志中的 `SkipPackage`、`Failed to find object`。

编辑器验证记录 `Saved/Logs/QA-PQS-Editor-22km.log` 显示 Foundry-1 在 22 km 投放后触地。落定时 `chunks=702 vis=600`，`noSection=0 boundsBad=0 holes=0 queue=0 pending=0 failed=0 updates/frame=0`，飞船体相对 `stepCm=0.0000` 且 `traceHit=1`。停稳时 `planetMapErrM` 仍在约 400–580 m，采样值与该帧的 `dragM` 一致。该项属于行星 Actor 和原点映射的更新时序，保留为独立复验项。

Win64 Development 包生成于 `Saved/Release/PQS-ChunkPlacement-QA`，烘焙 `/Engine/Maps/Entry`，日志 `Saved/Logs/Package-Development-20261203-235724.log`。`Windows/CosmFoundry.exe` 以等价 Demo 参数启动，英文窗口标题为 `CosmFoundry (64-bit Development PCD3D_SM5)`。Demo 日志记录 `Equator Base ready` 和 `galaxy dome ready`。引擎原生截图位于 `Saved/QA/PQS-ChunkPlacement`，包含启动 HUD、无棋盘格的基地地面和轨道银河。`Saved/Logs/QA-PQS-IoStore.csv` 列出两个目标材质，烘焙与运行日志均未出现 `SkipPackage` 或 `Failed to find object`。桌面控制权限未开放，VAB 到返回基地的交互链未复验。

初次打包版 22 km 投放在 `GPU Scene Lights is stale` 诊断处停止推进。同一引擎诊断见于 v0.2.0 留存日志。单独运行并传入 `-unattended -NoCrashDialog` 后，该诊断仍有记录，投放完成，见 `Saved/Logs/QA-PQS-Packaged-22km-Retry.log`。落定时 `chunks=614 vis=540`，`noSection=0 boundsBad=0 holes=0 queue=0 pending=0 failed=0 updates/frame=0`，飞船 `stepCm=0.0000`、`traceHit=1`，运行按验证时限退出。`planetMapErrM` 约 412 m，与当帧的 `dragM` 一致，打包版也复现了待修的行星 Actor 映射偏差。

## 13. 跨高度 PQS 交接与地面映射

在编辑器 `-game` 和由本轮源码重新烘焙的 Win64 Development 包分别运行。初始生成的 200 km 轨道验证球壳，随后投放到约 109 km 的行星基准面高度并下降。`CosmStartAlt` 参数以本地地形为基准，`CosmVis alt` 以行星基准半径为基准。

```text
-windowed -RenderOffscreen -unattended -NoCrashDialog -NoSplash -NoSound
-CosmStartBody=Foundry-1 -CosmStartAlt=104 -CosmLookDown
-CosmLandingLog -CosmOriginLog -seconds=235 -ExecCmds="t.MaxFPS 30"
```

- `CosmVis` 记录 `pqs=0 shell=1` 的远景、`pqs=1 shell=1` 的预热和 `coverage=1 shell=0` 的接管。接管后检查低于 30 km 时覆盖仍连续。`holes` 在此行表示可见缺口，`CosmTerrainStats` 的同名字段还计入背面待建块。
- `CosmLanding` 检查 `planetMapErrM`、`stepCm` 和 `traceHit`。`traceDelta` 比较网格与解析高度场，仍会反映高度插值和探针所在位置的差异。
- 上升时球壳应在 100 km 恢复，PQS 可工作至 110 km。该高度滞回和覆盖丢失分支由 `PLAN-A12` 覆盖。
- 旧版对照 `Saved/Logs/QA-PQS-Shell-Baseline-104km.log` 在接近 70 km 时仍保持 `shell=1`。

编辑器日志 `Saved/Logs/QA-PQS-Shell-Editor-104km.log` 记录 200 km 的单球壳视图、108.9 km 的重叠，以及 94.994 km 的接管。连续下降跨过 30 km 后，`CosmVis` 仍为 `shell=0 coverage=1 holes=0`。触地后稳定采样为 `planetMapErrM=0.0000`、`stepCm=0.0000`、`camStepCm=0.0000`、`traceHit=1`。`traceDelta` 约 `-1.64 m`，此值比较射线命中与飞船触地使用的解析采样面。

全量自动化日志为 `Saved/Logs/Tests-20261204-003232.log`。31 项通过，两个临时世界用例分别记录了一条 `CosmVis` 诊断警告。

Win64 Development 包位于 `Saved/Release/PQS-ShellTransition-QA`，烘焙并归档日志为 `Saved/Logs/Package-Development-20261204-004122.log`。打包版日志 `Saved/Logs/QA-PQS-Shell-Packaged-104km.log` 记录 94.997 km 接管，跨过 30 km 后仍为 `shell=0 coverage=1 holes=0`。落地后的样本中 `planetMapErrM=0.0000`、`stepCm=0.0000`、`camStepCm=0.0000` 且 `traceHit=1`，`traceDelta` 同为约 `-1.64 m`。

`Windows/CosmFoundry.exe` 启动窗口标题为 `CosmFoundry (64-bit Development PCD3D_SM5)`。`Saved/QA/PQS-ShellTransition` 保存原生 HUD、PQS 基地地面和球壳/银河截图，基地截图采自 `coverage=1 holes=0` 稳定后。`Saved/Logs/QA-PQS-Shell-IoStore.csv` 中核对了 `VertexColorMaterial` 和 `EmissiveTexturedMaterial`，烘焙及这些运行日志中均无 `SkipPackage` 或 `Failed to find object`。
