# CosmFoundry 性能测试系统：Phase 0 代码审查

> 状态：Phase 0 交付物，审阅用；本报告完成时尚未修改运行时 C++ 代码。
> Phase 1 已在此报告之后实现，见 [SYSTEM_DESIGN.md](SYSTEM_DESIGN.md)。
> 审查日期：2026-12-09
> 审查基线：`feature/shared-world-eva` / `79c17ef`
> 对应方案：`CosmFoundry_Performance_Testing_Agent_Handoff.md`
> 代码根目录：`E:\uep\CosmFoundry`

## 0. 结论摘要

1. 仓库可以构建，但**当前分支不是 `main`**，且与 `main` 分叉：`main` 有 1 个当前分支没有的提交，当前分支有 12 个 `main` 没有的提交。性能系统应基于当前 HEAD 建分支，还是先回到 `main`，需要明确决定。
2. 方案中的模块图和依赖方向**不完整**：实际还有 `CosmSignal`；`CosmColony` 依赖 `CosmCore + CosmPlanetary`，不是只依赖 `CosmCore`。
3. 世界存档**当前写入 schema 5**，不是方案写的 4；性能报告 schema 必须独立，这一点方案是正确的。
4. `CosmArchTrace` 已存在，但它**不是性能数据库**；而且它的根 operation 白名单不包含 `Time`、`Origin`、`Orbit`，所以方案中声称可直接观察的 `SetUniverseTime`、`ApplyRebase`、`FindSOIBody` 等根操作，在现有 F10 视图中**不会单独出现**（除非它们被某个白名单 operation 包住）。
5. 性能采集的核心缺口不是“没有计时器”，而是**没有统一的 Run 上下文、稳定指标名、线程安全聚合、报告导出和回归比较**。
6. P0 第一批应严格限制在：`CosmCore` Perf API、时间/Origin、轨道、飞船、PQS 的最小埋点，以及一个独立的性能测试入口。**不要**在第一阶段重构 `ACosmPlayerController`、改存档格式、改 PQS 算法或改 `CosmArchTrace` 的职责。
7. 现有 packaged baseline 路径（`RunPackagedChecks.ps1`，600 帧、丢弃 120 帧、中位数/P95）必须原样保留；新增性能测试必须走独立 filter 和独立输出目录，不能改 `CosmFoundry.Baseline` 的用例数。

---

## 1. 仓库状态与构建

### 1.1 Git

| 项 | 实测值 |
|---|---|
| 当前分支 | `feature/shared-world-eva` |
| HEAD | `79c17efa6016d04c00d38f327b83425c489ca317` |
| HEAD 时间 | 2026-12-09 12:12:21 +0800 |
| 工作区 | 审查开始时干净；审查过程中（2026-12-09 13:28–13:30）出现非本会话的并发改动，见 1.3 |
| `main` tip | `172c4c1856a319cfc46ccbc7831a363fa679581a` |
| 与 `main` 关系 | `main` 领先 1 个提交，当前分支领先 12 个提交 |
| 远程 | `origin` = `https://github.com/meowbot114514/CosmFoundry.git` |

当前分支包含 `main` 没有的共享世界 EVA、manual 飞行、殖民地 schema 5、信号系统等提交。若从 `main` 建性能分支，性能测试将面对一个更旧的世界；若从当前 HEAD 建分支，则与方案“从最新 main 创建功能分支”的字面要求不一致。

**建议**：从当前 HEAD 建 `feature/performance-observability`，并在交付说明里记录这一偏离及原因；等 `main` 合并当前功能后再 rebase。不要在没有确认的情况下切换或重置用户当前分支。

### 1.2 构建验证

- 在受限沙箱中，仓库脚本 `Scripts/Build/Build.ps1 -Target CosmFoundryEditor -Configuration Development` 会因 UnrealBuildTool 写 `%LOCALAPPDATA%\UnrealBuildTool` 被拒绝而失败（`UnauthorizedAccessException`）。这是**运行环境权限问题**，不是代码问题。
- 放开文件访问后，直接调用 UBT 构建成功：`Result: Succeeded`，8 个 action，约 34 秒。
- 随后用仓库脚本重新构建成功：`BUILD SUCCEEDED`，日志 `Saved/Logs/Build-CosmFoundryEditor-Development-20261209-132732.log`；第二次为增量构建，`Target is up to date`。
- 构建日志确认工具链：MSVC 14.44.35230 / Windows SDK 10.0.26100.0 / 24 physical cores / 31.43 GB RAM。
- 既有二进制：`Binaries/Win64/UnrealEditor-CosmFoundry.dll`（2026-12-09 12:10）与 `CosmFoundry.exe`（2026-12-04）。
- Editor 自动化基线：`Scripts/Test/RunTests.ps1 -TestFilter CosmFoundry` 通过 **58/58**，日志 `Saved/Logs/Tests-20261209-132844.log`。这与 README 的 58 项一致；模块文档里的 28/31 是更早的数字。
- 玩法基线：`Scripts/Test/RunTests.ps1 -Game -TestFilter CosmFoundry.Baseline` 通过 **17/17**，日志 `Saved/Logs/GameplayTests-20261209-132919.log`。`RunPackagedChecks.ps1` 里的 `Invoke-Automation "Gameplay" ... 14` 是成品包脚本的旧预期值，**当前源码基线已是 17**；这会成为后续成品包验收的一个已知不一致，但不在本轮性能系统范围内，不能顺手改。
- Flight：`Scripts/Test/RunTests.ps1 -Game -TestFilter CosmFoundry.Flight` 通过 **3/3**，日志 `Saved/Logs/GameplayTests-20261209-133024.log`。
- AutoTransfer smoke：`RunAutoTransferSmoke.ps1` **失败**（退出码 1），日志 `Saved/Logs/AutoTransferSmoke-20261209-133153.log` 第 1503 行：`CosmSmoke: AutoTransfer FAIL target=Ember phase=0 status=AUTO TRANSFER: OFF`。它选择了 `Ember` 而不是当前 SOI 的子天体，说明该 smoke 在当前分支上已有基线问题；这不是本次审查引入的。`PERF-006 BackgroundTransferStress` 依赖这条路径，实施前必须先决定是修复它还是把该场景降级。

