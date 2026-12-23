# S12 自动转移规划窗口（Transfer Planner）· 2026-12-22

把现有的自动转移从“单次优化结果 + 文本提示”升级为可交互的多方案规划窗口：**纯候选规划器 + PlayerController 状态与 Slate 窗口 + 地图多弧预览 + 既有 `FCosmAutomaticTransfer` 执行器**。第一版只处理同一拓扑的多窗口、Lambert 短/长分支、TOF 采样与捕获方式变体；飞掠、借力与多圈方案留到后续。

已确认的交互约定：窗口不冻结模拟、实时节流刷新（0.75 s）并保留选中项；界面英文；`F3` 开关；地图天体菜单 `PLAN TRANSFER` 打开并设定目标；保留 `[7]` 对推荐/已选方案一键执行。

## 1. 实现

| 能力 | 位置 | 说明 |
|---|---|---|
| 候选数据模型 | `Public/CosmTransferCandidates.h` | `ECosmTransferCandidateKind`（Hohmann / LambertShort / LambertLong）、`ECosmTransferFeasibility`（Ready / Tight / Insufficient / NeedsFix / Invalid）、`FCosmTransferSearchOptions`、`FCosmTransferCandidate`（路线、首段计划、出发/到达/TOF、Δv 分解 dep+cap+circ、余量、到达 Pe/Ap/e、目标半径/SOI、窗口索引、`bExecutable`、`bRecommended`、稳定 Key、标签与警告）。 |
| 纯候选规划器 | `Private/CosmTransferCandidates.cpp` | `CosmTransferPlanner::GenerateTransferCandidates(...)`，无副作用：不写船体、时钟、路线或节点。预算用 `Isp·g0·ln(wet/dry)`，默认保留 3%。**Local**：Hohmann 基线（`BuildLegPlan`）+ 密集 Lambert 扫描（短/长分支、8 轮瞄准点迭代、TOF 0.60–1.75×Hohmann、6 个搜索窗；`DepSteps` 按每圈约 12 个采样解析停车相位，上限 192；目标周期超过船体周期 6 倍时按目标半周期展开窗口，避免只在某个相位撞到低能解）。**Sibling**：基线 `OptimizeSiblingWindow` + 在优化窗及其后续窗口上扫描（7 个日心出发偏移 ±2 天 × 6 个停车相位 × TOF 采样 × 短/长分支）；出发代价用 `CosmEncounterWindow::EscapeVelocity` 按实际停车轨道状态求解，不可行窗口直接剔除（不再用纯 Oberth 标量下界推荐无法起飞的窗口）。 |
| 捕获变体 | 同上 | 每个 Lambert 解生成三种到达 profile：`Ellipse capture + circularize`（`bExecutable=true`，与自动捕获公式一致：`Ra = min(max(4Rp, Rp+50 km), max(Rp+1 km, 0.70 SOI))`）、`Direct circular insertion`（仅预览，`bExecutable=false`）、`Ellipse only (no circularize)`（仅预览，`bExecutable=false`，`bEllipticalArrival=true`）；捕获代价按实际到达近拱点计算。 |
| 排序与多样性 | 同上 | 可行且可执行优先，其次按 `Score = TotalDeltaVMps + 0.02 m/s/h × 等待时间` 排序（避免为了几 m/s 推荐远几个月后的窗口）。截断前先保留每种 `(Kind, 可执行, 捕获模式)` 与每个搜索窗口的代表解，再按名次补满，保证 Hohmann / 短程 / 长程 / 预览变体都可见。推荐 = 可行且可执行中 Score 最低者；另有 `CHEAPEST` / `FASTEST` / `RECOMMENDED` / `LOW MARGIN` / `INSUFFICIENT` / `PREVIEW` 标签。 |
| 窗口状态与节流刷新 | `Public/CosmPlayerController.h`、`Private/CosmPlayerController.cpp` | 新增状态：候选数组、搜索选项、目标、选中/悬停 Key、最多 2 个 Pin、错误文本、上次求解耗时/时刻、Revision。`Open/Close/ToggleTransferPlanner`、`ReplanTransfer`、`SetTransferSearchOptions`（钳制后立即重算）、`SelectTransferCandidate`、`SetHoveredTransferCandidate`、`TogglePinTransferCandidate`、`StartSelectedTransferCandidate`、`WarpToSelectedTransferWindow` 与只读访问器。`TickTransferPlanner` 在窗口打开时每 0.75 s 重算一次；`ReconcileTransferSelection` 先按精确 Key 匹配，失配时按 `Source + Kind + CaptureMode + 最近出发时间` 映射，Pin 同样映射，保证实时刷新不丢选中/固定项。选中变化同步到 `ActiveTransferPlan/ActiveRoute`，使地图单方案显示、HUD 目标、`[G]` 窗口跃迁和着陆守卫保持一致；自动转移/节点燃烧进行中不覆盖。 |
| Slate 浮动窗口 | `Private/SCosmTransferPlanner.h/.cpp` | 自绘 900×620 面板（右上角、距顶 104 留出地图时间徽标），全屏宿主 `SelfHitTestInvisible`，只有面板区域接收鼠标；不抢键盘焦点，W/S/A/D 等飞行按键继续有效。`PLAN` / `TRACK` 页签；`PLAN`：标题栏（目标、船名、SOI、停车轨道、可用 Δv、状态徽标、`LIVE 0.8 s` 与求解耗时）、路线与排序/过滤切换（`BEST/DV/T+/TOF/MARGIN`；`ALL/EXEC/READY/PINNED`）、搜索参数（WINDOWS / TOF SAMPLES / MAX RESULTS 加减，LONG-WAY / CAPTURE VARIANTS / LAMBERT SCAN 开关，改动即重算）、候选表（10 行可见、滚轮滚动、左边距滚动条、标签/类型/T+/TOF/到达轨道/Δv 分解/余量/burn 数/状态/PIN 单元格、选中高亮、悬停高亮）、详情区（预算条含 3% 保留刻度、Δv 分解、到达轨道、时间线标记、警告/预览提示）、底部 `START TRANSFER [7]` / `WARP TO WINDOW` / `ABORT AUTO` / `REPLAN`；`TRACK`：自动转移状态、阶段/腿/节点/warp 遥测、进度条、当前选中方案与中止/返回 `PLAN`。 |
| 输入与入口 | `Private/CosmInputRouterComponent.cpp`、`Private/CosmPlayerController.cpp` | 注册 `ToggleTransferPlanner` → `F3`（及 `Ctrl+F3` 和弦），绑定 `OnToggleTransferPlanner`；地图天体菜单 `PLAN TRANSFER` 改为设定导航目标并 `OpenTransferPlanner(Body)`；虚拟控制面板 MISSION 区增加 `PLANNER [F3]` / `AUTO [7]`；新增开发/QA 命令 `CosmPlanner <BodyName>`（`UFUNCTION(Exec)`）。地图拖拽/点击、地图缩放、飞行 LMB/RMB 视角、`OnSurfaceLookPressed`、`OnConfirmPlacement/CancelPlacement` 均对“光标在规划面板上”做穿透保护。 |
| `[7]` 一键执行 | `Private/CosmPlayerController.cpp`、`Private/CosmAutoTransfer.cpp` | `CosmAutoTransfer()` 保留原快捷键：当规划器目标等于导航目标且有过规划记录时，先按当前时刻刷新候选，再执行当前选中（若为可行且可执行）否则推荐（可行且可执行）候选；若两者都不可行（如预览型或超预算）或不满足规划目标条件，则回退到原 `StartAutoTransferTo(NavigationTarget)` 自动扫描路径，行为与旧版一致。 |
| 地图多弧预览 | `Private/Cosm3DMapPawn.cpp`、`Public/Cosm3DMapPawn.h`、`Private/CosmSystemMapHUD.cpp`、`Public/CosmSystemMapHUD.h` | `DrawTransferCandidates()` 在 `DrawMap()` 中绘制所有候选的首段转移弧：选中亮绿、悬停白、Pin A 青、Pin B 琥珀、其余淡显（预览型/超预算带色调区分）；出发点点标、`DEPART` / `PIN A/B` / `PREVIEW` 标签；选中方案额外绘制到达时刻目标残影球、目标 SOI 环、`ARRIVAL GHOST <目标> at T+…`、`CAPTURE` 标记，并输出 `TRANSFER PREVIEW` 画面摘要。`DrawTransferPlan()` 在规划器预览开启时让位，避免与单方案叠加；地图 HUD 底部绘制规划器图例。 |
| 执行联动 | `Public/CosmFlightState.h`、`Private/CosmAutoTransfer.cpp`、`Private/CosmFlightControlSubsystem.h` | `FCosmVesselFlightState` 新增 `bAutoUseSelectedCandidate`、`AutoSelectedCandidateKey`、`AutoSelectedFirstLegPlan`、`bAutoSelectedLongWay`（中止/完成时清空）。`StartAutoTransferTo(Target, const FCosmTransferCandidate*)` / `StartAutoTransferCandidate(...)` 校验候选可执行、预算可行、路线一致且未过期后记录选中首段。`StartAutoLeg()` 首段优先使用选中计划：Local 走 `DesignLocalLambertNodeAtWindow(...)`（固定出发/到达时刻、同一 8 轮瞄准、目标分支、节点重建与调度允许、按实际到达近拱点计价），Sibling 使用选中计划作为 `CreateEscapeNode` 的精确逃逸窗口；后续腿仍在到达后按既有逻辑重新规划。 |
| 测试 | `Private/Tests/CosmTransferPlannerTests.cpp` | 新增两个玩法测试：`CosmFoundry.Flight.TransferCandidates` 与 `CosmFoundry.Flight.TransferPlannerWindow`（详见下节）。 |

