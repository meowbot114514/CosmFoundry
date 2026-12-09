# CosmFoundry 性能监测系统设计与 Phase 1 说明

> 状态：Phase 1 已完成；Phase 2 的 Vessel 与 PQS 埋点已接入并通过编译/世界 smoke，Colony 与场景 runner 待做。
> 基线：`feature/performance-observability`（从 `79c17ef` 创建的工作分支）。
> 相关文档：[Phase 0 代码审查](CODE_AUDIT.md)、[性能测试计划](../../Tests/PerformancePlan.md)。

## 1. 目标与非目标

### 1.1 目标

在不改变模拟语义的前提下，提供一套可关闭、低开销、可导出的性能采集基础设施，回答：

- 帧时间、时间推进、轨道求解、SOI 查询和 Origin 更新的成本是多少？
- Rails 飞船/天体数量增加时，轨道更新成本如何变化？
- 时间倍率请求、有效倍率和实测倍率是否一致？
- 新提交是否造成可重复的性能回归？

### 1.2 非目标（Phase 1）

- 不引入 N-body、多人、网络压测、云端遥测。
- 不替换 Unreal Insights、CSV Profiler 或 `CosmArchTrace`。
- 不修改世界存档 schema（当前仍为 5）。
- 不承诺跨机器的固定 FPS/耗时阈值。
- 不在 Phase 1 实现 PQS/Vessel/Colony 的完整场景矩阵（见第 9 节）。

## 2. 架构

```text
Game / Automation
  └── CosmFoundry.Performance.* tests + WorldSmoke
        │ BeginRun / EndRun / AddAssertion / Export
        ▼
CosmCore / Performance
  ├── CosmPerfTypes.h        报告与指标数据结构
  ├── CosmPerf.h/.cpp        API、注册表、线程本地缓冲、聚合、帧采样
  └── CosmPerfExport.cpp     JSON / CSV 导出
        ▲
        │ FCosmPerfDurationScope / AddCounter / SetGauge / AddEvent
        ├── UCosmTimeSubsystem     requested/effective/measured warp、advance cost
        ├── UCosmOriginSubsystem   frame drag、rebase
        ├── UCosmOrbitSubsystem    body/Kepler/SOI/ephemeris
        └── CosmKepler             SolveState / StateToElements

现有 CosmArchTrace：保留调用树/诊断职责，不复制成第二套调用树。
UE 原生 Insights/CSV：保留引擎级 Trace 职责。
```

`CosmCore` 不依赖任何领域插件或游戏层；领域插件只上报指标，不写文件、不建数据库。

## 3. 数据模型

### 3.1 Run 元数据

`FCosmPerfRunMetadata` 包含：

- `schema_version`、`run_id`、`scenario_id`
- `git_commit`、`git_branch`（可通过 `-CosmPerfGitCommit=` / `COSM_GIT_COMMIT` 注入；C++ 不会猜测）
- `build_configuration`、`engine_version`、`platform`
- `cpu_name`、`physical_cores`、`logical_cores`、`ram_total_mb`
- `gpu_name`、`rhi`（GPU 名称当前留空；`gpu_frame_time_available=false`）
- `resolution_x/y`、`map_or_world`、`seed`
- `start_utc`、`warmup_seconds`、`measure_seconds`、`iterations`
- `warmup_frames`、`measured_frames`
- `mode`、`gpu_frame_time_available`

取不到的硬件字段留空或 0，并保持 `gpu_frame_time_available=false`；不伪造。

### 3.2 指标类型

| 类型 | 用途 | 存储 |
|---|---|---|
| `Counter` | 累计次数，如 Kepler 求解次数 | 原子 count/sum/last |
| `Gauge` | 当前值，如 body count、warp rate | 原子 count/last/min/max |
| `Duration` | 操作耗时，如 `advance_cost_ms` | 原子 count/sum/min/max + 有界分布样本 |
| `Event` | 离散事件，如 rebase | 原子 count + 有界事件记录 |

`FCosmPerfMetricSummary` 暴露 `count/sum/min/mean/median/p95/p99/max/last/retained/dropped/unit/category/type`。

### 3.3 帧样本

`FCosmPerfSample`：`frame_index`、`wall_time_seconds`、`universe_time_seconds`、`frame_time_ms`、`game_thread_ms`、`render_thread_ms`、`gpu_frame_ms`、`memory_mb`。

Phase 1 只有 `frame_time_ms` 和 `memory_mb` 可用；`game_thread_ms`、`render_thread_ms`、`gpu_frame_ms` 为 `-1`（unavailable），在报告中明确标记。不能用 GPU utilization 冒充 GPU frame time。

## 4. 开销与缓冲策略

