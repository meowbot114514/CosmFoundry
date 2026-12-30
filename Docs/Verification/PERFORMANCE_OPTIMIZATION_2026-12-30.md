# 性能优化：PQS / Orbit / 监测（2026-12-30）

> 接续 [跑道与横向起飞](RUNWAY_TAKEOFF_2026-12-29.md) 的手动试玩与 `F4` / `FlightMonitor` 采样。本轮目标：消除 CPU 游戏线程上的 PQS、Orbit 固定开销和无效每帧工作；按 **144 Hz（6.94 ms/帧）** 设计，并尽量把 **0.1% low** 提升到平均帧率以下 20 fps 以内。

## 1. 已落地的优化

### 1.1 PQS（`CosmTerrainLODComponent.h/.cpp`）

- **限频四叉树重建**：新增 `QuadtreeMoveFraction`（默认 0.15，按最细活跃叶块弧长缩放）、`QuadtreeMaxIntervalSec`（0.2 s）和静置跳过。焦点静止时不再每帧 `CollectLeaves` + `EnforceNeighborLodConstraint` + 排序；移动时按阈值或最长间隔重算。`CurrentFocusRelM` 仍每帧解析，`PqsFocusProvider` 行为和测试保持。
- **只刷新显示集合**：块上传完成时 `ChunksBuiltVersion` 自增；下一帧只调用 `ApplyLeafSet(false)` 从缓存排序叶重建 `DisplayLeaves`/fallback，不重新走树。`SweepHiddenChunks` 只在该刷新时执行。
- **排序键预计算**：叶节点排序前一次性计算 `SortDot`，避免比较器内重复 `QuadCenterDir` 点积；`BuildQueueHead` 代替 `BuildQueue.RemoveAt(0)` 的 O(n) 搬移。
- **邻居约束与边检查**：
  - `FindCoveringLeaf` 增加 `HintLevel`，从查询叶自身层级向上下逐级查找（邻接叶几乎总是同层或相邻层），不再从 Level 0 线性扫到 `MaxLODLevel`。
  - `EnforceNeighborLodConstraint` 对四边同层邻块都存在（且不在立方体面边上）的叶直接跳过 24 探针跨面查询。
  - `ShowLeaf` 不再逐块做邻居边查询；`TickNeighborSweep` 仅在 `DisplayTopologyVersion` 变化后按轮转游标、每帧最多 `NeighborChecksPerFrame=24` 块检查，流式重建池满时暂停而不消耗游标。`ShowEntry` 只在可见/碰撞开关变化时调用 `SetVisibility`/`SetCollisionEnabled`。
- **异步碰撞块**：`CosmBuildChunkCollisionMesh` 改为与视觉块同一 ThreadPool 的 worker 构建（`PendingCollisionBuilds`），`DrainCollisionBuilds` 每帧最多烹饪 `CollisionChunksPerFrame=1` 块，并且**视觉块上传帧不叠加碰撞烹饪**；`BuildCollisionChunk` 同步入口保留给测试/直接调用。碰撞块拓扑随视觉块重建而更新（`CollisionNeighbors` 与 `Neighbors` 不一致即重建）。
- **上传/淘汰时间片**：视觉块上传时间预算从 2.5 ms 收紧到 1.2 ms；`EvictStaleChunks` 每 pass 最多释放 8 块或 0.8 ms，避免一次淘汰数百块造成尖峰。
- **隐藏块脱离旋转根节点**：`SweepHiddenChunks`/`SetSuppressed` 隐藏块时 `DetachFromComponent(KeepWorldTransform)`，`ShowEntry` 显示时重新挂到行星根并恢复 `CenterRelM` 相对位置；`SyncCollisionTransforms` 只同步可见且已启用碰撞的块，`ShowEntry` 重新启用前补一次位姿同步。行星每帧旋转不再遍历数千个隐藏视觉块和碰撞块。
- **低空地平线裁剪**：`HorizonCullMinAltitudeM` 默认由 30000 m 降到 0 m，地面/低空也剔除星球背面叶块。现有焦点-纪元解析（`PqsFocusProvider` 测试覆盖）已保证方向一致；同一 `IsBeyondHorizon` 余量也用于 hole 统计，覆盖语义一致。低空 1200 m 高度测试中可见块约从 1260 降到 1032，并随焦点/大气高度继续裁剪背面环带。

### 1.2 Orbit / 场景同步（`CosmOrbitSubsystem`、`CosmPlanetActor`、`CosmPlanetSceneSubsystem`）

- 去掉 `UCosmPlanetSceneSubsystem` 对 `EphemerisUpdated` 的重复 `PushBodySpinToVessels` 绑定（`SyncPlanetPositionsInternal(true)` 本就会调用一次），每帧不再重复遍历船只并设置回调。
- `SetUniversePosMeters`/`SetUniverseRotation` 增加 `bSyncCollision` 参数；`SyncPlanetPositionsInternal` 在位置和旋转都应用完后**只做一次** `SyncCollisionTransforms`（原先位置和旋转各触发一次）；世界坐标未变化时跳过 `SetActorLocation`。
- `UpdateVisualState` 仅当 `FarShell`/`OceanSphere` 可见性真正变化时才调用 `SetVisibility`，避免 7 个天体每帧无谓标脏渲染状态。

