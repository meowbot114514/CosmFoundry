# Aero Monitor 交互分析深化——实现与验证（2026-12-29）

在 `main`（基线 `d49ac03`）的 `Tools/AeroMonitor/` 上继续优化监测系统：为遥测曲线加入悬停读数与点击定位，为会话告警加入时间轴轨迹、计数与逐条跳转，并补充快照自动化探针。**仅改外部监测程序与文档**，不改存档、`Config/CosmSystem.json`、记录器 CSV 格式、气动模型或游戏逻辑；快照 JSON 仅新增字段，既有字段保持兼容。

## 1. 实现内容

### 1.1 TELEMETRY 曲线悬停读数与点击定位
- 四个曲线图（MACH、DYN PRESS、AoA/SLIP、POLAR）在绘制时记录 plot 矩形与坐标映射（`chartPlots/chartMap*`，`AeroDashboard.cs`）。
- 悬停（`UpdateHover` → `ChartSampleAt`）：
  - 时间序列图按鼠标 X 在当前可见窗口（`WindowIndices`）内吸附最近样本，绘制竖向虚线 + 吸附圆环 + 2 行读数浮框：`T+xx.x s · xx.x km` 加 `Mach … · V … m/s` / `q … kPa · Mach …` / `AoA …° · Slip …°`。
  - 极线图（Cd–Mach / Cl–AoA / Cm–AoA）按样本点在屏幕坐标上的最近距离吸附，绘圆环 + `M … · Cd …` / `AoA … · Cd/Cl/Cm …` 浮框。
  - AoA/Slip 图同时圈出两条曲线上的样本点（薄荷绿 AoA + 粉色 Slip）；悬停不改变游标。
- 点击（`HandleLeftClick`）：点击任意 plot 跳到当前窗口内最近样本并进入 `PAUSED`（`JumpToSample`）；窗口随后以新游标结尾。图表区域鼠标指针为十字，hover 变化时才重绘。
- 曲线图例仍显示当前游标值；浮框明确标注被探针样本的 `T+` 时间与数值。

### 1.2 会话告警轨迹与导航
- `UpdateStats` 在逐行统计时增量维护 `alarmSampleIdx`/`criticalAlarmSampleIdx`（同一告警阈值，严重级别取该样本最严重者）；`ResetStats` 清空，`WorstAlarmIndex` 复用列表。
- `SESSION` 面板 meta 追加 `alarm N (M crit)`；宽度不足时自动压缩为 `ROWS · Hz · 时长 · lim · [skip] · alarm …`。
- 时间轴轨道上方新增会话告警刻痕（warning 琥珀、critical 粉色；按像素去重，严重优先）；图例动态居中布局，并按实际存在项显示 `telemetry event` 与 `alarm`（`alarm` 图标在同时存在两种级别时显示琥珀+粉双色）。
- 新增键盘：`[` / `]` 跳到上一个 / 下一个告警样本（不循环）；`Home` 跳到首样本；`Shift+←/→` 按 ±1.0 s 移动游标。
- 顺带修复时间轴/事件标记去重初始化 `int.MinValue` 导致首刻度相减溢出而被跳过的既有缺陷（首个 12g limiter 刻度、首个遥测事件菱形、及告警刻痕）；改为安全哨兵值。

### 1.3 快照自动化探针与 JSON（仅新增）
- `--hover <x>,<y>`：按客户区像素坐标调用与鼠标移动相同的 `UpdateHover`，重绘后保存 PNG；JSON 顶层新增 `hover` 对象（未指定 `--hover` 时为 `null`）：
  `{"x","y","target":"chart|part|polar_tab|hit|none", ...}`；chart 另含 `chart`（`mach/q/angles/polar`）、`chart_index`、`sample_index`、`time_s`；part 含 `part_id`；polar_tab 含 `tab_index`；hit 含 `key`。
- `--click <x>,<y>`：按客户区像素坐标执行一次左键点击处理（`HandleLeftClick`）后再保存；可驱动图表跳转、PARTS 行选择、排序/视图切换、时间轴、面板跳转等。探针模式忽略 `open`/`session` 弹窗动作，结束后清空拖拽状态。
- `stats` 新增 `alarm_samples`、`critical_alarm_samples`、`first_alarm_time_s`、`last_alarm_time_s`。

## 2. 验证

