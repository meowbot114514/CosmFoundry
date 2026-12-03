# 02 · Planet & Terrain — 开发任务

> 状态：TODO / DOING / DONE / BLOCKED  
> 优先级：P0 阻断无缝主路径，P1 影响可用性，P2 优化/扩展

## 1. 已完成

| ID | 任务 | 优先级 | 状态 | 证据 |
|---|---|---|---|---|
| PLAN-T01 | Cube sphere 六面映射 + 统一高度函数 | P0 | DONE | `CosmQuadDir`、`UCosmTerrainSampler` |
| PLAN-T02 | 四叉树动态细分 + horizon cull | P0 | DONE | `CollectLeaves` |
| PLAN-T03 | 2:1 邻居约束 | P0 | DONE | `EnforceNeighborLodConstraint` |
| PLAN-T04 | 边 fanning + skirt | P0 | DONE | `CosmBuildChunkMesh` |
| PLAN-T05 | 块中心相对 float 顶点 | P0 | DONE | `(UniM - Center) * 100` |
| PLAN-T06 | 视觉/物理分离组件 | P0 | DONE | `Mesh` / `CollisionMesh` |
| PLAN-T07 | 修复 LOD 滞回不可达 | P0 | DONE | `PrevSplitNodes` + `CosmShouldSplitQuad` |
| PLAN-T08 | 显示叶集合驱动邻居查询 | P0 | DONE | `DisplayLeaves` |
| PLAN-T09 | 邻居拓扑变化重建 | P0 | DONE | `MaybeRebuildNeighborEdges` |
| PLAN-T10 | 精确碰撞孪生 | P0 | DONE | `CosmBuildChunkCollisionMesh`、`CollisionGridRes=0` |
| PLAN-T11 | 近地飞行默认 PQS-only | P0 | DONE | `bUseLocalTileSurface=false`，`-CosmTileSurface` 回滚 |
| PLAN-T12 | 6 项接缝/碰撞自动化测试 | P0 | DONE | `CosmFoundry.Planetary.*` |
| PLAN-T13 | 跨立方体面 fanning | P0 | DONE | `bAllowCrossFace=true` + `CubeFaceSeamCoarseFine` 测试 |
| PLAN-T14 | fallback 祖先碰撞覆盖 | P0 | DONE | `MaybeBuildCollision` + `CollisionMaxDistanceM` |
| PLAN-T29 | shell 覆盖阈值按半径缩放 | P0 | DONE | 固定 2000 块导致小卫星永远显示 hex shell；已改为 128–2000 |
| PLAN-T30 | SOI/飞船父体仲裁 | P0 | DONE | 修复 Vesper 80 km 仍以 Ceria 为详细星球的问题 |
| PLAN-T31 | 固定 LOD QA 模式 | P0 | DONE | `-CosmFixedLOD=5` / `CosmFixedLOD <Level>`；6 面 6144 块稳定，无 split/merge 抖动 |
| PLAN-T32 | Mesh 校验 / TerrainStats / HUD | P0 | DONE | `failed=0`；稳定后 `updates/frame=0`；HUD `TERRAIN` 行 |
| PLAN-T33 | 海面/陆地颜色块排查 | P0 | TODO | `-CosmNoOcean -CosmUnlitTerrain -CosmFlatColor` 对照，区分水面/陆地/壳层 |
| PLAN-T34 | 近地性能优化 | P0 | DONE | Grid32/L15/Split2.25 + LOD 高度缓存；Foundry 地面 540 chunks，FPS 187–205 |
| PLAN-T35 | `-CosmNoShell` / Wireframe / 逐 Chunk 统计 | P0 | DONE | noSection=0、boundsBad=0；wireframe 表面连续 |
| PLAN-T36 | 水面/陆地低 LOD 颜色改进 | P1 | TODO | 逐顶点分类已确认；需改善低 LOD 海岸线颜色/采样 |
| PLAN-T37 | 落地抖动与浮动原点排查 | P0 | DONE | `-CosmLandingLog`/`-CosmOriginLog`；30 FPS 落地后 vessel step=0，相机 <0.05 cm |
| PLAN-T38 | PQS LOD 去 origin 单帧误差 | P0 | DONE | focus 用 planet-relative 世界差；PQS tick 移到 `TG_PostUpdateWork`；Origin 由 Orbit tick 驱动 |
| PLAN-T39 | 流式 chunk 相对 planet 定位 | P0 | DONE | 视觉/碰撞上传不再用 `ToWorldCm`；避免新块偏移一帧行星位移 |
| PLAN-T40 | shell/PQS 覆盖交接 | P0 | DONE | 高度窗口和可见覆盖控制交接；Foundry-1 实测在约 95 km 接管，跨 30 km 时未恢复球壳 |
| PLAN-T41 | 竖直 skirt 亮色斜墙 | P0 | DONE | 未知边改为 0.75 m 水平 flange（+2 cm），不再生成竖直墙；`-CosmNoSkirts` 关闭 |
| PLAN-T42 | 接地 clearance 与模型统一 | P0 | DONE | `GroundContactClearanceM` 由模型最低点计算；root agl 39.8→13.5 m；接触仍用解析高度场，trace 仅作诊断（trace 驱动接触会弹飞，已回退） |
| PLAN-T43 | 低空裂缝/flange 收尾 | P0 | DOING | `holes=0`；未知边水平 flange；仍需实机确认细裂缝与贴地抖动 |

