# S14 飞行信息可视化：六个独立窗口、地图叠加、机动节点手柄与遥测自动导出

日期：2026-12-23
状态：**已实施**
范围：`CosmTelemetry`（数据层 + 自动导出）、`SCosmVisualizationWindows`（六个独立窗口 + F2 Hub）、`ACosm3DMapPawn` 叠加层与节点手柄、`ACosmPlayerController` 机动节点微调/拖拽、`CosmInputRouterComponent` 输入绑定、`CosmVesselActor` 只读访问器。

---

## 1. 目标与决策

按用户确认的方案：

1. **六个独立窗口/面板**，各自有标题栏、拖动、折叠、关闭、HOLD/LIVE、位置持久化，可同时打开任意多个。
2. **F2（+ Ctrl+F2）打开可视化 Hub**（六窗口开关条 + ALL / CLOSE ALL / X），控制面板新增 `VISUALIZATION [F2]` 区域。
3. **保留底部节点面板**，并新增微调：STEP 阶梯（50 → 10 → 5 → 1 → 0.1 m/s），按钮/键盘操作按当前 STEP 缩放；Shift ×0.1、Ctrl ×0.01、Shift+Ctrl ×0.001（`FINE` 状态显示在节点摘要与新窗口里）。
4. **2D 图窗口内自绘 + 3D 地图叠加**两者都做。
5. **一次性完整实施**（数据层、六窗口、节点手柄、自动导出、测试与文档）。
6. **独立自动落盘导出**：不依赖 opt-in 的飞行录制器，新增常开遥测子系统自动写 `Saved/Telemetry/Flights/`。

---

## 2. 数据层（`CosmTelemetry.h` / `CosmTelemetrySubsystem`）

### 2.1 常开遥测环

`UCosmTelemetrySubsystem`（`UWorldSubsystem`）订阅 `UCosmTimeSubsystem::OnStepAdvanced`：

- 对场景中每艘 `AVessel` 按 **0.25 s 模拟时间** 采样，写入固定容量 `FCosmVizSampleRing`（1024 条/船，≈4 分钟历史，无 UObject 分配、不写存档）。
- `FCosmTelemetrySample` 包含：历元、参考天体、位置/速度、高度、轨道速度、竖速、束缚轨道要素（a/e/Ap/Pe/倾角）、质量、燃料、级、油门、推力、加速度、动压、EC/容量、热流/温度、SAS 模式、rails/landed/manual 标志、当前 guidance 类型/阶段、节点 Δv。
- **事件环**（全局 256 条）：分级、点火/关机、SOI 变化、Ap/Pe 通过、接触/起飞、对接/分离、Ascent/Landing/Rendezvous/AutoTransfer/Script/Node 阶段变化、自动转移启停。
- 业务代码不读内部状态：`GetSnapshot(Controller)` 以 **1/15 s 实际时间** 缓存共享 `FCosmVisualizationSnapshot`；`BuildSnapshot(Controller)` 供测试直接调用。

### 2.2 快照（`FCosmVisualizationSnapshot`）

一次构建产出六页全部内容：

