# VAB 部件可编辑功能与竖向整流罩设计器（2026-12-30）

> 状态（2026-12-31）：代码已实现并通过构建、自动化测试与游戏内交互验证；目录一致性第一轮修复与 F-35A 对称凸包标定保持不变。
>
> 关联：[全目录部件模型一致性审计](PART_MODEL_CONSISTENCY_AUDIT_2026-12-30.md) §8（原设计约定）。

## 1. 目标与结果

在机库（VAB）中点击任意部件后，都会弹出一个 **可拖动的 PART OPTIONS 浮动窗口**（拖标题栏移动）；窗口包含该部件信息与通用 `X/Y/Z`、`P/Y/R` 变换滑块，并按部件类型追加对应编辑项。所有编辑都写回 VAB 实例、预览定义、craft 文件与存档，并即时刷新 3D 预览。整流罩已从平面窗口绘制改为 **3D 视口内跟随鼠标/视角的实时绘制**。

| 部件类型 | 浮动窗口编辑项 | 运行时/预览效果 |
|---|---|---|
| 任意选中部件 | 标题栏可拖动；显示部件名/阶段/干重/尺寸；`X/Y/Z`（±5000 cm）与 `P/Y/R`（±180°）数值输入+**滑块** | 实时移动/旋转部件；滑块拖动期间只入一次撤销栈 |
| 整流罩（interface ring / barrel / nose） | `PETALS` **滑块**（2–6，映射到支持瓣数 2/3/4/6）、剖面摘要、`START DRAWING FAIRING` / `STOP DRAWING FAIRING`、`CONFIRM RING` / `CLOSE TOP` / `REMOVE LAST` / `CLEAR PROFILE` 按钮 | 点击 START 后进入 3D 实时绘制；花瓣数即时重建网格/抛罩碎片；绘制时 VAB 相机自动聚焦构图并缓慢环绕 |
| 着陆腿（`landing_leg*`、`cfp-000048`） | `ANGLE deg` 数值输入 + **0–75° 滑块** + `-5` / `+5` / `0` 按钮（0 为默认直腿） | VAB/飞行腿部网格绕顶部枢轴摆动；足端接触点、最低点间隙、Chaos 碰撞盒同步旋转 |
| 引擎（`HasEngine()`） | `TOGGLE CLOSURE SHROUD` + `SHROUD LENGTH m (0 = auto)` 数值输入 + **0–8 m 滑块**（上限按引擎高度钳制） | 引擎顶部生成程序化船尾闭合罩（boattail collar）连接上方部件 |

## 2. 数据结构

`Plugins/CosmVessel/Source/CosmVessel/Public/CosmVesselTypes.h`：

- `FCosmFairingProfileRing { double HeightM; double RadiusM; }`：单圈节点（相对整流罩环底面的高度、半径，米）。
- `FCosmFairingConfig` 新增：
  - `TArray<FCosmFairingProfileRing> Profile`：按高度升序的节点列表；
  - `bool bProfileClosed`：是否已在中轴闭合；
  - `int32 ProfileCursor`：当前选中节点。
- `FCosmPartCustomization { double LegDeployAngleDeg = -1; bool bClosureShroud = false; double ClosureShroudLengthM = 0; }`。
- 内联几何辅助：`CosmDeployedLegFootLocalM`、`CosmDeployedLegBoxCenterLocalM`、`CosmLegDeploySwingQuat`，供视觉、足端接触与 Chaos 碰撞共用同一摆动定义。

数据结构挂接：

- `FCosmVabPart` 与 `FCosmVesselPartInstance` 新增 `FCosmPartCustomization Customization`；
- `UCosmVabSubsystem` 的 `RebuildFromDefinition` / `BuildDefinition` 完整复制 `Fairing`（含 Profile）与 `Customization`；
- VAB craft JSON 写入 `fairing.profile`（`{h,r}` 数组）、`fairing.profile_closed`、`fairing.profile_cursor` 与 `customization.{leg_angle_deg,closure_shroud,shroud_length_m}`，读取时兼容缺省旧文件；
- `FCosmVesselPartSave` 增加 `Customization`，`CosmSaveSubsystem` 捕获/恢复时同步写入与回填。

