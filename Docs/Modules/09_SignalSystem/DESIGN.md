# 09 · Signal System — 技术设计

## 1. 模块边界

```text
CosmSignal (Plugin)
  ├── CosmSignalTypes.h     纯数据：终端、天体、链路、路由、调度、保存状态
  ├── CosmSignal.h/.cpp     链路预算、遮挡、路由、带宽分配、瓶颈、几何纯函数
  ├── CosmSignalTransfer    单份科研资料的可续传下行（支持调度速率）
  ├── CosmSignalSubsystem   运行时快照：天体 + 飞船 + 地面站 + 雨率
  └── Tests/                合成天体、传输、调度与指向/雨衰测试

依赖：CosmCore、CosmOrbital、CosmVessel
被依赖：CosmFoundry (Game) 的 CosmSignalInfo、生涯/存档/地图显示、信号电力桥
```

`CosmVessel` 不依赖信号模块；天线参数作为 `UPartDefinition::Antenna` 数据存在。地面站与殖民地电力的联动桥（`UCosmSignalPowerSubsystem`）位于游戏模块 `CosmSignalLinkActor.h/.cpp`，不向信号插件引入殖民地依赖。

## 2. 链路预算

```text
FSPL(dB)  = 20 log10(4π d f / c)
EIRP(dBW) = 10 log10(P_tx) + G_tx - L_point_tx
P_rx(dBW) = EIRP - FSPL - L_atm - L_plasma - L_rain + G_rx - L_point_rx
N(dBW)    = 10 log10(k T B) + NF + N_solar
SNR(dB)   = P_rx - N
margin    = SNR - required_SNR
rate      = B * log2(1 + 10^(SNR/10))
latency   = d / c
```

- `d` 为宇宙米；`T=290 K`；`k=1.380649e-23`。
- 等离子项 `0.02 dB/AU`。
- 大气：射线穿过 `R..R+AtmosphereTop` 壳层的长度，X 及以下 `0.002 dB/km`，光通信 `0.2 dB/km`。
- 速率使用收发双方较小的带宽；上限 1 Gbps。
- 频段必须相同，或任一方为 `ANY`。
- `PathLossDb = FSPL + 大气 + 等离子 + 雨衰`；指向损耗和太阳噪声单独记录在 `PointingLossDb` / `SolarNoiseDb`（`RainLossDb` 同时计入路径损耗）。
- 所有新增效应的默认值为 0/关闭，旧各向同性天线数值与历史测试完全一致。

### 2.1 天线指向与姿态误差（SIG-T15）

- `FCosmAntennaSpec`：`BeamwidthDeg`（全半功率波束宽度）、`BoresightLocal`、`bBodyFixed`。
- `FCosmSignalTerminal`：`Attitude`（宇宙系姿态四元数）、`AttitudeErrorDeg`。
- 只有 `BeamwidthDeg > 0` 才计算指向损耗；`BeamwidthDeg <= 0` 视为各向同性/旧固定增益。
- 偏移角：`bBodyFixed=true` 时取终端姿态旋转后的光轴与指向对端方向的夹角，并加上终端 `AttitudeErrorDeg`；`bBodyFixed=false` 视为可转向/跟踪天线，几何偏轴为 0，仅保留姿态误差。
- 高斯主瓣损耗 `L_point = 12·(offset / BeamwidthDeg)² dB`，上限 60 dB；Tx 与 Rx 分别计算并相加。
- 运行时 `CollectVessels` 把飞船 `GetActorQuat()` 写入终端 `Attitude`；地面站默认 `bBodyFixed=false`（跟踪）。目录中 `antenna_dish` 启用 `BeamwidthDeg=60`、`BoresightLocal=(1,0,0)`、`bBodyFixed=true`，其余天线保持默认各向同性。

### 2.2 太阳噪声（SIG-T15）

- `FCosmSignalBody::bStar` 标记恒星；子系统按根天体（`ParentHandle` 无效）自动标记。
- 仅对 `BeamwidthDeg > 0` 的接收天线：接收波束光轴（机身固定取姿态旋转，跟踪取对端方向）与“接收机→恒星”方向夹角 `θ`，耦合系数 `10^(-12·(θ/BeamwidthDeg)²/10)`，`Tsys = 290 + 50000·coupling`，`N_solar = 10 log10(Tsys/290)` dB（上限 40 dB）。
- 非方向性天线不计太阳噪声；恒星偏离主瓣时贡献为 0。