## 2. 验收证据

构建：`CosmFoundryEditor Win64 Development`，日志 `Saved/Logs/Build-CosmFoundryEditor-Development-20261222-223937.log`（Result: Succeeded）。

| 检查 | 结果 | 日志 / 报告 |
|---|---|---|
| 编辑器全量 `CosmFoundry` | **173/173** | `Saved/Logs/Tests-20261222-224151.log` |
| Baseline + Flight（`-Game`） | **61/61**（原 59 + 新增 2） | `Saved/Logs/GameplayTests-20261222-224305.log` |
| `CosmFoundry.Performance.ManualScale`（`-Game`） | **1/1**，报告 `PERF-004-20261222-145134-001` | `Saved/Logs/GameplayTests-20261222-225117.log` |
| 无头自动转移冒烟 `RunAutoTransferSmoke.cmd` | **PASS**（`CosmSmoke: AutoTransfer PASS`） | `Saved/Logs/AutoTransferSmoke-20261222-225149.log` |

### 2.1 新增测试 1：`CosmFoundry.Flight.TransferCandidates`

验证纯候选规划器在 Foundry-1 停车轨道上的行为：

- **本地月球（Dustmoon）**：12 个候选，耗时 **9.7 ms**（`pairs=1512 lambert=1512 aim=1509 plan=213 traj=36`）；含 Hohmann 基线、Lambert short-way（推荐）与 long-way、以及三种捕获 profile（1 个可执行 + 2 个仅预览）。推荐候选：`Lambert short-way`，**1443 m/s**（出发 975 + 捕获 421 + 圆化 47），T+10663 s，TOF 4794 s，到达 220×435 km（e=0.116），余量 62.5%。
- **低轨 125 km 同平面停车轨道**：12 个候选，**10.3 ms**；即使轨道半径降低，仍能找到可行的 short-way 可执行候选（修复了更早版本因出发窗口欠采样而只返回 long-way 的问题）。
- **行星际（Ceria）**：12 个候选，**8.8 ms**；首段为 Sibling，Hohmann 基线与 Lambert 解并存。推荐候选：`Lambert short-way`，**2827 m/s**（出发点火 1795 + 捕获 387 + 圆化 645），T+25,876,753 s（约 298 天窗口），TOF 18,221,212 s，余量 29.5%；远窗口 Lambert 仅略微便宜（几 m/s）但被时间权重排在后面。基线 Hohmann 为 4445 m/s（超预算 9.2%），long-way 为 5858 m/s（超预算 42.9%），均正确标记为不可行/仅预览。
- **确定性与无副作用**：相同状态下连续两次生成结果完全一致（Key / 出发时刻 / Δv）；规划前后燃料、船体状态时间、宇宙时间、位置、轨道半长轴/偏心率/父体、自动转移开关、活动节点、活动路线全部不变；规划器本身不打开窗口、不触发自动转移。
- **搜索选项开关**：关闭 `LONG-WAY` 后不再出现 long-way 候选；关闭 `LAMBERT SCAN` 只保留 1 个 Hohmann 基线；关闭 `CAPTURE VARIANTS` 后列表只含可执行 profile。

