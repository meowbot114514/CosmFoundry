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
| SIG-A08 | `CosmFoundry.Baseline.SwarmMapRoundTrip` | 10,000 条记录卫星图与 180 帧位置更新、代理实例与清理 | PASS |
| SIG-A09 | `CosmFoundry.Signal.DistanceSweep` | 1 Mm–500 Mm 距离扫描、100 Mm 连通/150 Mm 断链与 `FindRouteToGround` | PASS |
| SIG-A10 | `CosmFoundry.Signal.TransferResume` | 断链续传、读档、重叠时间窗和延迟送达 | PASS |
| SIG-A11 | `CosmFoundry.Signal.TransferPathChange` | 先发后至的分段、零速率、整步跨越传输和传播时间 | PASS |
| SIG-A12 | `CosmFoundry.Signal.RemoteControl` | UHF 基站、单向遥测、中继掉电与恢复、无转发设备 | PASS |
| SIG-A13 | `CosmFoundry.Baseline.SignalCommandAuthority` | 实体无人船覆盖、无电、背面遮挡、断链继续执行已上传脚本、拒绝新任务、沙盒恢复 | PASS |
| SIG-A14 | `CosmFoundry.Core.SaveRoundTrip` | `UCosmSaveGame` 写盘/读回：`SignalNetwork` 自动 DSN、绑定站（天体名 + 偏移）、固定站、天线硬件、中继标志、雨率 | PASS |
| SIG-A15 | `CosmFoundry.Baseline.SignalNetworkPersistence` | 子系统捕获/清除/恢复 + 真实 `SaveSlot/LoadSlot` 后站点位置/天线/中继标志/自动 DSN/雨率恢复 | PASS |
| SIG-A16 | `CosmFoundry.Signal.PointingAndSolar` | 15° 偏轴/10° 波束 = 27 dB、30° 达 60 dB 上限断链、4° 姿态误差、各向同性无指向损耗；恒星在接收主瓣内增加约 22.4 dB 噪声、90° 外/各向同性为 0 | PASS（2027-01-01） |
| SIG-A17 | `CosmFoundry.Signal.RainAttenuation` | 干/湿对比、25/50 mm/h 单调、PathLossDb/余量联动、S < X < OPT、雨层外为 0 | PASS（2027-01-01） |
| SIG-A18 | `CosmFoundry.Signal.SharedBandwidth` | 等权 500/500、1:3 权重 250/750、高优先级独占与需求封顶释放 400/600、上游瓶颈释放下游 100/900、独立链/非连通/零权重 | PASS（2027-01-01） |
| SIG-A19 | `CosmFoundry.Signal.TransferScheduled` | 两份 100 bit/s 共享流各 50；调度传输比原始速率慢；分配 0 暂停保留队列；3 s 时延在 t=16 送达 | PASS（2027-01-01） |
| SIG-A20 | `CosmFoundry.Baseline.SignalGroundPower` | 雷达站映射到殖民地地块；种子 Power 保持在线；耗尽 Power 后三站失电且飞船失联；补回 Power 后站点/路由恢复 | PASS（2027-01-01） |
| SIG-A21 | `CosmFoundry.Map.SignalDisplay` | 余量颜色梯度；活动链路去重；路由摘要路径/跳数/瓶颈跳/速率/余量格式与 `NO SIGNAL` | PASS（2027-01-01） |
| SIG-A22 | `CosmFoundry.Baseline.CareerFirstFlight` | 生涯首次飞行与科研回传（调度器 `AllocateSharedBandwidth` + `AdvanceAllocated` + `ReportTrafficFlows` 流量发布） | PASS（2027-01-01，`GameplayTests-20270101-125842.log`） |
| SIG-A23 | `CosmFoundry.Signal.AutoWeather` | `WeatherRainRateMmPerHour` 确定性、0–80 mm/h、24 h 采样含干/湿期、不同天体独立、负时间有限 | PASS（2027-01-01，`Tests-20270101-125254.log`） |
| SIG-A24 | `CosmFoundry.Signal.HalfDuplexModel` | 默认因子 1；协议开销 0.1→0.9、5.0 钳制 0.9→0.1；半双工中继 ×0.5/直连 ×1；重传 0 dB→0.5、20 dB→1−0.5e^(−20/6)；三者组合相乘 | PASS（2027-01-01，`Tests-20270101-125254.log`） |
| SIG-A25 | `CosmFoundry.Baseline.SignalGroundPower`（预算扩展） | 共享地块 1.5 Power 时低优先级雷达卸载、高优先级 `Budget_Low` 供电；提高雷达优先级后雷达恢复、`Budget_Low` 卸载 | PASS（2027-01-01，`GameplayTests-20270101-125809.log`） |

### SIG-A03/04/05 细节

- 地面站位于 `(R, 0, 0)`，目标位于 `(-R, 0, 0)`，直接链路被球体遮挡。
- 三颗中继星位于 30°、90°、150°，半径 `R + 高度`。
- 路径为 `TARGET → RELAY_3 → RELAY_2 → RELAY_1 → GROUND`，共 4 跳。
- 断言路径节点数 5、包含三颗中继、最小余量为正、数据率 > 0。