### 2.3 雨衰（SIG-T15）

- `FCosmSignalBody::RainRateMmPerHour`（0=干）；子系统由 `BodyRainRates` 表注入（`SetBodyRainRate`，可随档保存）。
- 对每个有雨天体取 `min(AtmosphereTopM, 5000 m)` 作为雨层，计算链路在该球壳内的路径长度 `PathM`。
- ITU-R P.838 水平极化系数表按 1–100 GHz 对数频率插值 `k, α`；`γ = k·R^α dB/km`；`L_rain = Σ γ·PathM/1000`，上限 300 dB。光通信频段按 100 GHz 上限系数处理（大雨下骤增）。

## 3. 遮挡

对每个不透明天体，计算线段与球的参数区间 `[t0,t1]`。若 `t1 > 1e-5` 且 `t0 < 1-1e-5`，判定遮挡。

- 地面站位于球面时，向外发射的线段 `t1≈0`，不会自遮挡；向球体另一侧发射会 `t1>0`，正确遮挡。
- 大气壳层只累计路径长度，不作为遮挡体。
- 不透明天体包含恒星；行星际链路穿过恒星即断。

## 4. 中继图

- 节点：地面站、飞船、卫星。
- 有向边：`EvaluateLink(i,j)` 有效（SNR 余量 ≥ 0 且未遮挡）。
- 中间节点必须 `CanRelay()`；源/目的例外；`bPowered=false` 的节点不能发出/转发。
- Dijkstra 代价 `1 + 0.05/(1+margin)`：优先少跳，余量高者略优。
- `FindRoute` 指定目的；`FindRouteToGround` 目标是任一 `bGroundStation`。
- 返回路径、最小余量、总时延、最小数据率、遮挡体。
- 稀疏万人网络走 `BuildSparseStatuses`：网格逐层搜索近邻中继，候选按距离取前 48 个；小规模图使用 `FindRoutesToGround` 批量求链路矩阵。
- `FindBottleneckLink(Route, OutIndex)` 返回有效跳中 `DataRateBps` 最低的一跳。

## 5. 调度与带宽争用（SIG-T13）

- 纯函数 `CosmSignal::AllocateSharedBandwidth(Flows, OutAllocations)`：
  - `FCosmSignalFlow`：`Id`、`Route`（`Path` 与 `Links`）、`Priority`（大者先）、`Weight`（同级份额；<=0 不分配）、`DemandBps`（<=0 为弹性流）。
  - 共享粒度：有向跳 `Path[i] -> Path[i+1]`，容量 `Links[i].DataRateBps`；重复边取最小容量。
  - 按 `Priority` 降序分组；每组内用加权 max-min 公平逐流剥离瓶颈：每轮对每条边计算剩余容量按权重应得分额，取各活动流“边份额最小值/需求上限”最小者成交，扣减其经过的所有边容量，再分配释放出的容量。无效路由、零权重流得 0。
  - 输出与输入同序的 `FCosmSignalAllocation{Id, GrantedBps, bDemandLimited}`。任一有向跳上的分配合计不超过其原始容量。
- 传输接入：`FCosmSignalTransfer::AdvanceAllocated(Status, AllocatedRateBps, Start, End)` 用调度速率替代 `Route.DataRateBps`；要求路由仍连通，使用路由时延；分配 0 时只推进时间游标、不丢队列、不回填；已发完的数据按最晚到达时刻独立完成。
- 生涯 `Observe` 将当前下行路由封装为单流调用调度器，再调用 `AdvanceAllocated`；多载荷并发时直接向同一 `Flows` 数组追加流。

## 6. 天线数据

`FCosmAntennaSpec`：频段、频率、Tx 功率、Tx/Rx 增益、噪声系数、带宽、最低 SNR、可中继、最大距离、`BeamwidthDeg`、`BoresightLocal`、`bBodyFixed`。

| 部件 | 频段 | 用途 | 方向性 |
|---|---|---|---|
| `antenna` / `antenna_omni` | UHF | 近地/地面短距 | 各向同性 |
| `antenna_dish` | X | 行星轨道直接链路 | 60° 机身固定（约 +X） |
| `antenna_relay` | S | 多跳中继卫星 | 各向同性（游戏抽象） |
| `antenna_optical` | OPT | 1 AU 级深空光通信 | 各向同性（游戏抽象） |

