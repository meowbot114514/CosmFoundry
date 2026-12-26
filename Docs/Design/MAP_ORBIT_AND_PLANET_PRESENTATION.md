# 系统地图轨道显示、焦点与操作体验升级（2026-12-26）

> 范围：系统地图（`M`）的轨道线表达、机动节点坐标轴、地图/殖民地/机库的模态优先级、可视化与转移规划浮动窗口拖拽、自适应折线段数、飞行器焦点以及完整行星细节显示。  
> 分支：`feat/map-orbit-vis-20261226`（基线 `main` `d59307e`）。  
> 关联：[核心框架状态](../Modules/01_CoreFramework/STATUS.md)、[核心框架测试](../Modules/01_CoreFramework/TESTS.md)、[行星地形状态](../Modules/02_PlanetTerrain/STATUS.md)、[装配系统状态](../Modules/04_AssemblySystem/STATUS.md)、[验证记录](../Verification/MAP_ORBIT_UI_2026-12-26.md)

## 1. 目标与非目标

### 目标

1. **轨道线表达统一**：实际轨道、机动节点预测轨道、逃逸后轨道、飞掠/捕获轨道都使用同一套 apsides、逃逸延伸、遭遇与目标近点注释；预测轨道不再只画一条没有近远点的曲线。
2. **逃逸后的具体轨道**：当轨道相对当前中心天体是双曲线逃逸时，求解离开当前 SOI 的时刻与状态，转换到父天体参考系并绘制逃逸后形成的具体椭圆/双曲线，给出中心天体名与近远点。
3. **飞掠/捕获显示**：预测/实际轨道进入同一中心天体下级天体的 SOI 时，计算最近距离、体相对偏心率与近点高度，区分 `FLYBY`（双曲飞掠）、`CAPTURE`（束缚捕获）与 `IMPACT`，并绘制天体相对轨道和近点。
4. **目标交汇近点**：设置导航目标后，在实际轨道与各节点预测轨道上显示 `CA`（天体目标）或 `TCA`（飞行器目标）位置、连线、距离与倒计时；逃逸后轨道在父天体参考系同样计算目标近点。
5. **机动坐标轴缩放限制**：机动节点六向手柄改为屏幕空间固定半径（56 px），世界空间代理长度受相机距离 22% 上限约束，轴线接近视线方向时使用确定的屏幕方向回退；不再随缩放出现无界的世界长度或标注重叠。
6. **模态操作优先级**：明确 `B` 机库、`Q` 殖民地、`M` 地图三者的互斥切换规则，避免在殖民地界面按 `B` 落入建筑放置、在地图里按 `B` 无响应、或在机库中按 `M` 无响应。
7. **可视化/规划器窗口拖拽**：可视化窗口共用一个稳定的 `SCosmVisualizationCanvas` 宿主，置顶只修改槽位 `ZOrder`，不再移除/重新添加 viewport widget；转移规划器（F3）支持按住标题栏拖动。
8. **自适应折线段数**：轨道/双曲线/转移弧段数由屏幕半径、偏心率和弧跨度决定，并随缩放连续变化，消除近距离折线与远距离过采样。
9. **飞行器焦点**：地图焦点类型扩展为 Body / Vessel / SwarmRecord；`TAB` 循环包含在轨飞行器，飞船菜单增加 `FOCUS VESSEL`，镜头跟随飞行器并保持合理轨道取景。
10. **完整行星细节**：地图中的行星不再使用纯色 BasicShape 球，而是将真实 `ACosmPlanetActor::FarShell`（完整全球表面网格与材质）以地图比例和位置预览显示；关闭地图恢复真实比例/位置；无真实行星 Actor 时保留纯色球回退。

### 非目标

- 不修改轨道力学积分、SOI 切换状态机、转移规划搜索算法与自动转移执行器。
- 不持久化地图焦点、面板位置或行星预览状态；不修改存档、 craft schema、`FCosmManeuverNode` 或 `FCosmBodyInfo` 布局。
- 不为转移规划器新增飞掠/借力/多圈候选；本轮的 `FLYBY`/`CAPTURE` 分类来自实际/机动预测轨道对下级天体 SOI 的遭遇计算，转移规划器保留既有候选捕获模式。
- 不改变 `cosm.ActuatorAuthority`、`cosm.Chaos.SurfacePhysics` 等回退路径。