### SIG-A09 细节

- 固定 X 波段 8.4 GHz、20 W、收发 30 dBi、1 MHz、要求 SNR 3 dB；两端同型终端，无天体遮挡。
- 距离序列：1、2、5、10、20、50、100、150、200、500 Mm；逐档断言损耗/接收功率/SNR/余量单调、10× 距离 +20 dB。
- 100 Mm 余量约 +1.05 dB 仍连通；150 Mm 约 −2.47 dB 断链且数据率为 0。

### SIG-A15/A14 细节

- 沙盒世界注册 `Saved_Radar`（绑定 Foundry-1，局部偏移 `(R+50, 250, -125)` m）和 `Saved_Fixed`（固定宇宙位置），设置雨率 12.5 mm/h。
- 捕获后断言 `bValid`、`bAutoGroundStations=false`、绑定站 `BodyName` + 偏移、固定站位置、天线数量与中继标志、雨率。
- 清除后恢复：两站位置/天线/中继/自动模式/雨率恢复，状态文本列出 2 ground stations；再经真实 `SaveSlot/LoadSlot` 验证世界重载后同样恢复。测试删除临时槽位并还原沙盒自动 DSN。
- `CosmFoundry.Core.SaveRoundTrip` 额外用 `SaveGameToSlot/LoadGameFromSlot` 验证这些字段的引擎存档序列化。

### SIG-A16/A17 细节

- 指向：1e6 m、X 波段 50 W/32 dBi、10 MHz，探针使用 `bBodyFixed=true`、波束 10°、光轴 −X，地面跟踪天线。对齐 0 dB；偏轴 15° → `12·(15/10)²=27 dB`；偏轴 30° → 封顶 60 dB 且断链；姿态误差 4° → 1.92 dB；各向同性偏轴 75° 仍 0 dB。
- 太阳噪声：恒星放在接收机→发射机连线上，`SolarNoiseDb = 10 log10(1+50000/290) ≈ 22.4 dB`；移到 90° 外为 0；各向同性接收为 0。
- 雨衰：母星半径 6.371e6 m、大气顶 100 km、卫星高度 1000 km 径向；25 mm/h 时 X 波段 0.5–10 dB，50 mm/h 更大；S < X < OPT 且 OPT > 20 dB；干天体/高空链路为 0；`PathLossDb` 与余量差值等于 `RainLossDb`。

### SIG-A18/A19 细节

- 调度：两份 `P→R→G`（共享 R→G 1000，入站 5000）等权各 500；权重 1:3 得 250/750；高优先级独占 1000/0，高优先级需求 400 时 400/600；A 入口瓶颈 100 时 A=100、B=900；独立链 300、非连通 0、零权重 0、需求 120 封顶。
- 传输：状态路由 100 bit/s、时延 3 s；调度 A/B 各 50。2 s 时调度传输剩 400，未调度 `Advance` 剩 300；分配 0 的 3 s 不推进；再 10 s 以 50 发完但等待时延；t=16 送达。

### SIG-A20 细节

- 调用 `CosmSignalRadarDemo`，将受控飞船放到 `RADAR_*` 之一直上方 500 km 并附加测试天线。
- `UCosmSignalPowerSubsystem::RefreshPower()` 后管理 3 个站点且全部有电，飞船状态连通。
- 清空 Foundry-1 所有已占领地块的 Power 库存；电力桥下一次刷新后三站 `bPowered=false`，飞船 `GetVesselStatus().bConnected=false`。
- 回填 500 Power 后下一次刷新三站恢复、飞船路由恢复。
- 预算步骤：在 `RADAR_*` 同一地块注册 `Budget_Low`（需求 1.0、优先级 −1），把 `RADAR_*` 调成优先级 −2，地块 Power 设为 1.5；刷新后只给优先级更高的 `Budget_Low` 供电，`RADAR_*` 卸载；把 `RADAR_*` 优先级调到 1 后角色互换。测试末尾恢复自动 DSN。

### SIG-A14/A15 流量与模型扩展

- `SignalNetworkPersistence` 额外断言：`SetAutoWeather(true)` 与 `Model{bHalfDuplex, bRetransmission, ProtocolOverhead=0.2}` 经捕获/恢复/真实存读档保留；`PowerDemandUnits=2.0`、`PowerPriority=3` 保留；`ReportTrafficFlows` 两条共享 1000 bit/s 中继的流各得 500，`ClearTrafficFlows` 清空缓存。
- `CosmFoundry.Core.SaveRoundTrip` 额外断言站点预算、`bAutoWeather`、模型选项、雨率字段经过 `SaveGameToSlot/LoadGameFromSlot` 写盘读回。
- `CosmFoundry.Map.SignalDisplay` 额外断言 `FormatFlowAllocation`：`GRANTED 12.5 kbps`、`QUEUED 0.0 kbps`、`DEMAND 0.5 kbps`。

