# 系统地图轨道显示、焦点与操作体验升级验证（2026-12-26）

> 分支：`feat/map-orbit-vis-20261226`（基线 `main` `d59307e`）  
> 设计说明：[MAP_ORBIT_AND_PLANET_PRESENTATION.md](../Design/MAP_ORBIT_AND_PLANET_PRESENTATION.md)  
> 关联：[核心框架测试](../Modules/01_CoreFramework/TESTS.md)、[飞行控制测试](../Modules/07_FlightControl/TESTS.md)、[装配测试](../Modules/04_AssemblySystem/TESTS.md)

## 1. 完成项

| 编号 | 项目 | 结果 |
|---|---|---|
| 1 | 轨道线统一：实际/机动预测轨道 apsides、逃逸后父天体参考系具体轨道、下级天体 SOI `FLYBY`/`CAPTURE`/`IMPACT`、目标 `CA`/`TCA` | `CosmMapOrbitMath` 纯函数与实际/预测共用 `DrawOrbitDetails`；目标近点包含逃逸后父天体参考系搜索 |
| 2 | 机动节点坐标轴缩放限制 | 六向手柄屏幕固定 56 px、世界代理受相机距离 22% 上限约束、正对视线轴确定性回退；`ACosmSystemMapHUD::DrawManeuverGizmo` 屏幕空间绘制并保留命中/拖动 |
| 3 | map / colony / B 机库操作优先级 | `B` 机库优先清理规划器/地图/殖民地并恢复真实飞船；`Q` 殖民地兼容机库/地图入口；`M` 地图清理机库/殖民地后打开；殖民地内 `B` 不再进入建筑放置 |
| 4 | VIS 窗口拖拽与转移界面拖动 | 新增 `SCosmVisualizationHost`/`SCosmVisualizationCanvas`，置顶只改槽位 `ZOrder` 不重挂 viewport；`SCosmTransferPlanner` 标题栏拖动、位置限制 |
| 5 | 轨迹线折线随缩放调整 | `CosmMapOrbit::OrbitSegments`/`HyperbolaSegments`/`ArcSegments` 应用于实际轨道、预测节点、转移弧与 HUD 2D 轨道；保留后台卫星自适应层级 |
| 6 | 地图飞行器焦点与选择 | `ECosmMapFocusKind::{Body,Vessel,SwarmRecord}`、`SetFocusVessel`、`TAB` 循环含活动飞行器、飞船菜单 `FOCUS VESSEL`、HUD 显示焦点/参考天体 |
| 7 | 完整星球细节显示 | `ACosmPlanetActor::SetMapPreview` 复用真实 `FarShell` 全球网格/材质按地图比例/位置显示并保持自转，关闭地图恢复真实变换与视觉状态；无行星 Actor 时回退纯色球 |

## 2. 自动化验证

最终构建：`Scripts/Build/Build.cmd` → `Result: Succeeded`  
`Saved/Logs/Build-CosmFoundryEditor-Development-20261226-153625.log`

| 检查 | 命令/filter | 结果 | 日志 |
|---|---|---|---|
| 轨道视图纯数学 | `RunTests.cmd -TestFilter CosmFoundry.Map.OrbitMath` | **1/1 通过** | `Saved/Logs/Tests-20261226-143342.log` |
| 本轮专项与既有映射回归 | `RunTests.cmd -Game -TestFilter "CosmFoundry.Flight.MapFocusAndPresentation+CosmFoundry.Flight.ScreenPriority+CosmFoundry.Flight.VisualizationWindowDrag+CosmFoundry.Flight.TransferPlannerDrag+CosmFoundry.Flight.VisualizationWindows+CosmFoundry.Flight.MapRemoteAttitude+CosmFoundry.Baseline.MapSAS+CosmFoundry.Baseline.MapAndVesselSwitch"` | **7/7 通过** | `Saved/Logs/GameplayTests-20261226-151439.log` |
| 渲染全量（含新增 `MapOrbitControls`、`MapVesselMenu`、`FlightInstruments`、`RcsHud`） | `RunTests.cmd -RenderedGame -TestFilter CosmFoundry.Rendered` | **10/10 通过** | `Saved/Logs/RenderedGameplayTests-20261226-155505.log` |
| Editor 全量 | `RunTests.cmd` | **236/236 通过** | `Saved/Logs/Tests-20261226-155138.log` |
| 玩法基线全量 | `RunTests.cmd -Game -TestFilter CosmFoundry.Baseline` | **29/29 通过** | `Saved/Logs/GameplayTests-20261226-155322.log` |
| 飞行全量（含 `Landing`/`LaunchPad` 回退路径） | `RunTests.cmd -Game -TestFilter CosmFoundry.Flight` | **64/64 通过** | `Saved/Logs/GameplayTests-20261226-153941.log` |