### 1.3 监测

- `UCosmMonitorSubsystem` 增加 2048 帧长环（约 14 s @144 Hz），`live-<pid>.json` 新增 `p999` 与 `low01 = 1000 / p999`，用于直接观察 0.1% low 目标（300 帧环的 0.1% 分位只是单帧最大值，不够用）。原有 `p95`/`p99`/1% low 口径不变。

## 2. 实测（离屏渲染 `F35ALaunch`）

统一命令（通过 `UnrealEditor-Cmd.exe ... -game -RenderOffscreen -Windowed -ResX=1280 -ResY=720 -CosmStream`，`t.MaxFPS 0, r.VSync 0`，`sg.ShadowQuality 1 / PostProcess 1 / Effects 1 / Foliage 0`，自动化 `CosmFoundry.Flight.F35ALaunch`，约 10 s 滑跑起飞；每 120 ms 采样 `live-<pid>.json`）。基线使用优化前 `Binaries`（`UnrealEditor-CosmFoundry.dll` 13:52 版及各插件旧 DLL），优化后使用本文件所述构建。系统后台 Resilio Sync 与并行会话仍在运行，测试为离屏 720p、低画质设置。

| 指标（滑跑/起飞阶段 250 ms 窗口均值） | 基线 | 优化后（地平线裁剪前） | 优化后（最终，含地平线裁剪） |
|---|---:|---:|---:|
| 平均帧耗时 `ms`（全部飞行窗口） | 15.82 ms | 6.87 ms | 6.36 ms |
| 末段 22 个窗口平均 `ms` | — | 7.58 ms（132 fps） | **6.94 ms（144 fps）** |
| `p95`（300 帧环） | 19.18 ms | 7.85 ms | 7.59 ms |
| `p99`（300 帧环，末段） | 216.65 ms* | 15.37 ms | 14.95 ms |
| Game Thread `gt` | 16.99 ms | 4.76 ms | 5.72 ms（末段 6.31 ms） |
| Render Thread `rt` | 5.38 ms | 6.68 ms | 6.04 ms（末段 6.58 ms） |
| GPU `gpu` | 2.86 ms | 2.61 ms | 2.65 ms |
| PQS `areas.PQS` | **8.33 ms** | **0.79 ms** | **0.94 ms**（末段 0.96 ms） |
| Orbit `areas.Orbit` | **2.59 ms** | **0.88 ms** | **1.20 ms**（末段 1.52 ms） |
| Vessel `areas.Vessel` | 0.28 ms | 0.15 ms | 0.16 ms |
| 250 ms 窗口内最慢帧 `worst_ms`（均值 / 最大） | 24.32 / 54.45 ms | 13.88 / 49.59 ms | 14.21 / 43.11 ms |
| 已缓存块 `chunks`（末值） | 1259（队列仍 434） | 1685（队列 0） | 1449（队列 0） |
| 可见块/三角形（`CosmTerrainStats` 末次） | — | 1260 vis / 6.1M tris | 1032 vis / 5.6M tris（日志同刻） |
| 进程内存 `ram` | 3.60 GB | 3.62 GB | 3.59 GB |

\* 基线 `p99` 均值被一次 1.16 s 的 VAB/加载帧拉高；优化后最终运行的 `p99` 同样受一次冷启动 17.5 s 世界加载停顿（`p999` 环）污染，因此改用末段 22 个 250 ms 窗口和 300 帧环读数评价稳态。

### 2.1 结论与目标达成情况

- **144 Hz 平均帧率**：末段稳态平均 `6.94 ms/帧 ≈ 144 fps`（优化前 15.8 ms ≈ 63 fps），达标；`gt` 从 17.0 ms 降到 5.7–6.3 ms，`PQS` 从 8.3 ms 降到 0.9 ms（约 −89%），`Orbit` 从 2.6 ms 降到约 1.0–1.5 ms（约 −40–65%）。瓶颈已从 CPU 游戏线程转到 **Render Thread（约 6.0–6.6 ms，贴近 6.94 ms 预算）**。
- **0.1% low 目标（平均帧率以下 20 fps 以内）未达成**。`p999/low01` 仍被一次性的 VAB 目录场景构建（`SCosmVabScreen` 构造中同步创建 `FCosmVabCatalogView`：62 个部件的预览组件、渲染目标与场景捕获）和冷启动世界加载（测试中有一次 17.5 s 帧间隙）主导，环读数约 0.25–0.6 s；进入稳态后仍有 10–50 ms 的偶发长帧（窗口 `worst_ms` 均值约 14 ms、最大 43–50 ms），折算 0.1% 约在 20–70 fps 区间，距离“平均帧率 − 20 fps”（约 124 fps / ≤8.06 ms）仍远。
- 剩余长帧主要来自：VAB 目录预览场景的一次性构建、流式过程中仍偶发的视觉/碰撞网格上传与对象创建/GC、Render Thread 6–7 ms 的余量不足，以及后台 Resilio/并行构建对 CPU/磁盘的竞争。这些是下一轮优化对象（见 §4）。