## 2. 实现概览

### 2.1 `CosmMapOrbitMath`（纯轨道视图数学）

新增 `Source/CosmFoundry/Private/CosmMapOrbitMath.{h,cpp}`，不依赖渲染或世界子系统：

| 函数 | 作用 |
|---|---|
| `DescribeApsides` | 由轨道根数求近/远点半径、高度、方向（与 `CosmKepler::OrbitPlaneRotation` 同约定） |
| `OrbitSegments` / `HyperbolaSegments` / `ArcSegments` | 屏幕半径与偏心率/跨度驱动的段数，带上下限 |
| `SampleHyperbola` | 由状态向量采样裁剪到最大半径的双曲线弧，返回偏心率、`v∞`、近点半径 |
| `EscapeToRadius` | 双曲线到达指定 SOI 半径的外向时刻与状态（解析近点角/双曲近点角） |
| `ClosestApproach` | 同一中心天体的两条开普勒轨道在给定时间窗内的最近距离，含三分细化 |
| `ClosestApproachHorizonSec` | 椭圆按周期、双曲按特征时间给出搜索窗口 |
| `EncounterWithBody` | 最近距离落入天体 SOI 时，用体相对状态判定飞掠/捕获/撞击、偏心率、`v∞` 与近点高度 |

`ACosm3DMapPawn::DrawOrbitDetails` 是统一的轨道注释入口，实际受控/选中轨道与每个机动节点预测轨道都调用它，因此 apsides、逃逸后轨道、遭遇和目标近点天然保持一致。逃逸后轨道在父天体参考系通过 `GetBodyInfoAtTime` 同时取逃逸天体和父天体状态，再 `StateToElements` 得到具体环绕轨道。

转移规划器选中的候选弧除原有 `CAPTURE` 标记外，还会在目标天体到达位置按 `ArrivalPeriapsisM/ApoapsisM` 与 `CaptureMode` 画出捕获椭圆（直接圆化时为圆轨道）及捕获轨道 Pe/Ap；预测遭遇下级天体时由 `DrawOrbitDetails` 按体相对能量区分 `FLYBY`/`CAPTURE`/`IMPACT` 并绘制对应双曲/椭圆轨道与 Pe。

### 2.2 机动节点坐标轴与 HUD 绘制

- `CosmVisualizationMath::ManeuverHandleWorldLengthM` 提供受 `CameraDistanceCm × 22%` 约束的世界代理长度；`ManeuverHandleScreenRadiusPx()` 固定 56 px。
- `ACosm3DMapPawn::GetManeuverHandleScreen` 输出固定的屏幕圆半径手柄；当轨道轴几乎正对相机时用确定的回退屏幕方向，保持可拖拽；`MpsPerPixel` 沿用既有限幅（0.01–2000 m/s/px）。
- 3D 调试层只保留节点/轨道/文本，六向手柄由 `ACosmSystemMapHUD::DrawManeuverGizmo` 在 Slate 之后的 HUD 画布上用固定像素长度绘制；悬停/拖动命中仍走原有 `HitTestManeuverHandleAtScreen` 与 `BeginManeuverHandleDrag`。

### 2.2.1 机动节点中心拖动 T+/T-（增量）

