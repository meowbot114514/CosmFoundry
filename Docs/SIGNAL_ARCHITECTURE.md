# 深空信号系统架构

> 模块：`Plugins/CosmSignal`  
> 详细设计：[09 · Signal System](Modules/09_SignalSystem/DESIGN.md)

## 1. 分层

```text
CosmVessel
  └── UPartDefinition::Antenna (FCosmAntennaSpec: band, power, gain, beamwidth, boresight)
          │
          ▼
CosmSignal（纯函数）
  ├── FreeSpacePathLossDb / NoisePowerDbW / plasma
  ├── SegmentSphereInterval / AtmosphericPathLengthM
  ├── EvaluateLink（多频段、多天线、指向/姿态、太阳噪声、雨衰）
  ├── FindRoute / FindRouteToGround（Dijkstra 中继图）
  ├── FindBottleneckLink / AllocateSharedBandwidth（调度与瓶颈）
  ├── WeatherRainRateMmPerHour（确定性自动天气）
  ├── ModeledRateFactor / ApplyModelToRoute（可选半双工/重传/开销）
  └── FCosmSignalTransfer（断链续传、传播时延、AdvanceAllocated）
          │
          ▼
UCosmSignalSubsystem（运行时）
  ├── 天体快照（恒星标记、雨率）
  ├── AVessel 活跃天线、姿态、供电
  ├── 地面站 / 自动 DSN（天体锚点或固定位置）
  ├── SetGroundStationPower / SetBodyRainRate / SetAutoWeather
  ├── SetGroundStationPowerBudget / SetModelOptions
  ├── ReportTrafficFlows / GetTrafficFlows / GetTrafficAllocations
  ├── CaptureNetworkState / RestoreNetworkState
  └── FCosmSignalStatus（每艘船，摘要含瓶颈）
          │
          ├──◄ UCosmSignalPowerSubsystem（游戏模块，殖民地地块 Power → 地面站供电）
          ▼
CosmSignalInfo / 地图 HUD 路由摘要 / 世界存档 SignalNetwork
```

## 2. 关键模型

- **链路**：`EIRP - FSPL - 大气 - 等离子 - 雨衰 + G_rx`，再减去指向损耗；接收噪声含太阳噪声。余量 ≥ 0 才可用。
- **遮挡**：线段与天体实心球求交；大气只做吸收/雨衰。地面站表面出射不会自遮挡。
- **中继**：中间节点必须有 `bCanRelay` 天线或显式 `bRelay`，且 `bPowered` 为真；Dijkstra 以跳数为主、余量为辅选择路径。
- **深空**：X/S 适合行星轨道，1 AU 级使用光通信（OPT）；距离 ×10 损耗约 20 dB。
- **多频段**：终端可以同时装 UHF/S/X/OPT，求解器选余量最高的兼容组合。
- **方向性**（opt-in）：`BeamwidthDeg > 0` 才启用；`bBodyFixed` 跟随终端姿态（飞船），否则视为跟踪/云台；高斯主瓣损耗 `12·(offset/HPBW)² dB`，上限 60 dB；`AttitudeErrorDeg` 叠加到偏轴。当前目录仅 `antenna_dish` 配置 60° 机身固定波束，其余天线保持各向同性。
- **太阳噪声**：`FCosmSignalBody::bStar` 为真时，接收主瓣内的恒星按 50000 K 耦合抬高系统噪声（上限 40 dB）；主瓣外可忽略。
- **雨衰**：`RainRateMmPerHour > 0` 的天体取 5 km 雨层路径，按 ITU-R P.838 水平极化系数 `k·R^α dB/km` 计入 `RainLossDb`/`PathLossDb`。
- **传输**：每份科研资料持有 `FCosmSignalTransfer`，按宇宙秒区间和调度器分配速率发送，断链/零分配暂停，已发数据在传播时延后到达。
- **调度（SIG-T13）**：`AllocateSharedBandwidth` 对有向跳容量做优先级 + 加权 max-min 公平分配，支持需求封顶；`AdvanceAllocated` 按分配速率推进传输。无效路由/零权重得 0。
- **流量报告（SIG-T18）**：`ReportTrafficFlows` 缓存当前并发流与分配结果；HUD 逐流显示 `GRANTED/DEMAND/QUEUED` 与分配速率。生涯发布 `CareerDownlink`。
- **自动天气（SIG-T19）**：`WeatherRainRateMmPerHour` 按天体名哈希与宇宙时生成确定性干/湿周期（0–80 mm/h）；`SetAutoWeather(true)` 对无手动雨率且有大气天体应用；手动雨率优先。`bAutoWeather` 入档。
- **站点预算（SIG-T19）**：同一殖民地地块内的地面站按 `PowerPriority` 降序累计 `PowerDemandUnits`，在可用 `Power` 库存内供电；预算不足的低优先级站点卸载，恢复/调整后重新入网；预算入档，供电状态为派生。
- **高保真模型（SIG-T20）**：`FCosmSignalModelOptions` 可选开启半双工中继（有中继路线 ×0.5）、重传余量因子 `1−0.5·exp(−max(margin,0)/6)`、协议开销（0–0.9）；默认全关且不改变旧数值；选项随 `SignalNetwork.Model` 入档。
- **遥控权限**：进度模式下无人船接收新指令需要供电、有效下行路由以及同一路径逐跳有效的反向链路；已上传程序在船上继续执行。

