# VAB 编辑体验优化（2026-12-31）

本轮在不改动气动/飞行与 F-35A 既有标定的前提下，收敛 VAB 建造编辑的六项问题：吸附可靠性、侧向自由角度吸附、整流罩自由视角绘制、浮动窗口内容、轴向对称编辑（可设轴数）、三向轴触控范围。

> 超声速推力表按用户要求“暂时先不动”，本变更未调整 `CosmVesselAero.cpp` 的推力/升阻数据与 F-35A 标定。

## 1. 改动摘要

| 需求 | 实现 |
|---|---|
| 吸附随时可用、不用反复移动视角 | `FindNearestFreeNodeCore` 去掉易过期的投影节点缓存，每次调用直接投影扫描所有部件（捕获半径 56→90 px）；命中部件表面时由 `FindNearestFreeNodeOnPart` 按命中点求连续侧向角；甲板拖放与自由拖动统一走同一套扫描。`FindGizmoSnap` 去掉 3×3 网格窗口（原先选中分支跨格移动会漏吸附），直接扫描全部固定部件，吸附距离 24→32 px（钳制 18–180 cm）。 |
| 侧向吸附点不止 4 个固定方向 | 新增 `RadialDirectionFreeForChild` / `ResolveFreeRadialDirection`：以父部件堆叠轴为基准求连续径向方向，按父子半宽/接触距离做角向净空检查（+0.02 rad 余量），被占用时以 2° 步长向两侧搜最近空位；`AttachToPart`、作品放置、`FindGizmoSnap` 均使用连续角度。侧节点标记由 top/bottom 改为额外 8 点可见环。 |
| 整流罩取消固定镜头、允许自由视角且导航不改建造 | `UpdateFairingDrawing` 删除每帧 `FocusOn` 与自动 `Orbit`；开始绘制时冻结构造平面（底面原点/轴向/法线）；绘制期鼠标射线只与冻结平面求交。RMB 环绕 / MMB 平移 / 滚轮缩放期间跳过一切塑形与 LMB 确认，并在导航结束首帧吸收残余光标位移（`bFairingNavAbsorb`）。绘制期 `HandleClick` 直接返回，点击释放不会改选部件。ESC 经 `CosmPlayMenuSubsystem::Pause()` 结束绘制而不弹暂停菜单；RMB 的 `CancelPlacement` 不再结束绘制；STOP 按钮同样结束绘制。 |
| 浮动窗口内容优化 | `BuildPartOptionsPanel` 宽 352→380，外套 `SBox MaxDesiredHeight(450)` + `SScrollBox`（在 1280×720 窗口内完整可见并可滚动）。新增 `AXIS EDIT / SYMMETRY` 区（开关、轴数滑块、AXIS Z / MIRROR X / MIRROR Y）；整流罩区新增 `RING < / RING >` 选中圈切换与 `HEIGHT m`、`RADIUS m` 数值滑块（不依赖 3D 视角）；拖放附着后自动选中新部件并在通知中显示真实部件名（原先进度条仍显示旧选中件）。`HandleClick` 增加 `bPointerOverFloatingPanel` 保护，点击浮窗不再穿透选中/拖动其后的 3D 部件。 |
| 轴向编辑且可设置轴数，按轴数对称摆放 | 新增 `SetAxisEditEnabled` / `IsAxisEditEnabled` / `SetAxisCount` / `GetAxisCount` / `GetAxisCountSetting`，`MaxAxisCount=12`（`SetSymmetry` 上限 8→12）。开启后 `SymmetryMode=Radial` 且 `SymmetryCount=N`，`MakeSymmetryTransforms` 以父部件局部 Z 轴按 `360°/N` 生成 N 个等角副本（径向放置围绕父轴、界面/悬停预览同步）。关闭后恢复单件放置并记住轴数；存档新增 `sym_count` / `axis_count` 字段并在读档恢复。 |
| 三向轴触控范围过大 | 轴/环拾取阈值 18→8 px、yaw ring 14→6 px；新增以部件中心为圆心 9 px 死区（中心区域始终属于部件自由拖动）；轴柄从轴长 22% 处开始绘制与拾取；投影长度 <12 px（几乎指向相机）的轴不再伪造延长到 90 px；轴长 `Clamp(Radius*2.5,140,700)` → `Clamp(Radius*1.6,90,360)`。抽出纯屏空间命中函数 `HitTestGizmo()` 供回归测试。 |