### 4.1 模式

| 模式 | 采集 | 默认 |
|---|---|---|
| `Off` | 不采集；所有 API 早退 | 普通运行 |
| `Counters` | 计数器、Gauge、帧样本、关键 Duration/Event | 性能测试默认 |
| `Trace` | Counters + 更详细的 Duration/Event（由调用点决定） | 定位问题 |

`BeginRun` 使用元数据里的 `mode`；`SetMode`/`CosmPerfMode` 可运行时切换。`Off` 下 `RegisterMetric` 仍可注册，但记录 API 不写任何数据。

### 4.2 热路径

- 计数器/Gauge：原子 count/sum/last/min/max，不写缓冲区。
- Duration/Event：写线程本地的固定大小 ring（65536 条），无锁、无分配、无字符串。
- Duration 分布采用确定性降采样：每个指标最多保留约 2K~10K 个样本，stride 随调用次数翻倍；`count/sum/min/max` 仍精确。
- Event 不降采样；超过 ring 容量才丢，并计入 `dropped_samples`。
- 每帧只由模块级 `FTickableGameObject` 采样一次帧时间；每 30 帧采样一次进程内存。
- 文件写入只在 `Export()`；每帧不写 JSON/CSV、不 `UE_LOG`。

### 4.3 并发与导出

- 线程本地 ring 用 `ActiveWriters` 计数；`EndRun` 先关闭 `bAccepting`，等待所有 writer 退出，再聚合。
- 指标注册使用 `RegistryLock`；注册后通过固定数组 + 原子 `NumMetrics` 发布，热路径无需锁。
- `EndRun` 后的 `FCosmPerfRunReport` 不可变；`Export` 只读该报告。
- 缓冲区满时：Duration 由降采样控制，Event 丢弃并累计；报告 `result` 变为 `WARNING`，同时写 `dropped_samples`。

## 5. Phase 1 已接入指标

### 5.1 Core.Time

```text
cosm.core.time.requested_warp_ratio      gauge   ratio
cosm.core.time.effective_warp_ratio      gauge   ratio
cosm.core.time.measured_warp_ratio       gauge   ratio
cosm.core.time.warp_cap_ratio            gauge   ratio
cosm.core.time.warp_locked               gauge   bool
cosm.core.time.real_delta_ms             gauge   ms
cosm.core.time.universe_delta_s          gauge   s
cosm.core.time.universe_time_s           gauge   s
cosm.core.time.step_count                counter count
cosm.core.time.advance_cost_ms           duration ms
cosm.core.time.jump_count                counter count
cosm.core.time.lock_change_count         counter count
cosm.core.time.cap_change_count          counter count
```

`measured_warp_ratio = universe_delta / real_delta`；`SetUniverseTime` 会记 `jump_count`，不会被当作高倍率性能。

### 5.2 Core.Origin

```text
cosm.core.origin.frame_drag_ms           duration ms
cosm.core.origin.last_frame_drag_m       gauge    m
cosm.core.origin.rebase_count            gauge    count
cosm.core.origin.rebase_ms               duration ms
cosm.core.origin.rebase_event            event    event
cosm.core.origin.rebase_rejected_count   counter  count
```

埋点不改变 frame drag / rebase 的调用顺序。

### 5.3 Orbital

```text
cosm.orbital.body_count                  gauge    count
cosm.orbital.register_body_count         counter  count
cosm.orbital.ephemeris_update_count      counter  count
cosm.orbital.ephemeris_update_ms         duration ms
cosm.orbital.resolve_all_ms              duration ms
cosm.orbital.soi_query_count             counter  count
cosm.orbital.soi_query_ms                duration ms
cosm.orbital.ephemeris_query_count       counter  count
cosm.orbital.update_positions_count      counter  count
cosm.orbital.update_positions_ms         duration ms
cosm.orbital.kepler_solve_count          counter  count
cosm.orbital.kepler_solve_ms             duration ms
cosm.orbital.state_to_elements_count     counter  count
cosm.orbital.state_to_elements_ms        duration ms
```

Kepler/SOI 埋点位于现有 `COSM_ARCH_SCOPE` 同一层，不新增调用层级。

### 5.4 Vessel

```text
cosm.vessel.tick_ms                    duration ms
cosm.vessel.tick_count                 counter  count
cosm.vessel.rails_update_ms            duration ms
cosm.vessel.rails_update_count         counter  count
cosm.vessel.manual_integration_ms      duration ms
cosm.vessel.manual_integration_count   counter  count
cosm.vessel.manual_substeps            counter  count
cosm.vessel.sas_update_ms              duration ms
cosm.vessel.sas_update_count           counter  count
cosm.vessel.stage_event_count          counter  count
cosm.vessel.mode_transition_count      counter  count
cosm.vessel.mode_rails_event           event    event
cosm.vessel.mode_manual_event          event    event
```

