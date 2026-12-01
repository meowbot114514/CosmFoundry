# 02 · Planet & Terrain — 需求

> 模块：Planet & Terrain  
> 文档版本：2026-12-01  
> 状态：Beta  
> 关联：`Plugins/CosmPlanetary`、`ACosmPlanetActor`、`UCosmTerrainLODComponent`

## 1. 目标

在 2,000 km 级星球上提供从轨道到地表的连续、无缝、确定性地形：

- 六面体映射球面（cube sphere），避免 UV 球极点畸变。
- 四叉树 LOD，按相机距离动态细分/合并。
- 相邻块边界水密：同 LOD 顶点重合，不同 LOD 有 T-junction 处理。
- 高度函数全局一致：同一个球面方向在任何块、任何 LOD 得到同一个高度。
- 顶点精度足够：近地不抖动，远地不裂缝。
- 视觉层与物理层分离但形状统一。
- 当前阶段使用 **shell + PQS** 两层；近地 tile 层暂时退出飞行主路径。

## 2. 非目标

- 本阶段不做体素/洞穴/悬垂地形（保留 `UCosmTerrainSampler::GetDensityMeters` 扩展缝）。
- 不做侵蚀、沉积、板块运动的时间演化。
- 不在 PQS 上实现完整水文/河流网格；EVA 仍可临时使用 local tile 作为桥。
- 不做 GPU 曲面细分；当前是 CPU 生成 + 异步上传。

## 3. 功能需求

| ID | 需求 | 优先级 | 验收标准 |
|---|---|---|---|
| PLAN-01 | 六个立方体面映射到单位球面，面边界方向连续 | P0 | 共享立方体边的两个面采样同一方向；高度差 < 1e-6 m |
| PLAN-02 | 四叉树按焦点距离细分，最大层级可配置 | P0 | 近地达到 `MaxLODLevel`；远地合并；块数受预算控制 |
| PLAN-03 | 相邻叶节点 LOD 差不超过 1 | P0 | `EnforceNeighborLodConstraint` 收敛；检查不通过时继续分裂粗侧 |
| PLAN-04 | 细分/合并必须有滞回，阈值附近不反复切换 | P0 | 已分裂节点使用 `SplitHysteresis`；纯函数测试覆盖 |
| PLAN-05 | 同 LOD 相邻块共享边顶点世界坐标一致 | P0 | 自动化测试 `ChunkSeamSameLod` 最大误差 < 5 cm |
| PLAN-06 | 细块对粗邻居的边必须 fan 到粗块弦上 | P0 | 自动化测试 `ChunkSeamCoarseFine` 最大误差 < 5 cm |
| PLAN-07 | 邻居拓扑变化后，已缓存块必须重建或补裙边 | P0 | `DisplayLeaves` + `MaybeRebuildNeighborEdges`；不依赖“旧 skirt 永远够用” |
| PLAN-08 | 立方体面边界不能出现可见裂缝 | P0 | 同 LOD 方向重合；差 1 级跨面边 fan 到粗块弦；未对齐层级回退 skirt |
| PLAN-09 | 顶点使用块中心相对的 float 厘米，中心用 double 米 | P0 | 近地局部坐标 < 数 km；无世界坐标大数抖动 |
| PLAN-10 | 物理碰撞体与视觉网格形状统一 | P0 | 默认 `CollisionGridRes=0`，同一 `GridRes`、同一邻居 fanning；`CollisionMatchesVisual` 通过 |
| PLAN-11 | 视觉与物理使用独立组件，可独立流式/开关 | P0 | 视觉 `NoCollision`；碰撞组件隐藏、`BlockAll`；视觉 LOD 切换不直接改物理 |
| PLAN-12 | 近地飞行主路径使用纯 PQS，tile 层不再接管 | P0 | 默认 `bUseLocalTileSurface=false`；`-CosmTileSurface` 仅作回滚 |
| PLAN-13 | 地表水/海洋在 PQS 上可见且不产生块状网格 | P1 | 海洋球或统一海平面；PQS 水下地形不露出水面 |
| PLAN-14 | 碰撞 LOD 与视觉 LOD 在切换时保持一致 | P1 | 视觉块显示/隐藏时碰撞同步；近焦点 fallback 祖先也生成碰撞 |
| PLAN-15 | 高度采样/网格生成可并行且确定性 | P0 | 纯函数、无全局可变状态；相同输入相同输出 |
| PLAN-17 | 可关闭动态 LOD 做固定等级 QA | P1 | `-CosmFixedLOD=<Level>` / `CosmFixedLOD`；六个面全部叶节点同 LOD |
| PLAN-16 | 烘焙全球图/球壳与 PQS 共享同一高度真值 | P1 | 轨道球壳与近地 PQS 地形轮廓一致；缓存可重建 |

## 4. 非功能需求

- **性能**：单块 GridRes=16 的生成约 0.3 ms（开发机）；每帧构建预算可配；异步构建不阻塞游戏线程。
- **内存**：块缓存 LRU 上限 `MaxCachedChunks`；网格池复用。
- **稳定性**：LOD 阈值附近不抖动；异步结果按帧预算上传；销毁时等待 worker。
- **可观测性**：`CosmVis`、`CosmPqs`、`CosmTouchdown` 日志包含高度、块数、可见块数、冻结状态。
- **可测试性**：网格/接缝/滞回/碰撞一致性必须有无 `UWorld` 的纯函数测试。

## 5. 三层结构与当前决策

原三层：

```text
shell（远景球壳）
  → PQS（中近景四叉树）
    → local tile（近地高精度 patch）
```

当前决策（临时）：

```text
shell（远景/流式兜底）
  → PQS（从轨道一直到地面）
```

- 近地 tile 不再参与飞行/着陆主路径。
- `-CosmTileSurface` 可恢复旧路径，仅用于对比/回滚。
- EVA 仍通过 local tile 进入，属于待迁移的临时桥；PQS 上的步行/碰撞是下一阶段任务。

## 6. 依赖与边界

- 上游：`CosmCore`（坐标/时间/原点）。
- 下游：`CosmOrbital`（天体注册/球壳 actor）、Game 层（着陆/EVA/VAB）。
- 禁止：`CosmPlanetary` 依赖 `CosmVessel` 或 Game 层。

## 7. 验收基线

```powershell
.\Scripts\Build\Build.cmd
.\Scripts\Test\RunTests.cmd -TestFilter CosmFoundry.Planetary
```

期望：

```text
ChunkSeamSameLod            PASS
ChunkSeamCoarseFine         PASS
CubeFaceHeightContinuity    PASS
SplitHysteresis             PASS
CollisionMatchesVisual      PASS
```

## 8. 变更记录

| 日期 | 变更 |
|---|---|
| 2026-12-01 | PQS-only 默认；视觉/物理统一；滞回修复；新增 6 项接缝/碰撞测试（含跨面 coarse/fine） |
