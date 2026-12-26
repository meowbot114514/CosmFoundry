# 机动节点中心沿轨道拖动 T+/T- 验证（2026-12-26）

> 分支：`feat/map-node-time-drag-20261226`（基线 `main` `d1542ad`）  
> 关联设计：[MAP_ORBIT_AND_PLANET_PRESENTATION.md 2.2.1](../Design/MAP_ORBIT_AND_PLANET_PRESENTATION.md)、[飞行控制设计](../Modules/07_FlightControl/DESIGN.md)、[飞行控制测试](../Modules/07_FlightControl/TESTS.md)

## 1. 行为

- **入口**：地图中选中机动节点后，节点中心（原 6×6 白点）外新增屏幕固定 14 px 圆环（命中半径 18 px）；悬停高亮并显示 `T+ <时长>  DRAG T+/T- ALONG ORBIT`，按住后显示 `DRAG T+/T-  ESC CANCEL`。六向 PRO/NRM/RAD Δv 手柄保持原有 56 px 屏幕空间行为。
- **拖动**：`OnConfirmPlacement` 命中中心环后调用 `BeginManeuverTimeDrag`；`UpdateMapDrag` 在拖动期间独占输入，`ACosm3DMapPawn::FindManeuverStageTimeAtScreen` 对所选阶段的基础椭圆轨道采样并取离指针最近的屏幕点，经 `CosmMapOrbit::ClosestOrbitOccurrence` 选择离上次时刻最近的轨道运行周（跨越 0/周期接缝连续），夹取到 `[Now+5 s, Now+max(1.5×T, 60 s)]`。
- **调整**：`UpdateManeuverTimeDrag` 从拖动开始时的整条节点链快照恢复，只改所选阶段 `NodeTimeSec`（P/N/R Δv 分量不变），后续阶段整体平移相同时间差，然后 `RebuildManeuverChain` 实时更新节点标记、预测轨道与 HUD `T+` 读数。
- **提交/取消**：松开左键提交并弹出节点状态消息；`Esc`（`OnCancelPlacement`）或 `CloseMapMode` 取消并恢复拖动前的节点链、选中阶段、base override 与全部结果轨道。多阶段时阶段 1 的最早时间不早于阶段 0 + 5 s。

## 2. 自动化验证

最终构建：`Scripts/Build/Build.cmd` → `Result: Succeeded`（`Saved/Logs/Build-CosmFoundryEditor-Development-20261226-163812.log`；全新工作树首次完整构建 `Build-CosmFoundryEditor-Development-20261226-162638.log` 同步成功）。

| 检查 | 命令/filter | 结果 | 日志 |
|---|---|---|---|
| 轨道视图纯数学（含 `ClosestOrbitOccurrence` 与时间手柄常量） | `RunTests.cmd -TestFilter CosmFoundry.Map.OrbitMath` | **1/1 通过** | `Saved/Logs/Tests-20261226-163849.log` |
| 节点时间拖动专项（headless） | `RunTests.cmd -Game -TestFilter CosmFoundry.Flight.ManeuverNodeTimeDrag` | **1/1 通过** | `Saved/Logs/GameplayTests-20261226-164103.log` |
| 渲染轨道操控（扩展中心/轨道屏幕映射与拖动断言） | `RunTests.cmd -RenderedGame -TestFilter CosmFoundry.Rendered.MapOrbitControls` | **1/1 通过** | `Saved/Logs/RenderedGameplayTests-20261226-164152.log` |
| Editor 全量 | `RunTests.cmd` | **236/236 通过** | `Saved/Logs/Tests-20261226-164325.log` |
| 玩法基线全量 | `RunTests.cmd -Game -TestFilter CosmFoundry.Baseline` | **29/29 通过** | `Saved/Logs/GameplayTests-20261226-164416.log` |
| 飞行全量（新增 `ManeuverNodeTimeDrag`） | `RunTests.cmd -Game -TestFilter CosmFoundry.Flight` | **65/65 通过** | `Saved/Logs/GameplayTests-20261226-164743.log` |
| 渲染全量 | `RunTests.cmd -RenderedGame -TestFilter CosmFoundry.Rendered` | **10/10 通过** | `Saved/Logs/RenderedGameplayTests-20261226-164554.log` |

### 2.1 断言摘要

- `CosmFoundry.Map.OrbitMath`：相位时间在参考时间附近保持最近运行周（`120/ref 2115/P 1000 → 2120`）；正向过接缝（`10/ref 995 → 1010`）、反向过接缝（`990/ref 10 → -10`）连续；正确夹到最早/最晚允许时间；非法周期回退夹取；时间手柄圆环/命中半径为正且命中半径 ≥ 圆环半径。
- `CosmFoundry.Flight.ManeuverNodeTimeDrag`：设置 P=120、N=-35、R=25 m/s 后开始拖动并更新到 `+0.2T`：节点时间跟随目标、三项 Δv 分量不变、节点位置在同一半径轨道上移动 >100 m、状态包含 `NODE T+`；拖过上限夹取到 `GetManeuverTimeDragMaxSec()`；`EndManeuverTimeDrag(true)` 完整恢复原时间、位置与 Δv；重新拖动并松开提交新时间；`CosmAddNextNode()` 后拖动阶段 0 时阶段 1 同步平移相同时间差；拖动阶段 1 低于阶段 0 时夹到阶段 0 + 5 s，取消后两阶段均恢复。
- `CosmFoundry.Rendered.MapOrbitControls`：在真实渲染视口中，节点中心屏幕位置经 `FindManeuverStageTimeAtScreen` 映射回原节点时间（误差 <2% 周期）；取轨道后段状态投影到屏幕再映射，时间误差 <3% 周期；用该映射时间驱动 `BeginManeuverTimeDrag/UpdateManeuverTimeDrag` 后节点时间与位置改变，取消后恢复；既有六向手柄 56 px（三档缩放）、目标/转移预览与飞行器焦点居中保持通过；全量 Rendered 中 `MapVesselMenu` 的 `FOCUS VESSEL` 菜单断言亦通过。

## 3. 手工复核建议

1. 进入 200 km 轨道按 `M`，按 `K` 创建机动节点，将镜头拉近/推远确认中心圆环仍约 14 px 且悬停显示 `T+ ... DRAG T+/T- ALONG ORBIT`。
2. 按住中心圆环沿轨道向前/向后拖动：节点标记与预测轨道平滑跟随，HUD 中 `T+` 实时变化；继续拖过一个整周观察经过 `Pe`/`Ap` 与周期接缝时无跳变。
3. 拖动中按 `Esc`：节点回到拖动前位置、时间与 Δv；重新拖动后松开左键提交。
4. 先按 `]`/`CosmAddNextNode` 增加第二阶段，再拖动第一阶段：第二阶段随同平移保持相对时间；切到第二阶段向第一阶段之前拖动时会在 `阶段 0 + 5 s` 处停住。
5. 验证 HUD `T+`/`T-` 按钮与 `PgUp/PgDn` 仍按步长调整时间，六向 PRO/NRM/RAD 手柄拖动与中心拖动互不干扰。