## 3. 整流罩编辑（2026-12-31 改版：浮动窗 + 3D 实时绘制）

### 3.1 操作（不再使用窗口内平面绘制）

- 点击整流罩接口（或任意整流罩部件）→ 弹出可拖动的浮动 `PART OPTIONS` 窗口（`SCosmVabScreen::BuildPartOptionsPanel` + `SCosmFloatingDragHandle`；`SConstraintCanvas` 按 `FloatingPanelPos` 绝对定位，标题栏拖动）。
- 窗口内 `PETALS` **滑块**（2–6，`NormalizePetals` 映射到 2/3/4/6）实时设置整个整流罩堆叠的花瓣数；下方显示设计器摘要、3D 绘制提示与按钮。
- 点击 `START DRAWING FAIRING` 进入 **3D 实时绘制模式**（`UCosmVabSubsystem::BeginFairingDrawing`）：
  - 自动在环顶建立基圈 + 当前活动圈（`Profile` 2 环），VAB 相机自动 `FocusOn` 取景并缓慢 `Orbit` 跟随，使壳体始终处于视野内；
  - 鼠标在 3D 视口内移动：从鼠标射线与“过环轴且面向相机”的竖直平面求交，拆成沿环轴分量（`HEIGHT`）和径向分量（`RADIUS`）；**竖直移动控当前圈高度，横向移动控半径**；
  - 当径向距离进入中轴阈值（`max(4% 基半径, 0.03 m)`）时自动把当前顶圈半径归零并设置 `bProfileClosed=true`；移开可重新打开；
  - 鼠标停住时不会因相机环绕而漂移（只在光标位置变化时重塑剖面）；每次变化调用 `RefreshCraft()` 实时重建放样壳层；
  - **左键点击**确认当前圈并在上方生成下一条活动圈（若当前已闭合则结束绘制）；**右键 / ESC** 结束；浮动窗口 `CONFIRM RING` / `CLOSE TOP` / `REMOVE LAST` / `CLEAR PROFILE` / `STOP DRAWING FAIRING` 可随时操作；
  - 鼠标移到浮动窗口/检查器/目录面板上时，绘制模式忽略该位置和点击，不会误改剖面。
- 原窗口内 520×250 平面剖面编辑器（`SCosmFairingProfileEditor`）已从 UI 移除，只保留源码定义未挂载。
- `ADD RING` 等旧平面按钮逻辑保留为 `ConfirmFairingDrawingRing/RemoveLastFairingProfileRing`（高度 +0.5 m、半径 ×0.9）。

### 3.4 滑块与连续编辑

- 所有数值编辑项均提供滑块（见 §1 表）：整流罩花瓣数、着陆腿角度、引擎闭合罩长度、检查器 6 个变换分量（浮动窗口与检查器内均提供变换滑块）。滑块使用 `MakeValueSlider`（`SSlider`，`OnValueChanged` 连续回调）。
- 连续拖动通过 `UCosmVabSubsystem::BeginFineEdit()/EndFineEdit()` 包裹：`PushUndoForEdit()` 在第一次实际改动时入一次撤销栈，后续 tick 只刷新预览；松开后一次 `Undo` 回到拖动前状态（`CosmFoundry.Vab.PartEditing` 已断言）。
- 检查器主体放入 `SScrollBox`，在 720p 下可滚动看到全部变换滑块与下方内容。

### 3.2 规则（`CosmFairing`）

- `HasCustomProfile(Config)`：`Profile.Num() >= 2` 即启用自定义剖面；
- `StartProfile`：空剖面时以环高度/基半径建立第 0 圈；
- `NormalizeProfile`：高度夹在 `[RingHeight+0.02, 200]`、半径夹在 `[0, 4×基半径]`，按高度排序并保证相邻高度差 ≥ 0.02 m；闭合时强制顶圈半径为 0；
- `ProfileTopHeightM` / `ProfileVolumeM3`：顶高与旋转体体积（圆台分段解析求和）。

