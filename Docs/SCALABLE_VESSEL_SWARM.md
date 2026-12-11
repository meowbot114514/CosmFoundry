# 可扩展飞船群架构

## 目标

- 数据层支持 10,000–50,000 艘逻辑飞船；
- 飞行视图只显示浮动原点安全范围内的对象；
- 地图只用质点/图标显示全量，不创建 Actor；
- 低端硬件优先保证 144 FPS 的可调档位；
- 玩家/近场对象保留完整 `AVessel` 行为。

## 分层

```text
UCosmVesselSimulationSubsystem
  FCosmVesselRecord[]                  data-only 记录
  ├─ UVesselDefinition / 部件 / 天线
  ├─ FOrbitalElements + parent body
  ├─ double PositionM / VelocityMps
  └─ TWeakObjectPtr<AVessel> ActiveActor

飞行视图
  ├─ 5 km 内：最多 8 个 AVessel（完整部件/物理）
  └─ 5 km 外：不渲染

地图
  ├─ UInstancedStaticMeshComponent：全部记录质点，1 个 draw
  ├─ 信号线：仅路由/采样链路
  └─ 图标：后续按选中/分类扩展
```

## 当前实现

### 数据记录

- `FCosmVesselRecord` 保存定义、轨道元素、天体、历元、位置/速度、天线和深空标记；
- 位置由 `CosmKepler::SolveState()` 解析推进，默认每 0.25 宇宙秒批量更新。位置用宇宙坐标米，速度用父天体相对米/秒。提升单条记录时按当前历元求值，降级时按相同参考系重建轨道。`cosm.vessel.swarm_update_ms` 和 `swarm_update_count` 只计入实际执行的批次。
- 不创建 Actor、组件或物理；
- 只有 `PromoteNearby()` 在玩家 5 km 内升级为 `AVessel`，最多 8 个；离开后销毁代理并回写状态。

### 压力测试

```text
CosmSignalSatelliteStress 10000
```

- 记录默认无 Actor；
- 随机高度/偏心率/倾角/RAAN/近地点幅角/初始平近点角；
- 20% 深空环日记录；
- 上限 50,000；
- 信号图先求地面直连，再逐层搜索已连通的中继网格，每个候选计算一次距离，取最近的最多 48 个评估链路。首次构图随压力命令同步完成，后续稀疏图在后台刷新。地图绘制稠密路由时按 1 Hz 的网格刷新周期同步端点，小图保持逐帧同步。

### 地图

- `UInstancedStaticMeshComponent` 一个组件绘制全部记录质点；
- active/hero 记录叠加一个更大的 ISM 图标层；
- 质点按 1 Hz 刷新。记录数相同时直接批量更新已有实例的世界变换。
- 地图信号线只处理当前路由边，不遍历 10k²；10k 路由合并为一个 GPU mesh；
- 高密度时普通网络边变细变暗，活动路由保持高亮；
- 地图点击轨道线会命中对应记录；再次点击青色节点会提升为 AVessel 并打开普通飞行器菜单。`SWITCH TO VESSEL` 会立即把浮动原点重定到该卫星并重新 possess，避免相机看到空空间。
- AVessel ↔ data-only 切换会保存/恢复当前级、逐级燃料、油门、SAS 模式与保持角、角速度、着陆休眠、结构/热状态、自动指令和 actor 姿态。
- 地图点击质点后会显示选中轨道并聚焦母天体。其余轨道按母天体合并为网格，随记录轨道变更或缩放档位更新。椭圆轮廓按偏近点角直接取样，每圈按屏幕尺寸和偏心率取 16–96 段。`CosmSwarmOrbits 0` 会关闭轨道层并跳过其网格重建。

### 固定步长

`AVessel::IntegrateManualFlight()` 现在由固定 1/120 s 累加器驱动：

```text
Pending += PhysicsDelta
while Pending >= 1/120 and steps < 60:
    Integrate(1/120)
```

低帧时不再静默丢失物理时间；积压上限 0.5 s。

## 实测

2026-12-10 在同一台机器上用 Win64 Development Editor、`-game -nullrhi` 和 `PERF-002-n10000` 的固定种子比较。压力命令的计时范围包含添加记录、首次轨道传播和同步信号构图。优化前测得 411.5 ms，优化后两次分别为 116.1 ms 和 122.1 ms。三次均生成 10,000 条记录，其中 2,000 条为深空记录，连通终端均为 9,795 / 10,001。运行 `Scripts/Test/RunPerformanceTests.ps1 -Scenario PERF-002` 可复测各档记录规模。

同日的 `CosmFoundry.Baseline.SwarmMapRoundTrip` 使用 Win64 Development 游戏进程、RTX 5070 Ti Laptop GPU 和 1280×720 离屏渲染。打开万颗地图并生成标记后，以墙钟记录连续 180 个引擎帧。三次采样分别为 1.463 s、1.264 s 和 1.524 s，平均 8.13、7.02 和 8.47 ms/帧。用例同时检查采样期间标记的实际位移。此段测量从地图生成之后开始。

此前开发机在 1600×900、`-game` 下的测量：

| 场景 | 结果 |
|---|---|
| 10,000 记录生成 | 17.2 ms |
| 5 天体 / 深空 2,000 | 成功 |
| 10k 地图质点 | 约 190 FPS（帧号采样） |
| 10k 飞行视图 | 平均约 230 FPS，1 s 窗口最大帧 7–11 ms |
| 稀疏图构建 | 后台线程约 0.5 s，主线程只应用结果 |
| `CosmSwarmNear` | 5 km 内记录升级为 AVessel 成功 |

这些是开发机数据，不代表低端硬件；低端硬件需要画质档和更低地图刷新。

## 已知限制

- 信号路由当前是地面直连 + 1 跳/链式稀疏中继；10k 时约 9,795 连通，仍约 205 个深空/遮挡节点无信号；
- 近场 5–50 km 已加入 HISM 代理，地图图标仅 active/hero 记录有放大图标，分类筛选未实现；
- 近场 AVessel 上限 8，尚未实现 LOD 距离档位；
- 低端硬件 144 FPS 仍需画质档、动态分辨率和近场 HISM。

## 后续

1. KNN 稀疏图 + 多源 BFS/Dijkstra，补齐最后约 200 个深空节点；
2. 地图图标/筛选层；
3. 近场 HISM 与 5 km/20 km/50 km LOD；
4. 低端画质档和 144 FPS 验收；
5. 固定步长飞行回归。
