# 02 · Planet & Terrain — 技术设计

> 状态：Beta  
> 关键代码：  
> `Plugins/CosmPlanetary/Source/CosmPlanetary/Public/CosmTerrainQuad.h`  
> `Plugins/CosmPlanetary/Source/CosmPlanetary/Private/CosmTerrainQuad.cpp`  
> `Plugins/CosmPlanetary/Source/CosmPlanetary/Public/CosmTerrainLODComponent.h`  
> `Plugins/CosmPlanetary/Source/CosmPlanetary/Private/CosmTerrainLODComponent.cpp`

## 1. 数据流

```text
UPlanetDefinition
  ├── RadiusMeters / SeaLevelMeters / bHasOcean
  ├── SurfaceProfile（高度色带、噪声层、海洋球开关）
  └── Shape / DetailNoiseStack
        ↓
UCosmTerrainSampler
  └── GetHeightMeters(LocalUnitDir) -> double 米
        ↓
FCosmQuadId (Face, Level, X, Y)
  ├── CosmQuadDir(Face, U, V) -> 单位方向
  └── CosmLODComponent 四叉树
        ├── CollectLeaves / EnforceNeighborLodConstraint
        ├── QueryNeighborLevels（按边分两半）
        ├── CosmBuildChunkMesh（视觉）
        └── CosmBuildChunkCollisionMesh（物理，同一几何）
              ↓
        FCosmChunkMeshData
          ├── Vertices: 块中心相对 cm (float)
          ├── Normals / UV / Colors / Weights
          └── Triangles
              ↓
        UProceduralMeshComponent
          ├── Mesh（NoCollision）
          └── CollisionMesh（BlockAll，隐藏）
```

## 2. Cube Sphere 与高度一致性

### 2.1 方向映射

```cpp
FVector CosmQuadDir(uint8 Face, double U01, double V01)
{
    const FCosmFaceBasis& B = GFaceBasis[Face & 7];
    const FVector CubePoint =
        B.Normal + (2*U01 - 1)*B.TangentU + (2*V01 - 1)*B.TangentV;
    return CubePoint.GetSafeNormal();
}
```

六面基向量保证：共享立方体边的两个面，用各自的 `(U,V)` 参数化得到同一个三维方向（浮点 ULP 级差异）。

### 2.2 高度函数

```text
H = Sampler.GetHeightMeters(unit_dir)
P = PlanetUniM + unit_dir * (Radius + RenderH)
```

高度只依赖单位方向，不依赖块、LOD、局部坐标。因此：

- 同一个方向在任意块得到同一个高度。
- 同 LOD 共享边顶点世界坐标一致。
- 不同 LOD 的高度差只来自“粗块直线弦 vs 细块采样点”，由 fanning 处理。

### 2.3 海洋

- `bHasOcean && !bUseOceanSphere`：水下顶点被压到 `SeaLevelMeters`，作为平面海面。
- `bUseOceanSphere`：保留水下地形，另建平滑海洋球。
- fanning 时使用 **渲染高度** 而不是原始高度，避免水陆混合边上出现绿色薄片。

## 3. 四叉树与 LOD

### 3.1 细分

```text
ShouldSplit(Quad) =
    FocusDistance < QuadArc * SplitDistanceFactor
        * (WasSplitLastFrame ? SplitHysteresis : 1)
```

- `QuadArc = (π/2) * R / 2^Level`。
- 近地时逐级细分到 `MaxLODLevel`（默认 16，约 48 m 块）。
- 远地/horizon cull 时合并。

**已修复的 Bug（问题 D）**：原实现每帧先 `SplitNodes.Reset()`，再在 `ShouldSplitQuad` 里查询 `SplitNodes`。被查询的节点永远不在当前帧集合里，`SplitHysteresis` 实际从未生效，阈值附近会 split/merge 反复切换。现在：

```text
PrevSplitNodes = MoveTemp(SplitNodes);
SplitNodes.Reset();
... CollectLeaves 使用 PrevSplitNodes 判断是否已分裂 ...
```

