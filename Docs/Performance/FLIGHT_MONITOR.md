# 飞行监测与任务运行器

> 相关：Aero Monitor（游戏外气动监测程序）见 [AERO_MONITOR.md](AERO_MONITOR.md)，它采用与本程序相同的独立窗口/只读文件监测方式，读取 `Saved/AeroLab/Flight/*.csv`。

## 启动

1. 在 UE 5.8 Development 游戏或 PIE 中按 **F4**。也可以在 UE 控制台输入 `CosmMonitor`，或启动时追加 `-CosmMonitor`。
2. Windows 上双击 [Start.cmd](../../Tools/FlightMonitor/Start.cmd)。脚本使用系统 .NET Framework 4.x 的 64 位 C# 编译器，输出并启动 `Saved/Tools/CosmFlightMonitor.exe`。已构建后可直接双击 EXE。使用 `Start.cmd --build` 只编译。
3. 独立窗口与游戏的启动顺序不限。窗口在本地写入心跳，游戏约 1 秒内开始推送，游戏内面板可以关闭。多个游戏进程可从右上角切换，或启动程序时传 `--pid 1234`。同一进程的多个 PIE 世界共用一个输出路径，建议用独立进程。
4. 默认读取 EXE 所在目录旁的 `../Telemetry`。其他构建或不同的用户目录可用 `--dir "D:\Game\Saved\Telemetry"` 指向实际游戏 Saved 下的目录。双方需要读写权限。窗口仅观察，不接收游戏控制权。

## 游戏内

- 左右箭头选择任务，RUN 启动或重试，CANCEL 取消。任务可以并行。关闭面板后，运行中的任务继续求值。
- FREEZE 冻结性能数值和图表，任务继续推进。RELOAD TASKS 重新加载定义，成功会重置所有任务，失败保留已有状态。
- RECORD 开始性能录制，STOP + SAVE 输出 `Saved/TestReports/Performance/Live/<run_id>/Metrics.csv` 和 `Summary.json`。如果其他基准测试正在录制，不会抢占。沿用性能框架的采样上限，帧记录最多 200000 条，长录制应检查丢弃计数。
- FLUSH EXPORT 立即把独立遥测导出的缓冲写入 `Saved/Telemetry/Flights/`（样本 CSV、事件 CSV 与 summary JSON）；VIZ HUB 与 F2 相同，切换六窗口可视化 Hub（S14）。
- UE 控制台支持 `CosmMonitor record`、`CosmMonitor reload`、`CosmMonitor flush`、`CosmMonitor hub`、`CosmMonitor run flight`、`CosmMonitor cancel flight`。
- `-CosmMonitorRecord` 自动录制，`-CosmMissions` 启动所有无前置任务，`-CosmStream` 在没有桌面窗口时也推送。

### S14 飞行遥测 / 可视化区

F4 面板（500×700）在帧耗时、模块条、SOI/轨道读数之后新增：

- **FLEET ROSTER**：最近 3 个实体的名称、SOI、高度（体相对）、速度（体相对）、距离与状态（RAILS/MAN/LIVE）。
- **FLIGHT TELEMETRY / VISUALIZATION**：当前任务与阶段、下一事件、自动驾驶程序/阶段/控制权/姿态误差、EC 与净功率、热与隔热覆盖、接头利用率、总/当前级 Δv、报警（最多 2 条）、可视化窗口数与名称、HUB 开关、快照/绘制耗时、独立遥测导出状态（文件名、已导出样本/事件行数、轮转次数、遥测环样本/事件数）。
- **RECENT FLIGHT EVENTS**：遥测事件环中最新 3 条飞行事件（历元、类型、船只、详情）。
- 底部新增 `FLUSH EXPORT`（调用 `UCosmTelemetrySubsystem::FlushExports`）与 `VIZ HUB`（切换 F2 Hub）按钮。

## 指标与回放