### 修改文件

- `Source/CosmFoundry/Public/CosmVabSubsystem.h`
- `Source/CosmFoundry/Private/CosmVabSubsystem.cpp`
- `Source/CosmFoundry/Public/CosmVabPawn.h`（暴露 `IsCameraOrbiting/IsCameraPanning`）
- `Source/CosmFoundry/Private/CosmVabScreen.cpp`
- `Source/CosmFoundry/Private/CosmPlayMenuSubsystem.cpp`（ESC 优先结束整流罩绘制）
- `Source/CosmFoundry/Private/Tests/CosmVabLargeCraftTest.cpp`

## 2. 自动化验证

构建：`Scripts/Build/Build.cmd` → `Saved/Logs/Build-CosmFoundryEditor-Development-20261231-185434.log` **Succeeded**；产物 `Binaries/Win64/UnrealEditor-CosmFoundry.dll` 时间戳 2026-12-31 19:11:52、大小 9,753,600 字节。测试期间保持独立 Aero Monitor 与 Flight Monitor 两个实时窗口（`StartTestMonitors.ps1` 校验通过；纯编辑器测试无飞行世界，无实时飞行数据记录）。

| 测试 | 结果 | 日志 |
|---|---|---|
| 定向 VAB（`CosmFoundry.Vab`，含新增 `FreeRadialAxis`） | **9/9 PASS**（FairingDesigner、FreeRadialAxis、GraphConnectivity、LargeCraftPreview、PartEditing、ProgressionBudgets、ReferenceRockets、ReleaseOrder、TransformPanel） | `Saved/Logs/Tests-20261231-191201.log` |
| 渲染 VAB 交互（`CosmFoundry.Rendered.VabEditor`） | **1/1 PASS** | `Saved/Logs/RenderedGameplayTests-20261231-191238.log` |
| 全量编辑器 | **320/320 PASS** | `Saved/Logs/Tests-20261231-191323.log` |
| 游戏内回归（AssemblyLaunch、CF25RAscentToOrbit、F35ALaunch、F35ASupersonicPass） | **4/4 PASS** | `Saved/Logs/GameplayTests-20261231-191435.log` |

新增/扩展断言：

- `CosmFoundry.Vab.FreeRadialAxis`（非渲染单元测试）：自由角度 37° 侧向附着并验证占用、净空与 205° 自由角度移动吸附；轴编辑开关/滑块（2–12、越界钳制、记忆值）、自由角度 17° 起 5 副本等角（72° 间隔）生成、`AttachPending` 实际放置 5 件、关闭后单件放置、`EncodeCraft/DecodeCraft` 保留 `axis_count`（7）与轴编辑状态。
- `CosmFoundry.Rendered.VabEditor` 新增阶段：
  - 屏幕空间自由角度扫描：在截图相机下对坦克中心周围多点采样（射线与过中心水平面求交，排除 ±X 鳍片方向与坐标轴方向），`FindNearestFreeNode` 返回连续角度（误差 <0.03 rad），`ComputeDropTarget("fin_basic")` 附着到 1 号件径向且方向无碰撞。
  - `HitTestGizmo`：部件中心及 3 px 偏移返回 `None`；三条轴的轴柄（55% 长度处 ±4 px）命中正确轴，11 px 外不命中该轴；至少 2 条轴投影可测；yaw ring 命中 `Yaw`，环外 9 px 不命中；轴长在 90–360 cm。
  - 整流罩阶段：`BeginFairingDrawing` 后等待 6 帧记录相机位置/朝向/焦点/距离与 profile 摘要 → 再等 20 帧三者不变（无 `FocusOn`/自动环绕）；执行 `Orbit/Pan` 后等待 10 帧相机确实改变而 profile 摘要逐字不变；`HandleClick` 不夺走选中；`CancelPending()`（RMB 路径）不结束绘制；`PlayMenu->Pause()`（ESC 路径）结束绘制且不暂停游戏。