**Phase 1 验收时必须重新跑一次仓库脚本构建**，并区分“代码失败”和“沙箱/权限失败”。

### 1.3 审查期间的并发改动

审查开始时 `git status --porcelain` 为空。审查过程中（13:28–13:35）工作区出现了不属于本会话的改动，且仍在增加。审查结束后，这些改动（连同本报告的早期版本和初步 Perf API）被另一个 Agent 提交为 `0cab400`；本报告的分析仍以 `79c17ef` 为基线。

```text
 M Plugins/CosmSignal/Source/CosmSignal/Private/CosmSignalSubsystem.cpp
 M Plugins/CosmSignal/Source/CosmSignal/Public/CosmSignalSubsystem.h
 M Plugins/CosmVessel/Source/CosmVessel/Private/CosmVesselActor.cpp
 M Plugins/CosmVessel/Source/CosmVessel/Public/CosmVesselActor.h
 M Source/CosmFoundry/Private/Cosm3DMapPawn.cpp
 M Source/CosmFoundry/Public/Cosm3DMapPawn.h
 M Source/CosmFoundry/Private/CosmPlayerController.cpp
?? Plugins/CosmVessel/Source/CosmVessel/Private/CosmVesselSimulationSubsystem.cpp
?? Plugins/CosmVessel/Source/CosmVessel/Public/CosmVesselRecord.h
?? Plugins/CosmVessel/Source/CosmVessel/Public/CosmVesselSimulationSubsystem.h
```

这些改动**不是本会话产生的**。本报告的所有结论基于 `79c17ef` 的已提交代码；实现阶段开始前必须重新检查 `git status`/`git diff`，确认这些并发改动是否已经提交、是否与性能埋点冲突。**不要**为了“干净起点”而回退、stash 或覆盖他人的改动。

### 1.4 实际模块与依赖

```text
CosmFoundry (Game)
  ├── CosmCore
  ├── CosmPlanetary
  ├── CosmOrbital
  ├── CosmVessel
  ├── CosmColony
  └── CosmSignal

CosmPlanetary -> CosmCore (+ ProceduralMeshComponent)
CosmOrbital   -> CosmCore
CosmVessel    -> CosmCore, CosmOrbital
CosmColony    -> CosmCore, CosmPlanetary (+ AssetRegistry)
CosmSignal    -> CosmCore, CosmOrbital, CosmVessel
```

证据：各插件 `*.Build.cs`、`CosmFoundry.uproject`、`README.md` 第 68–74 行。

方案第 1.1 节的依赖图缺少 `CosmSignal`，并把 `CosmColony` 写成只依赖 `CosmCore`；实现性能 API 时不能按旧图推断。

`CosmCore.Build.cs` 当前只依赖 `Core`、`CoreUObject`、`Engine`。JSON 导出需要新增 `Json` / `JsonUtilities`；如果决定采集 game/render thread cycles，还需要 `RenderCore`，但这会扩大 Core 的依赖面，建议第一阶段先不引入。

---

## 2. 运行时执行路径

### 2.1 帧、时间、轨道、Origin

| 顺序 | 位置 | 作用 | 线程/频率 |
|---|---|---|---|
| 1 | `Plugins/CosmCore/Source/CosmCore/Private/CosmTimeSubsystem.cpp:128` `Tick` | 调用 `AdvanceAndGetDelta` | 游戏线程，每帧 |
| 2 | 同文件 `:118` `AdvanceAndGetDelta` | 计算 `UniDelta = RealDelta * EffectiveWarp`，写 `LastStep`，广播 `StepAdvanced` | 游戏线程，每帧 |
| 3 | `Plugins/CosmOrbital/Source/CosmOrbital/Private/CosmOrbitSubsystem.cpp:119` `AdvanceEphemeris` | 绑定在 `OnStepAdvanced`；解析全部天体、喂 frame anchor、驱动 Origin、广播 `EphemerisUpdated` | 游戏线程，每步 |
| 4 | 同文件 `:80` `ResolveAllPositions` | 遍历 `Bodies`，对每个天体递归求解 Kepler | 游戏线程，每步；O(bodies × 深度) |
| 5 | 同文件 `:90` `FeedFrameAnchor` | 对焦点位置调用 `FindSOIBody`，把 SOI 天体交给 Origin | 游戏线程，每步 |
| 6 | `Plugins/CosmCore/Source/CosmCore/Private/CosmOriginSubsystem.cpp:79` `TickAfterOrbit` | frame drag；必要时 `ApplyRebase` | 游戏线程，每步 |
| 7 | 同文件 `:157` `ApplyRebase` | `SetNewWorldOrigin`，更新 `UniverseOriginM` 和 `RebaseCount` | 游戏线程，低频 |

关键点：

- `UCosmTimeSubsystem` 是 `UTickableWorldSubsystem`；`UCosmOrbitSubsystem` 本身**不 Tick**，完全由时间步驱动。性能埋点不能改变这个绑定关系。
- `UCosmOriginSubsystem` 在 Orbit 初始化时被 `SetOrbitDriven(true)`，其自身 `Tick` 不再调用 `TickAfterOrbit`；Origin 更新由 Orbit 的 `AdvanceEphemeris` 显式驱动。埋点必须插在现有顺序内，不能新增一次独立更新。
- `SetUniverseTime` 会把 `LastStep` 写成 `RealDelta=0` 的跳变。现有测试/QA 用它设置初始时刻，性能指标必须能区分“正常推进”和“显式跳变”，不能把跳变算成实测倍率。
- `AdvanceEphemeris` 每次都遍历所有天体；天体数量增加时，`ResolveAllPositions` 是 O(n) 但每步都跑，需单独测量。

### 2.2 飞船 Rails / Manual

