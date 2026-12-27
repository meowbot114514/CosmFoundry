# Aero Monitor 游戏外监测程序与独立窗口定位修正 · 2026-12-27

环境 Win64、.NET Framework 4.x（`C:\Windows\Microsoft.NET\Framework64\v4.0.30319\csc.exe`）、UE 5.8；基线 `main` 的 `35af5c5`。设计说明见 [Aero Monitor 使用说明](../Design/AERO_MONITOR.md) 与 [Aero Lab 风洞与姿态响应](../Design/AERO_LAB.md)。

## 背景与定位修正

上一轮演示把开发模式 `-CosmAeroLab`（在独立 Unreal 进程里显示风洞界面）当成“游戏外独立程序窗口”。实际需求中的“游戏外独立程序窗口（类似可视化检测系统）”是指与 [FlightMonitor](../Performance/FLIGHT_MONITOR.md) 同类的**游戏外监测程序**：独立进程窗口、不启动游戏、只读跟随实时数据。本轮新增 `Tools/AeroMonitor`（C# WinForms），构建为 `Saved/Tools/CosmAeroMonitor.exe`，实时读取 `UCosmFlightAeroRecorder` 写出的 `Saved/AeroLab/Flight/flight-aero-*.csv`，形成“游戏内 `AERO INFO / FLIGHT` 浮窗 + 游戏外 Aero Monitor 监测程序”两种独立窗口；`-CosmAeroLab` 保留为可脱离 VAB 的独立风洞窗口（开发用），文档中不再称其为游戏外监测窗口。本轮未修改任何 UE 游戏源码或 `Config/CosmSystem.json`。

## 实现摘要

- `Tools/AeroMonitor/AeroMonitor.cs`：入口与参数（`--dir`、`--file`、`--topmost`、`--size`、`--snapshot`、`--samples`、`--timeout`）；目录会话发现与最新会话自动跟随/轮换；按字节偏移增量尾读（半行缓冲、坏行/短行计入 `skipped`、文件截断重读、`FileShare.ReadWrite|Delete`）；35 列 CSV 解析（引号、逗号、`""` 转义）；`LIVE / IDLE / PAUSED / HISTORY / WAITING` 状态机；鼠标/键盘交互与快照导出（PNG + 同名 JSON 摘要）。
- `Tools/AeroMonitor/AeroDashboard.cs`：自绘深色仪表盘（顶栏与会话下拉、6 张指标卡、Mach/q/AoA-Slip/极线四图、飞行器与大气、气动力/力矩/系数、会话与统计、时间轴与事件标记）；最小窗口尺寸下压缩右栏与图例；极线支持 `Cd–Mach / Cl–AoA / Cm–AoA` 页签。
- `Tools/AeroMonitor/Start.cmd`、`Scripts/Test/RunAeroMonitor.cmd`、`Tools/AeroMonitor/Test.ps1`、`Docs/Design/AERO_MONITOR.md`。

## 实测记录

| 检查 | 结果 | 证据 |
| --- | --- | --- |
| 程序编译（`Tools\AeroMonitor\Start.cmd --build`） | 成功，生成 `Saved/Tools/CosmAeroMonitor.exe`（47,104 字节） | 构建日志无错误；`Saved/Tools/CosmAeroMonitor.exe` |
| `Tools/AeroMonitor/Test.ps1` | **通过**：① 实时会话轮换（A→更新会话 B）；② 增量尾读（半行拼接、坏行 `skipped=1`、限幅样本统计）；③ `--file` 回放带逗号/引号船名且末尾无换行 | 输出 `AeroMonitor live rotation, incremental tail, malformed-row recovery and replay passed. ...\Saved\Tools\TestAero-f1f8eef18abe482d8bd3111b157508dd` |
| 最小窗口布局（`--file` + `--size 1080x720`） | 约束到最小外部窗口 1120×800，右栏/图例自动压缩，无截断 | 临时快照 `aeromon_test_narrow.png`（1120×800） |
| 历史会话回放（`flight-aero-20261227-211949-779.csv`，reentry） | rows 1215、skipped 0、`HISTORY`；MAX Q 9500.894 Pa @ T+55.36 s、MAX MACH 0.85657 @ T+41.12 s；与 PowerShell 独立逐行统计完全一致 | 临时快照 `aeromon_test_reentry.png/.json` |
| 实机飞行（一）：`RunGame.ps1 -Scenario reentry`（PID 36992，`Launch-reentry-20261227-220317.log`） | 新会话 `flight-aero-20261227-220341-180.csv`；点击游戏窗口后真实按 `O` 打开游戏内 `AERO INFO / FLIGHT`（RECORDER ON，行数滚动）；外部 `CosmAeroMonitor.exe --topmost` 自动跟随并显示 `LIVE`（1126 行 @ T+113.0 s，Mach 0.413、q 8.94 kPa、AoA +131.53°，与游戏内浮窗同刻对照）；`--snapshot` 实时导出 `state=LIVE rows=1833 skipped=0` | `Saved/Screenshots/AeroMonitor.png/.json`、`AeroMonitorPair.png`（首轮整屏） |
| 实机飞行（二）：重开 `RunGame.ps1 -Scenario reentry`（PID 9340，`Launch-reentry-20261227-220747.log`） | 新会话 `flight-aero-20261227-220906-198.csv`；游戏窗口左侧 + 外部 Aero Monitor 右侧并排。T+72 s 再入段：游戏内浮窗 rows 722、ALT 8.853 km、SPEED 182.3 m/s、MACH 0.589、q 9.010 kPa；外部窗口 `LIVE` rows 718、T+72.0 s、ALT 8.914 km、Mach 0.589、q 9.02 kPa、AoA +132.64°、Cd 3.2730、MAX MACH 0.857 @ T+41.1 s、MAX Q 9.50 kPa @ T+55.3 s（外部落后约 0.4 s，对应 0.5 s 刷新批次） | `Docs/Verification/AeroMonitorLive.png`（外部窗口）、`Docs/Verification/AeroInfoLive.png`（游戏内窗口）、`Saved/Screenshots/AeroMonitorPair.png`（整屏） |