| 子结构 | 内容 |
|---|---|
| `FCosmVizVessel` | 身份/模式/SOI/SAS/链路/导出状态；高度、轨道/地表/竖直/水平速度、q、马赫、加速度、g、推力、TWR、油门、Isp、质量流率；EC/净功率、热、结构利用率（`AVessel::GetLastJointUtilization`）、最大步载荷；分级表（干重/燃料/容量/推力/Isp/Δv/发动机数）；报警；总计/当前级 Δv |
| `FCosmVizOrbit` | 轨道要素、周期、Ap/Pe、T_AP/T_PE、圆速度、逃逸 Δv、比能；平面基 `PlaneP/Q/N`；当前轨道轮廓（椭圆 160 段 / 双曲线按 SOI 裁剪）；选中节点结果轨道；目标天体轨道；遥测尾迹；高度剖面（历史环 + 未来 1 周期）；地面轨迹（体固系经纬度 + 惯性面点，含自转修正）；未来事件日程（Ap/Pe/节点/转移/交会） |
| `FCosmVizSeries` | 过去（环）+ 当前的高度、轨道速度、油门、q、加速度序列（X=相对 now 秒） |
| `FCosmVizManeuver` | 节点链（stage 0 = 下一节点）、选中节点 P/N/R 与结果轨道、燃烧计时（`GetNodeBurnTiming`）、执行进度/剩余/倒计时/姿态误差/命令油门、可用 Δv 与当前级 Δv、转移候选/活动计划摘要 |
| `FCosmVizNav` | 任务类型（ASCENT / LANDING / RENDEZVOUS / AUTO TRANSFER / MISSION SCRIPT / MANEUVER BURN / MANUAL）、阶段步骤（待/进行/完成/失败）、详情、近期事件、未来事件、时间轴范围、导航目标/相位角、信号/曲率文本、路由/自动转移状态 |
| `FCosmVizRendezvous` | 目标船名与指针、距离/闭合率/相对速度、目标 LVLH 分解（沿迹/径向/法向）、相位角、TCA 与最小距离（两体 Kepler 采样 + 三分细化）、LVLH 相对运动轨迹（历史环 + 未来 48 点）、对接端口匹配、轴向/横向偏移、闭合速度、角误差/滚转误差、六项上锁检查、RCS 余量/能力；无目标时列出本 SOI 最近 4 艘船 |
| `FCosmVizAutopilot` | `OwnsFlightControls` 组成旗帜（Guidance/Script/Burn/Transfer/Warp/Moon/Return）、程序名/详情/阶段、已运行时间、下一事件、命令/实际油门、姿态误差、q/加速度与 42 kPa / 4 g 包线及实测峰值、执行器力矩（Gimbal/RCS/Wheel/Max/Wheel 饱和）、命令链路、互锁清单、warp/信号、近期事件日志 |

`FCosmMapOverlayFlags`（8 项）随快照复制并同步到地图：
`ORBITS`、`NODE`、`ARCS`（旧三项默认开），`TRAIL`、`GROUND`、`SOI`、`TARGET`、`PORTS`（新五项默认关，保持旧地图外观）。

### 2.3 独立自动落盘导出

- 目录：`Saved/Telemetry/Flights/`（与 `UCosmMonitorSubsystem` 的 `Saved/Telemetry/live-*.json` 分开）。
- 每世界会话生成独立前缀 `flight-<yyyyMMdd-HHmmss>-<guid6>`：
  - `-samples.csv`：主控船 4 Hz 模拟采样（`utc,universe_sec,vessel_guid,vessel,soi,altitude_m,speed_mps,vertical_mps,apo_m,peri_m,ecc,inc_deg,mass_kg,fuel_kg,stage,throttle,thrust_n,accel_mps2,q_pa,ec,ec_cap,heat_flux_wm2,heat_k,guidance_kind,guidance_phase,node_dv_mps,sas_mode,flags`）。
  - `-events.csv`：所有船只事件（`utc,universe_sec,vessel_guid,vessel,kind,warning,detail`）。
  - `-summary.json`：schema、会话、分段、累计行数、采样间隔、文件名。
- 缓冲写入：每 ≥32 样本行 / ≥8 事件行或每 1 s 墙钟批量追加；`FlushExports()` 强制刷盘并写 summary；单文件 >16 MB 自动轮转到 `-p2` 分段并写上一段 summary。
- 可用 `-CosmTelemetryOff` / `-CosmTelemetryNoExport` 关闭（默认开启）。
- 与 `UCosmFlightRecorderSubsystem`（opt-in、存档携带、手动 CSV 导出）互不依赖。

---

## 3. 六个独立窗口（`SCosmVisualizationWindows`）

公共 chrome：自定义绘制 `SCosmVizPanelWidget`（`SLeafWidget`，与 `SCosmTransferPlanner` 同模式；命中区每次绘制重建；非键盘焦点，不影响 WASD/数字键）：