### 3.2 2:1 邻居约束

`EnforceNeighborLodConstraint` 迭代分裂粗侧，直到相邻叶节点 LOD 差 ≤ 1。跨立方体面时用 `bAllowCrossFace=true` 把边界点投影到相邻面查询。

### 3.3 邻居层级查询

每条边分两半（A/B），因为一个 `Level+1` 块可能只覆盖粗边的一半。`QueryNeighborLevels` 在每半采样 3 个点，取最大邻居层级。

### 3.4 边 fanning

对每条边、每个半段：

```text
Diff = Quad.Level - NeighborLevel
Step = 1 << Diff
把 Step 之间的中间顶点 lerp 到两端顶点连线上
```

效果：细块边界收敛到粗块实际渲染的弦，消除 T-junction。顶点位置、法线、颜色、权重都做 lerp，避免几何缝合但着色仍有缝。

### 3.5 Skirt

- 邻居未知（跨面/未构建）或更粗时，沿边向下生成裙边。
- 深度：`min(QuadArc * 0.12 + 2, 6)` 米。
- 同 LOD / 更细邻居不生成 skirt，避免平地上的亮竖条。
- skirt 只隐藏裂缝，不等于拓扑缝合；碰撞网格不包含 skirt。

### 3.6 显示叶集合与过期 fanning（问题 A）

**关键修复**：`FrameLeaves` 是“期望显示的叶节点”，不是“这一帧真正显示的节点”。在流式加载时，未构建的叶节点会用最近的已构建祖先 fallback 显示。如果邻居查询使用 `FrameLeaves`，已构建块会 fan 到一个还没显示的同级邻居，而屏幕上实际是更粗的祖先，裂缝就出现在流式前沿。

现在：

1. 先计算 `FallbackKeys`（每个未构建叶的最近已构建祖先）。
2. 构造 `DisplayLeaves`：已构建且不在 fallback 下的叶 + fallback 祖先。
3. `QueryNeighborLevels` / 新块构建 / `MaybeRebuildNeighborEdges` 都使用 `DisplayLeaves`。
4. `MaybeRebuildNeighborEdges` 检查每个可见块的 `Entry.Neighbors` 与当前 `DisplayLeaves` 推导出的邻居层级；如果拓扑要求变化（粗邻居合并、跨面未知边出现等），以每帧预算异步重建。
5. 重建结果上传时复用原 `Mesh` 组件，保持可见性；碰撞体同步重建。

这样：
- 邻居变细：细邻居会 fan 到我们的完整边，通常不需要重建。
- 邻居变粗/同級但我们是过度 fan：重建我们的边。
- 跨面从未知变为已知/反之：需要时重建，补/去 skirt。

## 4. 浮点精度（问题 B）

已采用三层：

```text
PlanetUniM          double 米（宇宙）
ChunkCenterRelM     double 米（块中心相对行星）
Vertex              厘米（相对块中心）
Component transform double（UE LWC）
```

几何生成器以调用方指定的原点计算中心和顶点。PQS 运行时传入零向量，将行星中心作为计算原点。生成器在 double 中计算顶点偏移：

```cpp
const FVector UniM = PlanetUniM + Dir * (R + RenderH);
OutMesh.Vertices[Idx] = (UniM - OutCenterUniM) * 100.0;
```

渲染阶段使用块中心相对顶点。近地高 LOD 块的局部范围只有几十米到几公里，保留了局部厘米精度。

**不要**把 `PlanetUniM + Dir*R` 直接存成 float 顶点；那会在 2,000 km 尺度上产生米级抖动。

### 4.1 浮动原点与 PQS 时序

`UCosmOriginSubsystem` 的 frame drag 不能早于本帧天体位置解析：

```text
Orbit::Tick
  ResolveAllPositions
  FeedFrameAnchor       // FrameBody = 本帧 P
  Origin::TickAfterOrbit // 应用 frame drag 和必要的 rebase
  PushToActors          // 视觉块与碰撞块共享最终的行星变换
```