运行时终端可以带多副天线，`EvaluateLink` 遍历组合选余量最高的组合。

## 7. 运行时子系统与电力联动

`UCosmSignalSubsystem`：

1. 从天体子系统读取半径、位置、大气顶，标记 `bStar` 与雨率；
2. 自动为每个有地表天体建立 `DSN_<Body>` 地面站（无手注册时）；
3. 遍历 `AVessel` 与 `UCosmVesselSimulationSubsystem` 记录，收集 `Stage >= CurrentStage` 且 `HasAntenna()` 的部件；写入飞船姿态与供电 `bPowered`；
4. 对每艘船调用 `FindRouteToGround`（或稀疏路径）；摘要附带瓶颈跳；
5. 缓存 `FCosmSignalStatus`，提供 `CosmSignalInfo` 输出；
6. `SyncTerminalPositions()` 在地图绘制前同步地面站与飞船端点；
7. `SetGroundStationPower(Id, bPowered)`：更新站点供电并在变化时 `InvalidateRouteCache()` + `Recalculate()`；
8. `SetBodyRainRate(Body, R)`：更新雨率并在变化时重建。

地面站锚点：固定宇宙位置或 `FCosmBodyHandle + BodyLocalOffsetM`；默认 `bRelay=true`。

### 7.1 殖民地电力桥（SIG-T16）

- `UCosmSignalPowerSubsystem`（游戏模块，`UTickableWorldSubsystem`）：每 0.25 s（首帧立即）调用 `UpdateGroundStationPower()`。
- 对每个有 `Id` 的地面站：
  - 若 `GetGroundStationBodyAnchor` 返回天体 + 局部偏移，则 `FindPlanetByName` 找行星；用 `Planet->GetActorQuat().UnrotateVector(offset.GetSafeNormal())` 得行星局部方向并 `GetTileIdAtDir`；若地块无主，再以未旋转方向重试（兼容按 grid-local 方向注册的旧雷达站）；
  - 地块属于已建立殖民地（`ColonyId` 非空）时计入管理站，供电判定为 `GetTileAvailableStock(Body, Tile, "Power") > 1e-6`；
  - 固定站、无地块/未占领站保持 `bPowered=true`（外部供电/旧 DSN 行为）。
- 断电是派生状态，不写入存档；`ApplySave` 之后由桥在下一刷新重新计算。`SetGroundStationPower` 仅在值变化时重建，避免每帧全图重算。
- `CosmSignalRadarDemo` 给每个雷达区块预置 2000 Power，因此新演示站初始有电；耗尽后站点失电、飞船失联，补回 Power 后恢复。
- 站点预算：每个地面站有 `PowerDemandUnits`（默认 1.0）与 `PowerPriority`（默认 0）。同一地块内按优先级降序、同优先级按 ID 字典序累计需求；`Used + Demand <= Available` 才供电，否则卸载断电。`SetGroundStationPowerBudget` 更新预算，预算随 `SignalNetwork` 保存。自动 DSN/固定站/无地块站不计预算。详见 §14。

## 8. 信号网络持久化（SIG-T14）

- `FCosmSignalStationRecord`：`Id`、`BodyName`（空=固定站）、`PositionM`（固定站=宇宙位置；绑定站=天体局部偏移）、`Antennas`、`bRelay`。
- `FCosmSignalNetworkState`：`bValid`、`bAutoGroundStations`、`GroundStations`（含 `PowerDemandUnits`/`PowerPriority`）、`BodyRainRates`、`bAutoWeather`、`Model`（`FCosmSignalModelOptions`）。
- `CaptureNetworkState()`：遍历 `GroundStations`，绑定天体写天体名 + 局部偏移，否则写固定位置；附带站点预算、雨率表、自动天气开关与高保真模型选项。站点供电不保存（派生）。
- `RestoreNetworkState(State)`：`bValid=false` 忽略；清空地面站、恢复自动 DSN 模式与雨率；按 `GetAllBodies` 建名称→句柄映射重建绑定站；跳过空/重复 Id、非有限位置、缺失天体的记录并输出 Warning；刷新 `bAutoStationsInitialized`、清路由缓存并 `Recalculate()`。
- 接入：`UCosmSaveGame::SignalNetwork` 为 schema 7 可选字段（不提升 `CurrentSchema`）；`BuildSave` 捕获；`ApplySave` 在建筑/殖民地/生涯恢复之后应用；旧档 `bValid=false` 时沿用 `Home_Base` 或自动 DSN 并 `Recalculate()`。
- 中继飞船由 `Vessels` 恢复；供电由 `bPowered` 与电力桥重新求解。