- 标题栏：面板名、船名、`LIVE/HOLD`（冻结当前快照用于读数对比）、`-` 折叠（30 px 标题条）、`X` 关闭；标题栏可拖动整窗（鼠标捕获，松手后 `SetVisualizationPanelPosition` 持久化）。
- 面板不在 Paint 中分配控件；仅 `Invalidate(Paint)` 重绘；`CosmPerf` 记录 `cosm.ui.viz_snapshot_ms` / `cosm.ui.viz_paint_ms`。
- 位置/折叠/overlay/STEP 持久化到 `GGameUserSettingsIni [CosmFoundry.Visualization]`（`PanelX_i` / `PanelY_i` / `Collapsed_i` / `Overlay_i` / `ManeuverStep`）；启动时读取（默认级联位置，1280×720 可用）。不写入存档。

| 窗口（尺寸） | 内容 |
|---|---|
| `VESSEL STATUS` (520×660) | 身份/模式/SOI/SAS/链路；资源条（油门、EC 净功率与耗尽时间、热与热流、接头载荷）；12 项飞行数值（高度/轨道速度/竖速/水平速度、q/马赫、推力/加速度 g、质量干重、总/当前级 Δv、燃料、TWR、Isp/质量流、地表速度）；当前及后续级列表（燃料条、推力、发动机数、Isp、Δv）；高度与速度 sparkline（最近 120 s）；报警行；自动导出文件与样本数 |
| `ORBIT & TRAJECTORY` (640×620) | 要素文本；2D 轨道图（体盘/大气环/SOI、目标轨道、历史尾迹、当前轨道、节点结果轨道、Ap/Pe 标、船/节点/目标标记，自动缩放）；高度剖面（大气顶/安全跃迁线）；地面轨迹小图（经纬网 + 过去/未来 + 当前点）；8 个 overlay 开关；即将发生事件（T− 倒计时） |
| `MANEUVER PLANNER` (620×580) | 节点链（选中高亮，T−/dV/P/N/R）；选中节点大号读数、燃烧/提前量/点火倒计时、结果轨道（Ap/Pe/e/i/P）、预算条；燃烧执行区（状态、进度条、命令/实际油门、姿态误差、ETA、auto 标志）；转移候选/活动计划摘要；底部按钮 `NODE+ / STAGE- / STAGE+ / WARP / AUTO BURN / MAN BURN / STOP / CLEAR / STEP / OPEN PLANNER F3 / MAP` |
| `FLIGHT & NAVIGATION` (620×600) | 任务类型 + 阶段；下一事件倒计时；阶段流水线（Ascent 四段/Landing 三段/Rendezvous 六段/AutoTransfer 四段/Script 步骤/NodeBurn 三段）；详情；近期/未来事件两列；时间轴条（过去灰、未来青、now 绿）；导航目标/相位角/信号/warp/路由/自动转移状态；`OPEN MAP` / `OPEN PLANNER F3` |
| `RENDEZVOUS & DOCKING` (620×620) | 目标卡（或最近 4 艘可选船）；距离/闭合率/相对速度/LVLH/相位；TCA 与最小距离；LVLH 相对运动图（过去灰/未来青/当前黄，目标红点，量程环）；对接面板（端口匹配、轴向/横向、闭合速度、角/滚转误差、2D 对准靶 1 m→24 px、容差环、滚转指针）；六项上锁清单（端口尺寸、距离 <0.4 m、对准 <5°、闭合 <0.4 m/s、目标被动、端口空闲，阈值来自 `TryDock`/`ValidJoint`）；RCS 余量/能力；overlay chips（TARGET/PORTS/ORBITS/TRAIL/SOI） |
| `AUTOPILOT` (620×660) | 程序名/onboard·manual；阶段/耗时/下一事件；详情；所有权徽标；命令卡（命令/实际油门、姿态误差、SAS、q/加速度与包线及实测峰值）；Q/MaxQ、ACCEL/4g 条；执行器力矩（Gimbal/RCS/Wheel、Max、Wheel 饱和、节点进度）；互锁（COMMAND LINK / POWER / FUEL / HULL INTACT / THERMAL）；warp/信号；事件日志；安全动作 `TAKE OVER / CANCEL AUTOPILOT / STOP BURN`（调用 `TakeOverGuidance` / `CancelAutoTransfer` / `CancelMissionScript` / `StopNodeBurn` / `CancelTargetWarp`，不绕过板载限制） |