## 3. 游戏内手工验证（最终二进制）

启动：`UnrealEditor.exe CosmFoundry.uproject -game -windowed -ResX=1280 -ResY=720 -NoSound -NoInfiniteFuel -CosmStartBody=Foundry-1 -CosmStartAlt=120 -CosmStockCraft=cosmfoundry.base:cf25_pathfinder -CosmStream -abslog=Saved/Logs/Launch-vab-final2-20261231.log`，通过游戏内控制台 `CosmVabEditor` 进入 VAB。所有截图为 1280×720 窗口实拍，存放于 `Docs/Verification/`：

| 验证项 | 观察结果 | 截图 |
|---|---|---|
| 浮动窗 + 轴向编辑 | 选中 M-6 Tank，浮窗显示 `AXIS EDIT / SYMMETRY` 区、`AXIS COUNT` 滑块、`AXIS Z / MIRROR X / MIRROR Y`、`TRANSFORM` 滑块；点 `AXIS EDIT ON/OFF` 后显示 `AXIS ON: x4…`，拖/点 `AXIS COUNT` 至 `x6`，通知 `Axis edit: x6 symmetric parts around the stack axis` | `VAB_20261231_AXIS_X6_PANEL.png` |
| 轴向编辑按轴数摆放 | 目录搜索 `fin`，把 Basic Fin 拖到 M-6 Tank 右侧（光标在轮廓外、未贴面），松手后绕该轴对称生成 6 片鳍（27 件）；浮窗自动切到 `Basic Fin`，Inspector 显示 `symmetry group: 6/6 parent #7`，通知 `Attached Basic Fin to M-6 Tank` | `VAB_20261231_AXIS_X6_FINS.png` |
| 自由角度侧向吸附（单件） | UNDO 撤销 6 片鳍，关闭 AXIS EDIT（`AXIS OFF (x6 ready)`）；Basic Fin 分别拖到 M-6 Tank 右侧 / 左侧两个不同对角位置（光标均在轮廓外）：各吸附 1 片，位置/朝向为连续角度（Y 旋转分别 −140.4°、−40.1°，非 0/90/180/270 轴向），浮窗/通知正确显示 `Basic Fin`，共 23 件 | `VAB_20261231_FREE_SIDE_SNAP_1.png`、`VAB_20261231_FREE_SIDE_SNAP_2.png` |
| 中心自由拖动（gizmo 不抢） | 选中 0 号 L-9 Tank，在部件中心附近按下并拖动 20 步：部件整体自由移动（面板 Z 由 −10.00→70.00），右下方提示 `Moved freely. Use FIT to attach.`；单击 UNDO 恢复 23 件 | `VAB_20261231_FREE_DRAG_CENTER.png` |
| 浮窗整流罩区 | 目录搜索 `fairing`，拖 2.5 m Fairing Interface Ring 到 Aerodynamic Nose Cone 顶部：自动选中新件，浮窗显示 `PETALS` 滑块（`2 PETALS (2 3 4 6)`）、剖面摘要、`START DRAWING FAIRING` 等；无模态旧窗口 | `VAB_20261231_FLOATING_FAIRING_PANEL.png` |
| 3D 绘制 + 自由视角（不再锁镜头） | 点 `START DRAWING FAIRING`（注意：对已有剖面会追加一个工作环，这是既有行为），鼠标在 3D 区移动：剖面 `2 rings, open / height 0.26 m / radius 2.11 m / volume 10.62 m3`，相机位置/距离与点击前一致（无自动聚焦、无自动环绕），3D 视口顶部可见放样壳；显示 `STOP DRAWING FAIRING`、`RING 1/2`、`HEIGHT m`、`RADIUS m` 与新提示 | `VAB_20261231_FAIRING_DRAWING_FREE_CAMERA.png` |
| 绘制中 RMB 环绕 | 保持光标位置直接按住右键水平/垂直拖动 24 步：镜头明显旋转+俯仰变化；仍处于 `DRAWING`（STOP 按钮存在），摘要逐字不变（`2 rings, open / 0.26 m / radius 2.11 m / 10.62 m3`），未因 `CancelPlacement` 结束绘制 | `VAB_20261231_FAIRING_RMB_ORBIT_WHILE_DRAWING.png` |
| 绘制中 MMB 平移 | 保持光标位置按住中键拖动 20 步：画面整体平移（火箭与平台位移明显）；仍处于 `DRAWING`，摘要保持 `0.26 m / radius 2.11 m` 不变 | `VAB_20261231_FAIRING_MMB_PAN_WHILE_DRAWING.png` |
| ESC 结束且不弹暂停菜单 | 按一次 ESC：直接回到 VAB（未出现 `Flight paused` 暂停菜单），通知 `Fairing drawing finished`；`START DRAWING FAIRING` 重新出现、STOP 隐藏，RING 数值滑块仍在，相机保持用户留下的视角 | `VAB_20261231_FAIRING_ESC_FINISH_NO_MENU.png` |
| 数值滑块编辑所选环 | 拖动 `HEIGHT m` 滑块约 9 px：摘要变为 `Height above ring base 2.46 m / volume 10.64 m3 / Selected ring 2: height 2.46 m, radius 2.11 m`，HEIGHT 读数 2.46；相机视角不变，3D 壳体随高度升起 | `VAB_20261231_FAIRING_HEIGHT_SLIDER.png` |
| 浮窗滚动 | 光标移到浮窗上滚轮向下两次：内容整体上滚，露出底部 `RING` 滑块、`START DRAWING / CONFIRM RING / CLOSE TOP / REMOVE LAST / CLEAR PROFILE` 与 `TRANSFORM X/Y/Z/P/Y/R` 滑块；窗口下沿未超出 720 窗口 | `VAB_20261231_FLOATING_PANEL_SCROLL.png` |
| STOP 按钮结束绘制 | 点击 `START DRAWING FAIRING`（profiles 3 rings，height 2.56 m，radius 1.50 m）进入绘制，再点 `STOP DRAWING FAIRING`：通知 `Fairing drawing finished`，START 重新显示、STOP 隐藏，剖面保留，未弹暂停菜单 | `VAB_20261231_FAIRING_STOP_FINISH.png` |

