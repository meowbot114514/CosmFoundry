# 09 · Signal System — 当前进度

> [阶段核对 · 2027-01-01](../../PROGRESS.md)　第 4 轮已接入逐流调度、站点供电预算、解析天气和可选链路模型，配置随存档恢复。 [详细依据](../../Verification/SIGNAL_SYSTEM_PHASE4_2027-01-01.md)
>
> **下一步**　生涯仅一条活动下行流。站点未逐秒扣电，旧雷达站注册表未重建。

下方保留各轮开发记录，日期和估算仅适用于对应阶段。

> 更新：2027-01-01（第 4 轮：SIG-T18/T19/T20）
> 成熟度：Beta
> 完成度：98%

## 1. 已完成

- [进度模式的遥控与数据回传](CAREER.md)。供电与在船天线参与真实路由，无人船须通过双向通信通道接收新指令。飞行仪表显示实时通信状态。科研资料按瓶颈速率与各跳传播时延回传，断链暂停，重新连通后续传。
- `CosmSignal` 独立插件：纯链路预算/遮挡/路由 + 运行时子系统。
- 自由空间损耗、热噪声、等离子、大气壳层损耗；球体遮挡区间，支持恒星/行星/卫星；多频段终端/天线组合/最大距离/最低 SNR 判定。
- Dijkstra 中继路由（少跳 + 高余量），`FindRoutesToGround` 批量路由；`FindBottleneckLink` 标记瓶颈跳。
- 天线部件：`antenna_omni`（UHF）、`antenna_dish`（X，60° 机身固定方向性）、`antenna_relay`（S，中继）、`antenna_optical`（OPT，深空）。
- `FCosmSignalTransfer`：按宇宙秒区间续传、传播时延、路径变化最晚到达、断链暂停/去重，支持 `AdvanceAllocated` 按调度速率推进。
- `UCosmSignalSubsystem`：天体/飞船/地面站快照、自动 DSN、地面站天体锚点、每帧刷新与 `SyncTerminalPositions`；`CosmSignalInfo` 摘要含瓶颈跳。
- 进度模式权限：`SetCareerMode`、`CanCommand`、`DescribeConnection`、`HasCommandChannel`（逐跳反向链路）。
- `CosmSignalRadarDemo` 三雷达站/殖民地；地图信号线仅地图显示；`ACosmSystemMapHUD` 建筑图标投影与点击联动。
- **信号网络持久化（SIG-T14）**：`UCosmSaveGame::SignalNetwork` 保存 `bValid`、`bAutoGroundStations`、地面站（ID/天体名 + 局部偏移或固定位置/天线/中继标志/用电预算）、`BodyRainRates`、`bAutoWeather`、`Model` 选项；旧档 `bValid=false` 保持原重建路径。绑定天体按名称恢复，不存运行时 handle；读档在建筑/殖民地/生涯恢复之后应用。
- **多用户链路调度（SIG-T13）**：`AllocateSharedBandwidth`（优先级先服务 + 加权 max-min + 需求封顶）；`AdvanceAllocated`；生涯回传已接入。
- **地面站供电（SIG-T16）**：`UCosmSignalPowerSubsystem` 每 0.25 s 将绑定殖民地地块的地面站映射到地块可用 `Power`；`SetGroundStationPower` 断电退出路由/中继、恢复重新入网；自动 DSN/固定站/无地块站外部供电。
- **指向/太阳噪声/雨衰（SIG-T15）**：`BeamwidthDeg/BoresightLocal/bBodyFixed`、`Attitude/AttitudeErrorDeg`；高斯主瓣指向损耗 12·(θ/HPBW)² dB（上限 60）；恒星主瓣噪声（50000 K，上限 40 dB）；ITU-R P.838 雨衰（5 km 雨层）；`SetBodyRainRate` 注入；`antenna_dish` 启用 60° 波束，其余各向同性。
- **地图/HUD 观测（SIG-T17）**：`SummarizeRoute/FormatRouteSummary`；HUD 显示最多 4 条活动路由的路径、跳数、瓶颈跳、瓶颈速率与最小余量。
- **多载荷流量报告与逐流 HUD（SIG-T18，2027-01-01）**：
  - `UCosmSignalSubsystem::ReportTrafficFlows/ClearTrafficFlows/GetTrafficFlows/GetTrafficAllocations`：调用方发布并发流后由调度器计算并缓存分配；空数组即清空。
  - 生涯 `Observe` 将当前下行作为 `CareerDownlink` 流发布到子系统（断链时发布空列表清除旧报告）。
  - `CosmMapSignalDisplay::FormatFlowAllocation` 输出 `flow <id> P<priority> w<weight> GRANTED/DEMAND/QUEUED <kbps>`；地图 HUD 在路由摘要下方显示最多 4 条流（`SIGNAL TRAFFIC`），0 分配显示红色 `QUEUED`。