### F2 Hub

`SCosmVisualizationHub`（728×38，顶部居中 Z=290，`SelfHitTestInvisible` 容器）：`VISUALIZATION` 标签 + 六个彩色面板开关（高亮=已打开）+ `ALL` / `CLOSE ALL` / `X`。控制面板 `VISUALIZATION [F2]` 提供同样的六窗口按钮、`VIZ HUB [F2]`、`STEP`、`CLOSE ALL`。

`IsVisualizationPointerOver()` 汇总 Hub 与全部窗口的指针命中，并接入：相机拖动/左键观察、地图拖拽与点击、地图缩放、放置确认/取消，避免点窗口时误触地图/相机。

---

## 4. 机动节点微调与 KSP 风格地图手柄

### 4.1 微调（底部节点面板 + 键盘 + 新窗口）

- STEP 阶梯 `50 / 10 / 5 / 1 / 0.1 m/s`（`VizManeuverSteps`）。
- `AdjustManeuverNodeByStep(Axis, ±1)` 使用 `STEP × 修饰键`；底部 HUD 节点面板的 `P±/N±/R±`、虚拟控制面板的 `PRO±/NRM±/RAD±` 和调试键 `U/I/O/P` 全部改为按步长；`T±` / `PageUp/PageDown` 改 `MoveManeuverNodeByStep`（0.125 周期 × 修饰键）。
- 修饰键：Shift ×0.1、Ctrl ×0.01、Shift+Ctrl ×0.001（`CosmVisualizationMath::FineModifierScale`）。
- 节点摘要第三行显示 `STEP <当前有效步长> m/s (Shift x0.1 Ctrl x0.01)`；MANEUVER 窗口 `STEP` 按钮循环档位（`CycleManeuverStep`）。

### 4.2 地图手柄（`ACosm3DMapPawn`）

- 选中节点处绘制三个双向轴共 6 个手柄：PRO（绿）/ RET（同轴反向）、NRM（紫）/ ANTI-NRM、RAD（蓝）/ ANTI-RAD；轴长按节点深度换算为约 68 px（`HandleLengthM = metersPerPixel × 68`）；轴旁显示 `PRO/NRM/RAD ±值 m/s`；hover 手柄白色放大并提示 `DRAG (Shift fine)`。
- 屏幕几何由 `GetManeuverHandleScreen(PC, Out)` 统一计算（投影节点、每轴端点、归一化屏幕方向、`MpsPerPixel`、`HandleLengthM`）；`HitTestManeuverHandleAtScreen` 以 18 px 半径选中最近的 6 个手柄之一。
- **灵敏度随缩放与轨道尺度变化**（`CosmVisualizationMath::ManeuverHandleMpsPerPixel`）：
  `MetersPerPixel = (2·DistCm·tan(FOV/2)/ViewH) / (MapScale·100)`；
  `m/s per px = clamp(0.5 · v_orbit · MetersPerPixel / r_orbit, 0.01, 2000)`。
  放大相机 → 每像素对应更小 Δv（更精细）；缩小 → 更粗；拖动幅度线性映射，并叠加 Shift/Ctrl 修饰。
- 交互：`OnConfirmPlacement`（地图 LMB 按下）先做手柄命中 → `BeginManeuverHandleDrag(Handle, Screen, AxisDir, MpsPerPixel)`，不启动相机拖动/轨道点击；`UpdateMapDrag` 在拖动中每帧调用 `UpdateManeuverHandleDrag`（按轴屏幕方向投影位移，>0.15 px 才重建链，避免抖动）；松手 `EndManeuverHandleDrag(false)`（显示节点状态）；取消恢复原值。`UpdateManeuverHandleHover` 每帧更新 hover（指针在 UI 上或菜单打开时清除）。
- 手柄顺序：0 PRO / 1 RET / 2 NRM / 3 ANTI-NRM / 4 RAD / 5 ANTI-RAD（Axis = Index/2，Sign：偶数 +1、奇数 -1）。

