# 信号系统第 4 轮验证记录（2027-01-01）：SIG-T18/T19/T20

> 模块：`Plugins/CosmSignal`、`Source/CosmFoundry` 信号桥/生涯/地图 HUD  
> 对应：[09 · Signal System](../Modules/09_SignalSystem/STATUS.md)

## 1. 本次交付

### 1.1 SIG-T18 多载荷流量报告与逐流 HUD

- `UCosmSignalSubsystem`：`ReportTrafficFlows(Flows)` 复制并发流并调用 `AllocateSharedBandwidth` 缓存 `TrafficFlows` / `TrafficAllocations`；`ClearTrafficFlows()`、`GetTrafficFlows()`、`GetTrafficAllocations()`。
- 生涯 `Observe`：连通时发布 `CareerDownlink`（Priority 0、Weight 1、弹性需求），断链时发布空列表清除旧报告，分配速率从子系统缓存读取并传给 `AdvanceAllocated`。
- `CosmMapSignalDisplay::FormatFlowAllocation`：`flow <id> P<priority> w<weight> GRANTED/DEMAND/QUEUED <kbps>`。
- `ACosmSystemMapHUD::DrawSignalRouteSummary`：在 `SIGNAL ROUTES` 下方绘制 `SIGNAL TRAFFIC`，最多 4 条活动流，GRANTED 绿色、DEMAND 青色、QUEUED 红色。

### 1.2 SIG-T19 自动天气与站点用电预算

- `CosmSignal::WeatherRainRateMmPerHour(BodyName, UniverseSec)`：`FCrc::StrCrc32` 派生相位、周期 3–10 h、峰值 8–71 mm/h，干湿正弦循环，输出 0–80 mm/h；负时间与非法时间安全。
- `UCosmSignalSubsystem::SetAutoWeather(bool)` / `IsAutoWeather()`：`Recalculate` 对 `AtmosphereTopM>0` 且无手动 `BodyRainRates` 项的天体按 `UCosmTimeSubsystem::GetUniverseTime()` 计算雨率；手动雨率优先。`bAutoWeather` 随 `SignalNetwork` 存档。
- 地面站预算：`FCosmSignalTerminal` 和 `FCosmSignalStationRecord` 增加 `PowerDemandUnits=1.0`、`PowerPriority=0`；`RegisterGroundStation*` 支持可选预算参数；`SetGroundStationPowerBudget(Id, Demand, Priority)`。
- `UCosmSignalPowerSubsystem::UpdateGroundStationPower` 重写为按“天体 + 地块”分组、按优先级降序（同级按 ID）在可用 `Power` 库存内累计需求；预算不足的低优先级站卸载，提高优先级/恢复库存后重新供电。预算数字随档保存，供电状态仍为派生。

### 1.3 SIG-T20 可选高保真链路/协议模型

- `FCosmSignalModelOptions`：`bHalfDuplexRelays`、`bRetransmission`、`ProtocolOverhead`（默认全关/0，随 `SignalNetwork.Model` 存档）。
- `CosmSignal::ModeledRateFactor(Route, Options)`：
  - `1 - clamp(ProtocolOverhead, 0, 0.9)`；
  - `bRetransmission`：`×(1 - 0.5·exp(-max(MinMarginDb,0)/6))`（0 dB 阈值损失 50%，20 dB 约 0.9821）；
  - `bHalfDuplexRelays` 且 `Path.Num()>2`（有中间中继）：`×0.5`。
- `ApplyModelToRoute` 按因子缩放 `Links[i].DataRateBps` 与 `Route.DataRateBps`，因子为 1 时不改动。
- `UCosmSignalSubsystem::SetModelOptions` 校验/钳制并在 `Recalculate` 对非稀疏路由应用；默认关闭时旧数值不变。

## 2. 构建与测试日志

| 项 | 结果 | 日志 |
|---|---|---|
| 增量构建（首次 2 并行） | 其他文件成功，`CosmPlayerController.cpp` 因内存峰值 C1060 失败；无代码错误 | `f35build/ubt_signal_p4_1.log` |
| 增量构建（1 并行重试） | **Succeeded**，139.24 s | `f35build/ubt_signal_p4_2.log` |
| 信号插件自动化 | **17/17 PASS**（新增 `AutoWeather`、`HalfDuplexModel`） | `Saved/Logs/Tests-20270101-125254.log` |
| 全量编辑器 `CosmFoundry` | **326/326 PASS** | `Saved/Logs/Tests-20270101-125701.log` |
| 玩法信号回归 | **3/3 PASS**（`SignalNetworkPersistence`、`SignalCommandAuthority`、`SignalGroundPower`） | `Saved/Logs/GameplayTests-20270101-125809.log` |
| 生涯首飞 `CareerFirstFlight` | **1/1 PASS** | `Saved/Logs/GameplayTests-20270101-125842.log` |

`UnrealEditor-CosmFoundry.dll`、`UnrealEditor-CosmSignal.dll`、`UnrealEditor-CosmVessel.dll` 与 modules/target 已同步主仓与 `fa18dproj`。

## 3. 断言覆盖摘要

- `AutoWeather`：同一天体/时刻确定性；0–80 mm/h；24 h 采样含干/湿期；不同天体独立变化；负时间有限。
- `HalfDuplexModel`：默认因子 1 且不改链路/路由；协议开销 0.1→0.9、5.0 钳制到 0.9→0.1；中继路线半双工 ×0.5、直连 ×1；重传 20 dB→`1−0.5e^(−20/6)`、0 dB→0.5；三者组合相乘到每条跳与路由瓶颈。
- `SignalNetworkPersistence`：站点预算（2.0/3）、`bAutoWeather`、`Model` 选项经捕获/恢复与真实 `SaveSlot/LoadSlot` 保留；`ReportTrafficFlows` 两条共享 1000 bit/s 中继的流各得 500，`ClearTrafficFlows` 清空缓存。
- `SignalGroundPower`：新增 1.5 Power 单位共享地块预算步骤——低优先级雷达卸载、高优先级 `Budget_Low` 供电；提高雷达优先级后两者互换。
- `SaveRoundTrip`：`PowerDemandUnits`/`PowerPriority`、`bAutoWeather`、`Model` 字段经 `SaveGameToSlot/LoadGameFromSlot` 写盘读回。
- `Map.SignalDisplay`：`FormatFlowAllocation` 的 GRANTED/DEMAND/QUEUED 文本与 `FormatRouteSummary` 瓶颈摘要。

## 4. 已知边界

- 生涯当前只有一条活动下行流；多载荷需要调用 `ReportTrafficFlows` 传入全部并发流（HUD 最多显示 4 条）。
- 自动天气为解析周期模型，不显示天气视觉，也不改变殖民地环境；站点预算为地块可用 Power 库存静态分配，站点耗电不扣减殖民地每秒 Power。
- 高保真模型是路由级因子，不是逐时隙 MAC/逐包重传；稀疏万人路径保持旧模型。
- 旧档 `SignalNetwork.bValid=false` 仍不重建旧 `RADAR_*` 注册表。
