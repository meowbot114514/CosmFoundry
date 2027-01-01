# 信号系统阶段 2–3 验证记录（2027-01-01）

> 模块：`Plugins/CosmSignal`、`Source/CosmFoundry` 信号桥/生涯/地图 HUD、`Plugins/CosmVessel` 天线定义  
> 对应：[09 · Signal System](../Modules/09_SignalSystem/STATUS.md)

## 1. 本次交付

### 1.1 SIG-T13 多用户链路调度与带宽争用

- `CosmSignalTypes.h`：`FCosmSignalFlow`（Id / Route / Priority / Weight / DemandBps）、`FCosmSignalAllocation`（Id / GrantedBps / bDemandLimited）。
- `CosmSignal.h/.cpp`：`AllocateSharedBandwidth` 按有向跳 `Path[i] -> Path[i+1]` 共享 `Links[i].DataRateBps`；高优先级先服务，同优先级加权 max-min 公平，`DemandBps > 0` 需求封顶并释放余量给低优先级；无效路由与零权重得 0。
- `CosmSignalTransfer.h/.cpp`：`AdvanceAllocated(Status, AllocatedRateBps, Start, End)` 用调度速率推进传输；分配 0 暂停且保留队列，已发数据仍按最晚到达时刻完成。`Advance` 保持旧行为。
- 生涯 `CosmCareerMissions.cpp::Observe`：单一下行流经 `AllocateSharedBandwidth` 得到分配速率后调用 `AdvanceAllocated`，为多载荷并发预留同一入口。

### 1.2 SIG-T16 地面站与殖民地电力联动

- `UCosmSignalSubsystem`：新增 `GetGroundStations()`、`GetGroundStationBodyAnchor()`、`SetGroundStationPower()`；供电变化时清路由缓存并重建，断电站点保留地图端点但不能参与路由/中继。
- 游戏模块 `CosmSignalLinkActor.h/.cpp`：新增 `UCosmSignalPowerSubsystem`（TickableWorldSubsystem，0.25 s/首帧立即）：
  - 绑定天体且有局部偏移的地面站，按 `Planet->GetActorQuat().UnrotateVector(offset)` 定位殖民地地块；无主时用原始方向重试以兼容雷达站；
  - 已占领地块内站点按 `GetTileAvailableStock(Body, Tile, "Power") > 1e-6` 供电；无电调用 `SetGroundStationPower(false)`，恢复后 `true`；
  - 未占领地表自动 DSN、固定站、无地块站保持外部供电。
- `CosmSignalRadarDemo` 的 `RADAR_1..3` 位于预置 2000 Power 的殖民地地块，自动接入；生涯 `Home_Base` 同样位于母基地地块。

### 1.3 SIG-T15 天线指向、姿态误差、太阳噪声、雨衰

- `CosmVesselTypes.h` `FCosmAntennaSpec`：新增 `BeamwidthDeg`、`BoresightLocal`、`bBodyFixed`（默认 0/各向同性，保持历史数值）。
- `CosmSignalTypes.h`：终端新增 `Attitude`、`AttitudeErrorDeg`；天体新增 `bStar`、`RainRateMmPerHour`；链路新增 `PointingLossDb`、`RainLossDb`、`SolarNoiseDb`。
- `CosmSignal.cpp`：
  - 指主瓣高斯损耗 `12·(offset/HPBW)² dB`（上限 60 dB），Tx/Rx 分别计算；机身固定用姿态旋转光轴，非固定视为跟踪/云台。
  - 恒星在接收主瓣内：`Tsys = 290 + 50000·10^(-12·(θ/HPBW)²/10)`，`SolarNoiseDb = 10 log10(Tsys/290)`（上限 40 dB）。
  - 雨衰：ITU-R P.838 水平极化系数表（1–100 GHz 对数插值），雨层 `min(AtmosphereTop, 5000 m)`，`L_rain = Σ k·R^α·PathKm`，并入 `PathLossDb`。
- `CosmVesselPartCatalog.cpp`：`antenna_dish` 启用 `BeamwidthDeg=60°`、`BoresightLocal=(1,0,0)`、`bBodyFixed=true`；其余天线保持 `BeamwidthDeg=0`（压力测试/既有平衡不变）。
- `CosmSignalSubsystem`：飞船姿态写入终端；根恒星自动标记 `bStar`；新增 `SetBodyRainRate/GetBodyRainRate` 并随 `SignalNetwork.BodyRainRates` 存档。