| 位置 | 作用 | 备注 |
|---|---|---|
| `Plugins/CosmVessel/Source/CosmVessel/Private/CosmVesselActor.cpp:741` `Tick` | 解析输入、SOI、模式、Rails 或 Manual 更新、SAS、相机、HUD | 每个 `AVessel` 每帧 |
| 同文件 `:970` `UpdateModes` | 在 manual/rails 之间切换；SOI 高度、安全高度、warp 自动 rails | 每艘船每帧 |
| 同文件 `:1263` `AdvanceRails` | `GetBodyInfoAtTime` → `CosmKepler::SolveState` → 写位置 → `FindSOIBodyAtTime`；SOI 变化时重根或转 manual | 每艘 rails 船每帧 |
| 同文件 `:1379` `IntegrateManualFlight` | 双精度积分；固定子步 `1/120 s`，最多 16 子步；气动、热、接触、SAS 力矩 | 每艘 manual 船每帧 |
| 同文件 `:2546` `LeaveRailsNow`、`:2755` `ForceRailsState`、`:2811` `ForceRailsStateAround` | 模式切换/强制写根数 | 事件/qa |
| 同文件 `:2177` `InputStage` | 分级/分离；可能生成子 `AVessel` | 玩家/自动化事件 |
| 同文件 `:1989` `ApplySas` | 每帧姿态控制 | 受控/远程船每帧 |

飞船没有中央注册表。要得到 `TotalVesselCount` / `RailsVesselCount` / `ManualVesselCount`，当前可行方式是：
- 游戏线程低频遍历 `TActorIterator<AVessel>`，或
- 在 `AVessel::BeginPlay/EndPlay`（或构造/销毁）维护一个静态计数，并明确只统计运行时世界。

**不要**在每艘船的 `Tick` 里做全局容器锁或遍历。推荐在性能采集子系统里每 N 帧做一次快照，或让 `AVessel` 在模式切换时上报事件，而不是每帧上报计数。

### 2.3 PQS / Quadtree / Chunk

| 位置 | 作用 | 频率/线程 |
|---|---|---|
| `Plugins/CosmPlanetary/Source/CosmPlanetary/Private/CosmTerrainLODComponent.cpp:1330` `TickComponent` | 每帧入口；`UpdateQuadtree` → `ProcessBuildQueue` → `SweepHiddenChunks`；每 256 帧 evict；每 300 帧打统计日志 | 游戏线程，`TG_PostUpdateWork` |
| 同文件 `:208` `UpdateQuadtree` | 六面递归 `CollectLeaves`、邻居约束、`FrameLeaves`/`DisplayLeaves` 重建 | 游戏线程，每帧 |
| 同文件 `:690` `ProcessBuildQueue` | 上传完成的 worker 结果；按预算启动新 build | 游戏线程，每帧 |
| 同文件 `:755` `StartChunkBuild` | `Async(EAsyncExecution::ThreadPool, ...)` 生成 mesh | 游戏线程提交，worker 线程构建 |
| 同文件 `:856` `UploadChunk` | 创建/替换 `UProceduralMeshComponent` section，更新统计 | 游戏线程 |
| 同文件 `:1027` `BuildCollisionChunk` | 碰撞 twin 构建（同步）；`MaybeBuildCollision` 每帧限 1 个 | 游戏线程 |
| 同文件 `:1173` `MaybeRebuildNeighborEdges` | 邻居边重建；每帧最多检查 64 个、每 5 帧一次 | 游戏线程 |
| 同文件 `:1236` `EvictStaleChunks` | LRU 淘汰 | 每 256 帧 |

现有统计：
- `GetBuiltChunkCount()`、`GetVisibleChunkCount()`、`GetFailedChunkCount()`、`GetTotalVertexCount()`、`GetTotalTriangleCount()`、`GetHoleLeafCount()` 等。
- `GetVisibleChunkCount()` 每次调用都会遍历 `Chunks`；**不能每帧当 Gauge 调用**。要么维护增量计数，要么每 N 帧采样一次。
- 每 300 帧的 `UE_LOG` 包含 `chunks/vis/queue/pending/failed/verts/tris/updates`，可作为低频日志基线，但不是时序数据库。

worker 线程只构建 mesh，不直接写 `Chunks`；结果通过 `TPromise/TFuture` 回到游戏线程。性能 API 的跨线程写入将主要来自：
- 未来可能给 `CosmBuildChunkMesh` 加的 worker 侧计时；
- `CosmPlanetGeography` / `CosmHydrology` / `CosmGlobalSurfaceMap` 的 `ParallelFor`；
- `CosmLocalMapActor` 的 `ParallelFor`。

第一阶段建议只在游戏线程埋点 PQS 入口/上传/碰撞/邻居重建，worker 侧只做“构建耗时”返回值，不在 worker 里写全局指标。

### 2.4 殖民地建筑与施工

| 位置 | 作用 | 频率 |
|---|---|---|
| `Plugins/CosmColony/Source/CosmColony/Private/CosmBuildManager.cpp:29` `Tick` | 清理失效建筑、遍历所有 `PlacedBuildings` 调 `AdvanceConstruction`、更新殖民地状态、**每帧构建 HUD 字符串** | 游戏线程，每帧 |
| 同文件 `:397` `ConfirmPlacement` | 放置校验、扣库存、注册建筑、发事件 | 玩家/QA 事件 |
| `Plugins/CosmColony/Source/CosmColony/Private/CosmConstructionSite.cpp:69` `AdvanceConstruction` | 施工进度推进 | 每建筑每帧 |

现有性能隐患：
- `UCosmBuildManager::Tick` 每帧对全部建筑做 `AdvanceConstruction`，并且每帧构造 `FString Flows`、拼资源文本、调用 `GEngine->AddOnScreenDebugMessage`。这本身就是需要测量的成本，**不要**为了性能系统再叠加一套每帧字符串。
- 建筑数量增加时，`GetNetworkFlows`、`GetBodyResourceTotals` 等也在每帧 HUD 路径上。性能埋点应测 `BuildManager Tick` 总耗时、建筑数、施工完成事件，而不是每帧重建报告。

