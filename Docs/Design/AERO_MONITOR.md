# Aero Monitor 游戏外气动监测程序

Aero Monitor 是类似 [FlightMonitor](../Performance/FLIGHT_MONITOR.md) 的**游戏外独立监测程序**：独立 WinForms 窗口（.NET Framework 4.x，`Saved/Tools/CosmAeroMonitor.exe`），由 `Tools/AeroMonitor/Start.cmd` 构建并启动。它不启动 Unreal、不是游戏进程、不与游戏建立端口或内存通信，只以只读方式跟随 `UCosmFlightAeroRecorder` 写出的实时飞行气动 CSV 与几何旁文件，因此可与游戏并排、放在副屏或事后离线回放。

窗口包含两个可切换视图（顶栏页签或 `Tab`）：

- **FLOW / 2D · 3D 气流演示**（默认）：左半 2D 侧视气流、右半可拖动旋转的 3D 火箭气流。
- **TELEMETRY / 遥测曲线**：Mach、动压 q、AoA/侧滑、极线四个曲线图。

无论哪个视图，顶部指标卡、右侧飞行器/气动力/会话信息与底部时间轴都保持显示。

![Aero Monitor 实时监测（再入段，FLOW 视图）](../Verification/AeroMonitorFlowLive.png)

## 飞行可视：2D / 3D 气流演示

两个气流图都是**由实时遥测驱动的几何气流示意（geometric flow guide）**，不是 CFD/压力场求解：来流方向由 `aoa_deg` 与 `slip_deg` 决定，流线按火箭投影轮廓做几何偏转，速度由外部播放相位驱动（随 Mach 加快），激波线按 Mach 角 `asin(1/M)` 绘制。

### FLOW 2D / 火箭气流（侧视）

- 侧视平面（箭体 Z–X）：水平为箭体 +Z（机头朝右），竖直为 −X（上为正）。几何来自记录器的部件快照（圆筒/锥段按半径与端面绘制，整流罩/翼面为多边形），无快照时使用内置示意火箭。
- **流线**：按迎流方向沿投影轮廓绕流；靠近箭体的流线由蓝转青并收束，亮色短划随相位沿流线移动，流线末端带方向箭头。真空（q ≤ 0.5 Pa 且 M < 0.05）或极低速时关闭流线并给出提示。
- **超声速激波**：M ≥ 1.05 时从迎流最前点画出 ±Mach 角的虚线激波并标注 `SHOCK μ`。
- **尾流摆动**：|AoA| > 12° 时下游流线出现分离摆动，幅度随攻角增大。
- **推力尾焰**：油门 > 2% 且推力 > 1 kN 时在尾部绘制闪烁尾焰。
- **姿态与力矢量**：从质心（COM，金色十字）画飞行速度矢量 `V`（蓝色虚线箭头）与 AoA 圆弧；自压心（CP，蓝色菱形）沿气流方向画阻力 `D`（琥珀）、沿 +X 侧垂直空速方向画升力 `L`（青）；自尾部沿 +Z 画推力 `T`（紫）。箭头长度按三者最大值开方缩放，字母标签自动避让。右下/右上角读数给出 `V / DRAG / LIFT / THRUST` 当前值。
- 画布底部与卡片页脚显示 Mach、q、AoA、Slip 与视图说明。

### FLOW 3D / 火箭气流（可旋转）

- 软件光栅化的 3D 展示：由部件位置、尺寸、四元数生成盒体（翼面、方体件）或 12 边棱柱/锥台（圆形件），按面深度排序 + 双面漫反射着色；颜色按部件名/标志区分（贮箱蓝灰、发动机钢灰、机头蓝、尾翼琥珀、隔热盾棕、降落伞紫等）。
- **3D 流线**：在垂直来流方向的 5 圈 × 8 方位流线上做轮廓偏转与尾流摆动，按相机深度分为火箭后/前两层分别绘制（前层半透明叠加）；M ≥ 1.05 时从迎流端绘制 8 条虚线激波锥。
- 标出 COM（金十字）与 CP（蓝菱形）的 3D 位置；左下角坐标三轴 `Z`（机头）、`V`（速度）、`F`（气流）；画布底部为转台参考环。
- **操作**：在 3D 画布拖动左键旋转（水平绕竖轴、垂直俯仰），双击画布或 `RESET` 复位；`AUTO`（默认开）让模型持续慢速自转，拖动时暂停自动旋转；`R` 键复位；滚轮在 FLOW 视图不生效（仅 TELEMETRY 视图缩放曲线时间窗）。