### 2.2 新增测试 2：`CosmFoundry.Flight.TransferPlannerWindow`

验证窗口状态机、实时刷新与执行器联动：

- `OpenTransferPlanner(Dustmoon)` 创建并显示窗口，目标/导航目标同步，暴露地图预览，默认选中推荐且可执行可行候选；标题摘要、路线摘要、目标名均有内容。
- 选中仅预览的捕获变体后 `StartSelectedTransferCandidate()` 返回 false 且不启动自动转移；未知 Key 不能被选中或 Pin。
- 立即重算与后续刷新均保留选中 Key；Pin 第一个/第二个候选分别标记 A/B，第三个被拒绝（上限 2），取消第一个后第三个重新打包为 B；悬停 Key 设置/清除正常。
- 搜索选项非法值被钳制（WindowCount 99→6，TofSamples -4→2，MaxCandidates 1→2），并立即重算；恢复默认后正常。
- **不冻结的实时刷新**：保持窗口打开等待真实宇宙时间前进超过 1 s，再重算；选中候选仍在列表中，并保持 `Source + CaptureMode` 且出发时刻漂移不超过 1800 s；`ActiveTransferPlan` 同步为选中方案（出发时刻一致）。
- **启动本地选中窗口**：`StartSelectedTransferCandidate()` 返回 true，自动转移激活，`bAutoUseSelectedCandidate=true`，`AutoSelectedCandidateKey` 等于选中 Key，节点时间落在选中出发窗口（±2 s）；执行器日志：`selected local lambert window dV=974 vinf=550 miss=1404 km Pe=221 km dep=+10663 tof=4794 long=0`，随后 `armed Vessel_0 at T=10658.2 s (15.7 s burn)`；`TRACK` 详情包含 `planner selection`，状态为 `AUTO TRANSFER: ON`。中止后开关与覆盖字段清空。
- **`[7]` 一键执行**：通过 `InvokeAction("AutoTransfer")` 触发绑定，刷新后执行当前选中候选；状态记录选中 Key 且已武装节点，随后中止。
- **窗口跃迁**：`WarpToSelectedTransferWindow()` 置位 `bWarpToTargetActive && bWarpToTransferWindow`，`WarpTargetSec` 等于选中出发时刻（±0.01 s）。
- **开关窗口**：关闭后 `IsTransferPlannerOpen()` 为 false 且地图多弧预览关闭；`OnToggleTransferPlanner()` 重新打开并保留目标。
- **行星际 Sibling 执行**：`OpenTransferPlanner(Ceria)` 后选中可执行可行的 Sibling 候选并启动，自动转移激活，`bAutoUseSelectedCandidate=true`，`ActiveRoute.Num()` 与候选一致，逃逸节点落在选中出发窗口（±2 s）；日志：`escape node origin=Foundry-1 center=Foundry dV=1797 burn=25.3 vinf=385 dotProg=0.172 dotOrigin=0.455`，`armed Vessel_0 at T=25876734.4 s (25.3 s burn)`；中止后恢复空闲。该测试同时验证了候选出发代价与实际 `EscapeVelocity` 逃逸节点一致。