---

## 5. 3D 地图叠加（`ACosm3DMapPawn`）

- `DrawMap()` 末尾调用 `DrawVizOverlays()`，读取 `FCosmMapOverlayFlags` 与 15 Hz 快照：
  - `TRAIL`：当前 SOI 内的历史尾迹 polyline（琥珀）。
  - `GROUND`：体固系地面轨迹（历史 + 未来）映射回惯性面点（青绿，忽略遮挡以便贴地可见）。
  - `SOI`：当前 SOI 天体与导航目标天体的 SOI 圆环（黄）。
  - `TARGET`（交会）：船→目标连线、目标标记、TCA 连线/标记与 miss 文本。
  - `PORTS`（对接）：主船/目标船所有可用端口的位置点 + 外法向线段 + 标签（金/红）。
- 旧层开关接入：`ORBITS`（`DrawVesselOrbits` 关时清空 `LiveOrbitLines` 并隐藏）、`NODE`（`DrawManeuverNode` 关时同时隐藏手柄并清 hover）、`ARCS`（转移候选/活动弧）。默认值与原行为一致。

---

## 6. 代码位置

新增：
- `Source/CosmFoundry/Public/CosmTelemetry.h`：快照/采样/事件/overlay 枚举、`CosmVisualizationMath`、`FCosmVizSampleRing`。
- `Source/CosmFoundry/Private/CosmTelemetrySubsystem.h/.cpp`：采样/事件/快照构建/自动导出。
- `Source/CosmFoundry/Private/SCosmVisualizationWindows.h/.cpp`：Hub + 六窗口 + 自绘六页。
- `Source/CosmFoundry/Private/Tests/CosmVisualizationTests.cpp`：`CosmFoundry.Viz.Math`（编辑器）与 `CosmFoundry.Flight.VisualizationWindows`（玩法，覆盖六窗口开关/持久化/快照/自动导出/微调/手柄拖拽/交会对接快照）。

修改：
- `Plugins/CosmVessel/.../CosmVesselActor.h/.cpp`：只读访问器 `GetAutomationCommand`、`GetLastAppliedThrustN`、`GetHullMaxTemperatureK`、`GetLastJointUtilization`（`SetMaxJointUtilizationGauge` 同步缓存）。
- `Source/CosmFoundry/Public/CosmPlayerController.h`、`Private/CosmPlayerController.cpp`：窗口生命周期、指针命中、overlay flags、微调/手柄拖拽、安全动作、设置读写、控制面板 `VISUALIZATION` 区、底部节点面板/虚拟面板/调试键改用步长函数、`GetActiveNodeDeltaSummary` 显示 STEP。
- `Source/CosmFoundry/Private/CosmInputRouterComponent.cpp`：`ToggleVisualizationHub` 绑定 F2（+ Ctrl）。
- `Source/CosmFoundry/Public/Cosm3DMapPawn.h`、`Private/Cosm3DMapPawn.cpp`：手柄几何/命中/绘制、`DrawVizOverlays`、旧层开关。

---

## 7. 已知限制 / 后续

- 时标：遥测采样按模拟时间 0.25 s；高曲率（100000×）每帧一个样本，不做逐帧插值。
- 遥测环仅内存（每船 1024 条）；磁盘导出仅写主控船样本 + 全船事件（避免 10k 集群时文件爆炸）。
- 对接“上锁检查”是可视化提示；真正对接仍由 `TryDock` 复核。`ClosingSpeedMps` 用端口相对速度幅值（含角速度贡献），与 `TryDock` 判据一致。
- 2D 轨道图把结果/目标轨道投影到当前轨道平面基上显示；跨平面变化以投影呈现，精确要素仍以文本为准。
- 界面文案英文（与现有 UI 一致）；设计与验证文档中文。

---

## 8. 监测器整合（S15，2026-12-23）