### 3.3 网格与视觉

- `CosmVesselVisuals::GetFairingProfileMesh(Rings, Petals, SinglePetal)`：按节点列表生成车削放样网格（局部坐标系 cm，环底面为 Z=0，identity 缩放）。按花瓣数分瓣并在每瓣两侧留 0.9° 缝；闭合时顶圈半径 0 自然收口到中轴；带 `SinglePetal` 时只生成指定花瓣扇区用于抛罩碎片。
- `ComposeFairingLayers`：环部件在基础环 + 琥珀标带之后追加自定义剖面壳层；启用自定义剖面时不再叠加旧版隐式 shroud / 堆叠段。
- 抛罩（`AVessel::JettisonFairings` / `HasFairing`）：自定义剖面按花瓣数切开为碎片（复用单瓣放样网格），环体留在飞行器上并清空 Profile（`CosmVesselDamage.cpp`）。

## 4. 引擎闭合罩

- `ComposePartLayers` 对启用了 `bClosureShroud` 的引擎追加程序化船尾罩层：默认长 `min(0.65, max(0.20, 0.32×引擎高))`，可自定义长度（0 = 自动，钳制到引擎高度）；半径由引擎半径的 0.74→0.93→1.07 三段放样，颜色取 `Metal.Gunmetal`。
- VAB 预览走 `RebuildDetailPreview`，飞行非批处理走 `CosmVesselAssembler::ComposeStageVisuals` 的 detail 层；批量（≥256 件）路径保持仅基础网格以维持性能上限。

## 5. 着陆腿角度

- 视觉：`GetCustomizedBaseTransform` 绕顶部枢轴（局部 +Z 半高）旋转；`ComposePartLayers` 的支腿细节层随基础变换一起摆动；VAB 主预览批次与大件批量路径都改用 `GetCustomizedBaseTransform`。
- 接触/物理：`AVessel::BuildHullContactCache` 的 `LegTipLocalM`、最低点高度、`EnterChaosSurface` 的下沉修正与 `CosmChaosVesselBody::Build` 的凸包/盒体都按同一摆动后的足端/盒体重算；0° 与历史直腿数值完全一致。
- 其余部件未启用自定义选项时行为与旧版完全一致。

## 6. 验证

### 6.1 构建与自动化测试（2026-12-30 夜 / 2026-12-31 凌晨）

| 检查 | 结果 | 日志 |
|---|---|---|
| UBT `CosmFoundryEditor`（Win64 Development，`-MaxParallelActions=2`） | **Succeeded**；第三轮改动（三角面证据/多凸包/3D 绘制/浮动窗/基线）经 `f35\ubt_fairing1..9.log` 增量重编并回拷 DLL；最终主模块 `ubt_fairing9.log` 成功，插件侧 `ubt_fairing3/4.log` 成功（一次 C1076 为他机 commit 压满后重试成功） | `f35\ubt_fairing9.log`、`f35\ubt_fairing4.log`（前序 `vab5..10.log`） |
| `CosmFoundry.Part + CosmFoundry.Vab + CosmFoundry.AeroLab` | **PASS 50/50**（Part 37、Vab 8、AeroLab 5；含新增 `CosmFoundry.Part.ModelConsistency`: 85 GLB parts, 24 multi/convex-hull parts, 0 failures） | `Saved/Logs/Tests-20261231-025407.log` |
| 游戏 `CosmFoundry.Flight.F35ALaunch + CosmFoundry.Baseline.AssemblyLaunch` | **PASS 2/2**；F-35A 起飞观测 `rotate 68.1 m/s at 236 m, liftoff 104.2 m/s at 588 m, lateral -0.4 m, max pitch 12.6 deg, climb 5.1 m, fuel 8215 kg`；默认火箭湿质心基准更新为 `10.805793`，分级后 `19.702561`（19 个部件改用两带凸包积分 COM/惯性，总质量不变） | `Saved/Logs/GameplayTests-20261231-025439.log` |

