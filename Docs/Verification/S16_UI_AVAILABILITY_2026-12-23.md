# S16 UI 可用性审查：可视化窗口点击拦截修复 — 2026-12-23

用户反馈：“可视化窗口点开之后会影响界面优先级导致无法点开别的窗口，必须关闭刚点开的窗口。”按要求检查全部 Slate UI 系统并修复。

## 1. 根因

- Slate 的命中测试网格（`FHittestGrid::AddWidget`）会为每个**已绘制且 `Visibility.IsHitTestVisible()`（即 `Visible`，不含 `SelfHitTestInvisible`）** 的控件按整块 arranged geometry 建索引；`FSlateApplication::RoutePointerDownEvent` 只把事件发给命中路径上的最上层控件/层，未处理的点击不会穿透到更低 Z 层的 viewport 内容。
- `SCosmVizWindow` 通过 `AddViewportWidgetContent(..., 241 + Slot)` 加入 viewport，根 `SCompoundWidget` 填满整个视口。旧实现 `Show()` 调用 `SetVisibility(EVisibility::Visible)`，把整个视口注册为命中区域；点击面板外任意位置（包括 F2 Hub 按钮、其他窗口、地图）都落到该窗口根控件上并返回未处理，因此必须关闭刚打开的窗口。
- 同类隐患：`SCosmTransferPlanner::Show()`、`SCosmArchWindow::Show()` 同样是全屏宿主设 `Visible`；`CreateVirtualLaunchButton` 的全屏 `SBox` 在显示时返回 `Visible`；地图选择/菜单的 `SConstraintCanvas` 默认 `Visible`；F2 Hub 右侧 `AddSmall` 三个按钮都锚定在 `P.W - Wd - 6` 导致 `X / CLOSE ALL / ALL` 互相重叠（只有 `ALL` 可命中）。

## 2. 修复内容

| 文件 | 修改 |
|---|---|
| `SCosmVisualizationWindows.cpp` | `SCosmVizWindow::Show()` 改为 `SelfHitTestInvisible`（只有按面板矩形排列的 `SCosmVizPanelWidget` 可命中）；`OnMouseButtonDown` 点击窗口主体时调用 `RaiseVisualizationPanel(PanelKind)` 置顶；Hub 右侧三按钮改从右向左依次排布（`X`、`CLOSE ALL`、`ALL` 不再重叠）。 |
| `CosmPlayerController.h/.cpp` | Hub Z `238 → 290`（位于六窗口 241–246、规划器 250、F4 监测器 280 之上，仍低于控制台 600 与暂停菜单 10000）；默认级联位置 `Y 92 → 132`（避开 Hub 84–122 条带）；新增 `VizZOrder` + `RaiseVisualizationPanel`/`ApplyVisualizationWindowZOrders`（按新顺序 241–246 重新挂载，点击置顶）；新增 `IsMonitorPointerOver()`；`CreateVisualizationHub`/`CreateVirtualLaunchButton`/三个地图菜单 `SConstraintCanvas` 宿主改为 `SelfHitTestInvisible`；把监测器/架构窗口/可视化窗口指针保护接入相机观察、地图拖拽、地图点击、确认/取消放置、地图缩放、节点手柄 hover 与殖民地视图。 |
| `SCosmTransferPlanner.cpp` | `SCosmTransferPlanner::Show()` 改为 `SelfHitTestInvisible`（仅 900×620 面板可命中）。 |
| `CosmArchWindow.cpp` | `SCosmArchWindow::Show()` 改为 `SelfHitTestInvisible`（仅右侧面板可命中，与 `IsCursorOverPanel` 一致）。 |
| `CosmMonitorSubsystem.h/.cpp` | 保存 `MonitorContent`（500×700 `SCosmMonitor` 叶控件），新增 `IsCursorOverPanel()`；宿主 `SBox` 仍为 `SelfHitTestInvisible`。 |
| `SCosmVisualizationWindows.h` | 新增 `SCosmVizWindow::GetPanelWidget()`，供命中测试与回归测试取得实际可命中的面板叶控件。 |
| `Tests/CosmVisualizationTests.cpp` | `CosmFoundry.Flight.VisualizationWindows` 新增步骤“window priority, hub Z-order and click-through hit testing”：用 `FSlateApplication::LocateWindowUnderMouse` 验证 (1) 顶层为 Vessel 时，未遮挡的 Autopilot 面板仍收到点击；(2) 重叠区（x=360..540）由置顶的 Vessel 命中；(3) Hub 的 ORBIT 按钮命中目标为 `SCosmVisualizationHub`。无 Slate 布局的 NullRHI 运行输出 `Slate hit test skipped` 并跳过；RenderedGame 下完整执行。 |

