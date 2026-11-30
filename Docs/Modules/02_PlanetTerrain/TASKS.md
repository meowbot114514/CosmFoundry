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
| PLAN-T12 | 5 项接缝/碰撞自动化测试 | P0 | DONE | `CosmFoundry.Planetary.*` |

## 2. 下一步（P0）

| ID | 任务 | 状态 | 依赖 | 验收 |
|---|---|---|---|---|
| PLAN-T13 | 跨立方体面边 fanning | TODO | 面邻接表 | 同/差 1 级跨面边无可见裂缝；新增 `CubeFaceSeamFanning` 测试 |
| PLAN-T14 | fallback 祖先碰撞覆盖 | TODO | PLAN-T10 | 近地显示的 fallback 块有碰撞或明确使用高度场接触 |
| PLAN-T15 | PQS 水面/海洋统一 | TODO | 海洋球/地形水 | 水面不出现块状网格；水下地形不穿出海面 |
| PLAN-T16 | 实际飞行接缝回归 | TODO | 构建 | 100 km→地面全程无可见裂缝/抖动；录屏/日志 |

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

## 5. 任务拆分：跨面 fanning

1. 建立 6 个面的边邻接表：`(Face, Edge, Direction)` → `(NeighborFace, Edge, Reversed)`。
2. 对跨面边，把本面边的参数 `t` 映射到邻居面的边参数 `t'`。
3. 在 `QueryNeighborLevels` 中允许跨面查询叶子层级。
4. 在 `CosmBuildChunkMesh` 中按 `t'` 对邻居边的粗顶点位置采样，fan 本面边到同一组世界点。
5. 加 `CubeFaceSeamFanning` 自动化测试：两个面、差 1 级、共享边顶点到粗面折线距离 < 5 cm。

## 6. 风险

- 跨面 fanning 涉及面旋转/镜像，参数映射错误会制造新的裂缝；先写纯函数测试再接渲染。
- 精确碰撞增加 cook 成本；高 LOD 块多时可能卡顿，需要测量后再决定是否分层。
- PQS-only 后 EVA 仍是 tile 桥，用户可能在地面看到 tile/PQS 两套地形；文档必须明确当前边界。