测试全程由 `Scripts/Test/RunTests.cmd` 启动并复用 `CosmAeroMonitor` / `CosmFlightMonitor` 双实时窗口（测试期间保持运行）。

`CosmFoundry.Vab.PartEditing` 断言覆盖：

- 纯规则：`StartProfile`/`NormalizeProfile`（排序、最小间距、高度/半径钳制、闭合顶圈半径 0）、`ProfileTopHeightM`、`ProfileVolumeM3`。
- VAB API：空剖面提示；添加/修改/闭合/清除节点；摘要包含 `CUSTOM VERTICAL PROFILE`、`3 rings`、`closed on the axis`；`GetFairingProfileMesh` 非空且 `ComposePartLayers` 含放样壳层；`AppendJettisonPetals` 按花瓣数释放单瓣剖面碎片；craft 文件保存/读取保留 3 环、闭合标志、顶高与游标。
- 着陆腿：`SelectedHasPartOptions`、0→35→钳制 75→40°；足端 `CosmDeployedLegFootLocalM` 侧摆/抬高、直腿仍在 -Z；`GetCustomizedBaseTransform` 绕顶部枢轴旋转且 `ComposePartLayers` 基础层旋转一致。
- 引擎：闭合罩默认 OFF/0 长度，开关 ON、长度 0.4 m、超界钳制到引擎高度；`ComposePartLayers` 多出与 `GetFairingProfileMesh(ExpectedRings, 4)` 相同的船尾罩层；摘要显示 `ON`。
- 存档/预览：`SaveCraft`/`LoadCraft` 后两部件 `Customization` 保留；`RefreshCraft` 后 `PreviewDefinition` 的实例携带角度 40° 与闭合罩 ON/0.4 m。
- 滑块/连续编辑（2026-12-31 追加）：`SelectFairingProfileNode`/`StepFairingProfileSelection` 与所选圈高度/半径读数；`BeginFineEdit→多次改角度/位移→EndFineEdit` 后一次 `Undo` 回到拖动前角度 40° 与 Z=0；`GetSelectedClosureShroudMaxLengthM` 等于引擎高度。

### 6.2 游戏内手工/自动交互验证

以 `-game -windowed -ResX=1280 -ResY=720 -NoSound -NoInfiniteFuel -CosmStartBody=Foundry-1 -CosmStartAlt=120 -CosmStockCraft=cosmfoundry.base:cf25_pathfinder -CosmStream -CosmMonitor` 启动游戏，打开 VAB 载入 CF25R Pathfinder（11 件），在游戏内实际鼠标操作（表中前段为 2026-12-30 平面编辑器版验证记录，2026-12-31 已改为浮动窗 + 3D 实时绘制，见后段）：