- **自动天气 + 站点用电预算（SIG-T19，2027-01-01）**：
  - `CosmSignal::WeatherRainRateMmPerHour(BodyName, UniverseSec)` 确定性正弦天气（周期 3–10 h、峰值 8–71 mm/h、干湿循环、0–80 mm/h 上限）；`SetAutoWeather(true)` 时对无手动雨率且 `AtmosphereTopM>0` 的天体在每次 `Recalculate` 按当前宇宙时计算雨率；手动 `BodyRainRates` 优先。`bAutoWeather` 随 `SignalNetwork` 存档。
  - 地面站新增 `PowerDemandUnits`（默认 1.0）和 `PowerPriority`（默认 0）；`RegisterGroundStation*` 可选参数与 `SetGroundStationPowerBudget(Id, Demand, Priority)` 可配置。
  - 电力桥按“天体 + 地块”分组，按 `PowerPriority` 降序、同优先级按 ID 排序，在地块可用 `Power` 库存内累计满足 `PowerDemandUnits`；预算不足的低优先级站点卸载断电，恢复/提高优先级后重新供电。预算随地面站记录存档。
- **可选高保真链路/协议模型（SIG-T20，2027-01-01）**：
  - `FCosmSignalModelOptions`：`bHalfDuplexRelays`（有中间中继的路线速率 ×0.5）、`bRetransmission`（速率因子 `1 - 0.5·exp(-max(margin,0)/6)`；0 dB 时损失 50%，余量越高损失越小）、`ProtocolOverhead`（0–0.9 固定开销）。
  - `ModeledRateFactor` / `ApplyModelToRoute` 纯函数；`UCosmSignalSubsystem::SetModelOptions` 在 `Recalculate` 对非稀疏路由应用（默认全关，旧数值不变）；选项随 `SignalNetwork.Model` 存档。
- `CosmFoundry.Part.SatelliteDefinition` 与 `CosmSignalSatelliteStress` 压力测试保持：S/OPT 各向同性，10,000 颗实测生成 17.2 ms，直连 + 稀疏中继 9,795/10,001 连通。

万艘压力场景的稀疏中继按网格逐层搜索，每一层只检查新增网格。候选按距离选出前 48 个再求链路。稠密地图按路由网格的刷新周期更新端点和有向边，保留小规模地图的逐帧刷新。实现与测试入口见[可扩展飞船群架构](../../SCALABLE_VESSEL_SWARM.md)。

## 2. 已知边界 / 可选后续

- 地图 HUD 已显示并发流的分配/排队状态，但生涯当前一次只有一个活动观测/下行（`CareerDownlink`）；多载荷任务可直接调用 `ReportTrafficFlows`/`AdvanceAllocated`。
- 自动天气是解析正弦周期，不是气候模拟；雨率为 0 时与旧模型完全一致。地形/显卡不显示雨。
- 半双工模型是路由级 0.5 倍速率因子，不是逐时隙/队列的半双工 MAC；重传模型是余量衰减因子，不是逐包错误率/重传仿真。
- 高保真选项只应用到小规模图（`FindRoutesToGround` 路径）；万人稀疏压力路径保持旧模型。
- 旧档（2027-01-01 之前保存、`SignalNetwork.bValid=false`）不会恢复当时的雷达站注册表。
- 高倍时间加速跨过整个遮挡区间时仍按模拟步几何快照评估可见性。

## 3. 验证基线

| 项 | 结果 |
|---|---|
| 构建 | 通过（2027-01-01，`ubt_signal_p4_2.log`，`-MaxParallelActions=1` 规避 CosmPlayerController 编译内存峰值） |
| 本模块信号插件自动化 | 17/17（`Tests-20270101-125254.log`） |
| 全局编辑器 | 326/326（`Tests-20270101-125701.log`） |
| 玩法信号回归 | 3/3：`SignalNetworkPersistence`、`SignalCommandAuthority`、`SignalGroundPower`（`GameplayTests-20270101-125809.log`） |
| 生涯首飞 | `CareerFirstFlight` 1/1（`GameplayTests-20270101-125842.log`） |
| 前序阶段日志 | `Tests-20270101-034642.log`（插件 15/15）、`Tests-20270101-034936.log`（324/324）、`GameplayTests-20270101-034900.log`（3/3）、`GameplayTests-20270101-035046.log`（1/1） |

## 4. 已知风险

1. 自动 DSN 固定放在每个天体 +X 地表，不接入殖民地电网；是 demo 兜底。
2. 仅 `antenna_dish` 启用方向性；`antenna_relay` / `antenna_optical` 仍是各向同性游戏抽象（光通信 95 dBi 非工程预算）。
3. 地面站用电预算按地块可用 `Power` 库存和站点需求单位做静态分配，没有独立站点功耗/发电优先级；殖民地经济本身不感知站点耗电。
4. 半双工/重传/开销模型是可选近似，不建模时隙、冲突、重传队列。
5. 自动天气不改变地形/视觉，也没有 HUD 天气面板；只影响链路雨衰。
6. 调度按有向链路容量共享，不建模半双工互斥（除非打开高保真选项）或协议开销。
7. 旧档雷达站注册表不迁移；高倍遮挡快照为原有边界。

## 5. 后续可选

1. 半双工 MAC/逐包重传的高保真仿真（替换当前路由级因子）。
2. 把站点功耗纳入殖民地每秒 Power 生产/消费，并增加天气可视化。
3. 独立多载荷任务（多飞行/多载荷同时回传）与历史流量统计。
4. 旧档地面站识别与迁移工具。