`UCosmVesselSimulationSubsystem` 提供数据型 swarm 与全局计数：

```text
cosm.vessel.total_count         gauge count
cosm.vessel.rails_count         gauge count
cosm.vessel.manual_count        gauge count
cosm.vessel.sleeping_count      gauge count
cosm.vessel.part_count          gauge count
cosm.vessel.record_count        gauge count
cosm.vessel.active_actor_count  gauge count
cosm.vessel.swarm_update_ms     duration ms
cosm.vessel.swarm_update_count  counter count
cosm.vessel.promotion_ms        duration ms
cosm.vessel.promotion_count     counter count
cosm.vessel.swarm_renderer_ms   duration ms
cosm.vessel.add_record_count    counter count
cosm.vessel.clear_stress_count  counter count
```

全局计数由已有子系统每 1 秒遍历一次 `AVessel` 得到；不会在每艘船的 Tick 里遍历全局容器。模式切换事件按“上一帧 rails 状态”比较，避免在每处 `bOnRails` 赋值点重复埋点。

### 5.5 Planetary / PQS

```text
cosm.planetary.pqs.tick_ms                duration ms
cosm.planetary.pqs.tick_count             counter  count
cosm.planetary.pqs.quadtree_ms            duration ms
cosm.planetary.pqs.build_queue_ms         duration ms
cosm.planetary.pqs.chunk_build_count      counter  count
cosm.planetary.pqs.chunk_build_ms         duration ms
cosm.planetary.pqs.chunk_upload_ms        duration ms
cosm.planetary.pqs.collision_build_count  counter  count
cosm.planetary.pqs.collision_build_ms     duration ms
cosm.planetary.pqs.neighbor_check_count   counter  count
cosm.planetary.pqs.neighbor_rebuild_count counter  count
cosm.planetary.pqs.neighbor_rebuild_ms    duration ms
cosm.planetary.pqs.evict_count            counter  count
cosm.planetary.pqs.visible_chunks         gauge    count
cosm.planetary.pqs.display_leaves         gauge    count
cosm.planetary.pqs.pending_builds         gauge    count
cosm.planetary.pqs.build_queue            gauge    count
cosm.planetary.pqs.fixed_lod_change_count counter  count
```

- `chunk_build_ms` 在 worker 线程测量，结果存入 `FCosmChunkBuildResult::BuildMs`，上传时由游戏线程记录；worker 不直接写全局指标。
- `visible_chunks` 每 300 帧采样一次，避免每帧遍历 `Chunks`；`display_leaves`/`pending_builds`/`build_queue` 每帧只读容器长度。
- `collision_build_count` 和 `evict_count` 只统计实际执行/淘汰的数量，不统计提前返回。
- 不改变 PQS 的 tick group、异步预算、邻居重建条件或碰撞一致性。

## 6. 使用方式

### 6.1 C++

```cpp
#include "Performance/CosmPerf.h"

FCosmPerfRunMetadata Metadata;
Metadata.ScenarioId = TEXT("PERF-002");
Metadata.Mode = ECosmPerfMode::Counters;
Metadata.Seed = 20261209;
Metadata.WarmupSeconds = 10.0;
Metadata.MeasureSeconds = 30.0;
Metadata.Iterations = 5;

if (CosmPerf::BeginRun(Metadata))
{
    // ... run the scenario ...
    CosmPerf::AddAssertion(TEXT("finite_state"), true, TEXT(""));
    CosmPerf::EndRun();

    FString Error;
    CosmPerf::Export(FString(), Error);
}
```

高频路径缓存 handle：

```cpp
static const auto Metric = CosmPerf::RegisterMetric(
    TEXT("cosm.vessel.manual_step_count"),
    ECosmPerfMetricType::Counter, TEXT("count"), TEXT("Vessel"));
CosmPerf::AddCounter(Metric);
```

耗时 scope：

```cpp
COSM_PERF_SCOPE(GetOrbitPerfMetrics().UpdatePositionsMs);
```

### 6.2 控制台

```text
CosmPerfMode <0|1|2>      Off / Counters / Trace
CosmPerfStatus            打印当前 run 状态
CosmPerfExport [Dir]      导出最后一次完成的 run
```

### 6.3 自动化测试

```powershell
.\Scripts\Test\RunTests.ps1 -TestFilter CosmFoundry.Performance
.\Scripts\Test\RunTests.ps1 -Game -TestFilter CosmFoundry.Performance.WorldSmoke
```

`WorldSmoke` 在真实 `/Engine/Maps/Entry` 游戏中开始 Run、采集 3 秒、结束并导出。报告写入：