说明：验证期间关闭了先前演示窗口以释放快捷键与窗口焦点；第（二）次实机为最终代码。本轮没有改动 UE 源码，上一轮在同一基线代码上的编辑器 273/273、离屏 3/3、玩法 9/9 仍然适用，无需重新运行。

## 复测命令

```powershell
# 外部监测程序构建 + 自动化（实时轮换、增量尾读、回放）
powershell -NoProfile -ExecutionPolicy Bypass -File Tools\AeroMonitor\Test.ps1

# 启动外部监测程序（默认跟随 Saved\AeroLab\Flight，自动 LIVE）
.\Tools\AeroMonitor\Start.cmd
# 指定目录 / 回放 / 置顶 / 快照
.\Tools\AeroMonitor\Start.cmd --dir "D:\...\Saved\AeroLab\Flight"
.\Tools\AeroMonitor\Start.cmd --file "Saved\AeroLab\Flight\flight-aero-20261227-220906-198.csv"
.\Tools\AeroMonitor\Start.cmd --topmost

# 实机对照：进入后再运行 Aero Monitor，游戏内按 O 打开 AERO INFO / FLIGHT
.\Scripts\Test\RunGame.ps1 -Scenario reentry
```

## 追加：2D / 3D 火箭气流演示与几何旁文件（同日后续）

需求：为独立监测窗口增加更多飞行可视，例如 2D 和 3D 火箭气流演示。

### 实现摘要

- **游戏端几何旁文件**：`UCosmFlightAeroRecorder`（`CosmFlightAeroRecorder.h/.cpp`）在会话首次记录与飞行中切换级段时写出/追加 `flight-aero-<时间戳>.parts.csv`（19 列：`vessel_stage,com_x_m,com_y_m,com_z_m,name,part_stage,rel_x_m,rel_y_m,rel_z_m,dim_x_m,dim_y_m,dim_z_m,qx,qy,qz,qw,wing_area_m2,top_diameter_m,flags`；坐标与 `cp_*` 同为箭体根坐标系，`com_*` 取 `AVessel::GetCenterOfMassLocalM()`；`flags`：1 圆形、2 锥、4 隔热盾、8 翼面、16 降落伞）。新增 `PartsCsvHeader()`、`FormatPartRow()`、`FormatPartsRows()`；`CosmFoundry.AeroLab.FlightRecorder` 增加 19 列表头、引号转义、尺寸/四元数与标志位断言。
- **监测程序 2D/3D 气流视图**：新增 `Tools/AeroMonitor/AeroFlow.cs`。
  - `FLOW 2D / 火箭气流（侧视）`：由 `aoa_deg`/`slip_deg` 驱动来流方向的侧视流线（轮廓外推偏转、蓝→青着色、移动亮划与方向箭头）、M ≥ 1.05 的 ±Mach 角激波虚线（`SHOCK μ`）、大攻角尾流摆动、推力尾焰、速度 `V` / 阻力 `D` / 升力 `L` / 推力 `T` 矢量与自动避让标签、AoA 圆弧、COM/CP 标记、右上读数与页脚。
  - `FLOW 3D / 火箭气流（可拖动旋转）`：按 `.parts.csv` 生成盒体/12 边棱柱或锥台的 3D 火箭（深度排序、双面光照、按部件类型着色）、前后分层 3D 流线、M ≥ 1.05 的 8 条 3D 激波锥线、CP/COM 3D 标记、坐标三轴（`Z`/`V`/`F`）与转台参考环；左键拖动旋转，双击或 `RESET` 复位，`AUTO`（默认开）自动慢速旋转。无 `.parts.csv` 的旧会话使用 9 部件示意火箭（`schematic`）。
  - `AeroMonitor.cs` / `AeroDashboard.cs`：顶部新增 `FLOW / 2D · 3D 气流演示`（默认）与 `TELEMETRY / 遥测曲线` 页签（`Tab` 切换，`1`/`2` 直选）；窗口默认客户区 1360×900（最小外框 1140×820）；新增 `--view <flow|telemetry>`、`--cursor <maxq|maxmach|秒>`；快照 JSON 增加 `view` 与 `geometry`（`source`、`vessel_stage`、`block_stage`、`part_count`、`max_radius_m`、`length_m`）；`Start.cmd` 编译列表追加 `AeroFlow.cs`。
  - `Test.ps1` 增加 `.parts.csv` 多级段解析、`--view` 切换、`--cursor maxq`/秒与回放 `fallback` 断言。