### 2.5 CosmSignal（方案未覆盖）

`CosmSignal` 是当前仓库额外存在的插件，`UCosmSignalSubsystem::Tick` 每帧收集天体/飞船/地面站并按刷新间隔重算；`CosmSignalSatelliteStress` 已经能生成 240（上限 1200）颗真实 `AVessel`。

它不是本方案的 P0 领域，但：
- 它会放大飞船/轨道/场景成本，性能场景必须能控制它（关闭或固定刷新间隔）；
- 它的 `CosmSignalSatelliteStress` 是现成的“多 Rails 飞船”生成路径，可复用其生成/清理逻辑，而不是新写空 Actor。

---

## 3. 线程模型与生命周期

### 3.1 线程

| 线程 | 工作 | 性能含义 |
|---|---|---|
| Game Thread | 时间推进、天体解析、Origin、飞船 Tick、PQS 队列/上传/碰撞、殖民地、Slate/UI | 主要采样对象；埋点默认在此线程 |
| ThreadPool | `CosmTerrainLODComponent` 的 `CosmBuildChunkMesh` | 每帧最多 `MaxAsyncChunkBuilds=4` 个在飞；结果回游戏线程 |
| ParallelFor workers | 地理、水文、全球图、局部地表的高度/网格生成 | 初始化/烘焙路径，不是每帧；第一阶段不埋 |
| Render Thread / RHI | 渲染 | 仅通过 UE 原生 Trace/CSV 取得；当前项目没有自建 GPU 计时 |

### 3.2 生命周期

- `UCosmTimeSubsystem`、`UCosmOriginSubsystem`、`UCosmOrbitSubsystem`、`UCosmBuildManager` 都是 `UWorldSubsystem`；随世界创建/销毁。
- `AVessel` 是 `APawn`，随世界/生成销毁。
- `UCosmTerrainLODComponent` 是 `UActorComponent`，`EndPlay` 会等待所有 pending worker future，避免 worker 访问已销毁的 sampler/definition。
- 没有跨 `OpenLevel` 存活的性能上下文；如果 Run 需要跨世界连续，必须用 `UGameInstanceSubsystem` 或模块级单例，不能只靠 WorldSubsystem。
- `ACosmFoundryGameMode` 通过 `UCosmSessionSubsystem` 在 `/Engine/Maps/Entry` 内切换太空/地表世界；场景测试会重新进入 Entry。

**建议**：Perf Run 上下文放在 `UGameInstanceSubsystem`（跨世界）+ 模块级 ticker/采样器（跨世界帧采样）；指标注册和缓冲用进程级单例。不要新建 `CosmPerf` 插件。

---

## 4. 现有性能与调试基础设施

### 4.1 `CosmArchTrace`

文件：`Plugins/CosmCore/Source/CosmCore/Public/CosmArchTrace.h`、`Private/CosmArchTrace.cpp`。

已确认：
- 宏：`COSM_ARCH_SCOPE`、`COSM_ARCH_SCOPE_CAT`、`COSM_ARCH_EVENT`。
- 有界缓存：96 个 operation、每 operation 3000 spans。
- 全局 `FCriticalSection`；`BeginSpan/EndSpan` 都在锁内；`AddEvent` 会二次取锁。
- 默认 `bEnabled=false`；`FCosmArchScope` 在禁用时构造/析构都是空操作。
- 每个 span 保存 `FString File`、`FName Name/Category`、起止时间、线程 ID、父 ID、深度。
- `GetSnapshot` 合并最近 64 个 operation 的节点/边；节点按名字合并，不区分 category。
- `CosmArchDump` 导出 `Saved/CosmArchitecture.txt`。

**关键缺口**：
- `IsOperationCategory` 的白名单只有 `Input/Map/AutoTransfer/Planner/Lambert/Node/Mission/VAB/Colony/Surface/World/Arch/UI/Vessel/Planet`，**没有 `Time`、`Origin`、`Orbit`、`Planetary`、`PQS`**。
- 因此 `CosmTimeSubsystem::SetUniverseTime`（category `Time`）、`ApplyRebase`（`Origin`）、`FindSOIBody`/`UpdatePositionsNow`（`Orbit`）在没有父 operation 时**不会创建根 operation**，`COSM_ARCH_EVENT` 也会因 `BeginSpan` 返回 0 而被丢弃。
- 这与 `Docs/RuntimeArchitectureDebugger.md` 中“Time/Origin/Orbital 路径已埋点、可观察”的描述不完全一致。它们只在被白名单 operation 包住时才作为子 span 出现。

**结论**：保留 `CosmArchTrace` 作为调用树/诊断，不把它改造成性能仓库；新增 Perf API 通过 RunId + frame/time 关联，不复制调用树。若要补根 operation 白名单，必须单独评估它对 F10 列表的噪声影响，不能顺手改。

### 4.2 现有帧率/统计

| 位置 | 内容 | 问题 |
|---|---|---|
| `Source/CosmFoundry/Private/CosmPlayerController.cpp:696` `Tick` | 平滑 FPS；维护 240 帧 `FrameTimeMsHistory`；每帧复制并排序，算 1%/0.1% low | 每帧排序是固定成本；不能作为性能系统数据源 |
| `CosmTerrainLODComponent.cpp:1349` | 每 300 帧打 `CosmTerrainStats` | 低频日志，非时序 |
| `CosmOriginSubsystem.cpp:96` | `-CosmOriginLog` 每秒打 origin/frame drag | 可选日志，非指标 |
| `CosmVesselActor.cpp:927` | `-CosmVesselLog` 逐帧/每 0.033 s 打船状态 | 可选日志，非指标 |
| `Scripts/Test/RunPackagedChecks.ps1:64` | 外部 CSV 帧时间，600 帧、丢 120 帧、中位数/P95、Entry 加载、地形缓存读入 | **必须保留**；不是 C++ 指标 |

### 4.3 现有脚本入口