面板的 FPS 使用最近 60 个世界 tick 的平均实时时间换算。P95/P99 使用最近 300 个间隔，1% low 为 1000/P99 的近似值。`live-<pid>.json` 额外发布基于 2048 帧长环的 `p999` 与 `low01 = 1000 / p999`（更接近 0.1% low；300 帧环的 0.1% 分位只是单帧最大值）。引擎 CSV 的 frame_time_ms 仍遵循原采样器 DeltaTime，固定步长下会与实时时间不同。GT、RT、GPU 使用引擎最近可用的线程计时和 RHI GPU 计时，可能存在延迟，不可用时显示横线。RAM 为进程当前和进程启动以来峰值物理内存，单位 MiB。

模块条按本次最慢模块归一化。覆盖飞行器、机队、轨道、PQS、殖民地、信号、地图、太阳能、HUD、生涯、存档、读档和任务。值为刷新周期内选定函数在游戏线程的累计耗时除以帧数，含子调用，不能直接相加。后台线程、GPU、完整子系统成本不能由这些条形图推断。

桌面端最近 120 个采样点显示为曲线，内存保存最近 2400 点。冻结后拖动底部时间轴检查历史，继续后重新接收。冻结期间桌面端不追加样本。保存历史产生 JSONL，打开回放或传 `--file "D:\captures\flight.jsonl"` 离线浏览。回放最大 64 MiB、2400 条。进程切换会清空未保存历史。任务过多时用滚轮浏览。

2026-12-29 桌面端交互增强：曲线图悬停显示十字线、样本圆环与读数浮框（采样序号/帧号/UT 与当前视图各系列值、卡顿/超预算/诊断），点击曲线跳到最近样本（实时模式自动冻结）；图表脚注首行追加 1% low，第二行显示整段缓冲的会话摘要（采样数、卡顿样本数、最差间隔与最差帧号、峰值内存）。顶部指标卡按预算着色：平均帧耗时或 P95/P99 超过 `budget_ms` 为琥珀、超过 `hitch_ms` 为粉红；`growth=1` 时内存卡为琥珀。

每个游戏进程约 4 Hz 异步替换 `Saved/Telemetry/live-<pid>.json`，只保留最新快照。桌面端忽略超过 4 秒的文件。退出查看器约 5 秒后游戏停止为此心跳推送。无网络端口。做基准时关闭查看器以避免额外采样成本。

`live-<pid>.json` 在原有字段之后追加 S14 字段（旧查看器/回放忽略未知键）；性能字段同时包含 `p999`（2048 帧环 P99.9 帧耗时）和 `low01`（对应 0.1% low 帧率，单位 fps）：

- 任务与自驾：`telemetry_valid`、`task_kind`、`task_phase`、`next_event`、`nav_target`、`autopilot_program`、`autopilot_phase`、`autopilot_owns`、`autopilot_has_attitude`、`autopilot_attitude_error_deg`、`autopilot_cmd_throttle`、`autopilot_actual_throttle`。
- 资源与载荷：`charge_ec`、`charge_capacity_ec`、`net_ec_per_s`、`heat_k`、`heat_limit_k`、`heat_shield_coverage`、`max_joint_utilization`、`total_dv_mps`、`current_stage_dv_mps`。
- 可视化与导出：`viz_panels_open`、`viz_hub_open`、`viz_panels`（空格分隔的短名）、`viz_snapshot_ms`、`viz_paint_ms`、`telemetry_export_on`、`telemetry_export_file`、`telemetry_samples`、`telemetry_events`、`telemetry_rotations`、`telemetry_ring_samples`、`telemetry_ring_events`。
- 结构：`alarms: [{severity,text}]`、`recent_events: [{epoch,kind,vessel,detail,warning}]`（最新 3 条）。
- 同时写入 `Metrics`（可用于任务条件与 CSV）：`charge_cap_ec`、`net_ec_per_s`、`heat_k`、`heat_limit_k`、`joint_utilization`、`total_dv_mps`、`current_stage_dv_mps`、`attitude_error_deg`（有姿态目标时）、`viz_panels_open`、`viz_hub_open`、`viz_snapshot_ms`、`viz_paint_ms`、`auto_export`、`telemetry_samples`、`telemetry_events`、`telemetry_rotations`、`telemetry_ring_samples`、`telemetry_ring_events`。

