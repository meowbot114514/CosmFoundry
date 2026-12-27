# Aero Monitor 游戏外气动监测程序

Aero Monitor 是类似 [FlightMonitor](../Performance/FLIGHT_MONITOR.md) 的**游戏外独立监测程序**：独立 WinForms 窗口（.NET Framework 4.x，`Saved/Tools/CosmAeroMonitor.exe`），由 `Tools/AeroMonitor/Start.cmd` 构建并启动。它不启动 Unreal、不是游戏进程、不与游戏建立端口或内存通信，只以只读方式跟随 `UCosmFlightAeroRecorder` 写出的实时飞行气动 CSV，因此可与游戏并排、放在副屏或事后离线回放。

![Aero Monitor 实时监测（再入段）](../Verification/AeroMonitorLive.png)

## 启动

```powershell
# 构建并启动（默认跟随 Saved/AeroLab/Flight）
.\Tools\AeroMonitor\Start.cmd
# 或
.\Scripts\Test\RunAeroMonitor.cmd
# 只编译：
.\Tools\AeroMonitor\Start.cmd --build
```

1. 先开游戏或先开监测程序均可。游戏进入任意有受控飞船的飞行场景（`cosm.AeroRecord 1`，默认开）后，`Saved/AeroLab/Flight/` 会出现 `flight-aero-<时间戳>.csv`，监测程序自动切换到该会话并显示 `LIVE`。
2. EXE 位于 `Saved/Tools/`，默认数据目录为 `Saved/AeroLab/Flight`。其他构建或用户目录可传 `--dir "D:\...\Saved\AeroLab\Flight"`。
3. 游戏端实现见 [AERO_LAB.md](AERO_LAB.md)（`UCosmFlightAeroRecorder`，`cosm.AeroRecord` / `cosm.AeroRecordHz`）。

## 界面

- **顶栏**：`AERO MONITOR / FLIGHT AERODYNAMICS MONITOR`、状态胶囊与说明、`冻结/继续`、`最新`、`打开回放`、`置顶`（切换窗口置顶）以及会话下拉（列出目录内全部 CSV，标注大小与修改时间，可切换历史会话或选“跟随最新记录（实时）”）。
- **指标卡（6 张）**：MACH（空速）、动压 q（密度）、攻角 AoA（侧滑）、气动载荷（阻力/升力）、阻力系数 Cd（Cl/Cm）、质量（燃料/油门）。
- **图表（4 个）**：
  - `MACH / 马赫数`：Mach 随时间，M 1.0 虚线参考。
  - `DYN PRESS / 动压 q`：q（kPa）随时间，窗口内标出 MAX Q 三角标记。
  - `AoA / SLIP / 攻角与侧滑`：AoA（青）与侧滑角（粉）随时间，0° 基准线。
  - `POLAR / 极线`：页签切换 `Cd–Mach`、`Cl–AoA`、`Cm–AoA`，显示所选时间窗口内的轨迹与当前点。
  - 时间窗口默认 120 s，滚轮在 15 / 30 / 60 / 120 / 300 / 600 / 1200 / 2400 s 间缩放。新会话从左侧向右延伸，超过窗口后滚动。
- **右栏**：
  - `VEHICLE / 飞行器与环境`：船名、GUID 前 8 位、级段、模拟时间、高度、大气密度/压力、温度/声速、推力/油门；右上显示天体名。
  - `AERO FORCES / 气动载荷`：阻力、升力、诱导阻力、载荷（kN）、力矩三分量（kN·m）、Cd/Cl/Cm、参考面积 S 与直径 D、CP 局部坐标；右上状态标签 `NOMINAL` / `VACUUM`（q ≤ 0.5 Pa）/ `12 G LIMITER`（当前样本 `limited=1`）。
  - `SESSION / 记录与统计`：文件名、行数、跳过行数、时长、采样率；整段会话的 MAX MACH（含所在高度）、MAX Q（含时间与高度）、MAX LOAD、PEAK ALT、限幅行数、文件最近写入时间。
- **时间轴**：整段会话的进度条。可点击/拖动定位样本（实时模式下自动进入 `PAUSED`，后台仍继续读取新行），双击或点 `最新` 回到实时。轨道上标出 12 g 限幅样本（粉色刻度）、MAX Q（琥珀）与 MAX MACH（蓝）；上方浅色带表示当前图表窗口覆盖的区间。

### 交互

| 操作 | 说明 |
| --- | --- |
| 点击顶栏按钮 / 会话下拉 | 冻结、回到最新、打开任意 CSV、切换置顶、切换会话 |
| 拖动或点击时间轴 | 定位历史时刻（`PAUSED`），图表与右栏按该时刻重算 |
| 双击时间轴 | 回到最新（实时跟随并继续） |
| 滚轮 | 缩放时间窗口 |
| 点击极线页签 | 切换 Cd–Mach / Cl–AoA / Cm–AoA |
| 空格 | 冻结 / 继续（实时模式下继续会跳到最新并读取新样本） |
| `End` | 回到最新 |
| `←` / `→` | 单步移动时间游标（单步为 0.1 s 采样） |

## 状态与数据源

