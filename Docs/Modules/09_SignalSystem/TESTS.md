# 09 · Signal System — 测试用例

## 1. 自动化

| ID | 测试 | 覆盖 | 状态 |
|---|---|---|---|
| SIG-A01 | `CosmFoundry.Signal.PathLoss` | FSPL 闭合公式、10× 距离 +20 dB、噪声、等离子 | PASS |
| SIG-A02 | `CosmFoundry.Signal.Occlusion` | 球体背面遮挡、头顶可见、大气路径 | PASS |
| SIG-A03 | `CosmFoundry.Signal.EarthOrbitRelay` | 地球 3 中继星绕过球体 | PASS |
| SIG-A04 | `CosmFoundry.Signal.MoonOrbitRelay` | 月球 3 中继星绕过球体 | PASS |
| SIG-A05 | `CosmFoundry.Signal.FoundryOrbitRelay` | Foundry-1 3 中继星绕过球体 | PASS |
| SIG-A06 | `CosmFoundry.Signal.DeepSpaceLink` | 1 AU/10 AU 光通信、40 AU 失败 | PASS |
| SIG-A07 | `CosmFoundry.Signal.AntennaCatalog` | 4 种天线部件的频段/中继/距离 | PASS |
| SIG-A08 | `CosmFoundry.Baseline.SwarmMapRoundTrip` | 生成 10,000 条记录，统计连通终端，开图检查 10,000 个质点和 180 帧内的位置更新，核对升降级状态、近场实体上限、代理实例与清理后的路由 | PASS（2026-12-10，Win64 游戏世界及离屏渲染） |
| SIG-A09 | `CosmFoundry.Signal.DistanceSweep` | 同一 X 波段终端在 1 Mm…500 Mm 距离扫描：路径损耗/接收功率/SNR/余量单调下降，数据率不增，100 Mm 连通、150 Mm 断链，并验证 `FindRouteToGround` | PASS（2026-12-11） |
| SIG-A10 | `CosmFoundry.Signal.TransferResume` | 断链续传、读档、重叠时间窗和延迟送达 | 新增 |
| SIG-A11 | `CosmFoundry.Signal.TransferPathChange` | 先发后至的分段、零速率、整步跨越传输和传播时间 | 新增 |
| SIG-A12 | `CosmFoundry.Signal.RemoteControl` | UHF 基站、单向遥测、中继掉电与恢复、无转发设备 | 新增 |
| SIG-A13 | `CosmFoundry.Baseline.SignalCommandAuthority` | 实体无人船地面覆盖、无电、背面遮挡、断链中继续运行已上传脚本、拒绝新任务、沙盒恢复 | 新增 |

### SIG-A03/04/05 细节

- 地面站位于 `(R, 0, 0)`，目标位于 `(-R, 0, 0)`，直接链路被球体遮挡。
- 三颗中继星位于 30°、90°、150°，半径 `R + 高度`。
- 路径为 `TARGET → RELAY_3 → RELAY_2 → RELAY_1 → GROUND`，共 4 跳。
- 断言路径节点数 5、包含三颗中继、最小余量为正、数据率 > 0。

### SIG-A06 细节

- 星体在原点，光通信终端在 +X。
- 1 AU 链路有效且余量为正，10 AU 仍有效，40 AU 超出预算/距离。
- 1 AU → 10 AU 的余量下降约 20 dB（包含少量等离子差）。

### SIG-A09 细节

- 固定 X 波段 8.4 GHz、20 W、收发 30 dBi、1 MHz、要求 SNR 3 dB；两端同型终端，无天体遮挡。
- 距离序列：1、2、5、10、20、50、100、150、200、500 Mm。
- 每一档断言：`DistanceM`、`LatencySec = d/c`、无遮挡；路径损耗/接收功率/SNR/余量严格下降；数据率不增。
- 每 10× 距离的路径损耗增加 20 dB（含等离子项，容差 0.02 dB）。
- 100 Mm 时余量约 +1.05 dB，链路仍有效；150 Mm 时约 −2.47 dB，链路断开且数据率为 0。
- 同一组近/远终端通过 `FindRouteToGround` 复查：近端连通且最小余量为正，远端不连通。

运行：

```powershell
.\Scripts\Test\RunTests.ps1 -TestFilter CosmFoundry.Signal.DistanceSweep
```

测试报告会输出每一档的 `Mm / FSPL / SNR / margin / LINK|NO LINK` 表，便于直接观察距离衰减曲线。

断链档也保留最佳候选的 `DistanceM / PathLossDb / ReceivedPowerDbW / SnrDb / MarginDb`，只有 `bValid=false`、`DataRateBps=0`。这使 HUD/日志能显示“差多少 dB”，而不是在断链时丢掉全部链路诊断。

## 2. 手工验收

| ID | 场景 | 步骤 | 期望 |
|---|---|---|---|
| SIG-M01 | 运行时地面站 | 启动 demo，控制台 `CosmSignalInfo` | 显示 5 个自动 DSN 与当前船状态 |
| SIG-M02 | 无天线船 | VAB `NEW` 空船发射后 `CosmSignalInfo` | `NO ANTENNA`；默认 demo 船则带测试天线 |
| SIG-M03 | 卫星中继 | 在 VAB 给船装 `S-Band Relay Mast`，发射到球体背面 | 状态显示中继路径/余量/时延 |
| SIG-M04 | 深空光通信 | 装 `Optical Deep-Space Terminal`，远离母星 | 1 AU 内有余量，远距离断链 |
| SIG-M05 | 遮挡 | 把船放到行星背面 | `blocked by <Body>` |
| SIG-M06 | 三雷达站与连线 | 控制台 `CosmSignalRadarDemo` 后 `CosmSignalInfo`；按 `M` 打开地图；`CosmSignalLines` 开关；按 `Q` 打开殖民地视图 | 母星出现 3 个 RadarStation 实体，同时创建 3 个殖民地/区块；信号状态显示 3 个 ground station；飞行视图没有信号线；地图显示路由/可用边/遮挡虚线，遮挡段不穿透星球；殖民地视图可选中/放大这 3 个区块 |
| SIG-M07 | 地图建筑联动 | 按 `M` 打开地图，观察行星周围建筑图标；点击雷达图标 | 地图显示信号链路和功能建筑图标；图标贴合真实地表方向、随缩放变化、背面隐藏；点击图标关闭地图并打开对应殖民地区块；不再出现白/蓝飘动点 |

## 3. 缺口

1. 天体在高倍率下跨过整个遮挡区间时，仍按模拟步的几何快照评估可见性。
2. 没有天线姿态/指向误差、太阳噪声、雨衰。
3. 没有链路调度和带宽争用。
4. 地面站/中继状态未入存档。
