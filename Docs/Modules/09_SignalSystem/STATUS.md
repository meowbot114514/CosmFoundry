# 09 · Signal System — 当前进度

> 更新：2026-12-08
> 成熟度：Alpha
> 完成度：70%

## 1. 已完成

- `CosmSignal` 独立插件：纯链路预算/遮挡/路由 + 运行时子系统。
- 自由空间损耗、热噪声、等离子、大气壳层损耗。
- 球体遮挡区间，支持恒星/行星/卫星；地面站表面不自遮挡。
- 多频段终端、多天线组合、最大距离、最低 SNR 判定。
- Dijkstra 中继路由，优先少跳 + 高余量；中间节点必须 `CanRelay()`。
- 天线部件：
  - `antenna` / `antenna_omni`（UHF）
  - `antenna_dish`（X）
  - `antenna_relay`（S，可中继）
  - `antenna_optical`（OPT，深空）
- `UCosmSignalSubsystem`：每帧收集天体/飞船/地面站，自动 DSN，缓存状态；地面站可绑定 `FCosmBodyHandle + 局部偏移`，每个图刷新按当前星历重算，不再随星球轨道漂移。
- 信号图默认每帧刷新；地图绘制前 `SyncTerminalPositions()` 再同步最新端点，高倍时间加速下链路端点仍跟随星球/飞船。
- `CosmSignalInfo` 控制台输出。
- `CosmSignalRadarDemo`：在母星放置 3 个实体雷达站并注册为地面终端；每个雷达站先建立/复用殖民地区块，因此可在殖民地视图选中放大。
- 信号线**只在地图**显示；飞行视图不生成 `ACosmSignalLinkActor`。`CosmSignalLines` 开关地图线：路由亮绿、普通可用边暗青、遮挡红色虚线；遮挡段按星球逐段裁剪，不穿透星球。
- demo 默认飞船附带可视化、非结构性的 X 波段测试天线（`AVessel::AttachSignalTestAntenna`），不进入质量/分级/VAB 部件数；启动后可直接看到信号路由。
- 地图层 `ACosm3DMapPawn` 同步绘制信号边；`ACosmSystemMapHUD` 按真实地表方向投影功能建筑，图标随星球屏幕半径缩放，星球背面建筑隐藏，点击图标打开对应殖民地区块。
- 7 项 `CosmFoundry.Signal.*` 自动化：路径损耗、遮挡、地球/月球/Foundry 中继、深空光通信、天线目录。
- `CosmFoundry.Part.SatelliteDefinition` 验证卫星样式的多部件/单级/S+OPT 天线；`CosmSignalSatelliteStress` 可生成 240（上限 1200）颗全星系卫星，随机高度/偏心率/倾角/RAAN/近地点/平近点角，并含 20% 深空环日卫星；实测 120 颗（24 深空）全部连通。

## 2. 进行中

- 天线指向、姿态误差、太阳噪声、雨衰。
- 链路调度/带宽争用。
- 地面站与中继状态入档。

## 3. 验证基线

| 项 | 结果 |
|---|---|
| 构建 | 通过（2026-12-08） |
| 本模块自动化 | 7/7 |
| 全局编辑器 | 58/58 |
| 玩法基线 | 17/17 |
| 运行时 | 默认船带测试天线，`CosmSignalInfo` 显示 `Vessel_0 > DSN...`；`CosmSignalRadarDemo` 后 3 个雷达站、3 colonies / 3 districts / 3 buildings；地图显示 4 个信号终端、6 条链路和按朝向遮挡的可见建筑图标 |

## 4. 已知风险

1. 自动 DSN 固定放在每个天体 +X 地表，是 demo 兜底，不是真实站点。
2. 天线增益固定，未计算指向误差；高增益深空链路对姿态过于宽容。
3. 光通信使用游戏尺度 95 dBi，属于可玩性抽象，不是工程链路预算。
4. 所有链路按瞬时几何求解，没有排队/带宽争用。
5. `FCosmSignalStatus` 只存在于内存，读档后重新计算。

## 5. 下一里程碑

1. 天线姿态/指向误差与太阳噪声。
2. 多用户链路调度和带宽分配。
3. 地面站网络与殖民地电力/资源联动。
4. 存档记录已知地面站和中继状态。
5. 在 HUD/地图上显示链路和中继路径。