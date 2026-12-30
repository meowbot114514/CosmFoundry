# F-35A Phugoid 分析、运行时稳定性与启动环境修复（2026-12-31）

> 本轮针对用户反馈的五个现象逐项定位并修复/验证：① F-35A 无 SAS 全油门长周期震荡；② Aero Monitor 仍会“内存不足”崩溃；③ 平均 200+ FPS 但 1% low 个位数；④ 每次启动处于日食环境、画面很暗；⑤ 启动时火箭卡在地里。所有改动未提交、未推送。

## 1. F-35A 自由飞行长周期震荡：是 Phugoid（能量-高度振荡），不是气动模型错误

### 1.1 数据来源与复现

- 真实飞行记录：`Saved/AeroLab/Flight/flight-aero-20261231-040857-677.csv`（F-35A，89 列，18607 行，`universe_s` 8.0–1948.9 s；起飞约 282 s，燃油耗尽约 1348 s）。
- 分析脚本：`Tools/PartStudio/analyze_f35a_phugoid.py <csv> [t0 t1]`（仅标准库；输出高度极值、同型周期、俯仰/迎角、经典 Phugoid 周期与每周期推力/阻力功）。

### 1.2 周期性：高度、速度、机头/俯仰、迎角

用 `pitch ≈ 飞行路径角 γ + 迎角 α`（`γ = asin(vertical_mps / speed_mps)`）观察：

- 用户描述的早期循环：最低 6.76 km @457.5 s（v=423.5 m/s）→ 最高 14.03 km @545.5 s（v=298.2 m/s）→ 最低 7.72 km @624.5 s（v=510.7 m/s）；同型高度周期 **149–167 s**，高度幅值约 7 km，速度幅值约 210 m/s。
- 修正后进入极限环的平稳循环（燃油尚足阶段）：

| 时刻 | 高度 | 速度 | Mach | 俯仰角 | 迎角 | T/D | L/W | 比能 E |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| 724.5 s min | 2.40 km | 557.9 m/s | 1.66 | +0.5° | 1.16° | 0.89 | 3.25 | 179.2 kJ/kg |
| 805.5 s max | 18.66 km | 136.4 m/s | 0.46 | +4.5° | 3.03° | 12.56 | 0.09 | 192.4 kJ/kg |
| 881.6 s min | 2.92 km | 560.2 m/s | 1.68 | +2.1° | 1.15° | 0.89 | 3.35 | 185.6 kJ/kg |
| 962.5 s max | 19.35 km | 150.3 m/s | 0.51 | +2.5° | 2.79° | 10.62 | 0.10 | 201.1 kJ/kg |
| 1038.5 s min | 3.43 km | 563.4 m/s | 1.70 | +0.7° | 1.14° | 0.88 | 3.45 | 192.4 kJ/kg |
| 1120.5 s max | 19.82 km | 170.8 m/s | 0.57 | +2.0° | 2.53° | 8.38 | 0.12 | 209.0 kJ/kg |
| 1197.5 s min | 4.13 km | 562.9 m/s | 1.71 | +1.4° | 1.13° | 0.88 | 3.49 | 199.0 kJ/kg |
| 1279.5 s max | 20.44 km | 188.4 m/s | 0.63 | +3.1° | 2.39° | 6.93 | 0.13 | 218.3 kJ/kg |

- 同型周期：后半段高度最小/最大间隔 **157–160 s**；经典 Phugoid 周期 `2πV/(g√2)` 在平均速度 350–400 m/s 下为 **156–180 s**，与观测吻合。
- **迎角全程保持在约 1.1–3.0° 的配平附近**（平均 ~1.7°；仅 665 s 附近出现一次 13.5° 的控制/扰动瞬态），没有短周期俯仰发散、没有失速；俯仰角（机头）基本等于 γ + 小迎角，即机头跟随飞行路径缓慢上下，而不是机头先于轨迹振荡。这正是 Phugoid（长周期能量交换）特征，而不是短周期或纵向静不稳定。
- 在 18–20 km 顶点，`q≈1.2–1.8 kPa`，`L/W≈0.1`，飞机实际处于弹道式上抛顶点；低速下推力仅 15–20 kN，随后下坠加速；到 2–4 km 低空 `q≈145–170 kPa`，`L/W≈3.3–3.5`，升力把航迹重新拉起。

### 1.3 为什么幅值不衰减/还在增长：全油门发动机给周期净注入能量