```text
Saved/TestReports/Performance/PERF-001-WORLD-SMOKE/<RunId>/
  Metadata.json
  Summary.json
  Assertions.json
  Metrics.csv
  MetricSummary.csv
```

## 7. 报告格式

- `Summary.json`：元数据、`result`、`sample`、`metrics`、`assertions`、`warnings`、`dropped_samples`。
- `Metadata.json`：完整运行元数据。
- `Assertions.json`：断言数组。
- `Metrics.csv`：长表，列固定为
  `run_id,scenario_id,sample_index,frame_index,wall_time_seconds,universe_time_seconds,metric_name,metric_value,unit,category`。
- `MetricSummary.csv`：每个指标的聚合，含 `retained`/`dropped`。

`result` 规则：任一断言失败 → `FAIL`；有 warning/丢样 → `WARNING`；否则 `PASS`。

## 8. 验证结果（2026-12-09）

| 检查 | 结果 |
|---|---|
| `Build.ps1 -Target CosmFoundryEditor -Configuration Development` | 通过（受并发工作区影响时单独记录） |
| `RunTests.ps1 -TestFilter CosmFoundry.Performance` | 4/4 通过 |
| `RunTests.ps1 -TestFilter CosmFoundry` | 62/62 通过（含 4 项 Perf） |
| `RunTests.ps1 -Game -TestFilter CosmFoundry.Baseline` | 17/17 通过 |
| `RunTests.ps1 -Game -TestFilter CosmFoundry.Performance.WorldSmoke` | 1/1 通过，生成报告 |
| `RunTests.ps1 -Game -TestFilter CosmFoundry.Performance.PQSSmoke` | 1/1 通过，生成报告 |
| `RunTests.ps1 -Game -TestFilter CosmFoundry.Performance` | 2/2 通过（WorldSmoke + PQSSmoke） |
| 玩法基线第一次尝试 | 进程在 `LandingAndEva` 地图重建时以 exit -1 结束；日志无测试失败，属于引擎 `GPU Scene Lights is stale` 的已知诊断/闪退，重试通过 |

WorldSmoke 最新报告（`PERF-001-WORLD-SMOKE-20261209-071015-002`）：`result=PASS`、`dropped_samples=0`、6205 帧，`rails_update_count=6205`，说明 rails 路径已被实际测量。

PQS smoke 最新报告（`PERF-007-PQS-SMOKE-20261209-071007-001`）：`result=PASS`、`dropped_samples=0`、1897 帧。关键指标：

```text
pqs.tick_ms             count 9355
pqs.quadtree_ms         count 1897, mean 3.27 ms
pqs.chunk_build_count   755
pqs.chunk_build_ms      755, mean 3.0 ms
pqs.collision_build_count 359
pqs.neighbor_check_count 34431（修正后只统计实际邻居查询）
pqs.visible_chunks      669（1 Hz 采样）
pqs.display_leaves      687
```

这些数字只用于证明链路可用，不作为跨机器门槛。

这些数字只用于证明链路可用，不作为跨机器门槛。

## 9. 已知限制

1. `game_thread_ms` / `render_thread_ms` / `gpu_frame_ms` 当前为 unavailable；GPU 时间来源未验证，不能填猜测值。
2. 没有独立场景 JSON/runner；目前用自动化测试和 `WorldSmoke` 验证。Phase 3 再实现 `RunPerformanceTests.ps1` 与场景配置。
3. Colony 埋点尚未接入（Phase 2 后续批次）；Vessel/PQS 已接入，但还没有对应的大规模专用场景。
4. `git_commit`/`git_branch` 需要由脚本或环境变量注入；C++ 不读取 `.git`。
5. 报告 schema 为 1，尚未做历史基线比较器。
6. 世界存档 schema 未改变（仍为 5）；性能报告 schema 独立。
7. 报告中的 `dropped_samples` 只在 Event ring 溢出时出现；Duration 降采样不算丢样，但会反映在 `retained` 小于 `count`。

## 10. 下一阶段

1. Vessel：Rails/Manual 数量、积分子步、Aero/SAS 耗时、模式/分级事件。
2. PQS：visible chunks、pending builds、chunk build/upload/collision/neighbor rebuild、LOD 转变。
3. Colony：建筑数、放置耗时、施工完成事件；不虚构居民 AI/资源网络。
4. `RunPerformanceTests.ps1` + `Scripts/Test/Performance/Scenarios/*.json`。
5. 基线比较器与 PASS/WARNING/FAIL 阈值配置。
6. 报告关联 `git_commit`/`run_id`，并评估 CI 机器是否具备 UE 5.8/渲染能力。