## 3. 全 UI 系统审查表

| UI 系统（入口） | 宿主 / 命中结构 | 结论 | 处理 |
|---|---|---|---|
| F2 可视化 Hub（F2 / 控制面板 / 监测器 `VIZ HUB`） | `SBox` 宿主 `SelfHitTestInvisible`；728×38 `SCosmVisualizationHub` 叶控件 | **可用（修复）** | Z→290；右侧三按钮重排；实测点击各按钮正确。 |
| 六个可视化窗口 | 旧：全屏根 `Visible`（阻断）。新：根 `SelfHitTestInvisible`，仅面板叶 `SCosmVizPanelWidget` 可命中 | **可用（修复）** | Show 可见性、置顶、默认位置、点击置顶；实测打开/折叠/展开/关闭/多窗口并存。 |
| 转移规划窗口（F3 / 地图 PLAN TRANSFER） | 旧：全屏根 `Visible`。新：`SelfHitTestInvisible`，仅 900×620 面板可命中 | **可用（修复）** | 同模式修复；`IsTransferPlannerPointerOver` 保护保留。 |
| 架构调试器（F10 / `CosmArch`） | 旧：全屏根 `Visible`。新：`SelfHitTestInvisible`，仅右侧 62% 面板可命中 | **可用（修复）** | 同模式修复；地图拖拽/点击/手柄 hover/殖民地视图补 `IsArchWindowPointerOver`。 |
| F4 飞行监测面板（F4 / `-CosmMonitor`） | `SBox` 宿主 `SelfHitTestInvisible`；500×700 `SCosmMonitor` 叶控件，Z280 | **可用（增强）** | 新增 `IsCursorOverPanel` + `IsMonitorPointerOver` 并接入 7 处指针保护，点击面板不再触发相机/地图操作。 |
| 飞行 HUD（NavBall/SAS/节点面板） | 根 `SBox` `SelfHitTestInvisible`；子 `SBorder` 按模式切 `Visible/Collapsed` | 可用 | 无全屏阻断；按钮可点击。 |
| 虚拟控制面板 / CONTROLS·CONSOLE 按钮（Z120/119） | 两个全屏 `SBox` 均为 `SelfHitTestInvisible`（关闭态 `Collapsed`） | 可用 | 仅面板内容/按钮命中；`bVirtualControlPanelOpen` 保护保留。 |
| 虚拟发射按钮（勘测模式） | 旧：全屏 `SBox` 显示时 `Visible`。新：`SelfHitTestInvisible`，仅 `SButton` 命中 | **可用（修复）** | 不再吞掉按钮外的视口点击。 |
| 开发控制台（CONSOLE / 绑定键） | 根 `SOverlay` `SelfHitTestInvisible`；560×260 面板 Z600 切换 `Visible/Collapsed` | 可用 | 实测打开时确实拦截面板区域点击（符合预期），输入框与按钮工作。 |
| 生涯面板（Career） | 多层 `SBox/SBorder` 均为 `SelfHitTestInvisible`；动作 `SButton` `Visible` 且 `IsFocusable(false)` | 可用 | 地图/VAB/殖民地界面下自动 `Collapsed`。 |
| 地图船只选择 / 船只菜单 / 天体菜单（Z300） | 旧：`SConstraintCanvas` 默认 `Visible` 全屏。新：`SelfHitTestInvisible`，仅菜单 `SBorder` 命中 | **可用（修复）** | 不再遮挡更低 Z 的 Hub/监测器/HUD。 |
| 殖民地屏幕（B / 地图 OPEN COLONY VIEW） | 根 `SelfHitTestInvisible`；面板 `SBorder` 可命中；`TickColonyView` 轮询鼠标 | **可用（增强）** | 轮询前检查可视化/规划器/架构/监测器指针，避免透过浮窗旋转/选择星球。 |
| VAB 屏幕 | 全屏 `SOverlay` 分区面板；`bVabMode` 下 PlayerController 提前返回，独立 `GameAndUI` 输入 | 可用（模式独占） | 设计上占满编辑模式；Hub(290)/监测器(280)/规划器(250)/窗口(241–246) 仍在其上可点击。 |
| 标题/暂停菜单（`SCosmPlayMenu` Z10000） | 全屏暗化 `SBorder`，`UIOnly` + 暂停 + 恢复原光标/输入模式 | 可用 | 模态阻断为预期；既有 `CosmPlayMenuTests` 覆盖光标恢复。 |
| 独立桌面监测程序（`Tools/FlightMonitor`） | WinForms；非 Slate | 可用 | 本轮未改；`Test.ps1` 继续通过。 |