### 2.1 专项断言摘要

- `CosmFoundry.Map.OrbitMath`：验证 `DescribeApsides`（含 30°/40°/55° 轨道面旋转）、椭圆/双曲段数随缩放单调且限幅 48–512、转移弧随跨度/缩放增长、`EscapeToRadius` 出口半径/SOI 精度与双曲超速能量守恒、逃逸后父天体束缚轨道、共面最近点距离、双曲飞掠（`e≈1.307`、Pe≈120 km）与负能量捕获分类、机动世界代理长度相机距离限幅。
- `CosmFoundry.Flight.MapFocusAndPresentation`：验证地图打开时真实行星 `FarShell` 预览激活且 Actor 按地图比例缩放、地图关闭后预览恢复为 1:1 比例；缩放前/后自适应段数由 73 增至 120；飞行器焦点成为一等焦点、镜头跟随飞行器移动；`TAB` 循环可命中飞行器；双曲逃逸状态在地图中绘制逃逸后轨道不崩溃。
- `CosmFoundry.Flight.ScreenPriority`：验证飞行中 `B` 进机库、机库中 `Q` 切殖民地、殖民地中 `B` 切回机库且不进入建筑放置、机库中 `M` 切地图、地图中 `B` 切机库、机库中 `M` 切地图。
- `CosmFoundry.Flight.VisualizationWindowDrag` / `CosmFoundry.Flight.TransferPlannerDrag`：直接驱动真实 Slate 窗口控件的标题栏按下/移动/抬起，验证窗口最终位置等于原位置加指针位移，不发生先跳中心再拖拽；转移规划器同样可拖动。
- `CosmFoundry.Rendered.MapOrbitControls`：在真实渲染视口创建机动节点，验证六向手柄在初始/缩小/放大三档缩放下屏幕长度均为 56 px；对 Dustmoon 设为目标并打开转移规划器输出转移弧与捕获轨道后 Tick 不报错；飞行器焦点将飞船投影到视口中心（偏差 <12 px）。
- `CosmFoundry.Map.OrbitMath`/`Flight.MapFocusAndPresentation`：后台卫星记录（无活动 Actor 的 `SwarmRecord`）选中轨道也走自适应段数与 `DrawOrbitDetails`；转移规划器选中的候选弧在目标到达位置画出 `CAPTURE ORBIT` 捕获椭圆/圆与 Pe/Ap。
- `CosmFoundry.Rendered.MapVesselMenu`：新增断言飞船菜单存在 `FOCUS VESSEL`；既有 `SWITCH TO VESSEL`/后台卫星提升流程保持通过。
- `CosmFoundry.Flight.VisualizationWindows`：既有 F2 Hub / 窗口叠加命中测试在共享宿主画布下通过（低层窗口在非重叠区仍可命中、重叠区高 ZOrder 窗口胜出、F2 Hub 在最上）。
- `CosmFoundry.Rendered.FlightInstruments`：既有飞行仪表面板测试通过（渲染套件内）。

## 3. 已知说明与手工复核

- 中间调试期全量 Flight 运行曾偶发 `CosmFoundry.Flight.Landing.PadStability` / `CosmFoundry.Flight.LaunchPadCoRotation` 接触计数为 2 的失败；本轮未修改着陆台接触/接触事件记录逻辑，随后单独运行 `PadStability`、`LaunchPadCoRotation` 及最终全量 Flight（`GameplayTests-20261226-153941.log`）均通过。如后续专项出现类似偶发，应与本轮地图/HUD/窗口/行星预览改动无直接关联，按既有接触计数问题排查。
- 本轮自动化与渲染视口断言已覆盖状态、几何和控件交互，但未进行人工长时间飞行并截图复核地图视觉风格。建议实机复核：
  1. 进入 200 km 轨道打开 `M`：行星显示真实大陆/海洋/极冠细节而非纯色球；关闭地图后行星恢复真实尺度。
  2. 拖动 `F2` 可视化窗口标题栏与 `F3` 转移规划器标题栏：窗口随指针平滑移动，不先跳中心。
  3. 点击飞船标记 → `FOCUS VESSEL`；`TAB` 在星球与飞船之间切换；聚焦飞船时镜头跟随飞船。
  4. 在轨道上创建机动节点并拖住 PRO/NRM/RAD 手柄；连续缩放地图，手柄始终约 56 px。
  5. 将轨道设为双曲逃逸并设置目标，观察逃逸后父天体轨道、目标近点、预测飞掠/捕获标签；打开转移规划器选中候选弧，观察目标处 `CAPTURE ORBIT` 椭圆/圆与 Pe/Ap。