桌面端（`Tools/FlightMonitor`）同步更新：

- 顶部指标卡改为 6 张，新增“任务”卡（`task_kind` / `task_phase`）。
- 顶栏新增“飞行遥测”按钮（或启动参数 `--telemetry`），右侧面板切换为飞行遥测视图：任务与下一事件、自动驾驶控制权/姿态误差/命令与实际油门、电量/热/隔热/接头利用率/Δv、报警、可视化窗口与 HUB/快照/绘制耗时、自动导出文件与行数、最近飞行事件；`性能诊断`/`查看任务`/`飞行遥测` 三视图互斥返回任务列表。
- “保存历史”CSV 追加新数值列（`charge_capacity_ec`、`net_ec_per_s`、`heat_k`、`heat_limit_k`、`max_joint_utilization`、`total_dv_mps`、`current_stage_dv_mps`、`attitude_error_deg`、`viz_panels_open`、`viz_hub_open`、`viz_snapshot_ms`、`viz_paint_ms`、`auto_export`、`telemetry_samples`、`telemetry_events`、`telemetry_rotations`、`telemetry_ring_samples`、`telemetry_ring_events`）。

## 定位卡顿

F4 柱图每根柱子显示约 250 ms 采样周期中的最长实时间隔。青色表示符合预算，橙色表示超预算，红色表示达到卡顿阈值。下方 Max 为本周期最大值，预算旁的分数为超预算次数 / 总间隔数，Hitch 为本周期 / 本次连续监测累计卡顿数。首个 tick 没有上一个时间戳，不计入间隔。

| UE 控制台变量 | 默认 | 作用 |
| --- | --- | --- |
| `cosm.Monitor.TargetFPS 60` | 60 | 目标 10–360 FPS，间隔严格超过 1000 / 目标 FPS 时计为超预算 |
| `cosm.Monitor.HitchMs 50` | 50 | 间隔达到阈值即计为卡顿，阈值限制在 1–60000 ms 且不低于预算 |

两个变量只影响监测，从下一个完整周期起生效。录制期间 Summary.json 中可查 `cosm.live.wall_ms` 和卡顿计数 `cosm.live.hitches`。截图、断点、切后台或阻塞加载也会延长实时间隔。世界 tick 之间的区间以结束时的引擎帧编号标识，模块值来自这段时间的游戏线程计时差值，无法直接归因到某一次 GPU 提交。

独立窗口可点击图表顶部切换视图。

- **帧耗时**显示近期平均和 GT、RT、GPU。粉色标记表示该周期内出现卡顿。
- **卡顿**显示最慢间隔、帧预算和卡顿阈值，下面的模块条同步切换为最慢间隔内耗时。用“上个卡顿”和“下个卡顿”跳到对应采样，实时模式会冻结。一个周期内多次卡顿只定位最慢一次。
- **内存**显示进程当前和峰值物理内存，纵轴按观测范围缩放。
- **模块**对照周期均值和最慢间隔的模块耗时。点击任意模块条直接切换。启动可传 `--view Module --module PQS`，其他视图名为 Frame、Stall、Memory。

“保存历史”可选择 JSONL 或 CSV。CSV 每行一个收到的采样周期，avg_ 开头为周期平均，worst_ 开头为最慢间隔内的值，单位 ms。缺失值留空。CSV 用于表格分析，回放使用 JSONL。旧版回放缺少逐帧字段时仍可查看原有指标。窗口仅接收最新快照，如冻结期间或读取延迟导致部分卡顿周期漏收，累计次数可能高于可跳转的次数，界面会提示。

### 桌面端交互、诊断页签与导出（2026-12-29）