| 项目 | 结果 | 证据 |
| --- | --- | --- |
| `Tools/AeroMonitor/Start.cmd --build` | **成功**（退出码 0） | 编译到 `Saved/Tools/CosmAeroMonitor.exe` |
| `Tools/AeroMonitor/Test.ps1` | **通过** | 输出 `... chart hover/click probes, alarm trace and legacy compatibility passed.`；目录 `Saved/Tools/TestAero-26c01ef02aba4b818797e77ec1b869be` |
| 真实大会话视觉/探针检查 | **通过** | `Saved/AeroLab/Flight/flight-aero-20261229-004731-432.csv`（3021 行、328.55 s、16 部件、8 个联动遥测事件）；临时快照目录 `C:\Users\meowb\AppData\Local\Temp\opencode\aero_p1\` |
| 1140×820 小窗口 hover 检查 | **通过** | `Saved/Tools/TestAero-26c01ef02aba4b818797e77ec1b869be\charts\hover_small.png` |

### 2.1 `Test.ps1` 新增断言

- 告警轨迹统计：
  - tail fixture（仅 T+0.4 s 样本触发 CHUTE HOT）：`alarm_samples=1`、`critical_alarm_samples=1`、`first/last_alarm_time_s=0.4`。
  - ext fixture（T+0.1/0.2 s）：`alarm_samples=2`、`critical_alarm_samples=2`、首末 `0.1/0.2`。
  - legacy 35 列 CSV：`alarm_samples=0`、`critical_alarm_samples=0`、首末 `0`。
  - charts fixture（T+40/60/80 s 告警，其中 T+80 s 为 CHUTE HOT 严重）：`alarm_samples=3`、`critical_alarm_samples=1`、首末 `40/80`。
- 图表 hover 探针（`--size 1360x900 --view telemetry --cursor 100`，6 个样本 T+0/20/40/60/80/100 s）：
  - `--hover 272,320` → `target=chart, chart=mach, chart_index=0, sample_index=3, time_s=60`，游标保持 `5`。
  - `--hover 764,320` → `chart=q, chart_index=1, sample_index=3, time_s=60`。
  - `--hover 272,649` → `chart=angles, chart_index=2, sample_index=3, time_s=60`。
  - `--hover 800,650` → `chart=polar, chart_index=3, sample_index=3, time_s=60`。
- 图表点击探针：`--click 272,320` → 游标由 5 跳到 `3`，`latest.universe_s=60`，`state=HISTORY`，`hover=null`。
- PARTS 行探针（ext fixture，1360×900，`--cursor 0.1`）：
  - `--hover 100,245`（表首行，LOAD 排序 `fin_basic` 2500 N）→ `hover.target=part, part_id=fin_basic`，`selected_part=null`。
  - `--click 100,245` → `selected_part.part_id=fin_basic`、`moment_y_nm=-6250`，`hover=null`。
- 回归：原有实时轮换、尾读/坏行恢复、回放、几何、热/结构、遥测联动、CP–COM/派生指标、`--select`、小窗口 PARTS、旧 35 列兼容全部通过。

### 2.2 视觉检查要点

- 真实大会话 `--cursor 100 --view telemetry`：悬停 Mach 图 T+60.0 s 显示 `Mach 2.000 · V 594.2 m/s · 16.8 km`、q 图 `q 31.15 kPa · Mach 2.000`、AoA 图 `AoA +7.66° · Slip -0.58°`（双圆环）、极线图 `M 2.932 · Cd 1.5803`；点击 Mach 图 T+60 s 后游标跳至样本 600（T+60 s），时间窗与图表随新游标重排（本会话首段显示 0–120 s、曲线截至 T+60 s）。
- `charts/telemetry.png`：时间轴上 40/60 s 为琥珀告警刻痕、80 s 为粉色刻痕；底部图例含 `alarm` 双色图标；SESSION meta 显示 `alarm 3 (1 crit)`。
- `ext/parts_hover_row.png` / `parts_click_row.png`：hover 卡片 `HOVER` 与点击钉选 `PINNED` 正常，行/2D/3D 联动不受影响；meta 显示 `alarm 2 (2 crit)`。
- 1140×820：hover 浮框、告警时间轴刻痕与告警图例、SESSION meta 均完整显示。

## 3. 限制与说明

- 本轮仍只验证 Aero Monitor 外部程序（构建 + `Test.ps1` + 生成 PNG/JSON 人工检查 + 真实历史 CSV 回放），未重跑 UE 构建/玩法测试；未改变游戏端数据。
- 图表悬停/点击只在当前可见窗口样本中取最近者，不插值；点击后窗口以新游标结尾并重排。`--hover`/`--click` 坐标是客户区像素，依赖 `--size` 布局，默认尺寸 1360×900 下测试坐标固定。
- 探针点击不模拟拖拽/鼠标释放和弹出菜单（`open`/`session` 被忽略）；`--click` 与 `--hover` 同时给出时先执行点击、再按点击后的布局应用 hover。
- 告警轨迹按已加载样本与同一阈值统计，不持久化；`[`/`]` 不循环；像素去重可能合并极密集告警的显示刻痕，但统计数据仍按样本计数。

复跑命令：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File Tools\AeroMonitor\Test.ps1

# 图表 hover / click 探针（1360x900 客户区）
.\Saved\Tools\CosmAeroMonitor.exe --file "<csv>" --telemetry-dir "<telemetry-dir>" --view telemetry --cursor 100 --hover 272,320 --snapshot "<out>\hover.png" --timeout 10
.\Saved\Tools\CosmAeroMonitor.exe --file "<csv>" --telemetry-dir "<telemetry-dir>" --view telemetry --cursor 100 --click 272,320 --snapshot "<out>\click.png" --timeout 10
```