### 1.4 地图/HUD 瓶颈与路由摘要

- `CosmSignal::FindBottleneckLink` 求有效跳中最低数据率跳；`CosmSignalSubsystem` 摘要附带 `bottleneck A > B`。
- `CosmMapSignalDisplay.h`：`SummarizeRoute` / `FormatRouteSummary`。
- `ACosmSystemMapHUD::DrawSignalRouteSummary`：地图信号线开启时按余量着色列出最多 4 条活动路由（路径、跳数、瓶颈跳速率、最小余量）。

## 2. 构建与测试日志

| 项 | 结果 | 日志 |
|---|---|---|
| 增量构建（首次含 UHT/广泛头文件，2 并行规避内存不足） | Succeeded，165.64 s | `f35build/ubt_signal_p23_2.log` |
| 测试修正后增量构建 | Succeeded，6.30 s / 12.50 s | `f35build/ubt_signal_p23_3.log`、`ubt_signal_p23_4.log` |
| 信号插件自动化（15 项 `CosmFoundry.Signal.*`，含 4 项新增） | **15/15 PASS** | `Saved/Logs/Tests-20270101-034642.log` |
| 全量编辑器 `CosmFoundry` | **324/324 PASS** | `Saved/Logs/Tests-20270101-034936.log` |
| 玩法信号回归 `SignalNetworkPersistence + SignalCommandAuthority + SignalGroundPower` | **3/3 PASS** | `Saved/Logs/GameplayTests-20270101-034900.log` |
| 玩法生涯首飞 `CareerFirstFlight` | **1/1 PASS** | `Saved/Logs/GameplayTests-20270101-035046.log` |

> 说明：首次构建 `ubt_signal_p23_1.log` 因主机提交内存紧张出现 C1060 并暴露两处编译错误（`TMap::FindRef` 不能绑定 `double&`、`ProcessConsoleExec` 需要 `FOutputDevice&`），两处已修复并用 `-MaxParallelActions=2` 重编通过。`UnrealEditor-CosmFoundry.dll`、`UnrealEditor-CosmSignal.dll`、`UnrealEditor-CosmVessel.dll` 与 modules/target 已同步到主仓与 `fa18dproj`，hash 校验一致。

## 3. 新增/调整测试摘要

- `CosmFoundry.Signal.PointingAndSolar`：对齐/15° 偏轴（27 dB）/30°（60 dB 上限断链）/4° 姿态误差（1.92 dB）/各向同性忽略姿态；恒星主瓣内 22.4 dB 噪声、90° 外 0。
- `CosmFoundry.Signal.RainAttenuation`：干/湿、25/50 mm/h 单调、S < X < OPT（OPT > 20 dB）、雨层外 0、`PathLossDb` 与余量联动。
- `CosmFoundry.Signal.SharedBandwidth` & `TransferScheduled`：等权、权重 1:3、优先级、需求封顶、上游瓶颈释放下游、独立/非连通/零权重；传输按分配速率、0 分配暂停、最晚到达时刻。
- `CosmFoundry.Baseline.SignalGroundPower`：雷达站三站管理、种子供电在线、飞船连通、耗尽 Power 后三站失电且飞船失联、回填 Power 后恢复。
- `CosmFoundry.Map.SignalDisplay`：新增路由摘要/瓶颈断言（`A > B > C | bottleneck B > C 0.8 kbps | min margin 6.5 dB` 与 `NO SIGNAL`）。
- `CosmFoundry.Core.SaveRoundTrip`、`CosmFoundry.Baseline.SignalNetworkPersistence`：增加 `BodyRainRates` 存档往返断言。
- `CosmFoundry.Baseline.CareerFirstFlight`：覆盖调度器接入后的生涯科研回传路径。

## 4. 已知边界

- 多载荷并发 UI 与逐流排队列表尚未接入（调度器、`AdvanceAllocated`、生涯单流入口已就绪）。
- 雨率需 `SetBodyRainRate` 注入并随档保存，无自动气候模拟；地面站供电按地块可用 Power 库存，无独立站点用电预算。
- 有向链路共享容量，未模拟半双工中继、协议开销或重传。
- `antenna_relay` / `antenna_optical` 仍为各向同性；仅 `antenna_dish` 使用方向性。