| 脚本 | 用途 | 关键参数/行为 |
|---|---|---|
| `Scripts/Build/Build.ps1` | 构建 Editor/Game | `-Target`、`-Configuration`、`-EngineRoot`、`-UseUBA` |
| `Scripts/Build/Build.cmd` | 包装 | 默认 Development Editor |
| `Scripts/Build/Package.ps1` | BuildCookRun 打包 | `-ArchiveDir`、`-Maps`、`-SkipBuild`、`-SkipCook` |
| `Scripts/Test/RunTests.ps1` | Automation | `-TestFilter`、`-Game`、`-RenderedGame`、`-BuildFirst`、`-ReportExportPath` 固定到 `Saved/TestReports` |
| `Scripts/Test/RunAutoTransferSmoke.ps1` | 启动路径 smoke | `-game -nullrhi -CosmAutoTransferSmoke` |
| `Scripts/Test/RunPackagedChecks.ps1` | 成品包验收 + 性能基线 | `-PackageArchive`、`-BaselineArchive`；硬编码用例数（Gameplay 14、Flight 3、Map 1 等） |
| `Scripts/CI/BuildAndTest.ps1` | CI | 脏工作区检查、模块文档、构建、全量测试 |
| `.github/workflows/ue-build.yml` | GitHub Actions | self-hosted Windows + UE 5.8；构建、全量测试、Baseline、Flight、Surface、AutoTransfer smoke |

**注意**：`RunPackagedChecks.ps1` 对 `CosmFoundry.Baseline` 的预期数量是 14。新增性能测试如果挂到 `CosmFoundry.Baseline` 会直接破坏该脚本。性能测试必须是独立 filter（例如 `CosmFoundry.Performance`）和独立报告目录。

---

## 5. 指标缺口矩阵

| 模块 | 已有可复用数据 | 缺失的稳定指标 | 建议埋点位置 | 频率 |
|---|---|---|---|---|
| Time | `GetRequestedWarpRate`、`GetEffectiveWarpRate`、`GetWarpRateCap`、`IsWarpLocked`、`LastStep` | requested/effective/measured warp、RealDelta、UniDelta、advance cost、step count | `AdvanceAndGetDelta`、`SetWarpRateCap`、`SetWarpLocked` | 每步/事件 |
| Origin | `GetRebaseCount`、`GetLastRebaseDeltaM`、`GetLastFrameDragM` | frame drag ms、rebase ms、rebase 事件、不变量断言 | `TickAfterOrbit`、`ApplyRebase`、`InitializeOriginAt` | 每步/事件 |
| Orbital | `GetAllBodies().Num()`、`GetBodyInfo` | body count、Kepler solve count/ms、SOI query count/ms、SOI transition event、UpdatePositionsNow ms、ephemeris query count | `ResolveBodyState`、`FindSOIBodyInternal`、`RegisterBody`、`UpdatePositionsNow` | 每次调用/每步 |
| Vessel | `IsOnRails()`、`IsLandedSleeping()`、`GetPartStates().Num()`、`GetStageFuelKgArray()` | vessel/rails/manual/sleeping counts、part count、manual substeps、integration ms、aero ms、SAS ms、mode transition events、stage events | `Tick`、`UpdateModes`、`AdvanceRails`、`IntegrateManualFlight`、`InputStage`、`ApplySas` | 每船每帧/事件 |
| PQS | `GetBuiltChunkCount`、`GetVisibleChunkCount`、`GetFailedChunkCount`、`GetTotalVertexCount`、`GetHoleLeafCount` | visible/leaf count、queue/pending、build count/ms、neighbor rebuild count/ms、collision ms、LOD transition、evict count | `TickComponent`、`UpdateQuadtree`、`ProcessBuildQueue`、`UploadChunk`、`BuildCollisionChunk`、`MaybeRebuildNeighborEdges`、`EvictStaleChunks` | 每帧/事件；`GetVisibleChunkCount` 不能每帧调用 |
| Colony | `GetBuildingCount`、`GetPlacedBuildings`、`GetNetworkFlows` | building count、construction tasks、placement ms/fail reason、construction complete event、anchor update ms | `Tick`、`ConfirmPlacement`、`AdvanceConstruction` | 每帧/事件 |
| Engine | `FApp::GetDeltaTime`、`GEngine`、`GRenderThreadTime`/`GGameThreadTime`（cycles，需 `RenderCore`） | frame time、game/render thread ms、GPU ms（当前不可靠，标记 unavailable） | 模块级帧采样器 | 每帧 |

GPU 时间：当前项目没有验证过的 GPU frame time 采集路径。**第一阶段必须把 `gpu_frame_ms` 标记为 `unavailable`，不得用 GPU utilization 冒充帧时间。**

内存：`FPlatformMemory::GetStats()` / `FPlatformMemory::GetPhysicalGBRam()` 可用；建议采集 `peak_memory_mb`、`current_memory_mb`、`physical_ram_mb`。不要每帧分配/格式化。

---

## 6. 现有测试基础设施

### 6.1 测试分层

| 层 | 位置 | 例子 |
|---|---|---|
| 纯函数/数学 | `Plugins/*/Source/*/Private/Tests/` | Kepler、Lambert、PQS seam、殖民地状态 |
| 框架/追踪 | `Source/CosmFoundry/Private/Tests/` | `CosmArchTrace` 捕获、存档、地图遮挡 |
| 无渲染玩法 | `Source/CosmFoundry/Private/Tests/CosmGameplayBaselineTests.cpp` | `CosmFoundry.Baseline.*`、`CosmFoundry.Flight` |
| 模块文档 | `Docs/Modules/*` | 9 个一级模块 × 5 份 |
| 手工验收 | `Tests/Stage0Baseline.md`、`Tests/ManualChecks.md` | 端到端飞行、视觉/LOD |
| 成品包 | `Scripts/Test/RunPackagedChecks.ps1` | 600 帧性能、Mod、存档、smoke |

当前源码中 `IMPLEMENT_SIMPLE_AUTOMATION_TEST` 声明 84 个（含 Editor/Game/Rendered/Mod/Persistence 等）。README 写“58/58 编辑器 + 17/17 玩法”，模块文档写 28/31，**数字已过时**；Phase 1 不要以这些数字作为硬门槛，先跑当前基线。