## 4. 验证证据

| 检查项 | 结果 | 日志 / 说明 |
|---|---|---|
| 编辑器构建 | BUILD SUCCEEDED | `Saved\Logs\Build-CosmFoundryEditor-Development-20261223-085818.log` |
| 编辑器全量测试 | **176/176 PASS** | `Saved\Logs\Tests-20261223-090001.log` |
| 监测玩法测试（Live/Telemetry/TravelReward） | **3/3 PASS** | `Saved\Logs\GameplayTests-20261223-090050.log` |
| 监测渲染测试（Live + 截图） | **1/1 PASS** | `Saved\Logs\RenderedGameplayTests-20261223-090118.log` |
| 可视化窗口渲染测试（含命中测试步骤） | **1/1 PASS**（无 skip，三条命中断言全部执行） | `Saved\Logs\RenderedGameplayTests-20261223-085837.log` |
| 可视化窗口玩法测试（NullRHI，命中步骤按设计跳过） | **1/1 PASS** | `Saved\Logs\GameplayTests-20261223-085926.log` |
| 玩法回归 Baseline+Flight | **63/63 PASS** | `Saved\Logs\GameplayTests-20261223-090158.log` |
| ManualScale 性能 | **1/1 PASS** | `Saved\Logs\GameplayTests-20261223-091145.log`；`PERF-004-20261223-011203-001`：count 129,294，manual_integration_ms median 0.0165 ms / max 1.582 ms，max_joint_utilization max **0.021024** |
| 自动转移冒烟 | **PASS** | `Saved\Logs\AutoTransferSmoke-20261223-091211.log` |
| 独立桌面程序 `Test.ps1` | **PASS** | 输出目录 `Saved\Tools\Test-a5b6adf0a290481eaa4a5efc0455e665` |

### 4.1 实机鼠标点击验证（`-Scenario normal -ExtraArgs -CosmMonitor`，1600×900 窗口，Slate 逻辑视口 1920×1080）

以真实 `SetCursorPos + mouse_event` 点击游戏窗口，读取 `Saved/Telemetry/live-<pid>.json` 的 `viz_hub_open / viz_panels_open / viz_panels` 与 `GameUserSettings.ini`：

1. 点击监测面板 `VIZ HUB` → `hub=1`。
2. 点击 Hub `VESSEL` → `panels=1 names=VESSEL`；**保持 VESSEL 打开**再点 Hub `ORBIT` → `panels=2 names=VESSEL ORBIT`（原故障点，已通过）；再点 `AUTOPILOT` → 3 个窗口。
3. 点 Hub `CLOSE ALL` → `panels=0`，Hub 保持打开。
4. 重新打开 `VESSEL` 后点 Hub `X` → `hub=0`，VESSEL 保持打开。
5. 在 AUTOPILOT 位于顶层时点击 VESSEL 主体 → 置顶逻辑执行，无崩溃、窗口计数不变。
6. VESSEL 标题栏 `-`/`+` → `Collapsed_0` 在 `True/False` 间切换并持久化；点 `X` → `names=none`（面板关闭）。
7. 全部操作后进程存活、`live-*.json` 持续刷新（age ≤ 0.2 s）。
