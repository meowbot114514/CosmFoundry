# S15 监测器整合 S14 飞行遥测与可视化 — 2026-12-23

依据用户要求“同样按照当前新增内容修改监测系统独立程序窗口的内容”，把 S14 新增的遥测/可视化/自动驾驶/导出/事件/资源状态接入监测系统两侧：游戏内 F4 面板（`UCosmMonitorSubsystem` + `SCosmMonitor`，数据来自 `live-<pid>.json`）和独立桌面程序（`Tools/FlightMonitor`，读取同一份 live JSON）。设计与字段说明见 `Docs/Performance/FLIGHT_MONITOR.md` 与 `Docs/Refactor/INFO_VISUALIZATION_DESIGN_2026-12-23.md` §8。

## 1. 变更内容

### 1.1 监测子系统（`CosmMonitorSubsystem.h/.cpp`）

- `FCosmMonitorSample` 新增 S14 字段：
  - 任务/自驾：`bTelemetryValid`、`TaskKind`、`TaskPhase`、`NextEvent`、`NavTarget`、`AutopilotProgram`、`AutopilotPhase`、`bAutopilotOwns`、`bHasAttitude`、`AutopilotAttitudeErrorDeg`、`AutopilotCommandThrottle`、`AutopilotActualThrottle`。
  - 报警/事件：`TArray<FCosmVizAlarm> Alarms`、`TArray<FCosmMonitorEvent> RecentEvents`（最新 3 条）。
  - 可视化：`VizPanelsOpen`、`bVizHubOpen`、`VizPanelsText`、`VizSnapshotMs`、`VizPaintMs`。
  - 自动导出：`bTelemetryExportOn`、`ExportFile`、`ExportedSamples`、`ExportedEvents`、`TelemetryRotations`、`TelemetryRingSamples`、`TelemetryRingEvents`。
  - 资源/载荷：`ChargeEC`、`ChargeCapacityEC`、`NetPowerECPerSec`、`HeatTempK`、`HeatLimitK`、`HeatShieldCoverage`、`MaxJointUtilization`、`TotalDeltaVMps`、`CurrentStageDeltaVMps`。
- `FillTelemetryView`（4 Hz 刷新时调用）从 `UCosmTelemetrySubsystem::GetSnapshot(*PC)` 与遥测 getter、`ACosmPlayerController` 的窗口状态取数，并写入 `Metrics`：`charge_cap_ec`、`net_ec_per_s`、`heat_k`、`heat_limit_k`、`joint_utilization`、`total_dv_mps`、`current_stage_dv_mps`、`attitude_error_deg`（有姿态目标时）、`viz_panels_open`、`viz_hub_open`、`viz_snapshot_ms`、`viz_paint_ms`、`auto_export`、`telemetry_samples`、`telemetry_events`、`telemetry_rotations`、`telemetry_ring_samples`、`telemetry_ring_events`。
- 无控制器/时钟分支调用 `ResetTelemetryFields` 保持安全默认值（`TaskKind="MANUAL"`、`AutopilotProgram="MANUAL CONTROL"`、`AutopilotAttitudeErrorDeg=-1` 等）。
- `Publish()`：`live-<pid>.json` 追加 S14 字段及 `alarms`、`recent_events` 数组，旧字段全部保留。
- 新增动作 `FlushTelemetryExport()`（`FlushExports` + 结果消息）、`ToggleVisualizationHub()`（与 F2 一致）；控制台新增 `CosmMonitor flush|hub`。
- 修复舰队 roster 的高度/速度：改为体相对（减去 `FCosmBodyInfo::UniPosM/UniVelMps`），不再显示宇宙原点距离。

### 1.2 游戏内 F4 面板（`SCosmMonitor.h`）

- 尺寸 422×562 → 500×700，重排全部区域（同时修正原 SOI/FLEET 行重叠）。
- 新增区域：
  - `FLEET ROSTER nearest 3`：名称、SOI、高度 km、速度 m/s、距离 km、状态（RAILS/MAN/LIVE）。
  - `FLIGHT TELEMETRY / VISUALIZATION`：TASK、NEXT、AUTO（程序/阶段/控制权/姿态误差）、EC/HEAT/JOINT/dV、ALARMS（最多 2 条）、VIZ（窗口数/名称/HUB/快照/绘制 ms）、EXPORT（文件/行数/轮转/环）。
  - `RECENT FLIGHT EVENTS`：最新 3 条（UT、类型、船只、详情），告警用琥珀色。
- 底部按钮：`RECORD/STOP + SAVE`、`FREEZE/RESUME`、`RELOAD TASKS`、`FLUSH EXPORT`、`VIZ HUB`；命中区域按新坐标重排。
- 文本通过 Slate 字体测量自动省略号裁切（`FitText`），防止超宽。

### 1.3 独立桌面程序（`Tools/FlightMonitor`）