## 3. 实际执行的检查

| 检查 | 结果 | 日志 |
|---|---|---|
| 优化后首次构建（f35build 完整构建，`-NoMutex -MaxParallelActions=8`） | Succeeded，增量/全量日志 | `C:\Users\meowb\AppData\Local\Temp\opencode\f35\ubt_perf4.log` |
| 最终构建（地平线裁剪 + 回退 VAB 预加载后） | Succeeded（`ubt_perf6.log`） | `C:\Users\meowb\AppData\Local\Temp\opencode\f35\ubt_perf6.log` |
| 编辑器测试 `CosmFoundry.Planetary` | **PASS 20/20** | `Saved/Logs/Tests-20261230-003513.log` |
| 编辑器测试 `CosmFoundry.Part.F35A + Planetary.ChunkPlacementWhilePlanetMoves + Planetary.PqsFocusProvider + Vab` | **PASS 12/12** | `Saved/Logs/Tests-20261230-003607.log` |
| 编辑器测试 `CosmFoundry.Part + Vab + AeroLab` | **PASS 47/47** | `Saved/Logs/Tests-20261230-003752.log` |
| 游戏测试 `CosmFoundry.Flight.F35ALaunch + CosmFoundry.Baseline.AssemblyLaunch` | **PASS 2/2** | `Saved/Logs/GameplayTests-20261230-003821.log` |
| 游戏测试 `CosmFoundry.Flight.Landing.Atmosphere + Landing.PadStability + LaunchPadCoRotation` | **PASS 3/3** | `Saved/Logs/GameplayTests-20261230-003642.log` |
| 性能捕获（基线 / 优化 / 最终） | 已采集 JSONL | `Saved/Logs/Perf-baseline-20261229-180804.log`、`Perf-optimized-20261229-180956.log`、`Perf-opt4c-20261230-003324.log`；采样文件在临时目录 `f35\perf_*.jsonl` |

关键飞行日志（最终优化构建，`F35ALaunch`）：
- `F-35A takeoff: rotate 68.0 m/s at 236 m, liftoff 98.7 m/s at 522 m (lateral -0.4 m), max pitch 12.3 deg, climb 5.0 m, fuel 8225 kg`（与优化前 68.1 m/s / 97.9 m/s / 12.5° 一致，气动/起落架行为未回退）。
- `CosmTerrainStats` 在飞行中可见块从优化前约 1260（`L17:128`、`L16:100` 等）降到约 1032，`queued=0`、`holes=0`、`failed=0`。

## 4. 已知限制与下一步

1. **VAB 目录预览场景**（最大单次长帧，约 250–600 ms）：`SCosmVabScreen::Construct` 同步创建 `FCosmVabCatalogView`，其中 `ComposePartLayers` 同步 `LoadSynchronous` 形状/部件网格并为每个部件创建预览组件、渲染目标，`Tick` 第 1/6/24 帧同步执行 `CaptureScene`。建议做逐帧分摊/后台预构建（第一帧先显示占位图，再按预算补全图集；或在加载界面完成后预构建并缓存），同时覆盖 `CosmVabLargeCraftTest` 对 `Image()` 立即可用的断言（可先返回 1×1 占位 brush）。
2. **Render Thread 贴近预算**：最终稳态 `rt≈6.0–6.6 ms`，144 Hz 余量不足 1 ms。可见块/三角形仍多（约 1032 块 / 5.6M 缓存三角形），后续可评估更紧凑的 LOD 环（如分面合并、限制低空可见环带、适度调整 `SplitDistanceFactor`/`MaxLODLevel`，需同步视觉/画质验证）或把多个小 chunk 合批绘制。
3. **偶发 10–50 ms 长帧**：需补打 `worst_areas`/GC 对象数（`-CosmMonitorObjects`）进一步定位；优先检查流式上传/碰撞烹饪与 `UObject` 创建销毁、GC 触发、以及隐藏块 attach/detach 频率。可考虑碰撞组件池化与分帧释放。
4. **测量环境**：离屏 720p、低画质、Resilio Sync 与并行会话在后台；未做真实 144 Hz 显示器 + 交互式长时间巡航的 0.1% low 统计；`HorizonCullMinAltitudeM=0` 的低空视觉正确性仅由自动化覆盖（`PqsFocusProvider`、`Planetary` 20 项、Gameplay 3 项、F35A 起飞）验证，建议人工低空目视复核地平线无缺块。
