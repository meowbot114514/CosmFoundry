# 10k 星群与地图：当前问题交接

> 更新时间：2026-12-09  
> 分支：`feature/performance-observability`  
> 最新提交：`950ed7a feat: preserve full vessel state across data-only transitions`

## 1. 当前架构结论

10k 卫星采用 **data-only + 按需升级 AVessel** 方案：

```text
UCosmVesselSimulationSubsystem
  FCosmVesselRecord[]（10k）
    ├─ Definition / 部件 / 天线
    ├─ 轨道元素 / 母天体 / 位置 / 速度
    ├─ 完整 RuntimeState
    └─ ActiveActor（仅被控制/近场时有效）

飞行视图
  ├─ 5 km 内：最多 8 个 AVessel
  └─ 5–50 km：HISM 代理
  └─ 50 km 外：不渲染

地图
  ├─ 10k 质点 ISM
  ├─ 按母天体分组的 GPU 轨道 ribbon
  └─ 活动信号路由 GPU route mesh
```

**不采用**“10k 个完整 AVessel”。这是为了保留 10k 数据量和可用帧率。

## 2. 已验证的部分

- 10k 记录生成：约 17 ms
- 10k 地图：约 80–97 FPS（开发机 1600×900）
- 10k 飞行视图：约 240–380 FPS
- 信号压力：`9,795 / 10,001` 活跃路由连通
- 轨道分段自适应：16–96 段，高轨最大约 96 段
- 玩法基线：17/17
- 构建：通过
- 编辑器自动化：最近一次完整运行 61/62，唯一失败是并发加入的
  `CosmFoundry.Performance.BufferOverflow`，与星群/地图逻辑无直接关系

## 3. 最高优先级未解决问题

### 3.1 切换到卫星后相机固定/看不到卫星

**现象：**

- 地图点击卫星节点，`SWITCH TO VESSEL` 后：
  - 相机固定在原地；
  - 没有跟随卫星；
  - 画面几乎为空，看不到卫星。

**已确认的日志：**

```text
CosmMap: switched to vessel 'Vessel_1' via menu pos=V(0) hidden=0
CosmSwarmDbg: pawn=Vessel_1 view=Vessel_1
pos=(920050, 2407417, 978100)
cam=(918104, 2398020, 978226)
onRails=1 orbit=1
```

**结论：**

- Possess 和 ViewTarget 已经是 `Vessel_1`；
- 卫星仍在 analytic rails，轨道参数正常；
- 但 `PlayerCameraManager` 的相机位置与卫星差约 **8–9 km**；
- 不是“没有对象”，而是相机没有跟随卫星的 actor transform。

**已尝试但未彻底解决：**

- `InitializeOriginAt(卫星位置)`；
- `SetViewTarget(Vessel)`；
- `PlayerCameraManager->SetViewTarget(Vessel)`；
- `UpdateCamera(0.0f)`；
- `Root->UpdateComponentToWorld()`；
- `MarkRenderTransformDirty()`；
- 缩短 spring arm。

**建议下一步：**

不要再依赖 `AVessel` 自带的 spring arm/camera cache。为卫星控制实现一个专用观察相机：

```text
ACameraActor（或专用 USceneComponent 相机）
  - 每帧跟随当前 possessed satellite
  - 位置 = satellite + 固定偏移
  - 旋转 = LookAt(satellite)
  - SetViewTarget(这个相机)
```

同时确认：

- origin rebase 与 camera manager 更新顺序；
- `APlayerCameraManager` 是否在 rebase 后仍缓存旧 view；
- 专用相机是否在 `SetViewTarget` 后立即更新 component transform。

**复现命令：**

```text
CosmSignalSatelliteStress 10000
M
```

点击青色节点，选择 `SWITCH TO VESSEL`。  
自动复现/诊断：

```text
CosmSwarmSwitchTest
```

日志会输出 `CosmSwarmDbg`（pawn/view/pos/cam/onRails/orbit）。

## 4. 地图轨道与高亮问题

### 4.1 多次蓝色高亮

之前出现：

- 点击轨道后多条蓝色轨道；
- 切换其他轨道后旧蓝色不消失；
- 缩放时蓝色粗块。

已做：

- 10k 地图隐藏 maneuver stage 轨道；
- 独立 line-batch ID；
- 每帧清除旧/新 batch；
- 轨道 ribbon 变细；
- 选中轨道使用青色高亮。

**仍需 QA：**

- 连续点击不同轨道；
- 放大/缩小；
- 点击天空/天体；
- 切换卫星菜单；
- 确认只保留一条选中轨道。

### 4.2 轨道点击命中