### 2.3 实时扫描遥测

玩法测试日志（`GameplayTests-20261222-224305.log`）中的规划器扫描摘要：

```text
CosmTransferScan: local vesselP=3273 targetP=22696 baseSpan=11348 depSpan=34044 depSteps=125 tofSamples=5 hohmann=5776 now=2 pairs=1512 lambert=1512 aim=1509 plan=213 traj=36
CosmPlannerTest: Dustmoon candidates=12 in 9.7 ms
CosmPlannerTest: Ceria candidates=12 in 8.8 ms
CosmPlannerTest: 125 km orbit Dustmoon candidates=12 in 10.3 ms
```

### 2.4 性能回归（`PERF-004-20261222-145134-001`，10 艘手动轨道船，5 s）

```text
cosm.vessel.manual_integration_count = 123596
cosm.vessel.manual_integration_ms    median 0.0169 ms, max 1.64 ms
cosm.physics.ledger_rows             count 123596, min 1, median 1, max 13
cosm.physics.ledger_force_n          min 148285 N, median 148285 N, max 2160344 N
cosm.physics.max_joint_utilization   count 123596, min 2.97e-16, median 7.21e-15, max 0.0210243352
```

与 P1 记录（`PERF-004-20261222-063754-001`：130559 步、max_joint_utilization 0.0210）一致；本次改动未触碰手动积分热路径。

