# CosmFoundry 性能监测系统设计与 Phase 1 说明

> 交接摘要、当前状态与未完成项见 [HANDOFF.md](HANDOFF.md)。
> 状态：Phase 1/2 已完成；Time/Origin/Orbital/Vessel/PQS/Colony 埋点均已接入；runner、variants、同机基线与回归比较器已可用；CI `Performance Smoke` run `48301322485` 通过。
> 基线：`feature/performance-observability`（从 `79c17ef` 创建，已合并到 `main`）。
> 相关文档：[Phase 0 代码审查](CODE_AUDIT.md)、[性能测试计划](../../Tests/PerformancePlan.md)、[CI 实测](CI.md)。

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
- Duration/Event：写线程本地的固定大小 ring（131072 条），无锁、无分配、无字符串。
- Duration 分布采用确定性降采样：每个指标最多保留约 1K~5K 个样本，stride 随调用次数翻倍；`count/sum/min/max` 仍精确。131072 容量是为 100 条 rail records、约 5 秒高帧率场景校准的；更长的 soak 需要继续观察 `dropped_samples`。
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

力学核心（S12 P0）在每个手动积分步上报当步权威力账本的规模与合计，供 `ManualScale` 等性能场景和飞行监测核对：

```text
cosm.physics.ledger_rows         gauge rows
cosm.physics.ledger_force_n      gauge N
cosm.physics.ledger_torque_nm    gauge N*m
cosm.physics.contact_impulse_ns  gauge Ns
cosm.physics.contact_legs        gauge count
cosm.physics.max_joint_utilization gauge ratio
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

### 5.6 Colony

```text
cosm.colony.build.tick_ms                       duration ms
cosm.colony.build.tick_count                    counter  count
cosm.colony.build.building_count                gauge    count
cosm.colony.build.placement_ms                  duration ms
cosm.colony.build.placement_count               counter  count
cosm.colony.build.placement_failed_count        counter  count
cosm.colony.build.construction_complete_count   counter  count
cosm.colony.build.construction_complete_event   event    event
```

只测已实现的建筑放置/施工路径；不包含居民 AI、寻路或完整资源网络。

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

### 6.3 自动化测试与场景 runner

```powershell
.\Scripts\Test\RunTests.ps1 -TestFilter CosmFoundry.Performance
.\Scripts\Test\RunTests.ps1 -Game -TestFilter CosmFoundry.Performance.WorldSmoke
.\Scripts\Test\RunTests.ps1 -Game -TestFilter CosmFoundry.Performance.PQSSmoke

# 场景 runner（JSON 配置）
.\Scripts\Test\RunPerformanceTests.ps1 -Scenario PERF-001
.\Scripts\Test\RunPerformanceTests.ps1 -Scenario all -Iterations 3
```

场景配置位于 `Scripts/Test/Performance/Scenarios/`，说明见
`Scripts/Test/Performance/README.md`。Runner 会注入 Git commit/branch、
scenario id、seed、clock mode、frame cap 和 measure 秒数，并检查
`TEST COMPLETE. EXIT CODE: 0`。

场景支持 `variants` 矩阵，例如：

```json
"variants": [
  { "id": "n1", "arguments": [ "-CosmPerfVesselCount=1" ] },
  { "id": "n10", "arguments": [ "-CosmPerfVesselCount=10" ] }
]
```

每个 variant 生成独立场景 ID（如 `PERF-002-n10`）和独立报告，便于逐级比较。

### 6.4 基线与回归比较

```powershell
# 从最近的报告生成同机基线（默认每个场景取最近 3 次）
.\Scripts\Test\NewPerformanceBaseline.ps1 `
  -Scenario all -Runs 3 `
  -Thresholds .\Scripts\Test\Performance\Thresholds.json `
  -Output .\Tests\PerformanceBaselines\local.json

# 跑场景并立即比较
.\Scripts\Test\RunPerformanceTests.ps1 `
  -Scenario PERF-003 `
  -Baseline .\Tests\PerformanceBaselines\local.json `
  -Thresholds .\Scripts\Test\Performance\Thresholds.json