- `Dashboard.cs`：
  - 顶部卡片 5 → 6 张，新增“任务 `<task_kind>`”卡（值为 `task_phase`）。
  - 新增 `Telemetry(g,x,y,w,h)` 飞行遥测视图：任务/下一事件、自动驾驶（程序/阶段/ONBOARD·MANUAL/姿态误差/命令与实际油门）、电量/净功率/热量/隔热覆盖/接头利用率/总与当前级 Δv、报警（最多 3 条，严重为粉色）、可视化窗口列表/HUB/快照/绘制/导航目标、导出文件与样本/事件/轮转/遥测环、最近飞行事件（最新在前，带 T− 与告警色）。
- `Monitor.cs`：
  - 右侧面板改为三态：任务列表 / 性能诊断 / 飞行遥测；顶栏新增“飞行遥测”按钮（`--telemetry` 启动），`--diagnostics` 仍进入诊断视图，按钮在对应视图显示“查看任务”。
  - 滚轮只在任务/诊断视图生效。
  - CSV 导出追加 18 个 S14 数值列。
- `Test.ps1`：测试帧加入 S14 字段；增加 `--telemetry --file ... --snapshot telemetry.png` 渲染校验与新指标 CSV 列断言。

### 1.4 兼容性说明

- `SCosmVisualizationWindows.cpp` 的匿名命名空间颜色常量改为 `Viz*` 前缀，避免与同一 unity 编译块内其他 Slate 源（`SCosmTransferPlanner.cpp` 等）重定义；纯重命名，无行为变化。
- 外部 FlightMonitor 旧版继续只读取原有字段即可工作；新字段为追加。

## 2. 自动化测试更新

- 新增编辑器测试 `CosmFoundry.Monitor.Fields`：校验 `FCosmMonitorSample` 的 S14 默认值（无效→`MANUAL`/`MANUAL CONTROL`/姿态与油门 sentinel/-1、自动导出默认开、报警/事件/窗口为空、热限 1500 K）及 `FCosmMonitorEvent` 默认告警为关。
- 扩展 `CosmFoundry.Monitor.Live`（ gameplay，`-Game` 与 `-RenderedGame`）：校验 S14 摘要已填充、打开 `VESSEL` 窗口 + F2 Hub 后 `View.VizPanelsOpen==1`/`bVizHubOpen`/`VizPanelsText`、资源/载荷字段有限、`FlushTelemetryExport` 消息、`live-<pid>.json` 含新键；关闭窗口/Hub 后导出性能报告；`-RenderedGame` 生成 `Saved/Screenshots/WindowsEditor/FlightMonitor.png`。
- 新增游戏测试 `CosmFoundry.Monitor.Telemetry`（fresh space，真实飞行器）：打开监测面板与 `VESSEL`/`ORBIT` 窗口 + Hub，验证 `View` 镜像 `TaskKind=="MISSION SCRIPT"`、`AutopilotProgram` 含 `MISSION`、`bAutopilotOwns`、`VizPanelsOpen==2`/`VizPanelsText` 含窗口名、`bTelemetryExportOn`/`ExportFile`/`ExportedSamples>0`、`RecentEvents` 含 `SCRIPT`（带船只与详情）、资源字段有限；调用 `FlushTelemetryExport` 后消息含 `Flushed telemetry export` 且导出行数 > 0；读取 `live-<pid>.json` 确认 `task_kind`/`autopilot_program`/`viz_panels_open`/`viz_panels`/`telemetry_export_file`/`alarms`/`recent_events` 存在；最后取消脚本、关闭窗口与面板。

## 3. 验收证据

| 检查项 | 命令 | 结果 | 日志 / 报告 |
|---|---|---|---|
| 编辑器构建 | `Scripts\Build\Build.cmd` | BUILD SUCCEEDED | `Saved\Logs\Build-CosmFoundryEditor-Development-20261223-041541.log` |
| 编辑器全量测试 | `Scripts\Test\RunTests.cmd` | **176/176 PASS** | `Saved\Logs\Tests-20261223-041557.log`（含新 `CosmFoundry.Monitor.Fields`） |
| 监测玩法测试 | `Scripts\Test\RunTests.cmd -Game -TestFilter CosmFoundry.Monitor` | **3/3 PASS**（Live / Telemetry / TravelReward） | `Saved\Logs\GameplayTests-20261223-041638.log` |
| 监测渲染测试（真实 Slate 绘制 + 截图） | `Scripts\Test\RunTests.cmd -RenderedGame -TestFilter CosmFoundry.Monitor.Live` | **1/1 PASS** | `Saved\Logs\RenderedGameplayTests-20261223-041706.log`；截图 `Saved\Screenshots\WindowsEditor\FlightMonitor.png` |
| 独立桌面程序测试 | `powershell -File Tools\FlightMonitor\Test.ps1` | **PASS**（心跳/重连/坏帧恢复/回放/遥测视图快照/新 CSV 列） | 输出 `Saved\Tools\Test-972372cd61d64b1799462ed50eec74f8`；遥测视图截图副本 `Saved\Screenshots\FlightMonitorTelemetryView.png` |
| 玩法回归 Baseline+Flight | `Scripts\Test\RunTests.cmd -Game -TestFilter CosmFoundry.Baseline+CosmFoundry.Flight` | **63/63 PASS** | `Saved\Logs\GameplayTests-20261223-041800.log` |
| 性能 ManualScale | `Scripts\Test\RunTests.cmd -Game -TestFilter CosmFoundry.Performance.ManualScale` | **1/1 PASS** | `Saved\Logs\GameplayTests-20261223-042650.log`；`Saved\TestReports\Performance\PERF-004\PERF-004-20261222-202707-001\Summary.json` |
| 自动转移冒烟 | `Scripts\Test\RunAutoTransferSmoke.cmd` | **PASS** | `Saved\Logs\AutoTransferSmoke-20261223-042722.log` |

