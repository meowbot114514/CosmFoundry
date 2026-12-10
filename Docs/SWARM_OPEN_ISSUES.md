# 10k 星群与地图：当前问题交接

> 历史记录日期：2026-12-09
> 分支：`feature/performance-observability`  
> 最新提交：`950ed7a feat: preserve full vessel state across data-only transitions`

2026-12-10 复核了第 3 节的切船与相机问题。普通船与同轨道后台记录现在共用飞船相机参数和地图切换入口。`CosmFoundry.Baseline.SwarmCameraParity` 在切换当帧及随后两帧核对了相机组件和玩家视角相对船体的位姿、弹簧臂、控制权、级号、燃料和 SAS。`CosmFoundry.Baseline.SwarmMapRoundTrip` 验证了万颗场景中的轨道状态往返。两项均已在 Win64 渲染游戏进程通过。下文保留原始故障记录和手工复现步骤。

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

### 1.1 不可违反的设计约束

压力测试的最终目标不是“地图上能看到 10k 个点”，而是证明**实际 AVessel 部署路径**在万级规模下仍然成立。因此：

- data-only 只是存储/性能优化，不是另一套飞行器；
- 任意一颗压力卫星被提升时，必须得到一个与正常部署 AVessel **完全相同**的对象；
- 相机、Possess、`CameraBoom`、`Camera`、Origin、输入、物理/rails、状态恢复必须复用 AVessel 现有实现；
- **不允许**为压力卫星单独做 camera actor、专用相机、特殊视角或绕过 AVessel 相机；
- 如果提升后的 AVessel 相机/控制与正常 AVessel 不一致，必须修复提升路径，而不是替换相机。

验收标准：

```text
正常部署一颗 AVessel A
提升一颗同轨道状态的 data-only 卫星 B
分别 SWITCH TO VESSEL
A 与 B 的 CameraBoom 参数、Camera world transform、
相对姿态、输入行为、SAS/燃料/级状态必须一致
```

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

> 注意：上述性能数字只证明 data-only 显示和批量渲染可行，**不证明**
> promoted AVessel 与正常部署 AVessel 在相机/输入/控制路径上等价。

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
- 缩短 spring arm（`SetViewerCameraDistance`）。

**设计结论：**

这些做法里有一部分已经偏离正常 AVessel 路径，不能作为最终方案：

- `SetViewerCameraDistance()` 是压力卫星专属相机参数，违反“复用 AVessel 相机”约束；
- `InitializeOriginAt()` + 强制 camera manager 刷新是卫星切换专属逻辑，正常 AVessel 切换并不需要；
- 专用观察相机 actor 同样不可接受，因为它没有验证真实 AVessel 相机。

**下一步应做的是对齐创建/切换路径，而不是替换相机：**

1. 用正常部署路径生成一颗 AVessel（`SpawnActor`/`FinishSpawning`、定义、初始宇宙状态、Origin），记录其：
   - Actor transform
   - `CameraBoom->TargetArmLength` / `SocketOffset`
   - `Camera` world transform
   - `PlayerCameraManager` view target / camera cache
2. 用 `PromoteRecord()` 在同轨道状态生成卫星 AVessel；
3. 两者都走**同一个** `SwitchToVesselFromMap()`，删除压力卫星专属的 origin/camera 覆盖；
4. 逐帧比较两者相机相对卫星的 transform；
5. 找出差异来自：
   - `Promise`/`FinishSpawning` 顺序；
   - `PossessedBy` 是否 `LeaveRailsNow()`；
   - `InitializeOriginAt`/Rebase 时序；
   - `CameraBoom` 是否被 `UpdateCameraForAltitude()` 改写；
   - `PlayerCameraManager` 的 view target/camera cache 更新顺序。

**必须保持的共同路径：**

```text
Spawn AVessel
  -> Set definition
  -> FinishSpawning
  -> InitializeInUniverse
  -> ForceRailsStateAround / normal flight init
  -> ApplyRuntimeState (if record had one)
  -> SwitchToVesselFromMap
  -> Possess
  -> normal AVessel CameraBoom/Camera
```

压力卫星不应有额外的 camera/origin 分支。

**复现命令：**

```text
CosmSignalSatelliteStress 10000
M
```

点击青色节点，选择 `SWITCH TO VESSEL`。  
自动复现/诊断：

```text
CosmSwarmSwitchTest
CosmSwarmDebug
```

日志会输出 `CosmSwarmDbg`（pawn/view/pos/cam/onRails/orbit）。

### 3.2 必须补的 AVessel 等价性回归

在修复前先建立对照测试，避免再用“地图看起来能动”当作通过：

1. **正常部署 AVessel A**
   - 使用与真实游戏相同的 `SpawnActor`/`FinishSpawning`/初始化路径；
   - 位置/速度与某条 data-only 记录 E 完全一致；
   - 正常 `SWITCH` 到 A。
2. **提升 AVessel B**
   - 用 `PromoteRecord(E)` 生成 B；
   - 使用同一个 `SwitchToVesselFromMap(B)`。
3. **逐帧记录**
   - Pawn / ViewTarget 是否都指向 B；
   - `Camera` 相对卫星的 transform；
   - `CameraBoom->TargetArmLength`、`SocketOffset`；
   - `onRails`、当前级、燃料、油门、SAS；
   - `PlayerCameraManager` camera location。
4. **判定**
   - A/B 相机相对 transform 在容差内一致；
   - A/B 输入、SAS、级/燃料行为一致；
   - 任何卫星专属分支造成的差异都视为 bug。

建议新增：

```text
CosmSwarmCompareTest <RecordId>
```

自动创建一个正常 AVessel 和一个 promoted AVessel，在同一轨道状态切换并输出对照表。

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

2026-12-09 的实现对每条轨道采样 6 段。2026-12-10 将 `HitTestSwarmOrbitAtScreen()` 的取样改为与显示轨道相同的 16–96 段，并在一次点击中共用视口投影矩阵。当前仍需遍历记录来选择屏幕上最近的轨道段。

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

1. **对齐 promoted AVessel 与正常 AVessel 的创建/切换路径**，删除压力卫星专属 camera/origin 覆盖，修复真实 AVessel 相机（最高优先级）；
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