| 状态 | 含义 |
| --- | --- |
| `LIVE` | 跟随目录内最新会话，且文件 3 s 内有写入（游戏正在记录） |
| `IDLE` | 跟随最新会话但超过 3 s 无新写入（游戏暂停、轨道托管、飞船落地或已关闭） |
| `PAUSED` | 用户冻结/拖动时间轴；后台继续读取新样本，`最新` 或空格恢复 |
| `HISTORY` | 通过 `--file`、会话下拉或“打开回放”固定的文件/会话，不追加 |
| `WAITING` | 目录内尚无 CSV 或文件为空 |

数据读取细节：

- 每 125 ms 轮询目录，按修改时间选择最新的非空 `*.csv`；跟随最新时如果游戏退出并开始新会话（新文件），自动切换并从头读取。
- 以 `FileShare.ReadWrite | FileShare.Delete` 打开文件，按字节偏移增量读取；只解析完整行（以 `\n` 结尾），半行保留在缓冲区等待下一次写入，不阻塞游戏端追加/刷新（0.5 s 或 8 KB）。
- CSV 按 35 列解析，支持带引号字段、字段内逗号、`""` 转义；列数不足或数值无法解析的行计入 `skipped`，不中断读取。文件被截断/替换时自动重读。
- `Cd/Cl/Cm`、参考面积/直径直接取 CSV 列（与 Aero Lab 同口径）；`limited` 为当步 12 g 限幅标记。

CSV 列定义与游戏端实现见 [AERO_LAB.md](AERO_LAB.md#飞行气动实时记录)。

## 命令行参数

| 参数 | 默认 | 说明 |
| --- | --- | --- |
| `--dir <目录>` | `<EXE 目录>\..\AeroLab\Flight` | 实时会话目录（`Saved/AeroLab/Flight`） |
| `--file <CSV>` | 无 | 以 `HISTORY` 模式直接打开指定 CSV（可与 `--snapshot` 配合） |
| `--topmost` | 关 | 启动时窗口置顶（顶栏 `置顶` 可随时切换） |
| `--size <W>x<H>` | `1320x840`（客户区） | 初始客户区大小，下限 1000×700 并按最小窗口约束 |
| `--snapshot <PNG>` | 无 | 载入至少 `--samples` 行后把窗口绘制到 PNG，并在旁边写同名 `.json` 摘要（模式、状态、数据源、行数、跳过数、统计与最新样本），随后退出 |
| `--samples <N>` | `1` | 快照前需要的最少行数（用于实测/自动化） |
| `--timeout <秒>` | `30` | 快照等待超时；超时退出码 2 |

快照 `.json` 的 `stats` 含 `max_mach / max_mach_alt_m / max_q_pa / max_q_alt_m / max_q_time_s / max_load_n / max_alt_m / limited_rows`，`latest` 为游标处样本（字段名与 CSV 列一致）。

## 构建与测试

- `Tools/AeroMonitor/Start.cmd` 调用系统 .NET Framework 4.x 64 位 `csc.exe`（`/target:winexe /optimize+ /codepage:65001`）编译 `AeroMonitor.cs` 与 `AeroDashboard.cs`，安装到 `Saved/Tools/CosmAeroMonitor.exe`；若旧 EXE 正在运行会先重命名再替换。
- `Tools/AeroMonitor/Test.ps1` 编译后使用隔离临时目录验证：① 实时跟随从旧会话自动轮换到新会话；② 增量尾读、半行拼接、坏行计入 `skipped`、限幅样本统计；③ `--file` 回放带逗号/引号船名且末尾无换行的 CSV。失败抛错，成功输出测试目录。
- 手动验收：运行 `.\Scripts\Test\RunGame.ps1 -Scenario reentry`，进入后按 `O` 打开游戏内 `AERO INFO / FLIGHT`，再运行 `.\Tools\AeroMonitor\Start.cmd --topmost`；两者数值应对应同一时刻的飞行状态。实测记录见 [AERO_MONITOR_2026-12-27.md](../Verification/AERO_MONITOR_2026-12-27.md)。

## 文件

| 文件 | 作用 |
| --- | --- |
| `Tools/AeroMonitor/AeroMonitor.cs` | 程序入口、参数、CSV 发现/尾读/解析、状态机、输入与快照导出 |
| `Tools/AeroMonitor/AeroDashboard.cs` | GDI+ 仪表盘绘制（顶栏、指标卡、四图、右栏、时间轴） |
| `Tools/AeroMonitor/Start.cmd` | 编译并启动（`--build` 只编译） |
| `Tools/AeroMonitor/Test.ps1` | 自动化验证脚本 |
| `Scripts/Test/RunAeroMonitor.cmd` | 仓库脚本入口包装 |

## 限制

- 监测数据完全来自飞行记录器（默认 10 Hz 模拟采样、0.5 s 刷盘），窗口刷新约 2 Hz 批量推进；不是独立的高频遥测通道。游戏暂停、进入轨道托管或关闭后不会产生新行。
- 仅显示整船气动结果（记录器 35 列）；逐件载荷分布请在 VAB 的 Aero Lab 中查看。
- 同一时刻只显示一个会话；会话切换会清空当前窗口内历史，不回写游戏或记录文件。
- 窗口不随系统 DPI 缩放调整布局（按 100% 像素绘制，最小外部窗口 1120×800 时自动压缩右栏与图例）。