按 `W = ∫ ((T−D)/m)·v dt` 逐周期积分（kJ/kg）：

| 周期 | 时间 | 推力功 | 阻力功 | 净功 | 实际 ΔE |
| --- | --- | --- | --- | --- | --- |
| min→max | 724→806 s | 254.9 | 244.2 | **+10.7** | +13.2 |
| max→min | 806→882 s | 262.5 | 268.0 | −5.5 | −6.8 |
| min→max | 882→962 s | 248.1 | 234.0 | **+14.1** | +15.5 |
| max→min | 962→1038 s | 258.0 | 264.1 | −6.1 | −8.8 |
| min→max | 1038→1120 s | 276.6 | 262.7 | **+13.9** | +16.7 |
| max→min | 1120→1198 s | 269.1 | 276.4 | −7.3 | −10.1 |
| min→max | 1198→1280 s | 283.7 | 267.3 | **+16.4** | +19.3 |

每个完整周期净增约 **+5～+9 kJ/kg**；比能从 179→185.6→192.4→199 kJ/kg 逐周期抬升，高度上限从 18.7 km 抬到 20.4 km，速度下限从 136 抬到 188 m/s。原因：

1. 发动机始终 100% 油门（无油门/速度保持）；F-35A 空气呼吸推力 `AirBreathingThrustFactor(Mach, densityRatio)` 在 M1.4–1.6 的 Mach 因子仍为 1.36–1.42，低空高速时推力接近阻力（T/D≈0.88），高空低速时 T/D 高达 6.9–12.6，形成周期净正功。
2. 燃油消耗使总质量从 14,259 kg 降到 10,227 kg，T/W 上升，进一步放大能量泵入。
3. 燃油耗尽（约 1348 s）后发动机熄火，能量开始单调下降并转滑翔，之前的高能极限环终止。

早期 457–624 s 循环也呈现同样的能量增加（E 156.0→206.1 kJ/kg，周期 ~167 s），与用户观察的 6–15 km 循环对应。

### 1.4 结论与修改对象判断

- **现象定性**：大振幅 Phugoid / 能量-高度振荡（zoom-dive），由全油门空气呼吸发动机的能量注入驱动；不是短周期俯仰振荡，不是失速，不是静稳定/重心/尾容量标定错误。
- **不需要修改气动模型求解器**：`CosmVesselAero` 的分部件受力、静态裕度、短周期阻尼在记录中表现正常，AoA 始终在配平附近。
- **不建议修改 F-35A 气动部件系数（机翼/平尾/进气道等）**：为“压住”振荡去削弱升力斜率/静稳定或加虚假阻尼，会破坏已验证的 42.7 m² / MAC 4.17 / 巡航 L/D / 极速/升限标定。
- **应修改的是发动机/控制侧（或玩法层）**：全油门自由飞行本身不是配平状态；可选方案按优先级：
  1. 加入速度/高度保持（自动油门或巡航推力）或 SAS 下的俯仰阻尼/自动配平；
  2. 调整 `AirBreathingThrustFactor` 的 Mach/密度包线（尤其 M1.4–1.7 与高空低 q 段的剩余推力），让全油门下的周期净功 ≤0（这是“部件/发动机”标定改动，而非机翼气动）；
  3. 若坚持无 SAS 纯手动，应期待 Phugoid 存在，由玩家控制油门/俯仰；或给 F-35A 增加一个可开关的“电传增稳/自动油门”开关。

## 2. Aero Monitor 仍“内存不足”崩溃：根因是 32 位进程

- 检查 `Saved\Tools\CosmAeroMonitor.exe` PE 头：`machine 0x14c / magic 0x10b` → **PE32 (x86)**。`Start.cmd` 虽用 `Framework64\csc.exe`，但未指定 `/platform:x64`，csc 默认生成 32 位优先/PE32；在长时间实时跟随或大回放时受 2 GB 地址空间与 LOH 碎片限制，容易 `OutOfMemoryException`（WinForms 显示“内存不足”）。
- 修复：
  - `Tools/AeroMonitor/Start.cmd` 增加 `/platform:x64`；新 exe `machine 0x8664 / magic 0x20b`（PE32+ x64）。x64 进程不再受 2 GB 限制。
  - 之前的流式 CSV/遥测内存优化保留：64 KiB 分块、只保留未完成行、当前 GUID 过滤、样本 8000 上限、遥测 12000 样本/2000 事件上限、重复元数据按值复用。
  - 新增 `Application.ThreadException`/`AppDomain.UnhandledException` 处理，异常详情（类型、栈、WorkingSet/Managed MB）写入 `Saved/Logs/AeroMonitor-crash.log`，避免无记录静默崩溃。
