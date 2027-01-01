# 09 · Signal System — 开发任务

## 1. 里程碑

| ID | 任务 | 状态 | 说明 |
|---|---|---|---|
| SIG-T01 | 纯数据与链路预算 | DONE | `CosmSignalTypes`、`FreeSpacePathLossDb`、噪声、等离子 |
| SIG-T02 | 天体遮挡与大气路径 | DONE | `SegmentSphereInterval`、`AtmosphericPathLengthM` |
| SIG-T03 | 多频段链路求解 | DONE | 天线对遍历、频段/距离/预算判定 |
| SIG-T04 | 中继图与路由 | DONE | Dijkstra、余量/跳数、遮挡诊断 |
| SIG-T05 | 天线部件 | DONE | UHF omni、X dish、S relay、OPT deep-space |
| SIG-T06 | 运行时子系统 | DONE | 飞船/天体/地面站快照、自动 DSN、状态缓存 |
| SIG-T07 | 地球/月球/Foundry 中继测试 | DONE | 3 颗中继星绕球体背面 |
| SIG-T08 | 深空光通信测试 | DONE | 1 AU 闭合、40 AU 失败 |
| SIG-T09 | 天线目录测试 | DONE | 4 种天线频段/中继/距离 |
| SIG-T10 | 三雷达站 demo | DONE | 母星 3 个实体 RadarStation + `RADAR_1..3` 地面终端 |
| SIG-T11 | 信号连线显示 | DONE | 仅地图显示；路由/可用边/遮挡虚线，遮挡段按星球裁剪 |
| SIG-T12 | 地图建筑联动 | DONE | 功能建筑图标环、点击打开对应殖民地视图 |
| SIG-T13 | 链路调度/带宽争用 | DONE | `AllocateSharedBandwidth`（优先级 + 加权 max-min + 需求封顶）、`AdvanceAllocated`；生涯下行接入 |
| SIG-T14 | 存档 | DONE | `FCosmSignalNetworkState` 入档：地面站/中继站、天体锚点/固定位置、自动 DSN、雨率、自动天气、站点预算、模型选项 |
| SIG-T15 | 天线指向/姿态/太阳噪声/雨衰 | DONE | 波束/光轴/机身固定、姿态误差、恒星噪声、ITU-R P.838 雨衰；`antenna_dish` 启用 60° 波束，其余各向同性 |
| SIG-T16 | 地面站与殖民地电力联动 | DONE | `UCosmSignalPowerSubsystem` 将地块可用 `Power` 映射到地面站；断电退出路由/中继，恢复后重新入网 |
| SIG-T17 | 地图/HUD 瓶颈与路由摘要 | DONE | `FindBottleneckLink`、HUD 路由/中继路径/瓶颈/余量列表、`CosmSignalInfo` 摘要附带瓶颈 |
| SIG-T18 | 多载荷流量报告与逐流 HUD | DONE | `ReportTrafficFlows/ClearTrafficFlows` 缓存流与分配；生涯发布 `CareerDownlink`；`FormatFlowAllocation` 与 HUD `SIGNAL TRAFFIC` 显示 GRANTED/DEMAND/QUEUED；生涯当前单流，接口支持多流 |
| SIG-T19 | 自动天气与站点用电预算 | DONE | `WeatherRainRateMmPerHour` 确定性天气 + `SetAutoWeather`（手动雨率优先，随档保存）；地面站 `PowerDemandUnits/PowerPriority` 按地块预算排序卸载，`SetGroundStationPowerBudget` |
| SIG-T20 | 高保真中继/协议模型 | DONE | `FCosmSignalModelOptions`（半双工中继 ×0.5、重传余量因子、协议开销）、`ModeledRateFactor/ApplyModelToRoute`、`SetModelOptions`（默认全关，随档保存） |
| SIG-T21 | 逐时隙半双工/逐包重传仿真 | TODO | 替换 SIG-T20 的路由级因子；可选高保真模式 |
| SIG-T22 | 站点功耗纳入殖民地经济与天气可视化 | TODO | 当前站点预算按地块可用 Power 库存静态分配，天气不显示 |
| SIG-T23 | 旧档地面站迁移 | TODO | 2027-01-01 前旧档 `SignalNetwork.bValid=false` 不重建 `RADAR_*` 注册表 |

## 2. 验收

```text
- CosmFoundry.Signal.* 17 项自动化通过
- CosmFoundry.Core.SaveRoundTrip 覆盖 SignalNetwork 站点/预算/雨率/自动天气/模型选项字段写出/读回
- CosmFoundry.Baseline.SignalNetworkPersistence：站点/中继/预算/自动 DSN/雨率/自动天气/模型选项经子系统往返和真实世界存读档恢复；ReportTrafficFlows 两流共享各得 500
- CosmFoundry.Baseline.SignalGroundPower：雷达站接入殖民地电网；耗尽 Power 全站失电与飞船失联；恢复供电；1.5 单位预算下按优先级卸载与恢复
- CosmFoundry.Baseline.SignalCommandAuthority 保持通过；CosmFoundry.Baseline.CareerFirstFlight 覆盖调度器与流量发布
- 地图 HUD 路由摘要与流量行格式：`flow <id> P<n> w<w> GRANTED/DEMAND/QUEUED <kbps>`
- 全球编辑器 326/326、玩法信号 3/3、CareerFirstFlight 1/1
```