运行：

```powershell
.\Scripts\Test\RunTests.ps1 -ProjectFile "$env:TEMP\opencode\fa18dproj\CosmFoundry.uproject" -TestFilter "CosmFoundry.Signal"
.\Scripts\Test\RunTests.ps1 -ProjectFile "$env:TEMP\opencode\fa18dproj\CosmFoundry.uproject" -TestFilter "CosmFoundry"
.\Scripts\Test\RunTests.ps1 -ProjectFile "$env:TEMP\opencode\fa18dproj\CosmFoundry.uproject" -Game -TestFilter "CosmFoundry.Baseline.SignalNetworkPersistence+CosmFoundry.Baseline.SignalCommandAuthority+CosmFoundry.Baseline.SignalGroundPower"
.\Scripts\Test\RunTests.ps1 -ProjectFile "$env:TEMP\opencode\fa18dproj\CosmFoundry.uproject" -Game -TestFilter "CosmFoundry.Baseline.CareerFirstFlight"
```

## 2. 手工验收

| ID | 场景 | 步骤 | 期望 |
|---|---|---|---|
| SIG-M01 | 运行时地面站 | 启动 demo，控制台 `CosmSignalInfo` | 显示 5 个自动 DSN 与当前船状态，摘要含瓶颈跳 |
| SIG-M02 | 无天线船 | VAB `NEW` 空船发射后 `CosmSignalInfo` | `NO ANTENNA`；默认 demo 船则带测试天线 |
| SIG-M03 | 卫星中继 | 在 VAB 给船装 `S-Band Relay Mast`，发射到球体背面 | 状态显示中继路径/余量/时延 |
| SIG-M04 | 深空光通信 | 装 `Optical Deep-Space Terminal`，远离母星 | 1 AU 内有余量，远距离断链 |
| SIG-M05 | 遮挡 | 把船放到行星背面 | `blocked by <Body>` |
| SIG-M06 | 三雷达站与连线 | 控制台 `CosmSignalRadarDemo` 后 `CosmSignalInfo`；按 `M` 打开地图；`CosmSignalLines` 开关；按 `Q` 打开殖民地视图 | 母星出现 3 个 RadarStation 实体与 3 个殖民地/区块；状态显示 3 个 ground station；地图显示路由/可用边/遮挡虚线；殖民地视图可选中/放大 3 个区块 |
| SIG-M07 | 地图建筑联动 | 按 `M` 打开地图，点击雷达图标 | 图标贴合真实地表方向、随缩放变化、背面隐藏；点击打开对应殖民地区块 |
| SIG-M08 | 雷达站存读档 | `CosmSignalRadarDemo`、`CosmSignalInfo`；`CosmQuickSave`/`CosmSaveSlot sigtest`；`CosmQuickLoad`/`CosmLoadSlot sigtest`；`CosmSignalInfo` | 读档后仍列出 `RADAR_1..3`（位置跟随母星）且自动 DSN 关闭；雷达建筑和区块保留 |
| SIG-M09 | 雷达站电力 | `CosmSignalRadarDemo` 后把母星三个雷达地块 `Power` 库存清零（或让其耗尽），等待约 0.5 s，`CosmSignalInfo`；再补回 Power | 失电时三站不再连通、飞船无信号/无遥控；补回后恢复；自动 DSN 不受影响 |
| SIG-M10 | 地图路由/流量摘要 | `M` 打开地图并开启 `CosmSignalLines`；生涯观测回传时观察 HUD | 右侧余量图例下显示 `SIGNAL ROUTES`（路径/跳数/瓶颈/余量）与 `SIGNAL TRAFFIC`（`flow CareerDownlink P0 w1.0 GRANTED xx kbps`）；分配 0 时显示红色 `QUEUED` |
| SIG-M11 | 方向性碟形天线 | VAB 给船装 `X-Band Dish`，在不同姿态下 `CosmSignalInfo` | 光轴大致朝目标时链路正常；明显偏轴（>60°）余量显著下降，必要时改用全向/中继天线 |

## 3. 缺口

1. 天体在高倍率下跨过整个遮挡区间时，仍按模拟步的几何快照评估可见性。
2. 自动天气为确定性周期解析模型，不显示天气视觉；地面站预算按地块可用 Power 库存静态分配，站点耗电不进入殖民地每秒经济（SIG-T22）。
3. 生涯当前只有一个活动下行流；多载荷任务可调用 `ReportTrafficFlows` 并共享 HUD（当前 HUD 最多显示 4 条流量）。
4. 高保真模型为路由级因子（半双工 ×0.5、重传按余量指数衰减、协议开销固定比例），不是逐时隙 MAC 或逐包重传仿真；稀疏万人路径不应用（SIG-T21）。
5. 旧档（2027-01-01 之前保存）缺少 `SignalNetwork`，不会恢复当时注册的雷达站；新档完整保存（SIG-T23）。