![FLOW 2D / 3D 气流演示（上升段 MAX Q，M 1.43，AoA +6.3°）](../Verification/AeroMonitorFlowAscent.png)

### 几何数据（`.parts.csv` 旁文件）

- 游戏端 `UCosmFlightAeroRecorder` 在每个飞行会话开始（及飞行中切换级段）时，把活动气动部件快照追加到与 CSV 同名的 `flight-aero-<时间戳>.parts.csv`：
  `vessel_stage,com_x_m,com_y_m,com_z_m,name,part_stage,rel_x_m,rel_y_m,rel_z_m,dim_x_m,dim_y_m,dim_z_m,qx,qy,qz,qw,wing_area_m2,top_diameter_m,flags`
  共 19 列；坐标与 CSV 的 `cp_x_m/cp_y_m/cp_z_m` 同属箭体根坐标系（米）；`com_*` 为当前质心局部坐标（米）；`flags` 位掩码：1 圆形、2 锥、4 隔热盾、8 翼面、16 降落伞。
- 监测程序按当前样本的 `stage` 选择匹配的 `vessel_stage` 快照（没有精确匹配时取不大于该级段的最大快照，再退回最小快照），文件追加新级段时自动重读。
- 旧会话没有 `.parts.csv`（或回放外部 CSV）时使用内置示意火箭（9 个部件：锥形头锥、上贮箱、级间段、芯级贮箱、发动机与 4 片尾翼），界面与快照会标注 `schematic`。

## 界面

- **顶栏**：`AERO MONITOR / FLIGHT AERODYNAMICS MONITOR`、状态胶囊与说明、`冻结/继续`、`最新`、`打开回放`、`置顶`（切换窗口置顶）以及会话下拉（列出目录内全部 CSV，标注大小与修改时间，可切换历史会话或选“跟随最新记录（实时）”）。
- **视图页签**：`FLOW / 2D · 3D 气流演示` 与 `TELEMETRY / 遥测曲线`，右侧提示当前可用的快捷操作。
- **指标卡（6 张）**：MACH（空速）、动压 q（密度）、攻角 AoA（侧滑）、气动载荷（阻力/升力）、阻力系数 Cd（Cl/Cm）、质量（燃料/油门）。
- **TELEMETRY 视图（4 个图表）**：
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
| 点击视图页签 / `Tab` | 切换 FLOW 与 TELEMETRY 视图（`1` TELEMETRY，`2` FLOW） |
| 3D 画布拖动 / 双击 / `R` | 旋转视角 / 复位视角（默认 yaw 0.65 rad、pitch 0.42 rad） |
| 3D 标题栏 `AUTO` / `RESET` | 切换自动旋转 / 复位视角 |
| 拖动或点击时间轴 | 定位历史时刻（`PAUSED`），图表、气流与右栏按该时刻重算 |
| 双击时间轴 | 回到最新（实时跟随并继续） |
| 滚轮（TELEMETRY 视图） | 缩放时间窗口 |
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

