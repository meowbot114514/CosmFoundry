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
- 位置由 `CosmKepler::SolveState()` 解析推进，默认 0.25 s 批量更新；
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
- 生成后信号图先做地面直连，再让未连通记录通过已连通节点做稀疏中继；10k 实测 9,795/10,001 连通；所有活动路由合并为一个 GPU route mesh。稀疏图在后台线程每 1 s 构建，主线程只应用结果；端点每帧同步。

### 地图

- `UInstancedStaticMeshComponent` 一个组件绘制全部记录质点；
- active/hero 记录叠加一个更大的 ISM 图标层；
- 刷新 1 Hz，避免每帧 10k transform 上传；
- 地图信号线只处理当前路由边，不遍历 10k²；10k 路由合并为一个 GPU mesh；
- 高密度时普通网络边变细变暗，活动路由保持高亮；
- 地图点击轨道线会命中对应记录；再次点击青色节点会提升为 AVessel 并打开普通飞行器菜单。`SWITCH TO VESSEL` 会立即把浮动原点重定到该卫星并重新 possess，避免相机看到空空间。
- AVessel ↔ data-only 切换会保存/恢复当前级、逐级燃料、油门、SAS 模式与保持角、角速度、着陆休眠、结构/热状态、自动指令和 actor 姿态。
- 地图点击质点选中记录：选中项显示完整轨道并聚焦母天体；其余轨道按母天体分组建模为 GPU procedural ribbon（10k 默认全部显示，约 79 FPS）。轨道分段按屏幕半径、半长轴/天体半径和偏心率自适应（16–96 段），高轨保持平滑；`CosmSwarmOrbits 0` 可关闭轨道层。

### 固定步长

`AVessel::IntegrateManualFlight()` 现在由固定 1/120 s 累加器驱动：

```text
Pending += PhysicsDelta
while Pending >= 1/120 and steps < 60:
    Integrate(1/120)
```

低帧时不再静默丢失物理时间；积压上限 0.5 s。

## 实测

开发机、1600×900、`-game`：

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