S14 的可视化/遥测状态接入两处监测界面，共用同一份 `live-<pid>.json`：

- **数据层**：`FCosmMonitorSample` 新增 `TaskKind/TaskPhase/NextEvent/NavTarget`、`AutopilotProgram/Phase/Owns/AttitudeError/Throttle`、`Alarms`、`RecentEvents`（最新 3 条 `FCosmMonitorEvent`）、`VizPanelsOpen/bVizHubOpen/VizPanelsText/VizSnapshotMs/VizPaintMs`、`bTelemetryExportOn/ExportFile/ExportedSamples/ExportedEvents/TelemetryRotations/TelemetryRingSamples/TelemetryRingEvents`、`ChargeEC/ChargeCapacityEC/NetPowerECPerSec/HeatTempK/HeatLimitK/HeatShieldCoverage/MaxJointUtilization/TotalDeltaVMps/CurrentStageDeltaVMps`。`Tick()` 4 Hz 刷新时由 `FillTelemetryView` 从 `UCosmTelemetrySubsystem::GetSnapshot` 与控制器/遥测 getter 填充，并写入 `Metrics`（`charge_cap_ec/net_ec_per_s/heat_k/heat_limit_k/joint_utilization/total_dv_mps/current_stage_dv_mps/attitude_error_deg/viz_panels_open/viz_hub_open/viz_snapshot_ms/viz_paint_ms/auto_export/telemetry_samples/telemetry_events/telemetry_rotations/telemetry_ring_samples/telemetry_ring_events`）；无控制器/时钟分支调用 `ResetTelemetryFields` 保持默认安全值。
- **`Publish()`**：`live-<pid>.json` 追加 S14 字段与 `alarms` / `recent_events` 数组（保留全部旧字段）。舰队实体的高度/速度改为体相对（减去 `FCosmBodyInfo` 的 `UniPosM/UniVelMps`），修复原宇宙坐标导致的异常数值。
- **游戏内 F4 面板**（`SCosmMonitor.h`，500×700）：新增 `FLEET ROSTER nearest 3`、`FLIGHT TELEMETRY / VISUALIZATION`（任务/下一事件/自驾/资源/报警/VIZ/EXPORT 两行）、`RECENT FLIGHT EVENTS`（3 行），底部新增 `FLUSH EXPORT`（`FlushTelemetryExport` → `FlushExports`）与 `VIZ HUB`（`ToggleVisualizationHub`）按钮，新增控制台 `CosmMonitor flush|hub`。文本用 Slate 字体测量自动省略号裁切。
- **独立桌面程序**（`Tools/FlightMonitor`）：顶部卡片增至 6 张（新增“任务”）；`Dashboard.Telemetry` 新视图显示任务、下一事件、自动驾驶、电量/热/载荷/Δv、报警、可视化、导出、最近飞行事件；顶栏“飞行遥测”按钮（`--telemetry`）与任务/诊断三视图互斥；CSV 追加新数值列。

## 9. UI 命中与优先级修复（S16，2026-12-23）

- 修复“打开一个可视化窗口后其它窗口/Hub 无法点击”的 Slate 命中拦截：六个窗口、转移规划器、架构调试器、虚拟发射按钮、地图选择/菜单的全屏宿主由 `Visible` 改为 `SelfHitTestInvisible`，仅各自面板叶控件参与命中；详见 `Docs/Verification/S16_UI_AVAILABILITY_2026-12-23.md`。
- F2 Hub 升至 Z=290（窗口 241–246、规划器 250、F4 监测器 280 之上），默认窗口级联 Y 从 92 改到 132（避开 Hub 条带）；Hub 右侧 `X / CLOSE ALL / ALL` 从右向左重排修复重叠；窗口支持点击置顶（`VizZOrder` 重新挂载 241–246）。
- F4 监测器/架构窗口/可视化窗口指针保护补齐到相机、地图、放置、缩放与殖民地视图；`CosmFoundry.Flight.VisualizationWindows` 增加 Slate 命中回归断言（RenderedGame 执行）。