- 每 125 ms 轮询目录，按修改时间选择最新的非空 `*.csv`；跟随最新时如果游戏退出并开始新会话（新文件），自动切换并从头读取，同时切换对应的 `.parts.csv` 几何。
- 以 `FileShare.ReadWrite | FileShare.Delete` 打开文件，按字节偏移增量读取；只解析完整行（以 `\n` 结尾），半行保留在缓冲区等待下一次写入，不阻塞游戏端追加/刷新（0.5 s 或 8 KB）。
- CSV 按 35 列解析，支持带引号字段、字段内逗号、`""` 转义；列数不足或数值无法解析的行计入 `skipped`，不中断读取。文件被截断/替换时自动重读；`.parts.csv` 仅在其长度或修改时间变化时重读。
- `Cd/Cl/Cm`、参考面积/直径、CP 直接取 CSV 列（与 Aero Lab 同口径）；`limited` 为当步 12 g 限幅标记。

CSV 列定义与游戏端实现见 [AERO_LAB.md](AERO_LAB.md#飞行气动实时记录)。

## 命令行参数

| 参数 | 默认 | 说明 |
| --- | --- | --- |
| `--dir <目录>` | `<EXE 目录>\..\AeroLab\Flight` | 实时会话目录（`Saved/AeroLab/Flight`） |
| `--file <CSV>` | 无 | 以 `HISTORY` 模式直接打开指定 CSV（可与 `--snapshot` 配合）；同目录同名 `.parts.csv` 自动加载 |
| `--view <flow\|telemetry>` | `flow` | 启动视图（`charts`/`0` 等同 telemetry，`1` 等同 flow） |
| `--cursor <maxq\|maxmach\|秒>` | 末尾 | 初始/快照游标：取会话 MAX Q、MAX MACH 或距 T+秒 最近的样本（`--file` 立即生效；`--dir` 快照时生效） |
| `--topmost` | 关 | 启动时窗口置顶（顶栏 `置顶` 可随时切换） |
| `--size <W>x<H>` | `1360x900`（客户区） | 初始客户区大小，下限 1000×700 并受最小窗口约束（最小外框 1140×820） |
| `--snapshot <PNG>` | 无 | 载入至少 `--samples` 行后把窗口绘制到 PNG，并在旁边写同名 `.json` 摘要，随后退出 |
| `--samples <N>` | `1` | 快照前需要的最少行数（用于实测/自动化） |
| `--timeout <秒>` | `30` | 快照等待超时；超时退出码 2 |

快照 `.json` 含：`mode`、`state`、`source`、`rows`、`skipped`、`cursor`、`window_s`、`view`、`duration_s`、`geometry`（`source` 为 `parts` 或 `fallback`、`vessel_stage`、`block_stage`、`part_count`、`max_radius_m`、`length_m`）、`stats`（`max_mach / max_mach_alt_m / max_q_pa / max_q_alt_m / max_q_time_s / max_load_n / max_alt_m / limited_rows`）与 `latest`（游标处样本，字段名与 CSV 列一致）。

## 构建与测试

- `Tools/AeroMonitor/Start.cmd` 调用系统 .NET Framework 4.x 64 位 `csc.exe`（`/target:winexe /optimize+ /codepage:65001`）编译 `AeroMonitor.cs`、`AeroDashboard.cs`、`AeroFlow.cs`，安装到 `Saved/Tools/CosmAeroMonitor.exe`；若旧 EXE 正在运行会先重命名再替换。
- `Tools/AeroMonitor/Test.ps1` 编译后使用隔离临时目录验证：① 实时跟随从旧会话自动轮换到新会话；② 增量尾读、半行拼接、坏行计入 `skipped`、限幅样本统计；③ `--file` 回放带逗号/引号船名且末尾无换行的 CSV（无几何旁文件 → `fallback`）；④ `.parts.csv` 多级段几何解析、`--view flow/telemetry`、`--cursor maxq/秒` 与快照 PNG/JSON。失败抛错，成功输出测试目录。
- 手动验收：运行 `.\Scripts\Test\RunGame.ps1 -Scenario reentry`，进入后按 `O` 打开游戏内 `AERO INFO / FLIGHT`，再运行 `.\Tools\AeroMonitor\Start.cmd --topmost`；默认 FLOW 视图应显示记录器几何（16 部件）的 2D/3D 气流，按 `Tab` 切到 TELEMETRY 可看曲线。实测记录见 [AERO_MONITOR_2026-12-27.md](../Verification/AERO_MONITOR_2026-12-27.md)。

## 文件

| 文件 | 作用 |
| --- | --- |
| `Tools/AeroMonitor/AeroMonitor.cs` | 程序入口、参数、CSV 发现/尾读/解析、几何旁文件解析、状态机、输入与快照导出 |
| `Tools/AeroMonitor/AeroDashboard.cs` | 顶栏、视图页签、指标卡、遥测曲线、右栏、时间轴绘制 |
| `Tools/AeroMonitor/AeroFlow.cs` | 2D/3D 气流视图：几何模型、3D 投影与着色、流线/激波/尾焰/矢量绘制、3D 轨道相机 |
| `Tools/AeroMonitor/Start.cmd` | 编译并启动（`--build` 只编译） |
| `Tools/AeroMonitor/Test.ps1` | 自动化验证脚本 |
| `Scripts/Test/RunAeroMonitor.cmd` | 仓库脚本入口包装 |

## 限制

- 监测数据完全来自飞行记录器（默认 10 Hz 模拟采样、0.5 s 刷盘），窗口刷新约 2 Hz 批量推进；不是独立的高频遥测通道。游戏暂停、进入轨道托管或关闭后不会产生新行。
- 2D/3D 气流为几何示意，不是 CFD：流线只按轮廓偏转、不求解压力场、粘性、真实激波或尾流；侧视 2D 只反映俯仰平面（AoA），侧滑仅在 3D 中体现；3D 部件形状用盒体/棱柱近似真实网格。
- 仅显示整船气动结果与部件几何位置；逐件载荷分布请在 VAB 的 Aero Lab 中查看。
- 同一时刻只显示一个会话；会话切换会清空当前窗口内历史，不回写游戏或记录文件。
- 窗口按 100% 像素绘制，不随系统 DPI 缩放；最小外部窗口 1140×820 时自动压缩右栏与图例。

## 待办（已确认，后续必须完成的三项飞行数据扩展）

用户已确认以下 1/2/3 全部要完成（本轮先做参考数据检索，功能实现排后）：

1. **热 / 结构层**：导出并显示逐件温度 `GetThermal().Parts()`（与 `AeroParts` 同序：`PartId/TemperatureK/AblatedKg`）、`HottestShieldK`、`PeakFluxWm2`、`TotalLossKg`、`AblatorFraction()`、`ShieldCoverage()`、`CriticalK/LimitK`、`CriticalPartId`、`bChuteTooHot`、`HeatFluxWm2/HeatTempK`；2D/3D 部件按温度热着色、隔热盾烧红/发光；结构载荷 `MinJointStrengthN`、`GetLastJointUtilization()`、`GetDamagedJointCount()` 的读数与报警。
2. **姿态 / 真实力矢量 / 逐件力**：导出 `GetAngularVelocityLocalRad()` 让 3D 火箭按真实角速度翻滚旋转并显示角速度表；导出 `LastAero.DragDirLocal`、`LiftDirLocal`、`DragForceLocalN`、`LiftForceLocalN` 修正大攻角/侧滑下的 3D 力矢量；在 `EvaluateAero` 缓存 `OutForcesN/OutPointsM` 做逐件受力热图/部件载荷表；顺带轨道要素（`GetOrbitElements`）、垂直速度、级段燃料、质量分布。
3. **联动已有 `Saved/Telemetry/Flights/*-samples.csv`**：按 `vessel_guid + universe_sec` 对齐，把 `vertical_mps`、`apo_m/peri_m/ecc/inc_deg`、`accel_mps2`、`heat_flux_wm2/heat_k`、`ec/ec_cap`、`sas_mode`、`guidance_kind/phase`、`node_dv_mps` 与 `*-events.csv` 事件接入监测程序（纯监测程序改动，不动游戏）。
