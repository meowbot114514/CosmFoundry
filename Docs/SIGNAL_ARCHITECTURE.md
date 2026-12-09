# 深空信号系统架构

> 模块：`Plugins/CosmSignal`  
> 详细设计：[09 · Signal System](Modules/09_SignalSystem/DESIGN.md)

## 1. 分层

```text
CosmVessel
  └── UPartDefinition::Antenna (FCosmAntennaSpec)
          │
          ▼
CosmSignal（纯函数）
  ├── FreeSpacePathLossDb / NoisePowerDbW / plasma
  ├── SegmentSphereInterval / AtmosphericPathLengthM
  ├── EvaluateLink（多频段、多天线）
  └── FindRoute / FindRouteToGround（Dijkstra 中继图）
          │
          ▼
UCosmSignalSubsystem（运行时）
  ├── 天体快照
  ├── AVessel 活跃天线
  ├── 地面站 / 自动 DSN
  └── FCosmSignalStatus（每艘船）
          │
          ▼
CosmSignalInfo / HUD / 未来地图链路层
```

## 2. 关键模型

- **链路**：`EIRP - FSPL - 大气 - 等离子 + G_rx`，对热噪声得到 SNR；余量 ≥ 0 才可用。
- **遮挡**：线段与天体实心球求交；大气只做吸收。地面站表面出射不会自遮挡。
- **中继**：中间节点必须有 `bCanRelay` 天线；Dijkstra 以跳数为主、余量为辅选择路径。
- **深空**：X/S 适合行星轨道，1 AU 级使用光通信（OPT）；距离 ×10 损耗约 20 dB。
- **多频段**：终端可以同时装 UHF/S/X/OPT，求解器选余量最高的兼容组合。

## 3. 天线部件

| PartId | 频段 | 典型用途 |
|---|---|---|
| `antenna` / `antenna_omni` | UHF | 近地、地面短距 |
| `antenna_dish` | X | 行星轨道直接链路 |
| `antenna_relay` | S | 中继卫星 |
| `antenna_optical` | OPT | 深空光通信 |

## 4. 运行时

- `UCosmSignalSubsystem` 每帧重建图（高倍时间加速时端点不滞后）。
- 地面站可绑定天体 + body-local offset，每次刷新按当前星历重算位置；自动 DSN 和雷达站都会跟随星球轨道。
- 没有手注册地面站时，为每个有地表天体建立 `DSN_<Body>` 兜底站。
- 每艘船只统计 `Stage >= CurrentStage` 的天线；分级后丢弃的天线不再参与。
- `CosmSignalInfo` 打印地面站数、每艘船的路径、跳数、最小余量、数据率、时延或遮挡体。
- `CosmSignalRadarDemo` 在母星放置 3 个 `RadarStation` 实体建筑；每个站点先建立/复用殖民地区块，再注册为 `RADAR_1..3` 地面终端，因此可在殖民地视图选中放大。
- `CosmSignalLines` 只切换地图内信号线；飞行视图不创建世界空间连线 Actor：
  - 亮绿：活动路由；
  - 暗青：可用直连/中继边；
  - 红色虚线：被球体遮挡的可见端，线段按星球逐段裁剪，不会横穿星球；
  - 地图 HUD 按真实地表方向投影功能建筑；图标大小随星球屏幕半径缩放，星球背面建筑隐藏，点击图标打开对应殖民地区块。
- 地图连线每帧重建，使用当前终端位置；与轨道线共用 `DrawMapLine` 屏幕空间绘制，线宽随地图缩放调整。
- `SyncTerminalPositions()` 在每帧绘制前刷新地面站和飞船端点，避免地图先于信号子系统 tick 时连接错位。
- 纯 `DSN_*` 自动地面站之间的遮挡链路不绘制；`RADAR_*`、飞船和卫星的遮挡诊断线保留。

## 5. 全星系卫星压力测试

- `UVesselDefinition` 由 `CosmVesselAssembler::CreateSignalSatellite()` 生成：octo probe、2×太阳能、电池、RCS、S 中继和光学终端，全部 stage 0；
- `CosmSignalSatelliteStress <N>` 将卫星作为真实 `AVessel` 生成，默认 240、上限 1200；
- 每个可殖民天体的卫星使用随机轨道高度、偏心率、倾角、RAAN、近地点幅角和初始平近点角；偏心率与近地点共同保证卫星不撞地表；
- 生成约 20% 的**深空环日卫星**，绕根恒星分布在 0.8e8–7.0e8 m 的随机偏心轨道；
- 生成后调用 `UCosmSignalSubsystem::Recalculate()`，日志报告 `spawned/requested bodies deep connected elapsed`；
- 压力测试期间信号图仍每帧刷新，绘制前同步端点；`CosmSignalSatelliteClear` 清理卫星并恢复默认刷新；
- 地图信号线在 900 条网络边后截断，但路由边始终保留。

## 5. 测试

- `CosmFoundry.Signal.PathLoss`
- `CosmFoundry.Signal.Occlusion`
- `CosmFoundry.Signal.EarthOrbitRelay`
- `CosmFoundry.Signal.MoonOrbitRelay`
- `CosmFoundry.Signal.FoundryOrbitRelay`
- `CosmFoundry.Signal.DeepSpaceLink`

## 6. 当前边界

- 不做天线指向/姿态误差；增益固定。
- 不做链路排队、带宽争用。
- 自动 DSN 是 demo 兜底，不是真实地面站网络。
- 状态不存档，读档后重新计算。