### 2.5 交互与视觉 QA（实机 1600×900）

通过 `LaunchGame.cmd normal` 启动 `UnrealEditor.exe -game`，在实机中打开 `CosmPlanner Dustmoon` 验证：

- 规划窗口正常渲染；标题栏、页签、搜索参数（WINDOWS / TOF SAMPLES / MAX RESULTS 与三个开关）、候选表列宽、滚动条、详情时间线、提示行、按钮布局完整无重叠；放大字体后无截断（修正了 `TOF SAMPLES`、`BURNS` 列头与右侧 PIN 列被滚动条遮挡的问题）。
- 鼠标点击行可切换选中并刷新详情；点击 `PIN` 单元格可依次得到 `A`/`B`（第二个 Pin 跨 0.75 s 刷新仍保留），Pin 标记显示在行首色条与标签列。
- 选中仅预览行时详情出现 `PREVIEW ONLY: the automatic executor flies ellipse capture + circularize; this arrival profile is not flown yet.`，`START TRANSFER [7]` 变灰；`OVER BUDGET` 行同步禁用启动。
- 点击 `TRACK` 页签显示 `IDLE` 状态、`No active automatic transfer`、进度条占位与选中候选摘要；点击 `BACK TO PLAN` / `REPLAN` / `X` 正常；关闭后 `F3` 可重新打开。
- `M` 进入地图后规划窗口保持显示，地图绘制多条候选弧（选中绿、悬停白、Pin 着色、其余淡显）与 `DEPART SHIP T+…`、`PIN B` 等标签；光标移开表格后白色悬停弧消失、仅保留选中高亮；地图 HUD 底部显示 `PLANNER Dustmoon | 12 arcs | …` 图例；点击面板区域不会触发地图拖拽/选点/缩放。
- 说明：`LaunchGame.cmd normal` 的 QA 起步使用 `CosmOrbitBody` 将船放入与黄道/月球轨道面不一致的极轨 125 km 圆轨道，因此该存档下所有候选都超预算（正好覆盖 `OVER BUDGET`/`PREVIEW` 渲染与禁用状态）；同平面停车轨道由自动化测试与常规启动路径覆盖，出现绿色 `READY` 推荐与可执行的 1.4–1.8 km/s 级别候选。

## 3. 行为影响