- **曲线悬停 / 点击**：鼠标位于曲线绘图区时吸附当前窗口（最近 120 采样）最近样本，绘制虚线、各系列圆环与三行浮框（样本 `采样 n/N · 帧 # · UT`、当前模式数值、`卡顿/超预算/诊断`）；点击相同区域跳到该样本并进入冻结（回放时直接定位）。悬停不改变游标；点击、时间轴拖动/点击与实时样本更新后重算/清除悬停。曲线图高度由 232 调到 250，为会话摘要行留出空间；模块条卡片相应下移。
- **键盘**：`Space` 冻结/继续（实时）；`1`/`2`/`3`/`4` 切换帧耗时/卡顿/内存/模块；`←`/`→` 游标 ±1 采样、`Shift+←/→` ±10、`Home`/`End` 首尾（实时下自动冻结）；`[`/`]` 跳到上一个/下一个卡顿采样（等同按钮，实时冻结）。
- **诊断页签**（性能诊断视图）：原 GPU 区域改为 `GPU` / `异步作业` / `对象` 三个页签，右端显示 `当前页 / 总数`，滚轮分别滚动各页签。`异步作业` 读取 live JSON 的 `jobs: [{id,thread,name,state,queue,work,return}]`（`CosmLive` 最近 32 条，按 `work` 降序、`queue` 降序），显示名称/状态（Failed 红、Queued/Running 琥珀、Saved/Applied/Consumed 薄荷绿）/线程/排队/执行/返回 ms；`对象` 读取对象扫描 `objects` 字符串数组（`CosmMonitor objects` 开启后的分组与示例路径），未开启时给出手动开启提示；`GPU` 保持原 Busy 阶段条形图与空态提示。
- **CSV 追加数值列**：在原有固定列之后追加 `low_fps`（由当前行 `p99` 推导 `1000/p99`）、`map eva warp soi_radius_m body_rotation_s stage throttle rails landed soi_geometric surface_speed_mps body_tilt_deg soi_parent orbit_apo_m orbit_peri_m orbit_e orbit_period_s docked impact_damage nearest_entity_m heat_shield_coverage charge_cap_ec joint_utilization vessels debris object_base object_new object_retained gc_epoch`（仍保持文本字段只进 JSONL，旧列名和顺序不变；`avg_/worst_` 模块列与动态 `gpu_*` 列仍在末尾）。
- **快照摘要 JSON**：`--snapshot <PNG>` 除原有同名 `.csv` 与（实时的）`.jsonl` 外，新增同名 `.json` 摘要：`state`（`live`/`frozen`/`offline`/`disconnected`）、`view`、`module`、`side`（`tasks`/`diagnostics`/`telemetry`）、`diag_tab`（`gpu`/`jobs`/`objects`）、`samples`、`cursor`、游标样本的 `frame/ut/ms/p95/p99/low_fps/worst_ms/worst_frame/hitches/total_hitches/ram/peak/growth/diagnosis/jobs/objects/gpu_passes`、`session`（`max_worst_ms`、`worst_sample`、`worst_sample_frame`、`worst_frame`、`worst_fps`、`max_ms`、`max_ram`、`max_peak`、`max_gpu`、`max_gt`、`max_rt`、`hitch_samples`、`hitch_events`）与 `hover`（未指定 `--hover` 为 `null`，否则 `{x,y,sample_index,frame,ut,ms,worst_ms,view}`）。
- **快照探针**：`--hover <x>,<y>` 按客户区像素坐标先绘制布局、再应用悬停并重绘；`--click <x>,<y>` 在绘制布局后执行一次左键点击（图表模式页签、诊断页签、模块条、曲线跳转）再保存；`--diag-tab <gpu|jobs|objects>` 直接指定诊断页签。探针坐标依赖当前窗口布局（默认客户区 1180×790 时图表绘图区为 `x=78..679, y=210..338`，`--hover 439,250`/`--click 439,250` 命中当前窗口中央附近样本），仅用于自动化/回归。

## 任务定义 v1