- 压力验证（x64 新 exe）：
  - 12000 行全列回放：`rows=8181`，Working Set **56.2 MB**，Managed **19.5 MB**；
  - 真实 37 MB F-35A 日志回放：`rows=8040`，WS **66.7 MB**，Managed **23.5 MB**；
  - **112 MB** 旧飞行日志回放：`rows=8019`、`skipped=0`、耗时 3 s、WS **75.3 MB**、Managed 30.7 MB；
  - 30 MB 遥测文件（15 万行、仅 6 万行目标 GUID）+ 5000 事件：0.9 s、WS **48.9 MB**，事件裁剪到 2000。
  - `Tools/AeroMonitor/Test.ps1` 全部通过；实时窗口（PID 40316，x64）运行 WS 约 54.6 MB。

## 3. 平均 200+ FPS 但 1% low 个位数：同步 CSV 导出在游戏线程做磁盘 I/O

### 3.1 现场证据

- 真实 F-35A 飞行时的 `Saved\Telemetry\live-45984.json`：`ms=8.0`（≈125–200 FPS）、`worst_ms=138.2`、`p999=143.3`、`low01=6.98`（≈1% low 7 FPS）、`total_hitches=1586`（>50 ms 卡顿，飞行会话约 0.8 次/秒）。最慢帧的 `worst_areas` 中已埋点子系统总和仅约 5–6 ms（Vessel 3.14、Orbit 2.15、PQS 0.06…），说明 138 ms 花在**未埋点的游戏线程同步阻塞**上。
- 同一 JSON 的 32 个后台 `Telemetry` 任务 `work` 达 **70–243 ms**（写 9 KB JSON 的磁盘延迟异常高，典型是实时防护/杀软扫描+慢盘）；而游戏线程上当时还有两个同步写 CSV：
  - `UCosmFlightAeroRecorder::Flush()`：每 ≤0.5 s 或 8 KB 调用 `FFileHelper::SaveStringToFile(..., FILEWRITE_Append)`，F-35A 行宽约 2 KB，约每 0.5 s 一次同步开/写/关；
  - `UCosmTelemetrySubsystem::FlushBuffers()`：每 1 s 同步追加 `*-samples.csv`/`*-events.csv`，另有 `FM.FileSize` 检查与 summary 写。
- 同期还有每 0.25 s 一次（4 Hz）的 `live-*.json` 异步写/临时文件重命名，进一步放大磁盘/防护压力。

### 3.2 修复与结果

- `CosmFlightAeroRecorder`：`Flush()` 改为把 `Pending` 移交给 `Async(EAsyncExecution::ThreadPool)` 追加写；同一时刻仅一个写入在飞，忙时继续在内存缓冲（4 MB 上限保护），下一轮/退出时写；`Deinitialize` 用 `FlushAndWait()` 同步收尾，保证数据不丢。
- `CosmTelemetrySubsystem`：周期 `FlushBuffers(false)` 改为单个异步 worker 顺序追加 samples/events（用内存标志记录文件头是否已写，避免并发写重复 header）；`FlushBuffers(true)`（显式 `FlushExports`/Deinitialize/旋转）等待在飞任务并同步落盘，保持测试与退出完整性。
- `UCosmMonitorSubsystem::Publish` 节奏从 4 Hz 降到 2 Hz（0.5 s），减少小文件写入频率；FlightMonitor 仍保持实时窗口。
- 修复后实测（最终二进制，PID 34084，45 s 稳定运行，双 Monitor 窗口开启）：**0 次 hitch**，最大帧 **22.7 ms**，`p999=8.6 ms`，`low01=114–117 FPS`，平均约 206 FPS。对比修复前飞行记录的 `total_hitches=1586 / low01=7`，同步磁盘 I/O 造成的主要卡顿已被移除。
- 若实飞仍偶发单帧长尖峰，下一优先排查点已缩小到地形 chunk 流式更新（飞行日志中 `CosmTerrainStats updates/frame=1–2`、`pending=4` 周期性出现）与 UE GC；本轮已先把可控的游戏线程文件 I/O 全部移出主线程。

## 4. 启动“日食环境”修复：真实月食 + 基站点选择