补充观察：

- 独立程序遥测视图截图（`FlightMonitorTelemetryView.png`）：顶部 6 张卡片含“任务 MANUAL / LANDED”；右侧“飞行遥测 / 可视化”面板显示任务、下一事件、自动驾驶（MANUAL / 姿态误差 —）、电量/热/隔热 50%/接头 0.02/总 Δv 1234/当前级 900、报警 `LOW FUEL STAGE 0`、可视化 `1/6 窗口 [VESSEL] HUB 开`、快照 0.12 ms / 绘制 0.05 ms、导出 ON `flight-test-samples.csv`（样本 10/事件 2/轮转 0/环 8 样本/1 事件）、最近飞行事件 `T-0s STAGE Vessel_0 stage 1 -> 0`。
- 游戏内 F4 面板截图（`FlightMonitor.png`，RenderedGame）：500×700 面板在 1280×720 右侧完整显示，各区域无重叠；FLEET ROSTER 显示体相对高度 200 km / 速度 6449 m/s（修复后）。
- ManualScale（`PERF-004-20261222-202707-001`，PASS，NullRHI，5 s）：`manual_integration_count` 129,459；`manual_integration_ms` median 0.0163 ms / max 1.351 ms；`ledger_rows` median 1 / max 13；`max_joint_utilization` max **0.021024**（与 S14 轮次一致；监测器改动不涉及手动物理路径）。
- 冒烟：`CosmSmoke: AutoTransfer PASS target=Dustmoon phase=1 status=AUTO TRANSFER: ON -> Dustmoon  leg 1/1  DEPARTURE node dV 1483 m/s  Pe 220 km`。

## 4. 布局微调复验（最终代码）

在上述验证后按实机重启画面又做了三处小修改：

- `SCosmMonitor.h`：底部按钮宽度重排（`FREEZE 78`、`RELOAD TASKS 98`、`FLUSH EXPORT 104`、`VIZ HUB 60`）及对应点击阈值，修复实测中 `FLUSH EXPORT` 被省略为 `FLUSH EXPO...`；SOI 行缩写为 `orb/surf/Ap/Pe` 以完整显示；FLEET ROSTER 列宽重排（名称 176 / SOI 82 / 高度 56 / 速度 56 / 距离 48 / 状态 40），修复 `Foundry-1` 被省略。
- `SCosmVisualizationWindows.cpp`：局部变量 `RowH` 改名 `CellRowH`，避免 unity 编译块与 `SCosmTransferPlanner.cpp` 的匿名命名空间 `RowH` 冲突（纯重命名）。

| 检查项 | 结果 | 日志 |
|---|---|---|
| 编辑器构建（最终） | BUILD SUCCEEDED | `Saved\Logs\Build-CosmFoundryEditor-Development-20261223-043358.log` |
| 编辑器全量测试（复验） | **176/176 PASS** | `Saved\Logs\Tests-20261223-043623.log` |
| 监测玩法测试（复验） | **3/3 PASS** | `Saved\Logs\GameplayTests-20261223-043706.log` |
| 监测渲染测试（复验） | **1/1 PASS** | `Saved\Logs\RenderedGameplayTests-20261223-043749.log` |
| 可视化窗口玩法测试（复验） | **1/1 PASS** | `Saved\Logs\GameplayTests-20261223-043820.log` |

`CosmFoundry.Baseline+CosmFoundry.Flight`（63/63）、ManualScale（1/1）与自动转移冒烟在 041541 构建上通过；上述改动仅涉及监测面板文案/列宽与一个局部变量重命名，不触及模拟逻辑。

### 实机重启展示

已用最终构建重启监测系统：旧桌面查看器进程被替换为新版 `CosmFlightMonitor.exe --telemetry`，游戏以 `-Scenario normal -ExtraArgs -CosmMonitor` 启动（PID 随本次会话生成），查看器自动连接并切换到实时飞行遥测视图（实时连接、任务 `RAILS`、下一事件 `APOAPSIS`、电量/热/Δv、自动导出文件与最近飞行事件）。实机截图：`Saved\Screenshots\MonitorRestartDesktop.png`、`Saved\Screenshots\MonitorRestartGame.png`；实时遥测视图快照：`Saved\Screenshots\MonitorViewerLive.png`。