## 9. 地图/HUD

- 地图线：`CollectActiveLinks(Statuses)` 输出每条活动路由跳的最弱余量；`ColorForMargin` 映射红/黄/绿。
- 路由摘要：`CosmMapSignalDisplay::SummarizeRoute(Status)` 用 `FindBottleneckLink` 求瓶颈跳与速率；`FormatRouteSummary` 输出 `路径 | 跳数 | bottleneck A > B x kbps | min margin y dB`。
- `ACosmSystemMapHUD::DrawSignalRouteSummary()` 在信号线开启时按余量着色绘制最多 4 条活动路由摘要；`CosmSignalInfo` 摘要同样附带瓶颈跳。
- `CosmMapSignalDisplay::FormatFlowAllocation(Flow, Allocation)` 输出 `flow <id> P<priority> w<weight> GRANTED/DEMAND/QUEUED <kbps>`；`DrawSignalRouteSummary` 在其下方显示最多 4 条活动流量行（`SIGNAL TRAFFIC`，0 分配红色 `QUEUED`）。

## 10. 失败模式

| 现象 | 判定 | 诊断 |
|---|---|---|
| 星球背面 | 遮挡区间有效 | `BlockedBy` |
| 距离太远 | 余量 < 0 或超过 MaxRange | margin / range |
| 频段不匹配 | 无兼容天线对 | 无链路 |
| 没有天线 | 终端无有效天线 | `NO ANTENNA` |
| 中间节点不中继 | 路由跳过 | 无路由 |
| 飞船无电 | `bPowered=false` | `NO POWER` / 遥控权限拒绝 |
| 地面站断电 | 地块 Power 库存为 0 | 站 `bPowered=false`、路由失去目的地、中继不可用 |
| 姿态偏轴/雨衰/太阳噪声 | 链余量降至 < 0 | `PointingLossDb` / `RainLossDb` / `SolarNoiseDb` |
| 多流争用/饿死 | 调度器分配为 0 | `GrantedBps=0`，传输暂停不丢队列 |
| 信号站存档损坏 | 非法/重复记录被跳过 | 日志 Warning |

## 11. 测试

- `PathLoss`、`Occlusion`、`EarthOrbitRelay`、`MoonOrbitRelay`、`FoundryOrbitRelay`、`DeepSpaceLink`、`AntennaCatalog`、`DistanceSweep`。
- `TransferResume`、`TransferPathChange`、`RemoteControl`。
- `PointingAndSolar`：15° 偏轴 10° 波束损耗 27 dB、30° 达 60 dB 上限并断链、4° 姿态误差 1.92 dB、各向同性忽略姿态；恒星在波束内约 22.4 dB 噪声、90° 外为 0。
- `RainAttenuation`：干/湿对比、25/50 mm/h 单调、S < X < OPT 频率缩放、路径雨层外为 0。
- `SharedBandwidth`：等权/1:3/优先级/需求封顶/上游瓶颈释放下游/独立链路/无效路由/零权重。
- `TransferScheduled`：两份等流共享 100 bit/s 各得 50；调度传输比原始速率慢；分配 0 暂停保留队列；最晚到达时刻。
- `CosmFoundry.Baseline.SignalCommandAuthority`、`SignalNetworkPersistence`、`SignalGroundPower`。
- `CosmFoundry.Baseline.CareerFirstFlight`：调度器接入后生涯科研回传。
- `CosmFoundry.Core.SaveRoundTrip`：`SignalNetwork` 站点、天线、中继标志、雨率字段写盘/读回。
- `CosmFoundry.Map.SignalDisplay`：余量颜色、路由摘要格式（路径/瓶颈/速率/余量）与流量行格式（GRANTED/DEMAND/QUEUED）。
- `CosmFoundry.Signal.AutoWeather`：天气确定性、0–80 mm/h、24 h 采样含干/湿期、不同天体独立变化、负时间合法。
- `CosmFoundry.Signal.HalfDuplexModel`：默认因子 1、协议开销及 0.9 钳制、半双工中继 ×0.5/直连不受影响、重传余量因子（0 dB→0.5、20 dB→约 0.9821）、组合相乘。

## 12. 后续

