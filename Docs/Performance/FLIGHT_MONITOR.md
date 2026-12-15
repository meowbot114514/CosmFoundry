# 飞行监测与任务运行器

## 启动

1. 在 UE 5.8 Development 游戏或 PIE 中按 **F4**。也可以在 UE 控制台输入 `CosmMonitor`，或启动时追加 `-CosmMonitor`。
2. Windows 上双击 [Start.cmd](../../Tools/FlightMonitor/Start.cmd)。脚本使用系统 .NET Framework 4.x 的 64 位 C# 编译器，输出并启动 `Saved/Tools/CosmFlightMonitor.exe`。已构建后可直接双击 EXE。使用 `Start.cmd --build` 只编译。
3. 独立窗口与游戏的启动顺序不限。窗口在本地写入心跳，游戏约 1 秒内开始推送，游戏内面板可以关闭。多个游戏进程可从右上角切换，或启动程序时传 `--pid 1234`。同一进程的多个 PIE 世界共用一个输出路径，建议用独立进程。
4. 默认读取 EXE 所在目录旁的 `../Telemetry`。其他构建或不同的用户目录可用 `--dir "D:\Game\Saved\Telemetry"` 指向实际游戏 Saved 下的目录。双方需要读写权限。窗口仅观察，不接收游戏控制权。

## 游戏内

- 左右箭头选择任务，RUN 启动或重试，CANCEL 取消。任务可以并行。关闭面板后，运行中的任务继续求值。
- FREEZE 冻结性能数值和图表，任务继续推进。RELOAD TASKS 重新加载定义，成功会重置所有任务，失败保留已有状态。
- RECORD 开始性能录制，STOP + SAVE 输出 `Saved/TestReports/Performance/Live/<run_id>/Metrics.csv` 和 `Summary.json`。如果其他基准测试正在录制，不会抢占。沿用性能框架的采样上限，帧记录最多 200000 条，长录制应检查丢弃计数。
- UE 控制台支持 `CosmMonitor record`、`CosmMonitor reload`、`CosmMonitor run flight`、`CosmMonitor cancel flight`。
- `-CosmMonitorRecord` 自动录制，`-CosmMissions` 启动所有无前置任务，`-CosmStream` 在没有桌面窗口时也推送。

## 指标与回放

面板的 FPS 使用最近 60 个世界 tick 的平均实时时间换算。P95/P99 使用最近 300 个间隔，1% low 为 1000/P99 的近似值。引擎 CSV 的 frame_time_ms 仍遵循原采样器 DeltaTime，固定步长下会与实时时间不同。GT、RT、GPU 使用引擎最近可用的线程计时和 RHI GPU 计时，可能存在延迟，不可用时显示横线。RAM 为进程当前和进程启动以来峰值物理内存，单位 MiB。

模块条按本次最慢模块归一化。覆盖飞行器、机队、轨道、PQS、殖民地、信号、地图、太阳能、HUD、生涯、存档、读档和任务。值为刷新周期内选定函数在游戏线程的累计耗时除以帧数，含子调用，不能直接相加。后台线程、GPU、完整子系统成本不能由这些条形图推断。

桌面端最近 120 个采样点显示为曲线，内存保存最近 2400 点。冻结后拖动底部时间轴检查历史，继续后重新接收。冻结期间桌面端不追加样本。保存历史产生 JSONL，打开回放或传 `--file "D:\captures\flight.jsonl"` 离线浏览。回放最大 64 MiB、2400 条。进程切换会清空未保存历史。任务过多时用滚轮浏览。

每个游戏进程约 4 Hz 异步替换 `Saved/Telemetry/live-<pid>.json`，只保留最新快照。桌面端忽略超过 4 秒的文件。退出查看器约 5 秒后游戏停止为此心跳推送。无网络端口。做基准时关闭查看器以避免额外采样成本。

## 任务定义 v1

复制 [missions.example.json](../../Tools/FlightMonitor/missions.example.json) 到 `Saved/Missions/missions.json` 后修改。文件缺失时使用内置定义。上限 256 KiB、64 个任务、每任务 64 个顺序步骤、每步 16 条条件。任务 id 唯一，requires 只能指向前文任务。前置任务完成后手动启动后继任务。

每步提供 label 及 all 或 any。条件可用 metric、op、value，运算符支持 >=、<=、==。也可用 event 与可选正整数 count，统计本步骤激活后世界事件总线的同名事件，无单船过滤。hold 表示连续满足时长，timeout 表示步骤超时，0 表示不限制。均使用模拟秒，时间回退会使正在运行的任务失败。每次 tick 最多推进每个任务一步。保留最近 64 条任务记录。运行状态只属于当前世界，不发放奖励或写入生涯存档。

| 字段 | 含义 |
| --- | --- |
| altitude_m、speed_mps | 相对参考天体基准面的高度和相对速度，并非离地高度 |
| fuel_kg、charge_ec、throttle、stage | 燃料、电量、油门、当前级 |
| rails、landed、map、eva | 轨道托管、着陆休眠、地图、出舱，取 0 或 1 |
| links、fleet | 已连接终端数、模拟记录数，分别区别于连线数和场景 Actor 数 |
| warp、elapsed_s、career_stage | 有效时间倍率、当前步骤经过秒数、生涯阶段枚举值 |

没有受控飞行器时缺失的指标不会满足条件。默认任务覆盖爬升后开地图、保持通信、放置建筑和轨道操作。

## 验证入口

- 编辑器自动化 `CosmFoundry.Monitor.Rules` 检查定义校验、依赖、并行、持续条件、事件、取消、超时。
- 游戏自动化 `CosmFoundry.Monitor.Live` 验证世界事件、实际采样和报告，RenderedGame 模式还会生成 `Saved/Screenshots/WindowsEditor/FlightMonitor.png`。
- [Test.ps1](../../Tools/FlightMonitor/Test.ps1) 使用隔离目录验证桌面端心跳、过期、无效快照恢复及 JSONL 回放。