```

比较器只比较同一场景、同一指标，默认使用 P95；`lower` 指标变差为回归，
`higher` 指标下降为回归。输出 `Compare-*.json` 和退出码；基线机器与当前机器
不一致时至少给出 WARNING。阈值配置见
`Scripts/Test/Performance/Thresholds.json`。

基线至少要取 3 次运行的**中位数**；单次基线会被亚毫秒级抖动放大（例如
`pqs.tick_ms` 从 0.0001 到 0.0002 就是 100%）。比较器默认跳过基线 P95 低于
0.01 ms 的指标；需要更严的阈值时在 `Thresholds.json` 中按指标覆盖
`warning_relative` / `fail_relative` / `min_absolute`。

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
| `RunPerformanceTests.ps1 -Scenario PERF-001` | PASS，dropped=0 |
| `RunPerformanceTests.ps1 -Scenario PERF-002` | PASS，100 records，dropped=0 |
| `RunPerformanceTests.ps1 -Scenario PERF-007` | PASS，dropped=0 |
| `RunPerformanceTests.ps1 -Scenario PERF-003` | PASS，1x/10x/100x/1000x 的 requested/effective/measured 一致 |
| `RunPerformanceTests.ps1 -Scenario PERF-004` | PASS，10 个 manual 船 |
| `RunPerformanceTests.ps1 -Scenario PERF-009` | PASS，10 次 rebase 断言 |
| `RunPerformanceTests.ps1 -Scenario all`（单点 smoke） | 6/6 PASS，dropped=0（`Runner-20261209-170729.csv`） |
| `RunPerformanceTests.ps1` variant 矩阵 | PERF-002 5/5、PERF-004 3/3、PERF-005 3/3、PERF-007 3/3、PERF-008 3/3、PERF-009 3/3 全部 PASS |
| `RunPerformanceTests.ps1 -Scenario PERF-006` | PASS，Dustmoon 捕获，fuel 14200 → 7521 kg |
| `RunPerformanceTests.ps1 -Scenario PERF-003`（5 倍率） | PASS，100000× requested，effective/measured 被 cap 到 1000× |
| `RunPerformanceTests.ps1 -Scenario PERF-000` | PASS，dropped=0（WorldSmoke 更名） |
| `RunPerformanceTests.ps1 -Scenario PERF-011` | PASS，60.0 s soak，125699 帧，dropped=0 |
| `CosmFoundry.Performance.SOITransition` | 1/1 PASS（120 m/s 进入 Dustmoon SOI） |
| `CosmFoundry.Performance.ColonyScale` | 1/1 PASS（雷达殖民地建筑） |
| `NewPerformanceBaseline.ps1` + `ComparePerformance.ps1` | 自身对比 PASS；合成 +50% `rebase_ms` 被判定 FAIL |
| GitHub Actions `performance.yml` | **PASS**：run [48301322485](https://github.com/meowbot114514/CosmFoundry/actions/runs/48301322485)，commit `6ffa0cd`；Build/API/PERF-003/上传全部 success |
| 玩法基线重试 | 17/17 通过；仍偶尔受引擎 `GPU Scene Lights is stale` ensure 影响，需要 CI 重试策略 |

最新 runner 报告：

| 场景 | RunId | 帧数 | 关键值 |
|---|---|---|---|
| PERF-000 | `PERF-000-20261209-101328-001` | 6730 | WorldSmoke，`rails_update_count` 与帧数一致 |
| PERF-001 | 外部 `RunPackagedChecks.ps1` | - | PackagedFrameBaseline；本轮未重新打包 |
| PERF-002 | `PERF-002-n500-20261209-111143-001` | - | 1/10/50/100/500 records 全部 PASS |
| PERF-003 | `PERF-003-20261209-114748-001` | - | 1/10/100/1000/100000×；100000× 被 cap 到 1000× |
| PERF-004 | `PERF-004-n50-20261209-111447-001` | - | 1/10/50 manual 船全部 PASS |
| PERF-005 | `PERF-005-v480-20261209-113806-001` | - | 120/240/480 m/s 进入 Dustmoon SOI 全部 PASS |
| PERF-006 | `PERF-006-20261209-114246-001` | - | 后台转移到 Dustmoon，fuel 14200 → 7521 kg |
| PERF-007 | `PERF-007-lod6-20261209-114642-001` | - | dynamic + LOD4/6 全部 PASS |
| PERF-008 | `PERF-008-alt10-20261209-113432-001` | - | 100/50/10 km 动态 LOD 全部 PASS |
| PERF-009 | `PERF-009-n200-20261209-110640-001` | - | 10/50/200 次 rebase 全部 PASS |
| PERF-010 | `PERF-010-20261209-102752-001` | - | 雷达殖民地建筑，build tick/建筑数有值 |
| PERF-011 | `PERF-011-20261209-101114-001` | 125699 | 60 s soak，dropped=0 |

这些数字只用于证明链路可用，不作为跨机器门槛。

## 9. 已知限制

1. `game_thread_ms` / `render_thread_ms` / `gpu_frame_ms` 当前为 unavailable；GPU 时间来源未验证，不能填猜测值。
2. `PERF-001 PackagedFrameBaseline` 仍由既有 `RunPackagedChecks.ps1` 承担，本轮没有重新打包/重跑；runner 的 `PERF-000` 是 WorldSmoke，不能替代 600 帧 packaged baseline。
3. `PERF-006` 已完成一次真实转移（43 s，fuel 14200 → 7521 kg）；后台换船/长时间转移仍需单独压力场景。
4. `PERF-007` 固定 LOD 只覆盖 4/6；LOD 10/12 在 10 km 下会产生过多 chunk，当前不作为门禁。
5. `PERF-010` 是雷达殖民地 smoke，不是建筑数量阶梯；`PERF-011` 是 60 秒进程内 soak，尚未验证跨 `OpenLevel` 的长会话连续性。
6. `PERF-012/013` 仍等资源系统/Agent 模块。
7. 回归比较器已实现，基线是机器本地文件；CI workflow 已在 self-hosted runner 上通过（run `48301322485`），但阈值仍只在单机单场景上验证，尚未做多机校准。
8. 报告 schema 为 1；`git_commit`/`git_branch` 由 runner 注入，C++ 不读取 `.git`。
9. 世界存档 schema 未改变（仍为 5）；性能报告 schema 独立。
10. `dropped_samples` 只反映 Event ring 溢出；Duration 降采样不算丢样，但 `retained` 会小于 `count`。

## 10. 下一阶段

1. 重跑 packaged 600 帧 baseline，确认既有路径与新报告链路兼容。
2. 在 self-hosted runner 上运行 `performance.yml`，校准 CI 阈值/重试策略。
3. 视需要扩展 PQS 固定 LOD 8（需评估 chunk 数量/内存）和 Colony 建筑数量阶梯。
4. 跨 `OpenLevel` 长会话 soak、peak memory、game/render thread/GPU 指标。
5. 更新模块 `TESTS.md/STATUS.md` 与 `Docs/README.md` 索引。