### 实测记录（最终代码）

| 检查 | 结果 | 证据 |
| --- | --- | --- |
| 编辑器构建（含几何旁文件） | 成功 | `Saved/Logs/Build-CosmFoundryEditor-Development-20261227-223130.log` |
| `CosmFoundry.AeroLab`（含扩展后的 FlightRecorder 几何断言） | **4/4 通过** | `Saved/Logs/Tests-20261227-223305.log` |
| 编辑器全量 | **273/273 通过** | `Saved/Logs/Tests-20261227-225356.log` |
| 玩法回归（同上一轮 9 项过滤） | **9/9 通过** | `Saved/Logs/GameplayTests-20261227-225437.log` |
| `Tools/AeroMonitor/Test.ps1`（实时轮换、增量尾读、回放 fallback、`.parts.csv` 三级段、FLOW/TELEMETRY、`--cursor maxq/秒`） | **通过** | 输出 `...flow 2D/3D geometry and view switching passed.`，目录 `Saved/Tools/TestAero-0e262ec9607a47f38ffa98aa7a36bb6c`；`CosmAeroMonitor.exe` 82,432 字节（22:50:25） |
| 实机再入（`Launch-reentry-20261227-225049.log`，PID 26588） | 会话 `flight-aero-20261227-225110-640.csv` 与 `.parts.csv`（`vessel_stage=0`：16 部件）；FLOW 视图实时窗口 `LIVE`：T+61.5 s、613 行、M 0.677、q 9.28 kPa、AoA +133.83°、Slip -42.14°、Drag 201.3 kN、Lift 130.4 kN、16 部件几何；`--view telemetry --cursor maxq` 实时快照 `state=LIVE rows=1436 cursor=550`（T+55.3 s MAX Q，M 0.748）、`geometry=parts/16` | `Docs/Verification/AeroMonitorFlowLive.png`、`Docs/Verification/AeroMonitorLive.png`、`Saved/Screenshots/AeroMonitorPair.png` |
| 离线快照：上升段 MAX Q（`AscentPlanner` 会话 `flight-aero-20261227-224035-900.csv` + `.parts.csv` 29 行：级段 0=21 部件、1=8 部件） | `--cursor maxq`：T+52.6 s、M 1.431、q 34.91 kPa、AoA +6.30°、Slip -0.91°、Drag 319.3 kN、Lift 34.4 kN、Thrust 2.40 MN；2D 激波 `SHOCK μ 44.3°`，3D 21 部件 + 激波锥 | `Docs/Verification/AeroMonitorFlowAscent.png` |
| 离线快照：旧 CSV 无旁文件（`flight-aero-20261227-211949-779.csv`） | `--cursor maxq`：`geometry=fallback` 9 部件；T+55.4 s、M 0.747、AoA +135.01°、q 9.50 kPa，2D/3D 以示意火箭显示 | 临时快照 `aeromon_flow_reentry_maxq.png/.json` |

### 追加复测命令

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File Tools\AeroMonitor\Test.ps1
# 上升段 MAX Q 快照（2D/3D 气流）
.\Tools\AeroMonitor\Start.cmd --file "Saved\AeroLab\Flight\flight-aero-20261227-224035-900.csv" --cursor maxq
# 实机：默认 FLOW 视图，拖动 3D 旋转，Tab 切 TELEMETRY
.\Scripts\Test\RunGame.ps1 -Scenario reentry
.\Tools\AeroMonitor\Start.cmd --topmost
```