补充说明：

- 手工阶段目录拖放验证中，松手后进度条/浮窗已按新逻辑选中新部件并显示 `Attached Basic Fin to M-6 Tank` / `Attached 2.5 m Fairing Interface Ring to Aerodynamic Nose Cone`（修复前显示旧的选中件名）。
- 自动化测试运行期间，`RunTests.cmd` 会调用 `StartTestMonitors.ps1`；若旧的 FOLLOW 窗口被判定失效会再拉起一个实例，本次结束时存在两组跟随窗口（AeroMonitor 16608/47832、FlightMonitor 46256/51428），均保持打开。
- 本轮未提交、未推送；未回退或修改并行会话的 FA-18D/气动/素材改动。

## 4. 复现命令

```powershell
# 构建
.\Scripts\Build\Build.cmd

# 定向 VAB + 渲染 VAB + 全量 + 游戏内回归
.\Scripts\Test\RunTests.cmd -TestFilter "CosmFoundry.Vab"
.\Scripts\Test\RunTests.cmd -TestFilter "CosmFoundry.Rendered.VabEditor" -RenderedGame
.\Scripts\Test\RunTests.cmd
.\Scripts\Test\RunTests.cmd -Game -TestFilter "CosmFoundry.Flight.F35ALaunch+CosmFoundry.Flight.F35ASupersonicPass+CosmFoundry.Baseline.AssemblyLaunch+CosmFoundry.Flight.CF25RAscentToOrbit"
```
