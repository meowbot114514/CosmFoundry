# Flight Monitor 性能监测交互与诊断增强——实现与验证（2026-12-29）

在 `main`（基线 `78e6658`）上开始优化性能监测系统，本轮范围限定在桌面端性能监测程序 `Tools/FlightMonitor`（`Monitor.cs`、`Dashboard.cs`、`Test.ps1`）与文档。**未修改游戏端 C++、live JSON 字段、存档、`Config/CosmSystem.json`、性能测试框架或游戏内 F4 面板**；使用 live JSON 已有的 `jobs`、`objects` 等字段。CSV 仅追加列，快照新增同名 `.json` 摘要，既有 `.csv`/`.jsonl` 行为与列名保持兼容。

## 1. 实现内容

### 1.1 曲线悬停读数与点击定位
- `Plot` 绘制时记录绘图区 `chartRect`（客户区坐标）；`Monitor.cs` 新增 `OnMouseMove`/`OnMouseLeave`、`UpdateHover`、`ChartIndexAt`、`HandleClick`。
- 悬停：在当前窗口（最近 120 采样）内按 X 吸附最近样本，绘竖向虚线 + 活跃系列圆环 + 三行读数浮框：`采样 n/N · 帧 #frame · UT s`、当前视图各系列值（帧：均值/GT/RT/GPU；卡顿：最慢/预算/阈值；内存：驻留/峰值；模块：`module` 均值/最慢帧内）、`卡顿 次 · 超预算 o/i · 诊断`。悬停不移动游标；鼠标指针为十字。
- 点击绘图区：跳到该样本；实时模式下自动冻结，回放模式下直接定位；清空悬停。鼠标离开/时间轴滚动/点击时间轴/切页签会清除或重算悬停。
- 四种模式（帧/卡顿/内存/模块）均支持，模块模式使用 `areas`/`worst_areas` 中当前 `module` 值。

### 1.2 顶部指标健康色、1% low 与会话摘要
- 顶部 6 张卡按当前样本健康度着色：平均帧耗时/P95/P99 超 `budget_ms` 为琥珀、超 `hitch_ms` 为粉红；`growth=1` 时内存卡为琥珀；FPS 卡正常为薄荷绿。
- 图表脚注首行追加 `1% low = 1000/p99`（`p99<=0` 或缺失显示 `—`）。
- 图表高度 232→250，第二行显示整段缓冲会话摘要：样本数、卡顿样本数（`hitches>0`）、最差 `worst_ms` 与对应 `worst_frame`、峰值内存；有卡顿样本时琥珀色。模块条卡片由 y=399 下移至 y=417 保持间距。

### 1.3 诊断页签：GPU / 异步作业 / 对象扫描
- 性能诊断下半区新增 `GPU`、`异步作业 N`、`对象 M` 三个可点击页签（`diagTabRects`），右端显示 `当前项 – 末项 / 总数`。
- **异步作业**：读取 live JSON `jobs` 数组（`CosmLive` 最近 32 条），按 `work` 降序、`queue` 降序排列，显示 作业名 / 状态（Failed 粉、Queued/Running 琥珀、Saved/Applied/Consumed 薄荷绿）/ 线程 / 排队 / 执行 / 返回 ms；无数据时显示空态提示。
- **对象扫描**：读取 `objects` 字符串数组（`CosmMonitor objects` 开启后的分组与示例路径），空态说明如何在游戏内开启；滚轮按当前页签分别滚动 `passOffset`/`jobOffset`/`objectOffset`。
- 页签高亮：当前页签薄荷绿粗体 + 下划线；原 GPU 列表排序/条形/空态保留。