## 2. 下一步（P0）

| ID | 任务 | 状态 | 依赖 | 验收 |
|---|---|---|---|---|
| PLAN-T15 | PQS 水面/海洋统一 | TODO | 海洋球/地形水 | 水面不出现块状网格；水下地形不穿出海面 |
| PLAN-T16 | 实际飞行接缝回归 | DOING | 构建 | 已完成 Foundry-1/Dustmoon/Ceria/Vesper 初步巡测；仍需固定样点/录屏复核 |
| PLAN-T28 | 近地 PQS 网格/暗面视觉排查 | TODO | 截图/材质 | Dustmoon 近地矩形网格、Foundry-1 低空偏暗；区分 LOD、法线、光照、材质 |

## 3. P1

| ID | 任务 | 状态 | 说明 |
|---|---|---|---|
| PLAN-T17 | EVA 迁移到 PQS | TODO | 新 pawn 或改造 `ACosmSurfaceCharacter`，用 PQS 碰撞/高度/重力；移除 EVA tile 桥 |
| PLAN-T18 | 跨面 UV/材质接缝 | TODO | face-global UV → 连续三平面/世界坐标 UV |
| PLAN-T19 | 自适应 skirt 深度 | TODO | 按局部高度差/坡度决定，不再固定 6 m |
| PLAN-T20 | 碰撞性能测量 | TODO | 统计精确碰撞的三角形数/cook 时间/内存 |
| PLAN-T21 | 四叉树遍历成本 | TODO | 缓存根面中心高度/邻居查询；减少每帧重复 Map 查找 |
| PLAN-T22 | 异步构建取消/超时 | TODO | 叶节点失效后取消 worker；避免销毁时长时间等待 |
| PLAN-T23 | 法线切线基连续化 | TODO | 去掉 `abs(Up.Z)>0.9` 分支造成的着色环带 |

## 4. P2

| ID | 任务 | 状态 | 说明 |
|---|---|---|---|
| PLAN-T24 | 体素/洞穴后端 | TODO | 实现 `GetDensityMeters` + dual contouring |
| PLAN-T25 | RVT/权重材质 | TODO | 使用 `Weights` 做草地/岩石/雪/水混合 |
| PLAN-T26 | 侵蚀/沉积 | TODO | 离线烘焙或运行时长期演化 |
| PLAN-T27 | GPU 驱动细分 | TODO | 保留 CPU 作为权威高度/碰撞 |

## 5. 跨面 fanning 的当前实现

已实现的最小路径：

1. 构建/重建时 `QueryNeighborLevels(..., bAllowCrossFace=true)`。
2. 邻面叶层级通过 `FindQuadForDir` + `FindCoveringLeaf` 查询。
3. `CosmBuildChunkMesh` 只使用层级，把细块边 fan 到自己的 even 顶点弦。
4. 依据：共享立方体边参数线性映射；2:1 时细边跨度为粗边一半；偶数 `GridRes` 下粗边中点是真实顶点。
5. 测试：`CosmFoundry.Planetary.CubeFaceSeamCoarseFine`。

仍未覆盖：

- fallback 层级差超过 `GridRes` 能覆盖的 2^d 对齐（回退 skirt）。
- 奇数 `GridRes`（已向下取偶，但编辑器配置需注意）。
- 跨面 UV/材质接缝（PLAN-T18）。

## 6. 风险

- 跨面 fanning 依赖边长/顶点对齐；改 `GridRes` 或层级约束时要重跑测试。
- 精确碰撞增加 cook 成本；高 LOD 块多时可能卡顿，需要测量后再决定是否分层。
- PQS-only 后 EVA 仍是 tile 桥，用户可能在地面看到 tile/PQS 两套地形；文档必须明确当前边界。
