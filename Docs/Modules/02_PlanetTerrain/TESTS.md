# 02 · Planet & Terrain — 测试用例

> 自动化命名：`CosmFoundry.Planetary.<Behavior>`  
> 当前：8 项自动化（本模块），全部 PASS；全局 13 项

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
| PLAN-M04 | 旧 tile 对比 | `-CosmTileSurface` | 旧路径仍可运行，用于对比 |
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