### 1.4 键盘与快照探针/摘要
- 新增 `KeyPreview` 与 `OnKeyDown`：`Space` 冻结/继续（实时）；`1`–`4` 切帧/卡顿/内存/模块；`←`/`→` ±1 采样、`Shift+←/→` ±10、`Home`/`End` 首尾（实时下自动冻结）；`[`/`]` 上/下一个卡顿采样（实时冻结）。
- 新增 CLI：`--diag-tab <gpu|jobs|objects>`、`--hover <x>,<y>`、`--click <x>,<y>`（客户区像素；快照流程先绘制建立布局，再应用点击/悬停后重绘）。`HandleClick` 同时支持图表模式页签、诊断页签、模块条、绘图区点选。
- `--snapshot <PNG>` 新增写同名 `.json` 摘要（`WriteSummary`）：`state`、`view`、`module`、`side`、`diag_tab`、`samples`、`cursor`、当前样本 `frame/ut/ms/p95/p99/low_fps/worst_ms/worst_frame/hitches/total_hitches/ram/peak/growth/diagnosis/jobs/objects/gpu_passes`、`session`（`max_worst_ms`、`worst_sample`、`worst_sample_frame`、`worst_frame`、`worst_fps`、`max_ms`、`max_ram`、`max_peak`、`max_gpu`、`max_gt`、`max_rt`、`hitch_samples`、`hitch_events`）与 `hover`（仅 `--hover` 时对象：`x/y/sample_index` + 命中样本的 `frame/ut/ms/worst_ms/view`）。

### 1.5 CSV 追加数值列
- 在原有固定列后、`avg_/worst_` 模块列与动态 GPU 列前追加：`low_fps`（由 `p99` 推导）、`map eva warp soi_radius_m body_rotation_s stage throttle rails landed soi_geometric surface_speed_mps body_tilt_deg soi_parent orbit_apo_m orbit_peri_m orbit_e orbit_period_s docked impact_damage nearest_entity_m heat_shield_coverage charge_cap_ec joint_utilization vessels debris object_base object_new object_retained gc_epoch`。
- 既有列名/顺序与文本字段只进 JSONL 的约定不变；缺失负数仍输出空（`altitude_m`/`ram_rate` 除外）。

## 2. 验证

| 项目 | 结果 | 证据 |
| --- | --- | --- |
| `Tools/FlightMonitor/Start.cmd --build` | **成功**（退出码 0） | `Saved/Tools/CosmFlightMonitor.exe` |
| `Tools/FlightMonitor/Test.ps1` | **通过** | 输出 `Monitor heartbeat, reconnect, malformed sample recovery, diagnostics tabs, chart hover/click probes, summary JSON, expanded CSV and telemetry view passed.`；目录 `Saved/Tools/Test-a3338880668845678af8a9f72a60d9df` |
| 真实 live JSON 回放检查（25 条 jobs） | **通过** | `Saved/Telemetry/live-35732.json` 转为临时 JSONL；`--diagnostics --diag-tab jobs` 截图 `C:\Users\meowb\AppData\Local\Temp\opencode\perf_p1\real_jobs2.png`（7 行/页，`1 – 7 / 25`，列对齐无重叠） |
| 多帧悬停/点击视觉检查 | **通过** | 8 帧临时回放 `multi_hover.png`/`multi_click.png`、测试目录 `hover.png`/`click.png`/`probes_stall.png` |

### 2.1 `Test.ps1` 新增断言