### 6.2 可复用的测试模式

- `FGameplayScenario`（`CosmGameplayBaselineTests.cpp:77`）：latent automation，打开 `/Engine/Maps/Entry`，等待世界和 `ACosmPlayerController`，按步骤执行。性能场景可以复用同样的“等待世界/占有飞船”模式，但它是文件内 namespace 类，不能直接 include；需要复制或抽取到公共测试 helper。
- `ACosmPlayerController::CosmSignalSatelliteStress`（`:5703`）：真实 `AVessel` 批量生成、随机轨道、`ForceRailsStateAround`、tag 清理。这是 `PERF-002 OrbitalRailsScale` 的最佳参考，不要新写空 Actor 负载。
- `CosmOrbitBody`（`:12033`）：把受控船送到指定天体/高度，可用于 `PERF-003 TimeWarp` 和 `PERF-005 SOI`。
- `-CosmFixedLOD=<Level>`、`-CosmStartBody`、`-CosmStartAlt`、`-CosmPqsOnly`、`-CosmNoShell`：PQS 场景的现成启动参数。
- `RunTests.ps1 -RenderedGame` / `RunPackagedChecks.ps1 -RenderOffscreen`：渲染帧时间路径。
- `-csvCaptureFrames`：现有 packaged 帧时间采样，不要替换。

### 6.3 自动化测试的硬约束

- `RunTests.ps1` 把 `LogAutomationController: Error`、`Result={Fail}`、`TEST COMPLETE. EXIT CODE: [1-9]` 视为失败。性能警告不能写 `Error`。
- `RunTests.ps1` 每个进程只跑一个 filter；性能场景需要独立进程，避免上一个场景的缓存/世界状态污染。
- `-Game -nullrhi` 下无法测量 GPU/渲染帧时间；仿真/CPU 指标可以测，但必须在报告中标记 `rhi=none`、`gpu_frame_ms=unavailable`。
- `-FPS=60` / `-Deterministic` 会限制帧率，不能用于“真实帧时间”场景；只有 packaged baseline 保留既有 `-FPS=60` 语义。
- 现有 `RunPackagedChecks.ps1` 的 `Measure-Rendering` 只解析 CSV 的 `FrameTime`、`Entry` 加载日志、`loaded baked planet asset` 日志；新增指标不能破坏这些解析。

---

## 7. 文档与代码差异清单

| # | 文档说法 | 实际代码/仓库 | 处理建议 |
|---|---|---|---|
| D1 | 目标分支 `main` | 当前 `feature/shared-world-eva`，与 `main` 分叉 | 实施前确认分支点；建议从当前 HEAD 建性能分支 |
| D2 | `CosmColony -> CosmCore` | 实际 `CosmColony -> CosmCore, CosmPlanetary` | 更新依赖说明；性能 API 仍在 Core |
| D3 | 模块列表 5 个插件 | 实际 6 个，含 `CosmSignal` | 性能场景需考虑 Signal 的飞船/刷新成本 |
| D4 | 世界存档 schema 4 | `UCosmSaveGame::CurrentSchema = 5`（`CosmSaveGame.h:348`） | 性能报告 schema 独立，不要动存档 |
| D5 | `Docs/ARCHITECTURE.md` 写 rebase 阈值 20 km | `CosmOriginSubsystem.h:127` 写 50 km | 以代码为准；文档后续修正 |
| D6 | `RuntimeArchitectureDebugger.md` 暗示 Time/Origin/Orbital 根操作可见 | `IsOperationCategory` 白名单不含 `Time/Origin/Orbit/Planetary/PQS` | 不要依赖 F10 根 operation；Perf API 单独建 Run/Event |
| D7 | README 写“存档写入 schema 4” | README 顶部写 schema 5，代码也是 5 | 文档内部不一致；以代码为准 |
| D8 | README 写 58/58 + 17/17 | 源码有 84 个测试声明，模块文档写 28/31 | 先跑当前基线，不把旧数字当门槛 |
| D9 | 方案说 `RunPackagedChecks.ps1`“先核对是否存在” | 文件存在，参数 `-PackageArchive`、`-BaselineArchive` | 直接复用，不改参数语义 |
| D10 | 方案说 PQS 540 chunks / 200 FPS | 模块文档确实有该记录，但来自特定开发机/分辨率/LOD | 只作为历史参考，不作为跨机器门槛 |

---

## 8. 实施风险与约束

1. **Tick 顺序风险**：Time/Origin/Vessel/PQS 分属不同 tick 组。埋点计时器只能包住自己那段，不能假定“本帧所有子系统已经更新”。PQS 已是 `TG_PostUpdateWork`；Vessel 默认组；Time 是 `UTickableWorldSubsystem`。性能报告必须记录 tick group 或至少注明测量位置。
2. **重入/递归**：`FindSOIBody` 会被 Orbit、Vessel Tick、Origin、PlanetScene 多处调用；如果在其中加通用 Scope，可能在同一帧产生大量 span/记录。建议只加 Counter/Total，不加 Arch Scope。
3. **每帧字符串/分配**：`BuildManager::Tick`、`PlayerController::Tick` 已有每帧字符串/排序成本。Perf API 的记录路径必须无分配、无格式化、无 `UE_LOG`。
4. **高基数**：不能把 Vessel GUID、Chunk 坐标、建筑实例 ID 作为指标标签。事件只记录类型/原因/数量。
5. **缓冲区满**：必须明确覆盖/丢弃策略，并导出 `dropped_samples`。不能静默丢数据。
6. **跨世界**：`OpenLevel` 会销毁 WorldSubsystem；Run 上下文/导出必须由 GameInstance 或模块单例持有。否则 `PERF-011 LongSessionSoak` 和场景切换会断。
7. **报告写入时机**：只允许在 `EndRun`/显式 `Export` 时写文件；不能每帧写 CSV/JSON。导出失败要保留内存数据并给出错误，不要伪造 PASS。
8. **正确性优先**：所有压力场景必须同时断言无 NaN/Inf、轨道有限、SOI 连续、Origin 映射不变量、PQS 接缝/碰撞不退化。性能数据不能覆盖正确性失败。
9. **不改语义**：不要在 `CosmTimeSubsystem` 里加“为了测量而多推进一次”；不要在 `ApplyRebase` 里改顺序；不要在 PQS worker 里读全局可变状态。
10. **现有基线不可回归**：`RunPackagedChecks.ps1` 的 1280×720、600 帧、丢 120 帧、中位数/P95、Entry 加载、地形缓存读入必须继续工作。