复制 [missions.example.json](../../Tools/FlightMonitor/missions.example.json) 到 `Saved/Missions/missions.json` 后修改。文件缺失时使用内置定义。上限 256 KiB、64 个任务、每任务 64 个顺序步骤、每步 16 条条件。任务 id 唯一，requires 只能指向前文任务。前置任务完成后手动启动后继任务。

每步提供 label 及 all 或 any。条件可用 metric、op、value，运算符支持 >=、<=、==。也可用 event 与可选正整数 count，统计本步骤激活后世界事件总线的同名事件，无单船过滤。hold 表示连续满足时长，timeout 表示步骤超时，0 表示不限制。均使用模拟秒，时间回退会使正在运行的任务失败。每次 tick 最多推进每个任务一步。保留最近 64 条任务记录。任务随当前存档保存，生涯模式下可发放科研抵扣额度。

| 字段 | 含义 |
| --- | --- |
| altitude_m、speed_mps | 相对参考天体基准面的高度和相对速度，并非离地高度 |
| fuel_kg、charge_ec、throttle、stage | 燃料、电量、油门、当前级 |
| rails、landed、map、eva | 轨道托管、着陆休眠、地图、出舱，取 0 或 1 |
| links、fleet | 已连接终端数、模拟记录数，分别区别于连线数和场景 Actor 数 |
| warp、elapsed_s、career_stage | 有效时间倍率、当前步骤经过秒数、生涯阶段枚举值 |

没有受控飞行器时缺失的指标不会满足条件。默认任务覆盖爬升后开地图、保持通信、放置建筑和轨道操作。

对于普通任务，`docked` 表示当前船是否已对接。加上 `"binding":"docking_pair"` 后，任务绑定启动时的追踪船与地图目标。只能使用这对船的 `target_distance_m`、`relative_speed_mps`、`port_distance_m`、`port_alignment_deg`、`closing_speed_mps`、`docked`、`transferred_fuel_kg`、`undocked_distance_m` 和步骤计时 `elapsed_s`，不能使用全世界事件。具体示例见 [D01 任务说明](../Verification/ORBITAL_DOCKING_D01_2026-12-27.md)。

## P6 任务存档与生涯

- 任务定义的可选字段 `reward_research` 为 0–1000 的整数，默认 0。示例按任务分别发放 5、2、3、10 点。生涯内从运行中转为完成才发奖。沙盒完成不补发。自定义任务文件由本地玩家控制，适用于单机。
- 生涯面板 Research 后的括号是任务额度。科研支出优先抵扣，余款通过原有库存预留和提交路径支付。库存扣款失败不消耗额度。支付记录随生涯保存，按 id 去重，最多保留 4096 个已支付 id。重试、重载定义和读档均不会重复发奖。
- 存档沿用 schema 6，增加可选的任务进度和生涯账本字段。旧档默认空进度与零额度。保存步骤、状态、已满足时长、步骤耗时及事件计数。跨关卡经 GameInstance 转交，按新世界时间重新建立计时起点。只恢复 id 与定义校验值都匹配的任务，变更后的定义从头开始。进度校验值包含 JSON 键顺序，任务编辑后应重新验收。关闭游戏前仍需保存存档。
- `-CosmStockMissions` 强制使用内置任务，自动化测试通过该参数避免读取用户自定义定义。

## P8 诊断窗口

点击独立程序上方“性能诊断”或启动时传 `--diagnostics`。查看 GT / RT 等待、RHI 线程、任务图线程数、地形待建与在途块、实体和轨道托管数量、在线终端与最大跳数。地形任务时间为各天体最近上传的构建结果中的最大等待时间与最大生成时间，两个最大值可能来自不同任务。它们在队列空闲时保留上次读数。下半区可切换 `GPU` / `异步作业` / `对象` 页签：异步作业来自 live JSON 的 `jobs`（C++ `CosmLive::Submit/StartJob/FinishJob/Consume` 记录的最近 32 条，含线程、排队、执行、返回 ms），对象来自 `CosmMonitor objects` 的对象扫描字符串列表；无数据时显示空态说明，滚轮按当前页签滚动。