| 验证项 | 观察结果 | 截图 |
|---|---|---|
| 选中引擎 Mainsail | 浮动 `PART OPTIONS` 窗口出现，显示 `Engine closure shroud: OFF. Length: auto.`、`TOGGLE CLOSURE SHROUD`、`SHROUD LENGTH m (0 = auto)` 数值框 | `VAB_ENGINE_CLOSURE_SHROUD_2026-12-31.png`（点 ON 后摘要为 ON） |
| 选中 `cfp-000048` ATL-1 着陆腿 | 浮动窗显示 `Landing leg deploy angle: 0 deg`、`ANGLE deg` 数值框与 `-5/+5/0`；连点 `+5` 四次后数值与摘要变为 `20 deg`，3D 腿部随动 | `VAB_LEG_PART_OPTIONS_2026-12-31.png`、`VAB_LEG_ANGLE_20_2026-12-31.png` |
| 目录搜索 `fairing` 选 2.5 m Fairing Interface Ring 拖入 | 25 件；浮动窗显示 `Vertical profile: not started...` 与 `FAIRING DESIGN / VERTICAL PROFILE` 按钮 | 见 `VAB_FAIRING_PROFILE_EDITOR_2026-12-31.png` 上方工具栏/25 件状态 |
| 点击 `FAIRING DESIGN / VERTICAL PROFILE` | 打开 FAIRING DESIGNER 模态窗，含花瓣数按钮、竖向剖面视图（网格+中轴）、`ADD RING/CLOSE TOP/CLEAR PROFILE` | `VAB_FAIRING_PROFILE_EDITOR_2026-12-31.png` |
| 剖面视图第一次拖拽（空白处按下→竖直/横向拖） | 生成 2 环开放剖面：`Height above ring base 3.37 m, base radius 1.25 m, enclosed volume 15.23 m3`，选中环高 3.37 m / 半径 1.02 m | 过程参考 `VAB_FAIRING_PROFILE_EDITOR_2026-12-31.png` |
| 第二次拖拽（空白处按下→拖到竖直中轴） | 生成第 3 环并闭合：提示 `[CLOSED]`，摘要 `3 rings, closed on the axis`、`Height above ring base 3.99 m`、`enclosed volume 15.26 m3`、`Selected ring 3: height 3.99 m, radius 0.00 m`；点 DONE 后浮动窗摘要同步 | `VAB_FAIRING_PROFILE_CLOSED_2026-12-31.png` |
| 滑块（2026-12-31 复验）| 选中 ATL-1 着陆腿：PART OPTIONS 显示 `0 [滑块] 75` 与 `ANGLE deg` 数值框、检查器 `X/Y/Z/P/Y/R` 每格下方均有细滑块；拖动腿部滑块后摘要与输入框变为 `30 deg` / `30.4`，3D 腿部随动 | `VAB_SLIDERS_PART_OPTIONS_2026-12-31.png`、`VAB_LEG_SLIDER_30_2026-12-31.png` |
| 点击普通部件（M-6 Tank） | 出现可拖动浮动 `PART OPTIONS` 窗（标题含 drag）：显示 `M-6 Tank | Stage 0 | CONNECTED / Dry 2.25 t ...`，下方 `TRANSFORM` 的 X/Y/Z/P/Y/R 文本+滑块；拖标题栏窗口从 `(510,66)` 移到当前位置 | `VAB_ALL_PARTS_FLOATING_WINDOW_2026-12-31.png`、`VAB_FLOATING_WINDOW_DRAGGED_2026-12-31.png` |
| 整流罩接口浮动窗（新流程） | 选中 2.5 m Fairing Interface Ring：窗内显示 `PETALS` 滑块（2–6，右侧 `2 PETALS (2 3 4 6)`）、剖面摘要、`START DRAWING FAIRING`/`CONFIRM RING`/`CLOSE TOP`/`REMOVE LAST`/`CLEAR PROFILE`；无模态平面窗口 | `VAB_FAIRING_FLOATING_PANEL_2026-12-31.png` |
| 点击 `START DRAWING FAIRING` + 移动鼠标 | 相机自动聚焦/环绕；鼠标射线与过环轴平面求交实时重塑放样壳，首次移动后摘要 `2 rings, open / Height 6.03 m / radius 3.37 m / volume 104.41 m3`，3D 视口实时显示白色整流罩壳；再次移动鼠标半径变为 `4.11 m`、体积 `70.81 m3`，壳体实时变形 | `VAB_FAIRING_3D_DRAWING_2026-12-31.png`、`VAB_FAIRING_3D_DRAWING_2_2026-12-31.png` |
| 花瓣数滑块 | 拖 `PETALS` 滑块到 4：显示 `4 PETALS (2 3 4 6)`，摘要变为 `Petals 4 (shell splits into 4 petals)`，网格花瓣数同步 | `VAB_FAIRING_PETALS_SLIDER_2026-12-31.png` |

说明：游戏内验证使用的是未连接的自由整流罩环（仅用于验证浮动窗/设计器交互），3D 预览细节层只对已连接部件绘制，因此放样壳的 3D 显示由 `CosmFoundry.Vab.PartEditing` 的 `ComposePartLayers` 断言覆盖；其余引擎闭合罩/着陆腿均为已连接部件，视觉与参数均已实际确认。