PQS 四叉树本身在 `TG_PostUpdateWork` 运行，并且焦点位置用：

```cpp
FocusUniM = PlanetUniM + (FocusWorld - PlanetWorld) / 100.0;
```

焦点与行星 Actor 的世界坐标差直接给出体相对位置，统一供 LOD 和近焦点碰撞查询使用。

近地 10 km 内禁止 world-origin rebase；触地时相机贴近地面，任何
actor/mapping 的一帧不一致都会表现为整块地形/相机跳动。

流式 worker 以行星中心为计算原点，输出双精度 `CenterRelM` 和块中心相对厘米顶点。视觉上传和碰撞组件都以各自的 `CenterRelM` 挂载到行星根组件：

```cpp
MeshComp->SetRelativeLocation(CenterRelM * 100.0);
```

异步任务提交和上传之间可能经过多个轨道更新。用提交时的宇宙块中心减去上传时的宇宙行星中心，会把这段轨道位移写进视觉块的相对位置。体相对中心由采样方向和高度确定，可在后续帧直接使用。近焦点碰撞距离也在体相对米中计算。视觉与碰撞继续共用高度函数、邻居层级和默认 `GridRes`。

### 4.2 球壳与 PQS 交接

- 默认在 110 km 以下开始流式加载 PQS；球壳在两层重叠期间提供内缩的深度背景。
- 下降到 95 km 且可见范围均被有效网格或祖先覆盖后，PQS 接管。背面待构建块不计入可见缺口，剔除界限包含 cube-sphere 块角。
- 上升到 100 km 恢复球壳，PQS 可继续显示到 110 km。视野覆盖丢失时立即恢复球壳。三个高度使用每颗行星现有的 `FadeStart`、`FadeEnd`、`Buffer` 配置。
- 海洋球在 PQS 建好可见陆地覆盖后显示，避免在流式缺口中把内缩球壳上的陆地染成海面。重叠的祖先兜底块只显示最外层祖先，对应后代的视觉与碰撞同时隐藏。

## 5. 视觉层与物理层

### 5.1 分离

- 视觉：`UProceduralMeshComponent`，`NoCollision`，可被池化/隐藏/重建。
- 物理：独立 `UProceduralMeshComponent`，隐藏，`BlockAll`，`bUseAsyncCooking=true`。
- 分离原因：视觉 LOD 流式/重建不能阻塞物理 cooking；未来可以独立控制碰撞更新频率。

### 5.2 统一

默认 `CollisionGridRes = 0`：

```cpp
CosmBuildChunkCollisionMesh(...)
  = CosmBuildChunkMesh(
        same GridRes,
        same NeighborLevels,
        bFanEdges = true,
        bAddSkirts = false,
        bMaterialTwoSided = true);
```

因此：

- 顶点位置/三角形与视觉表面完全一致。
- 边 fanning 完全一致。
- 不包含 skirt（垂直墙不参与碰撞）。
- 不复制背面三角形（碰撞不需要双面）。

`CollisionMatchesVisual` 测试逐顶点、逐索引比较。

已知邻居的 LOD 差由 `FanEdge` 接到粗边弦，跨面同/粗/细接缝也有
测试覆盖。未知边使用 **0.75 m 水平 flange**：在边缘外扩并抬高
2 cm，用上边缘的法线/颜色/权重填充细缝。它不会像旧的 2–6 m
竖直 skirt 那样在近地形成亮色斜墙。`-CosmNoSkirts` 可关闭；
碰撞块始终不加 flange。

### 5.3 LOD 切换

- 视觉块显示/隐藏时，对应碰撞组件同步启用/禁用。
- 视觉块因邻居拓扑重建时，碰撞体强制重建。
- `CollisionGridRes != 0` 仅作为性能实验；非 0 时内部网格是更粗的弦，可能与视觉有高度差，不满足“统一”承诺。

### 5.4 落地接触

控制器不再使用固定的 40 m root clearance：