游戏启动加 `-CosmMonitorGPU` 可在开始渲染约 2 秒后执行一次 `stat gpu`。也可以手动在游戏控制台执行一次该命令。两者均为切换开关，请避免叠加。支持统计的 Development 构建会显示各队列和渲染阶段的 Busy 均值，可滚轮浏览。阶段有嵌套和并行，不能相加。无渲染模式不提供 GPU 明细。JSONL 保留 GPU 阶段，CSV 在固定列后追加本次历史内最多 512 个 GPU 阶段列，缺失时留空。

内存每 10 秒采样一次，满 7 个点后显示 MiB/min。连续 6 次增加且总增长至少 64 MiB 时提示持续增长。该提示不能判定对象泄漏。诊断按内存增长、GPU 超预算、渲染线程超预算、单模块耗费至少一半预算、游戏线程超预算、墙钟尖峰的顺序显示首个匹配项。等待时间包含阻塞，不能直接视为 CPU 运算时间。

## 桌面端命令行参数

| 参数 | 说明 |
| --- | --- |
| `--dir <目录>` | 覆盖实时心跳目录（默认 EXE 旁 `../Telemetry`） |
| `--pid <PID>` | 只跟随指定进程的 `live-<pid>.json` |
| `--telemetry` / `--diagnostics` | 启动时切到飞行遥测视图 / 性能诊断视图（默认任务视图） |
| `--view <Frame\|Stall\|Memory\|Module>`、`--module <名称>` | 启动时的曲线模式与模块视图模块名 |
| `--diag-tab <gpu\|jobs\|objects>` | 性能诊断视图下半区初始页签 |
| `--file <path.jsonl>` | 离线回放保存的 JSONL（最多 64 MiB / 2400 条），退出实时跟随 |
| `--snapshot <PNG>`、`--samples <N>` | 收到至少 N 条样本后保存窗口 PNG，并写同名 `.csv`、实时 `.jsonl` 与 `.json` 摘要后退出 |
| `--hover <x>,<y>`、`--click <x>,<y>` | 快照自动化：按客户区像素坐标应用悬停 / 点击（图表页签、诊断页签、模块条、曲线跳转）后再绘制/保存 |

## 验证入口

- 编辑器 `CosmFoundry.Monitor.Persistence` 验证进度与奖励账本序列化。游戏 `CosmFoundry.Monitor.TravelReward` 验证跨关卡续跑、事件结算和重试不重复发奖。跨进程测试先用 `-Game -Surface -RoundTripSlot <名称>` 运行 `CosmFoundry.Persistence.SaveSurfaceFlight`，再用 `-Game -LoadSlot <同名>` 运行 `CosmFoundry.Persistence.ResumeSurfaceFlight`。
- 编辑器自动化 `CosmFoundry.Monitor.Rules` 检查定义校验、依赖、并行、持续条件、事件、取消、超时；`CosmFoundry.Monitor.Fields` 检查 S14 监测样本默认值（任务/自驾/导出/可视化/报警/事件）。
- 游戏自动化 `CosmFoundry.Monitor.Live` 验证世界事件、实际采样、报告和 S14 按钮/字段/实时 JSON，RenderedGame 模式还会生成 `Saved/Screenshots/WindowsEditor/FlightMonitor.png`；`CosmFoundry.Monitor.Telemetry` 在有飞行器的世界验证监测面板镜像任务脚本、可视化窗口/Hub、资源载荷、导出刷盘、最近飞行事件与 live JSON 字段。
- [Test.ps1](../../Tools/FlightMonitor/Test.ps1) 使用隔离目录验证桌面端心跳、过期、无效快照恢复、JSONL 回放、遥测视图快照（`--telemetry`）、诊断页签（`--diag-tab jobs/objects`）、曲线悬停/点击探针（`--hover`/`--click`）、快照摘要 JSON（含 session 统计与 low_fps）、扩展数值 CSV 导出，以及 6 帧回放的会话最差/卡顿统计。