- 加临时诊断（后移除）得到启动光照状态：`elev=84.0°`（HUD `sun=0.99`）但 `ecl=1.000`、`sunI=0.00`，即**太阳被 Dustmoon 完全遮挡**：启动 universe epoch 固定时 Dustmoon 轨道相位（mean anomaly 90° + 元素）恰好位于 Foundry-1 与恒星之间；`CosmSun::EclipseFraction` 计算正确，不是光照算法错误。
- 修复：`UCosmVabSubsystem::FindSunlitEquatorSite()` 扫描基站点时同时用 `CosmSun::MaxEclipseFraction` 检查候选点（把除恒星外的所有天体作为遮挡体），剔除 `eclipse > 0.02` 的点位；日志会输出站点与 `eclipse` 值。
- 修复后日志：`CosmDemo: sunlit equator base lat=0.000 lon=-160.033 height=1340 m (sea 1200, sun zenith 20.0 deg, eclipse 0.00)`（旧点位为 lon=-174.033，实际测得 ecl=1.0）。运行时诊断复核：`ecl=0.000 night=0.00 sunI=6.00 skyI=0.35 atm=1`，场景不再因日食变暗，白天地面正常受光。

## 5. 启动时火箭卡在地里：演示基座缺 seat reach

- `ACosmPlayerController::SetupDemoBase()` 把起始示范火箭放在主 pad 旁 `SourceLoc = PadLoc - 220m*Forward + 120m*Right`；只用了 pad 高度，**没有加 `GetGroundContactSeatReachM()`**，也没有按源点自身地形高度落座。16 件示范火箭的 hull reach/clearance 为 **13.7 m**，于是根节点在地表时下半机身埋入地形 13.7 m。
- 日志证据（修复前）：`CosmSurfaceDiag: alt=1340.9 height=-13.7 clearance=13.7 grounded=1 landed=1 settled=0`，随后接触求解在 ~20 s 后才慢慢把火箭顶出、伴随 `HARD LANDING`。
- 修复：`SetupDemoBase()` 对 `SourceLoc` 的径向位置调用 `HomePlanet->SampleSurface(Body, epoch, SourceUniM - Info.UniPosM, SourceGround)` 取该点真实 `GetSurfaceHeightM()` 和局部 `GetRadialUp()`，根位置设为 `SourceDir * (SurfaceRadius + SourceHeight + GetGroundContactSeatReachM())`；对齐/朝向/相机使用局部 `SourceUp`。
- 修复后日志：`alt=1355.3`（1340.9 + 14.4 m 地形/起伏 + seat reach）、`grounded=1 landed=1 settled=1`，火箭稳定坐在基座地面上，不再需要先飞起来才恢复正常。截图见 `DEMO_BASE_STARTUP_SEATED_2026-12-31.png`。

## 6. 构建与验证日志

- 最终 C++ 构建：`C:\Users\meowb\AppData\Local\Temp\opencode\f35build\f35\ubt_fix4.log` — `Result: Succeeded`（77 个 action；因 `CosmPlayerController.h` 布局变化强制重编全部依赖，修复了一次 ABI 不一致导致的 `FixVerify-2.log` 启动崩溃）。
- 自动测试（最终二进制）：
  - `RunTests.cmd -TestFilter "CosmFoundry.Part+CosmFoundry.Vab+CosmFoundry.AeroLab"`：**PASS 50/50**（`Saved/Logs/Tests-20261231-055802.log`）。
  - `RunTests.cmd -Game -TestFilter "CosmFoundry.Flight.F35ALaunch+CosmFoundry.Baseline.AssemblyLaunch+CosmFoundry.Flight.CF25RAscentToOrbit"`：**PASS 3/3**（`Saved/Logs/GameplayTests-20261231-055951.log`）。
  - Aero Monitor `Tools/AeroMonitor/Test.ps1`：**PASS**（含 12000 行回放裁剪、飞机摆正、COMP LOADS、遥测/事件上限；x64 新 exe）。
- 目视/运行验证：`Saved/Logs/FixVerify-3.log`（无崩溃，`sunlit equator base ... eclipse 0.00`，`CosmSurfaceDiag alt=1355.3 ... settled=1`），截图 `Docs/Verification/DEMO_BASE_STARTUP_SEATED_2026-12-31.png`。
- 保留：`Tools/AeroMonitor/Start.cmd` 的 `/platform:x64`、`AeroMonitor-crash.log` 诊断、`Tools/PartStudio/analyze_f35a_phugoid.py`。