## 3. 天线部件

| PartId | 频段 | 典型用途 | 方向性 |
|---|---|---|---|
| `antenna` / `antenna_omni` | UHF | 近地、地面短距 | 各向同性 |
| `antenna_dish` | X | 行星轨道直接链路 | 60° 机身固定波束（约 +X） |
| `antenna_relay` | S | 中继卫星 | 各向同性（游戏抽象） |
| `antenna_optical` | OPT | 深空光通信 | 各向同性（游戏抽象） |

## 4. 运行时

- `UCosmSignalSubsystem` 每帧重建图（高倍时间加速时端点不滞后）；压力网络可设置刷新间隔。
- 地面站可绑定天体 + body-local offset，每次刷新按当前星历重算位置；自动 DSN 和雷达站都会跟随星球轨道。固定站使用宇宙位置。
- 没有手注册地面站时，为每个有地表天体建立 `DSN_<Body>` 兜底站（进度模式关闭自动 DSN）。
- 每艘船只统计 `Stage >= CurrentStage` 的天线；分级后丢弃的天线不再参与；进度模式下飞船或 Swarm 记录无电时 `bPowered=false`。
- `UCosmSignalPowerSubsystem` 每 0.25 s 将绑定殖民地地块的地面站与地块可用 `Power` 库存同步：同一地块按 `PowerPriority` 降序累计 `PowerDemandUnits`，在可用库存内供电，预算不足的低优先级站点卸载；自动 DSN/固定站/无地块站保持外部供电。供电是派生状态，不存档，站点预算随档保存。
- `SetBodyRainRate` 注入/清除手动水体雨率并重建图；`SetAutoWeather(true)` 为无手动雨率且有大气天体按宇宙时计算雨率；雨率、自动天气开关随 `SignalNetwork` 存档。
- `SetModelOptions` 配置高保真选项并在 `Recalculate` 对小规模路由应用；`ReportTrafficFlows` 发布并发流并缓存调度分配。
- `CosmSignalInfo` 打印地面站数、每艘船的路径、跳数、最小余量、数据率、时延、瓶颈跳或遮挡体。
- `CosmSignalRadarDemo` 在母星放置 3 个 `RadarStation` 实体建筑；每个站点先建立/复用殖民地区块并预置 Power，再注册为 `RADAR_1..3` 地面终端，因此可在殖民地视图选中放大并参与电力联动。
- `CosmSignalLines` 只切换地图内信号线；飞行视图不创建世界空间连线 Actor：
  - 亮绿：活动路由；
  - 暗青：可用直连/中继边；
  - 红色虚线：被球体遮挡的可见端，线段按星球逐段裁剪，不会横穿星球；
  - 地图 HUD 按真实地表方向投影功能建筑；图标大小随星球屏幕半径缩放，星球背面建筑隐藏，点击图标打开对应殖民地区块。
  - 信号线开启时右侧显示 `SIGNAL MARGIN` 图例、`SIGNAL ROUTES` 摘要（最多 4 条活动路由：路径、跳数、瓶颈 `A > B` 速率、最小余量，按余量着色）与 `SIGNAL TRAFFIC` 逐流列表（`flow <id> P<n> w<w> GRANTED/DEMAND/QUEUED <kbps>`，最多 4 条）。
- 地图连线每帧重建，使用当前终端位置；与轨道线共用 `DrawMapLine` 屏幕空间绘制，线宽随地图缩放调整。
- `SyncTerminalPositions()` 在每帧绘制前刷新地面站和飞船端点，避免地图先于信号子系统 tick 时连接错位。
- 纯 `DSN_*` 自动地面站之间的遮挡链路不绘制；`RADAR_*`、飞船和卫星的遮挡诊断线保留。

## 5. 信号网络存档

- `UCosmSaveGame::SignalNetwork`（`FCosmSignalNetworkState`）保存：
  - `bValid`：旧档缺省 false；
  - `bAutoGroundStations`：沙盒自动 DSN 开关；
  - `GroundStations`：每个已注册地面站的 `Id`、`BodyName` + 天体局部偏移（或固定宇宙位置 `PositionM`）、`Antennas`、`bRelay`、`PowerDemandUnits`、`PowerPriority`；
  - `BodyRainRates`：天体名 → 手动 mm/h；`bAutoWeather`：自动天气开关；
  - `Model`：`FCosmSignalModelOptions`（`bHalfDuplexRelays`、`bRetransmission`、`ProtocolOverhead`）。