`HitTestSwarmOrbitAtScreen()` 当前对 10k 记录各采样 6 段并做屏幕空间距离判断。

问题：

- 点击可能延迟；
- 高轨/大偏心率轨道可能漏点；
- 命中后只移动到记录，节点菜单需要再次点击。

建议：

- 使用 GPU ID buffer/picking；
- 或对轨道 segment 做屏幕空间空间索引；
- 点击轨道后优先显示对应节点。

## 5. 信号线

### 已完成

- 10k 压力使用地面直连 + 已连通节点稀疏中继；
- 所有**活动路由边**合并成一个 GPU route mesh；
- 不再只显示 96 个代表节点；
- 9,795 个终端连通。

### 未完成

- **不是所有 KNN 候选边**；
- 约 205 个深空/遮挡节点仍无信号；
- 多节点链路的全部候选图尚未暴露到地图；
- 首次地图构建 route mesh 有约 100–250 ms 初始化停顿。

建议：

1. 后端暴露 KNN 稀疏边缓存（A/B 索引 + link）；
2. 地图用第二个 GPU mesh 绘制 KNN edges；
3. 对边数做 LOD/采样，但保留全部可查询信息；
4. 把 mesh 构建移到后台线程，避免首帧卡顿。

## 6. 性能与 LOD 注意点

- 10k 卫星不能全部创建完整 AVessel；
- 当前 `CosmSwarmOrbits` 每母天体一个 procedural mesh；
- 轨道 mesh 在**记录数量变化**或**缩放层级变化**时重建；
- 重建可能产生 100–350 ms 初始化帧；
- 地图 orbit mesh + signal route mesh + 10k ISM 是主要负载；
- 地图约 80 FPS，飞行约 240–380 FPS；
- 目标 144 FPS 在当前开发机地图尚未稳定达到。

建议：

- 后台构建 orbit/signal mesh；
- 或使用真正的 GPU buffer + compute 更新；
- 继续限制 AVessel 数量；
- 低端硬件需要画质档和更激进的 LOD。

## 7. 状态切换已实现

`FCosmVesselRuntimeState` 已保存并恢复：

- 当前级
- 每级燃料
- 油门
- SAS 模式/保持角/目标
- 手动角速度
- 着陆休眠
- 结构失效/加强
- 热流/温度
- 自动指令
- actor 姿态

`data-only → AVessel` 时 `ApplyRuntimeState()`；
`AVessel → data-only` 时 `CaptureRuntimeState()`。

无发动机信号卫星控制时保持 analytic rails，避免手动积分产生 bad orbit。

## 8. 关键文件

| 文件 | 作用 |
|---|---|
| `Plugins/CosmVessel/.../CosmVesselRecord.h` | 记录、轨道、RuntimeState |
| `Plugins/CosmVessel/.../CosmVesselSimulationSubsystem.*` | 10k 记录、提升/降级、近场 HISM |
| `Plugins/CosmVessel/.../CosmVesselSwarmRenderer.*` | 5–50 km HISM 代理 |
| `Plugins/CosmVessel/.../CosmVesselActor.*` | AVessel 状态捕获/恢复、相机、rails |
| `Plugins/CosmSignal/.../CosmSignalSubsystem.*` | 稀疏信号、异步路由、端点同步 |
| `Source/CosmFoundry/Private/Cosm3DMapPawn.cpp` | 地图轨道、信号 mesh、选中/焦点 |
| `Source/CosmFoundry/Private/CosmPlayerController.cpp` | 切换菜单、possess、origin、调试命令 |
| `Docs/SCALABLE_VESSEL_SWARM.md` | 架构说明 |

## 9. 建议接手顺序

1. **修复卫星专用观察相机**（最高优先级）；
2. 回归测试轨道点击/高亮/缩放；
3. 暴露并绘制 KNN 全边；
4. 把 orbit/signal mesh 构建移到后台；
5. 低端硬件画质档与 144 FPS 验收；
6. 补齐 `CosmPerformance.BufferOverflow` 外部测试失败。

## 10. 调试命令

```text
CosmSignalSatelliteStress 10000
CosmSignalSatelliteClear
CosmSwarmSwitchTest
CosmSwarmDebug
CosmSwarmFocus SAT_000001
CosmSwarmOrbits 0/1
CosmPerfStats
```

日志重点：

- `Saved/Logs/SwitchRailTest2.log`
- `Saved/Logs/CameraFinal.log`
- `Saved/Logs/CameraSwitch4.log`
- `Saved/Logs/GpuOrbits2.log`
- `Saved/Logs/AllSignalLines.log`
- `Saved/Logs/WarpLevels.log`