- 逐时隙半双工 MAC/逐包重传仿真（SIG-T21）。
- 把站点功耗纳入殖民地每秒经济、天气可视化与 HUD 天气面板（SIG-T22）。
- 独立多载荷任务（多飞行/载荷并发回传）与旧档地面站迁移（SIG-T23）。

## 13. 流量报告与逐流 HUD（SIG-T18）

- 子系统新增 `ReportTrafficFlows(Flows)` / `ClearTrafficFlows()` / `GetTrafficFlows()` / `GetTrafficAllocations()`；`ReportTrafficFlows` 复制流列表并调用 `AllocateSharedBandwidth` 缓存分配（不修改流本身）。
- 生涯 `Observe`：连通时构造 `CareerDownlink`（Priority 0、Weight 1、弹性需求）并调用 `ReportTrafficFlows`；断链时以空列表清除报告；分配速率取自子系统缓存并传给 `AdvanceAllocated`。
- HUD：`DrawSignalRouteSummary` 先画 `SIGNAL ROUTES`，再画 `SIGNAL TRAFFIC`（最多 4 条）：`flow <id> P<n> w<w> <STATE> <kbps>`，STATE 为 GRANTED（绿）、DEMAND（青，需求封顶）、QUEUED（红，分配 0）。
- 当前生涯只有一条活动下行，多载荷接入方只需向 `ReportTrafficFlows` 传入全部并发流，HUD 与分配同步更新。

## 14. 自动天气与站点用电预算（SIG-T19）

- `WeatherRainRateMmPerHour(BodyName, UniverseSec)`：`FCrc::StrCrc32(BodyName)` 派生相位、周期（3–10 h）与峰值（8–71 mm/h）；`Wave = 0.5 + 0.5·sin(2π·t/period + phase)`；`Wet = clamp((Wave-0.45)/0.55, 0, 1)`；返回 `clamp(Peak·Wet, 0, 80)`。
- 子系统 `SetAutoWeather(true)` 时，`Recalculate` 对 `AtmosphereTopM>0` 且没有手动 `BodyRainRates` 项的天体按 `CosmTimeSubsystem::GetUniverseTime()` 计算；手动雨率优先。`bAutoWeather` 随档保存；`SetAutoWeather`/`SetModelOptions` 变化时清缓存并重建。
- 地面站预算：`FCosmSignalTerminal`/`FCosmSignalStationRecord` 的 `PowerDemandUnits`、`PowerPriority`；`RegisterGroundStation*` 可传预算；`SetGroundStationPowerBudget` 更新并重建。
- `UCosmSignalPowerSubsystem::UpdateGroundStationPower` 按“天体 + `FCosmTileId`”分组；组内按 `PowerPriority` 降序、同优先级按 ID 字典序，贪心分配可用 `GetTileAvailableStock(Body, Tile, "Power")`：
  - `Demand <= 0` 视为不耗预算，始终供电；
  - 否则 `Used + Demand <= Available + 1e-6` 时供电并累加 `Used`，否则卸载；
  - 无电状态经 `SetGroundStationPower` 影响路由/中继/遥控；恢复可用 Power 或调整优先级/需求后下一次刷新重新供电。
- 预算判定是派生状态，不保存；预算数值随档保存。没有独立站点每秒耗电扣减。

## 15. 可选高保真模型（SIG-T20）

- `FCosmSignalModelOptions`（`CosmSignalTypes.h`）：`bHalfDuplexRelays`、`bRetransmission`、`ProtocolOverhead`（保存于 `SignalNetwork.Model`，默认关闭/0）。
- `ModeledRateFactor(Route, Options)`：
  - `factor = 1 - clamp(ProtocolOverhead, 0, 0.9)`；
  - `bRetransmission` 时 `factor *= 1 - 0.5·exp(-max(MinMarginDb,0)/6)`（0 dB 阈值损失 50%，高余量趋近 1）；
  - `bHalfDuplexRelays` 且 `Path.Num() > 2`（至少一个中间中继）时 `factor *= 0.5`；
  - 结果夹在 [0,1]。
- `ApplyModelToRoute(Route, Options)` 把因子乘到每条 `Links[i].DataRateBps` 和 `Route.DataRateBps`；因子为 1 时不改动。
- 子系统 `SetModelOptions` 校验/钳制并重建；`Recalculate` 在小规模路由上对 `Status.Route` 应用（稀疏压力路径保持旧模型）。