- `FCosmManeuverHandleScreen` 的中心原本只是 6×6 白点；现在叠加屏幕固定 14 px 的中心圆环（`CosmVisualizationMath::ManeuverTimeHandleScreenRadiusPx()`，命中半径 `ManeuverTimeHandleHitRadiusPx()` 18 px），悬停/拖动时高亮并显示当前 `T+` 及 `DRAG T+/T- ALONG ORBIT` / `DRAG T+/T- ESC CANCEL` 提示；六向 Δv 手柄行为不变。
- `OnConfirmPlacement` 在 Δv 手柄之后优先命中中心环并进入 `BeginManeuverTimeDrag`；`UpdateMapDrag` 在 `bManeuverTimeDragging` 时独占输入，调用 `ACosm3DMapPawn::FindManeuverStageTimeAtScreen` 对所选阶段的基础椭圆轨道采样取最近屏幕点，用 `CosmMapOrbit::ClosestOrbitOccurrence` 选择离上次时刻最近的轨道运行周（跨 0/周期接缝连续），再夹到 `[Now+5 s, Now+max(1.5×T, 60 s)]`。
- `UpdateManeuverTimeDrag` 从拖动开始时的整条节点链快照恢复后，只改所选阶段 `NodeTimeSec`（保留 P/N/R Δv 分量）并把后续阶段按同一时间差平移，再 `RebuildManeuverChain` 实时更新节点位置、预测轨道与 HUD；松开提交，`Esc`（`OnCancelPlacement`）或 `CloseMapMode` 取消并恢复拖动前的节点链、选中阶段与 base override。

### 2.3 模态优先级

三个独占视图互相排斥，高优先级入口负责先清理低优先级视图：

- **`B` 机库（最高）**：`EnterVab` 依次关闭转移规划器、地图、殖民地视图并恢复真实飞船 pawn，再进入 VAB；在殖民地视图按 `B` 不再落入 `BuildManager` 建筑放置。
- **`Q` 殖民地**：保持既有行为——从机库/地图进入时先退出原视图并保留地图聚焦天体；已在殖民地时先返回总览再关闭（`Q` 为殖民地入口，优先于地图、低于机库）。
- **`M` 地图（最低）**：`OpenMapMode` 先关闭规划器、VAB 与殖民地视图，再进入地图；`OnToggleOrbitMap` 不再在殖民地/机库中静默忽略。
- `OpenMapMode` 直接调用时也执行同样的清理，避免程序化入口绕过互斥；`OpenColonyScreen` 在创建殖民地视图前关闭规划器。

### 2.4 浮动窗口拖拽

- 新增 `SCosmVisualizationHost`（viewport 单个 241 层宿主）和 `SCosmVisualizationCanvas : SConstraintCanvas`；六个可视化窗口作为 canvas 子槽存在，`RaiseVisualizationPanel`/`ApplyVisualizationWindowZOrders` 只更新槽位 `ZOrder`，不再 `RemoveViewportWidgetContent`/`AddViewportWidgetContent`。拖拽期间鼠标捕获与几何保持连续，窗口只按指针位移移动。
- `SCosmTransferPlanner` 改为 `SConstraintCanvas` 绝对定位 `PanelPos`，`Show()` 首次按视口右侧定位，后续保留用户拖动位置；`SCosmTransferPlannerPanel` 的 `y ≤ 48` 标题带（已由命中区域处理的按钮除外）可按住拖动，位置限制在视口内且不丢失标题栏。

### 2.5 自适应折线

`OrbitSegments` 以 `32 + 6√(屏幕半径px) + 96e` 计算并限制在 `[48, 512]`；双曲线在同一基础上加偏心率项；转移弧按弧跨度占整周比例缩放。应用位置：

- `DrawVesselOrbits`：实际椭圆（选中 48–512，背景 48–160）与实际双曲线；
- `DrawManeuverNode`：预测椭圆/双曲线（64–512）；
- `DrawTransferCandidates` / `DrawTransferPlan`：Lambert/转移弧（32–256 / 32–512）；
- `CosmSystemMapHUD::DrawBodyOrbits2D`：2D 回退天体轨道（96–384，经 `MapPawn->GetAdaptiveOrbitSegments`）；
- 后台卫星轨道继续使用既有的 `SwarmOrbitSegments` 缩放层级；无活动 Actor 的选中后台卫星记录（`SwarmRecord`）改为按缩放层级采样椭圆/双曲线并调用 `DrawOrbitDetails`。

### 2.6 地图焦点