- `UCosmSignalSubsystem::CaptureNetworkState()` 在 `UCosmSaveSubsystem::BuildSave` 中调用。
- `ApplySave` 在殖民地/建筑/生涯恢复之后：
  - `SignalNetwork.bValid == true`：调用 `RestoreNetworkState` 清空并按存档重建地面站和雨率；重复/非法记录跳过并告警；
  - 否则沿用旧行为（生涯 `Home_Base` 或自动 DSN）并 `Recalculate()`。
- 中继卫星由 `Vessels` 存档恢复，天线/供电在刷新时求解；信号系统不单独保存路由缓存或站点供电。

## 6. 全星系卫星压力测试

- `UVesselDefinition` 由 `CosmVesselAssembler::CreateSignalSatellite()` 生成：octo probe、2×太阳能、电池、RCS、S 中继和光学终端，全部 stage 0；
- `CosmSignalSatelliteStress <N>` 将卫星作为真实 `AVessel` 生成，默认 240、上限 1200；
- 每个可殖民天体的卫星使用随机轨道高度、偏心率、倾角、RAAN、近地点幅角和初始平近点角；偏心率与近地点共同保证卫星不撞地表；
- 生成约 20% 的**深空环日卫星**，绕根恒星分布在 0.8e8–7.0e8 m 的随机偏心轨道；
- 生成后调用 `UCosmSignalSubsystem::Recalculate()`，日志报告 `spawned/requested bodies deep connected elapsed`；
- 压力测试期间信号图仍每帧刷新，绘制前同步端点；`CosmSignalSatelliteClear` 清理卫星并恢复默认刷新；
- 地图信号线在 900 条网络边后截断，但路由边始终保留。
- 卫星使用的 S/OPT 天线保持各向同性，压力连通数不因方向性改变。

## 7. 测试

- `CosmFoundry.Signal.PathLoss`
- `CosmFoundry.Signal.Occlusion`
- `CosmFoundry.Signal.EarthOrbitRelay`
- `CosmFoundry.Signal.MoonOrbitRelay`
- `CosmFoundry.Signal.FoundryOrbitRelay`
- `CosmFoundry.Signal.DeepSpaceLink`
- `CosmFoundry.Signal.AntennaCatalog`
- `CosmFoundry.Signal.DistanceSweep`
- `CosmFoundry.Signal.TransferResume`
- `CosmFoundry.Signal.TransferPathChange`
- `CosmFoundry.Signal.RemoteControl`
- `CosmFoundry.Signal.PointingAndSolar`
- `CosmFoundry.Signal.RainAttenuation`
- `CosmFoundry.Signal.SharedBandwidth`
- `CosmFoundry.Signal.TransferScheduled`
- `CosmFoundry.Baseline.SignalCommandAuthority`
- `CosmFoundry.Core.SaveRoundTrip`（含 `SignalNetwork` 站点/雨率字段）
- `CosmFoundry.Baseline.SignalNetworkPersistence`
- `CosmFoundry.Baseline.SignalGroundPower`（电网断电/恢复 + 站点预算卸载）
- `CosmFoundry.Baseline.CareerFirstFlight`（调度器/流量发布接入后的生涯回传）
- `CosmFoundry.Map.SignalDisplay`（余量配色 + 路由摘要/瓶颈 + 逐流格式）
- `CosmFoundry.Signal.AutoWeather`、`CosmFoundry.Signal.HalfDuplexModel`

## 8. 当前边界

- 方向性只对 `antenna_dish` 启用；中继与光通信天线仍是各向同性游戏抽象（SIG-T15 范围为模型+显式天线 opt-in）。
- 自动天气为确定性解析周期模型，不含天气视觉/气候模拟；雨率、干湿循环只影响链路雨衰（SIG-T19）。
- 地面站预算按地块可用 Power 库存与站点需求静态分配；站点耗电不进入殖民地每秒经济结算（SIG-T19/SIG-T22）。
- 高保真模型是路由级速率因子（半双工 ×0.5/重传余量指数/协议开销比例），不是逐时隙 MAC 或逐包重传仿真，且仅小规模图应用（SIG-T20/SIG-T21）。
- 生涯当前单一下行，HUD 逐流列表最多显示 4 条；多载荷接入方需调用 `ReportTrafficFlows`（SIG-T18）。
- 自动 DSN 是 demo 兜底，不是真实地面站网络，且不接入殖民地电网。
- 旧档（`SignalNetwork.bValid=false`）不会重建当时的雷达站注册表；新档完整保存地面站、中继站、预算、雨率、自动天气与模型选项。