```text
GroundContactClearanceM = -LowestPartZ + 0.5 m
```

接触球半径仍由解析高度场给出；`-CosmLandingLog` 的向下 line trace
只用于比较碰撞网格与高度场。不要让命中点直接驱动接触半径：贴地
时命中会在不同 chunk/缝之间跳变，弹簧会把飞船弹起。

## 6. 当前 PQS-only 路径

`ACosmPlayerController`：

```cpp
bUseLocalTileSurface = FParse::Param(CommandLine, TEXT("CosmTileSurface"));
```

默认 false：

```text
shell（远景/兜底）
  → PQS（近地，直到地面）
  → AVessel 高度场弹簧接触
```

- `-CosmTileSurface` 恢复旧的 local tile 接管。
- `-CosmPqsOnly` 仍被接受，但已是默认行为。
- EVA/`EnsureEvaSurfaceMap` 仍使用 local tile，是下一阶段迁移项。
- 退出 EVA 后，PQS-only 路径会销毁遗留 tile 并恢复 PQS/球壳，避免 tile 永久压制 PQS。

## 7. 故障模式与现状

| 问题 | 根因 | 现状 | 后续 |
|---|---|---|---|
| A. 相邻块 LOD 不一致 | 邻居 fanning 按期望叶集合烘焙；缓存块邻居拓扑变化 | 已加 `DisplayLeaves` + 拓扑重建；同面/跨面同/差 1 级有测试 | fallback 碰撞 LOD 待统一；未对齐层级回退 skirt |
| B. 浮点精度 | 直接使用地心大坐标 | 已使用块中心相对 float + double 中心 | 保持；新增块不要破坏此约定 |
| C. 高度函数不连续 | 块局部坐标采样/噪声不一致 | 高度只依赖全局单位方向；立方体面连续性有测试 | 水面/水文采样仍需统一 |
| D. LOD 切换不稳定 | 滞回集合每帧重置，分支不可达 | 已用 `PrevSplitNodes` 修复；纯函数测试 | 观察实际飞行中的 split/merge 频率 |

## 8. 已知剩余缺口

1. **跨面 fanning 已接入构建查询**：`QueryNeighborLevels(..., true)` 会返回跨面邻居层级；对于对齐的 2:1 边，细块 even 顶点落在粗块顶点上，fan 后与粗块弦一致。未对齐/差超过 `GridRes` 能覆盖的层级仍回退 skirt。
2. **EVA 仍使用 local tile**：PQS 上的步行、碰撞、重力、资源查询尚未接管。
3. **水面/水文**：PQS 海洋球与地形水的块边界、局部 tile 水文尚未统一。
4. **fallback 祖先碰撞已补**：`MaybeBuildCollision` 对 `CollisionMaxDistanceM` 内的显示块生成碰撞，不再只看 `CollisionLODLevel`；远距离 fallback 仍不生成。
5. **UV/材质接缝**：UV 是 face-global，跨立方体面 UV 不连续；顶点色材质不受影响，纹理材质会出现接缝。
6. **碰撞成本**：默认精确碰撞使每块碰撞三角形与视觉相同；高 LOD 块多时需要性能测量。
7. **GridRes 必须是偶数**：跨面 fanning 依赖粗边中点是真实顶点；`InitPlanet` 会把 `GridRes` 向下取偶。

## 9. 验证方式

自动化（`CosmFoundry.Planetary.*`）：

```text
ChunkSeamSameLod
ChunkSeamCoarseFine
CubeFaceHeightContinuity
SplitHysteresis
CollisionMatchesVisual
```

手工：

1. `-game -windowed -CosmPqsOnly` 从 100 km 降到地面，观察接缝/抖动。
2. 着陆后绕地形行走/低空飞行，观察 LOD 切换。
3. `-CosmTileSurface` 对比旧 tile 路径。
4. 日志：

```text
CosmVis ... chunks=... vis=...
CosmPqs: alt=... agl=... ground=... landed=... frozen=... chunks=...
CosmTouchdown: PQS landing ...
```