- 夹具扩展：`p95=18.5`、`p99=25.0`、`ut=12.5`、`altitude_m=1201.5`、`warp=1`、`joint_utilization=0.02`、轨道/对接字段、`jobs` 2 条（`TerrainUpload` Running 4.2 ms、`Telemetry` Saved 0.8 ms）、`objects` 2 行、`diagnosis=No alert`。
- 实时快照摘要 `live.json`：`state=live`、`samples=2`、`cursor=1`、`frame=2`、`side=tasks`、`view=frame`、`diag_tab=gpu`、`low_fps=40`、`jobs=2`、`objects=2`、`gpu_passes=1`、`diagnosis=No alert`、`session.max_worst_ms=80`、`worst_sample_frame=1`、`hitch_samples=2`、`max_peak=3456`。
- 回放摘要 `replay.json`：`state=offline`、`view=stall`、`side=diagnostics`、`diag_tab=gpu`、`cursor=1`、`low_fps=40`、`jobs=2`、`objects=2`、`gpu_passes=1`、`session.max_worst_ms=80`、`worst_sample=0`、`hitch_samples=2`、`max_peak=3456`；`telemetry.json`：`side=telemetry`、`view=frame`、`low_fps=40`。
- CSV：原断言（`gpu_Pass, A_ms=2.25`、`ram_rate=70.1`、`worst_Vessel_ms=55.2`、`avg_Vessel_ms=3.2`、缺失 `gpu` 为空、telemetry 指标）继续通过；新增 `low_fps=40`、`warp=1`、`altitude_m=1201.5`、`joint_utilization=0.02`、`object_new=2`、`orbit_apo_m=200000`。
- 诊断页签：`--diagnostics --diag-tab jobs --view Stall` 摘要 `diag_tab=jobs`、`jobs=2`、`view=stall`；`--diag-tab objects` 摘要 `diag_tab=objects`、`objects=2`；PNG > 1 KB，`diag_jobs.png`/`diag_objects.png` 人工检查正常。
- 6 帧回放 `probes.jsonl`（帧 1–6，`ms=8+i`、`worst_ms=10+5i`、第 5/6 帧含卡顿）：`--view Stall` 摘要 `samples=6`、`cursor=5`、`frame=6`、`worst_frame=106`、`session.max_worst_ms=40`、`worst_sample=5`、`worst_sample_frame=6`、`worst_frame=106`、`hitch_samples=2`。
- 悬停 `--hover 439,250`：`hover = {x:439,y:250,sample_index:3,frame:4,ut:12.5,ms:12,worst_ms:30,view:"frame"}`，游标保持 `5`。
- 点击 `--click 439,250`：`cursor=3`、`frame=4`、`ms=12`、`worst_ms=30`、`hover=null`、`samples=6`（回放模式）。
- 人工视觉：`hover.png` 显示竖虚线、样本圆环、三行浮框（`采样 4/6 帧 #4 UT 12.5 s / 均值 12.0 GT — RT — GPU — ms / 卡顿 0 次 超预算 2/10 诊断 No alert`）；`diag_jobs.png` 显示页签 `GPU 1 / 异步作业 2 / 对象 2`、`TerrainUpload Running 200 1.50 4.20 —`、`Telemetry Saved 100 0.02 0.80 12.5`；`diag_objects.png` 显示 `FActorComponent +2 GC2 3.5 KiB` 与 `/Game/ExamplePath`；`hover.png` 顶部 P95 18.5/P99 25.0 按预算 16.67 显示琥珀色。

## 3. 限制与说明

- 本轮未改游戏端或 live JSON 契约，未重跑 UE 构建/玩法测试；性能诊断页签中的 `jobs`/`objects` 依赖游戏 live JSON 已有字段（旧快照或没有该字段时显示空态，表中显示 0）。
- 数据窗口与摘要按桌面端已加载样本（`samples`，最多 2400 条）计算；`low_fps` 为 `1000/p99` 的近似值，无有效 `p99` 时为 `-1`；会话 `worst_*` 只在 `worst_ms` 有效样本中取最大值（并列取最早样本）。
- 悬停/点击只在最近 120 采样的可见绘图区中按 X 就近取整，不做插值；点击回放定位不改变 `offline` 状态，点击实时会进入 `已冻结` 状态。
- `--hover`/`--click` 坐标是客户区像素并依赖当前窗口布局（默认客户区 1180×790 时绘图区 `x=78..679, y=210..338`；测试坐标 `439,250`）；`--click` 仅模拟一次左键点击（页签、模块条、绘图区），不模拟按钮/下拉/滚动/拖拽与弹出菜单。
- 诊断页签的 `jobs` 按 `work` 降序排序，行高 22px；窗口高度变化会减少可见行数，可用滚轮滚动；`objects` 行保留原始字符串顺序。

复跑命令：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File Tools\FlightMonitor\Test.ps1

# 回放真实心跳 + 诊断作业页签
.\Saved\Tools\CosmFlightMonitor.exe --diagnostics --diag-tab jobs --file "<captures>.jsonl" --snapshot "<out>\jobs.png"
# 曲线悬停/点击探针（默认客户区 1180x790）
.\Saved\Tools\CosmFlightMonitor.exe --file "<captures>.jsonl" --hover 439,250 --snapshot "<out>\hover.png"
.\Saved\Tools\CosmFlightMonitor.exe --file "<captures>.jsonl" --click 439,250 --snapshot "<out>\click.png"
```