---

## 9. Phase 1 最小改动清单（建议）

### 9.1 新增文件

| 文件 | 职责 |
|---|---|
| `Plugins/CosmCore/Source/CosmCore/Public/Performance/CosmPerfTypes.h` | `ECosmPerfMode`、`ECosmPerfMetricType`、`FCosmPerfRunMetadata`、`FCosmPerfSample`、`FCosmPerfMetricSummary`、`FCosmPerfAssertion` |
| `Plugins/CosmCore/Source/CosmCore/Public/Performance/CosmPerf.h` | 公开 API：BeginRun/EndRun、AddCounter/SetGauge/RecordDuration/AddEvent、RunId、模式、导出 |
| `Plugins/CosmCore/Source/CosmCore/Private/Performance/CosmPerf.cpp` | 注册表、线程本地记录、有界缓冲、丢样统计、聚合 |
| `Plugins/CosmCore/Source/CosmCore/Private/Performance/CosmPerfExport.cpp` | JSON/CSV 导出、目录创建、报告 schema |
| `Plugins/CosmCore/Source/CosmCore/Private/Performance/CosmPerfSampler.cpp` | 模块级 `FTickableGameObject` 帧采样（frame time、wall time、universe time） |
| `Source/CosmFoundry/Private/Tests/CosmPerformanceTests.cpp` | Perf API 单元测试、缓冲区满、线程安全、导出可解析 |

### 9.2 修改文件

| 文件 | 改动 |
|---|---|
| `Plugins/CosmCore/Source/CosmCore/CosmCore.Build.cs` | 增加 `Json`、`JsonUtilities`（导出）；不引入 `RenderCore` 除非确认 game/render thread 指标来源 |
| `Plugins/CosmCore/Source/CosmCore/Private/CosmTimeSubsystem.cpp/.h` | 在 `AdvanceAndGetDelta` 记录 requested/effective/measured/RealDelta/UniDelta；`SetUniverseTime` 记录 jump 事件；不改变推进逻辑 |
| `Plugins/CosmCore/Source/CosmCore/Private/CosmOriginSubsystem.cpp` | 在 `TickAfterOrbit` 记录 frame drag 耗时；在 `ApplyRebase` 记录耗时/次数/事件；不改变顺序 |
| `Plugins/CosmOrbital/Source/CosmOrbital/Private/CosmOrbitSubsystem.cpp` | `ResolveBodyState`/`FindSOIBodyInternal`/`UpdatePositionsNow` 计数与耗时；`RegisterBody` gauge |
| `Plugins/CosmOrbital/Source/CosmOrbital/Private/CosmKepler.cpp` | `SolveState`/`StateToElements` 计数与耗时；仅在 Counters/Trace 下记录 |
| `Plugins/CosmVessel/Source/CosmVessel/Private/CosmVesselActor.cpp` | `Tick` 中每船总耗时、`AdvanceRails`、`IntegrateManualFlight` 子步数、`ApplySas`、`InputStage`/模式切换事件 |
| `Plugins/CosmPlanetary/Source/CosmPlanetary/Private/CosmTerrainLODComponent.cpp` | `TickComponent` 总耗时、`UpdateQuadtree`/`ProcessBuildQueue`/`UploadChunk`/`BuildCollisionChunk`/邻居重建耗时与计数；`GetVisibleChunkCount` 改为低频采样或增量 |
| `Plugins/CosmColony/Source/CosmColony/Private/CosmBuildManager.cpp` | `Tick` 总耗时、建筑数、`ConfirmPlacement` 耗时/失败原因、施工完成事件；不新增每帧字符串 |
| `Source/CosmFoundry/CosmFoundry.Build.cs` | 已有 `Json/JsonUtilities`；如需场景解析可复用 |

### 9.3 依赖顺序

1. `CosmPerfTypes.h`（纯类型，无依赖）。
2. `CosmPerf.h/.cpp`（Core 内部，先不导出）。
3. `CosmPerfExport.cpp` + `CosmCore.Build.cs` 的 Json 依赖。
4. `CosmPerfSampler.cpp`（帧采样）。
5. Perf API 单元测试 + 缓冲区/线程安全/导出测试。
6. Time/Origin 埋点（最小、可验证）。
7. Orbital 埋点。
8. Vessel 埋点。
9. PQS 埋点。
10. Colony 埋点（可作为 P1，不阻塞 P0）。
11. `Scripts/Test/RunPerformanceTests.ps1` + `Scripts/Test/Performance/Scenarios/*.json`。
12. `Docs/Performance/SYSTEM_DESIGN.md`、`Tests/PerformancePlan.md`、模块 `TESTS.md/STATUS.md` 更新。

### 9.4 建议的首批指标名