- **打开/关闭/重算/排序/过滤/Pin/悬停不写时间、不改船体**：规划器是只读求解；窗口打开期间模拟不暂停，候选每 0.75 s 在游戏线程刷新一次（本机约 9–11 ms/次）。选中/悬停/Pin 与排序/过滤属于 UI 状态，不写飞行状态。
- **选中同步**：仅当没有自动转移/节点燃烧运行时，把选中候选的首段计划与路线镜像到 `ActiveTransferPlan/ActiveRoute`，因此地图单方案显示、HUD 目标、`[G]` 窗口跃迁与着陆守卫自动跟随选中项。规划窗口关闭后仍保留最后一次镜像的计划，直到被新计划/清除覆盖。
- **执行入口不变**：`START TRANSFER` 与 `[7]` 最终都走 `UCosmFlightControlSubsystem::StartAutoTransferCandidate` → 现有的节点/油门/时间加速执行器；不直接写轨道状态，不瞬移。首段按选中窗口飞行：Local 用 `DesignLocalLambertNodeAtWindow` 固定出发/到达；Sibling 用选中计划作为精确逃逸窗口。首段之后的腿仍在到达时重新规划（沿用多段路线逻辑）。
- **预览型变体永不执行**：`Direct circular insertion` 与 `Ellipse only` 仅作信息展示，`bExecutable=false`，按钮禁用、`[7]` 回退到可执行推荐，`StartSelectedTransferCandidate` 二次校验拒绝。
- **超预算候选**：标记 `INSUFFICIENT` / `OVER BUDGET` 并给出缺口 m/s；可查看、可 Pin、可跃迁到窗口观察，但不能启动。
- **未使用规划器时行为不变**：原 `InterplanetaryWindow`、`AutoTransferToDustmoon`、`RunAutoTransferSmoke` 等全部通过；`CosmAutoTransfer()` 在从未规划过或目标不一致时完全走旧路径。

## 4. 已知限制 / 后续

- ~~**仅首版捕获变体可执行**：当前自动执行器只飞“椭圆捕获 + 圆化”；直接圆化插入与仅椭圆到达需要新增执行器分支，暂标记为预览。~~ **S17（2026-12-23）已解决**：三种捕获模式均可执行（`DirectCircular` 单次直接圆化、`EllipseOnly` 跳过圆化），见 `Docs/Verification/S17_TRANSFER_PLANNER_CAPTURE_MODES_2026-12-23.md`。下文关于 `PREVIEW ONLY`/`START TRANSFER` 变灰的实测记录仅反映 S12 当时状态。
- **Lambert 长程解多为超预算**：规划器会尝试并展示长程分支，短 TOF 下常为高能/超预算解；远窗口也会出现在列表中（按时间权重排序，不推荐远窗口）。~~UI 暂未开放 TOF 因子范围与目标高度的直接编辑（`TargetAltitudeM` 字段已保留，默认使用目标标准停车半径）。~~ **S17 已开放** PLAN 页 `TOF MIN/TOF MAX/RESERVE/TGT ALT` 控件并钳制写入（`TargetAltitudeM` 默认仍为 AUTO 标准停车半径）。
- **瞄准迭代阶数**：Local Lambert 采用 8 轮瞄准点固定点迭代（执行器与规划器共用同一实现）；极端几何下到达近拱点仍可能偏离请求值，界面展示的是实际到达轨道（Pe/Ap/e），捕获代价按实际近拱点计价。
- **求解在游戏线程同步执行**：当前系统规模下约 9–11 ms，0.75 s 节流可接受；若未来天体目录或 TOF 采样增大，应改为异步/缓存求解。
- **返回/借力/飞掠/多圈与深空机动**：不在本版范围；多段 Sibling 路线的 Sibling 首段已验证可执行，后续腿仍按既有到达重规划逻辑处理。
- **地图多弧可读性**：系统缩放很小时弧线可能被面板遮挡或淡显；仅对选中方案绘制到达残影与 SOI 环；地图 HUD 与面板未做 720p 以下分辨率适配测试（1600×900 实测正常，1280×720 面板底边仅余 4 px）。