- `ACosm3DMapPawn` 新增 `ECosmMapFocusKind { Body, Vessel, SwarmRecord }`、`SetFocusVessel`、`GetFocusVessel`、`GetFocusLabel`、`GetFocusMapPosCm`、`GetFocusKind`。
- `FocusMapPos` 对 Vessel/SwarmRecord 跟踪其宇宙位置换算到地图坐标；`RefitView` 按飞行器当前轨道远点/行星半径取景；`GetMinCameraDistanceCm` 为非天体焦点放开近距离缩放，并在相机靠近时推到实心天体球外。
- `CycleFocus` 顺序遍历全部天体与活动飞船（含受控船），保证 `TAB` 可切到飞行器；地图飞船菜单新增 `FOCUS VESSEL`；地图 HUD 显示焦点名称/参考天体并更新提示。

### 2.7 完整行星细节

- `ACosmPlanetActor` 新增 `SetMapPreview(bool bEnabled, const FVector& LocationCm, double Scale)` 与 `IsMapPreviewActive()`：地图打开期间暂存真实 `UniversePosM` 并阻止场景同步覆盖地图变换，切到 `FarShell` 细节球壳并抑制 PQS/海洋球，使用 `GetMapBodyRadiusCm` 与行星真实半径比值缩放；关闭时恢复比例 1、真实位置、原 `bFarShellOnly` 视觉状态与碰撞变换同步。
- `ACosm3DMapPawn::UpdateBodySpheres` 对找到真实 `ACosmPlanetActor` 且 `FarShell` 有材质的天体启用预览、隐藏纯色 BasicShape 球；其他天体（含恒星）保留原有纯色球与恒星贴图逻辑。`CloseMap` 调用 `RestorePlanetPreviews`。
- 不复制全球网格数据：直接缩放真实行星 Actor，完整保留六边形地形、颜色权重、材质与自转；`cosm.PlanetRotation=0` 时仍由场景系统给出恒等自转。

## 3. 边界与性能

- 双曲线逃逸要求 `e > 1` 且有父天体；抛物线/径向轨道或根天体逃逸不能计算后逃逸轨道时安全跳过，保留原双曲线。
- 目标近点搜索在同一中心天体参考系内使用开普勒根数（避免逐样本星历查询）；逃逸后目标近点在父天体参考系再做一次搜索。搜索窗口对椭圆取周期、对双曲取到达 SOI 的时间，统一限制在 300 s–60 d。
- 遭遇/近点搜索每次绘制进行有限采样（128–160 点 + 28 次三分细化）；如后续出现大地图性能压力，可在 `DrawOrbitDetails` 外层按帧缓存结果，不影响本轮数据契约。
- `SetMapPreview` 只修改运行时 Actor 状态；读档/切关时不写盘。旧地图/旧焦点调用仍保留 `SetFocusBody`、`FocusHandle` 兼容接口。

## 4. 验证

实现与自动化验证记录见 [MAP_ORBIT_UI_2026-12-26.md](../Verification/MAP_ORBIT_UI_2026-12-26.md)。纯数学回归：`CosmFoundry.Map.OrbitMath`（`CosmMapOrbitTests.cpp`）；地图焦点/预览/模态优先级：`CosmFoundry.Flight.MapFocusAndPresentation`、`CosmFoundry.Flight.ScreenPriority`；窗口拖拽：`CosmFoundry.Flight.VisualizationWindowDrag`、`CosmFoundry.Flight.TransferPlannerDrag`；渲染机动/焦点/转移预览：`CosmFoundry.Rendered.MapOrbitControls`；同时复跑既有 `CosmFoundry.Flight.VisualizationWindows`、`CosmFoundry.Rendered.MapVesselMenu`、Editor 236、Baseline 29、Flight 64 与 Rendered 10 套件，全部通过。

增量：机动节点中心沿轨道拖动 T+/T- 的实现见 2.2.1，验证见 [MANEUVER_NODE_TIME_DRAG_2026-12-26.md](../Verification/MANEUVER_NODE_TIME_DRAG_2026-12-26.md)（新增 `CosmFoundry.Flight.ManeuverNodeTimeDrag`，并扩展 `Map.OrbitMath` 与 `Rendered.MapOrbitControls`；最终 Editor 236、Baseline 29、Flight 65、Rendered 10 全部通过）。