```text
cosm.core.time.requested_warp_ratio
cosm.core.time.effective_warp_ratio
cosm.core.time.measured_warp_ratio
cosm.core.time.real_delta_ms
cosm.core.time.universe_delta_s
cosm.core.time.step_count
cosm.core.time.advance_cost_ms
cosm.core.origin.frame_drag_ms
cosm.core.origin.rebase_count
cosm.core.origin.rebase_ms
cosm.orbital.body_count
cosm.orbital.kepler_solve_count
cosm.orbital.kepler_solve_total_ms
cosm.orbital.kepler_solve_p95_ms
cosm.orbital.soi_query_count
cosm.orbital.soi_query_total_ms
cosm.orbital.soi_transition_count
cosm.orbital.update_positions_ms
cosm.vessel.total_count
cosm.vessel.rails_count
cosm.vessel.manual_count
cosm.vessel.manual_substeps
cosm.vessel.manual_integration_ms
cosm.vessel.aero_update_ms
cosm.vessel.sas_update_ms
cosm.vessel.mode_transition_count
cosm.planetary.pqs.visible_chunks
cosm.planetary.pqs.active_leaves
cosm.planetary.pqs.pending_builds
cosm.planetary.pqs.chunk_build_count
cosm.planetary.pqs.chunk_build_ms
cosm.planetary.pqs.neighbor_rebuild_count
cosm.planetary.pqs.collision_build_ms
cosm.planetary.pqs.lod_transition_count
cosm.colony.build.building_count
cosm.colony.build.placement_ms
cosm.colony.build.construction_complete_count
cosm.engine.frame.frame_time_ms
cosm.engine.frame.game_thread_ms
cosm.engine.frame.render_thread_ms
cosm.engine.frame.gpu_frame_ms        # unavailable unless verified
cosm.engine.memory.current_mb
cosm.engine.memory.peak_mb
```

单位：`ms`、`s`、`ratio`、count（整数）、`mb`。名称中体现单位；不要在同一指标里混用 ratio/%/倍率。

---

## 10. P0 场景可行性

| 场景 | 现状 | 可行性 | 关键依赖 |
|---|---|---|---|
| `PERF-001 PackagedFrameBaseline` | `RunPackagedChecks.ps1` 已实现 600 帧/丢 120/中位数/P95 | 直接扩展报告即可 | 不改现有采样语义 |
| `PERF-002 OrbitalRailsScale` | `CosmSignalSatelliteStress` 已能生成真实 `AVessel` 并 `ForceRailsStateAround` | 高 | 复用生成/清理；独立 filter；不启用 Signal 刷新 |
| `PERF-003 TimeWarpRailsSweep` | `UCosmTimeSubsystem` 有 preset/cap；`CosmOrbitBody` 可置轨 | 高 | 1×/10×/100×/1000×/100000×；必须分开 requested/effective/measured |
| `PERF-007 PQSFixedLODScale` | `-CosmFixedLOD=<Level>` 已有路径；PQS 统计 | 高 | 渲染/离屏模式才能测帧时间；nullrhi 只测 CPU/构建 |
| `PERF-004 ManualVesselScale` | `CosmVessel` manual 路径已有；生成多船需要设置体相对状态 | 中 | 每艘船要进入 manual 且不立即转 rails；要控制 warp ≤4× |
| `PERF-005 SOITransitionStress` | `AdvanceRails` 已有重根路径；`SoiContinuity` 测试存在 | 中 | 需要可控的 SOI 边界起点；断言连续性 |
| `PERF-006 BackgroundTransferStress` | `CosmAutoTransferSmoke` 和 `Flight` 测试已有 | 中 | 扩展现有 smoke，不新写转移算法 |
| `PERF-008 PQSDynamicLODSweep` | 动态 LOD 已有；需要相机/轨道下降脚本 | 中 | 依赖渲染模式；避免只测 CPU |
| `PERF-009 OriginRebaseStress` | `EphemerisAndRebase` 已有 | 高 | 复用现有 rebase 不变量断言 |
| `PERF-010 ColonyBuildingScale` | `ColonyPlacement` 已有单建筑；批量放置需要库存/地块 | 中 | 不虚构居民 AI/资源网络 |
| `PERF-011 LongSessionSoak` | 没有现成入口 | 低/中 | 需要跨世界 Run 上下文；先做进程内长跑 |
| `PERF-012/013` | 资源网络/Agent 未完成 | 不做 | 等模块落地 |

---

## 11. 需要确认的决策

1. **分支点**：从当前 `feature/shared-world-eva` HEAD 建 `feature/performance-observability`，还是先合并/切换到 `main`？建议前者。
2. **报告 schema 与目录**：确认 `Saved/TestReports/Performance/<ScenarioId>/<RunId>/` 不与现有 `RunTests` 的 `Saved/TestReports/` 冲突；计划使用独立子目录。
3. **Perf 上下文生命周期**：确认使用 `UGameInstanceSubsystem` + 模块级 ticker，而不是 `UWorldSubsystem`，以支持跨 `OpenLevel`。
4. **GPU 指标**：第一阶段是否接受 `gpu_frame_ms=unavailable`（建议接受），还是要求先单独验证 RHI/Trace 路径？
5. **P0 是否包含 Colony**：建议 P0 只做 Time/Origin/Orbital/Vessel/PQS；Colony 放 P1，避免第一批改动过大。
6. **是否允许新增 `CosmCore` 的 `Json/JsonUtilities` 依赖**：导出需要，建议允许；不新建插件。

---

## 12. Phase 0 交付状态

- [x] 检查分支、HEAD、工作区。
- [x] 阅读 `README.md`、`Docs/ARCHITECTURE.md`、`Docs/Modules/README.md`、`Docs/RuntimeArchitectureDebugger.md`、`Tests/Stage0Baseline.md`。
- [x] 检查 6 个插件和游戏模块的 `Build.cs`/依赖。
- [x] 定位时间推进、轨道更新、SOI、Rails/Manual、PQS、Origin、殖民地入口。
- [x] 审查 `CosmArchTrace` 数据结构、锁、缓冲、开关、导出。
- [x] 检查 `RunTests.ps1`、`RunPackagedChecks.ps1`、`RunAutoTransferSmoke.ps1`、`BuildAndTest.ps1`、CI workflow。
- [x] 形成本报告与差异清单。
- [x] 基线 Editor 构建通过（放开 UBT 的 AppData 写权限后）。
- [x] Editor 自动化基线 58/58；玩法基线 17/17；Flight 3/3。
- [ ] AutoTransfer smoke 基线失败（既有问题，见 1.2）；需要单独决定是否修复。
- [x] 差异清单与 Phase 1 最小改动清单。
- [ ] 性能 API 设计与实现（Phase 1，待确认后开始）。