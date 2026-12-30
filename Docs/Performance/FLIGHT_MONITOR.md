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

点击独立程序上方“性能诊断”或启动时传 `--diagnostics`。查看 GT / RT 等待、RHI 线程、任务图线程数、地形待建与在途块、实体和轨道托管数量、在线终端与最大跳数。地形任务时间为各天体最近上传的构建结果中的最大等待时间与最大生成时间，两个最大值可能来自不同任务。它们在队列空闲时保留上次读数。

游戏启动加 `-CosmMonitorGPU` 可在开始渲染约 2 秒后执行一次 `stat gpu`。也可以手动在游戏控制台执行一次该命令。两者均为切换开关，请避免叠加。支持统计的 Development 构建会显示各队列和渲染阶段的 Busy 均值，可滚轮浏览。阶段有嵌套和并行，不能相加。无渲染模式不提供 GPU 明细。JSONL 保留 GPU 阶段，CSV 在固定列后追加本次历史内最多 512 个 GPU 阶段列，缺失时留空。

内存每 10 秒采样一次，满 7 个点后显示 MiB/min。连续 6 次增加且总增长至少 64 MiB 时提示持续增长。该提示不能判定对象泄漏。诊断按内存增长、GPU 超预算、渲染线程超预算、单模块耗费至少一半预算、游戏线程超预算、墙钟尖峰的顺序显示首个匹配项。等待时间包含阻塞，不能直接视为 CPU 运算时间。

## 验证入口

- 编辑器 `CosmFoundry.Monitor.Persistence` 验证进度与奖励账本序列化。游戏 `CosmFoundry.Monitor.TravelReward` 验证跨关卡续跑、事件结算和重试不重复发奖。跨进程测试先用 `-Game -Surface -RoundTripSlot <名称>` 运行 `CosmFoundry.Persistence.SaveSurfaceFlight`，再用 `-Game -LoadSlot <同名>` 运行 `CosmFoundry.Persistence.ResumeSurfaceFlight`。
- 编辑器自动化 `CosmFoundry.Monitor.Rules` 检查定义校验、依赖、并行、持续条件、事件、取消、超时；`CosmFoundry.Monitor.Fields` 检查 S14 监测样本默认值（任务/自驾/导出/可视化/报警/事件）。
- 游戏自动化 `CosmFoundry.Monitor.Live` 验证世界事件、实际采样、报告和 S14 按钮/字段/实时 JSON，RenderedGame 模式还会生成 `Saved/Screenshots/WindowsEditor/FlightMonitor.png`；`CosmFoundry.Monitor.Telemetry` 在有飞行器的世界验证监测面板镜像任务脚本、可视化窗口/Hub、资源载荷、导出刷盘、最近飞行事件与 live JSON 字段。
- [Test.ps1](../../Tools/FlightMonitor/Test.ps1) 使用隔离目录验证桌面端心跳、过期、无效快照恢复、JSONL 回放、遥测视图快照（`--telemetry`）及新指标 CSV 导出。
