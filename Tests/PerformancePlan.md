# CosmFoundry 性能测试计划

> 首批 11 个场景、25 个运行点的验收记录见第 4 节。本轮新增 10 个真实渲染场景，见[专项测试与减面验证](../Docs/Performance/SPECIAL_SCENARIOS.md)。每次开测前须通过双监控窗口检查。
> 交接文档：[HANDOFF.md](../Docs/Performance/HANDOFF.md)
> 设计说明：[SYSTEM_DESIGN.md](../Docs/Performance/SYSTEM_DESIGN.md)
> 代码审查：[CODE_AUDIT.md](../Docs/Performance/CODE_AUDIT.md)

## 1. 当前可执行入口

```powershell
# 构建
.\Scripts\Build\Build.ps1 -Target CosmFoundryEditor -Configuration Development

# Perf API 单元测试（生命周期、线程、溢出、导出）
.\Scripts\Test\RunTests.ps1 -TestFilter CosmFoundry.Performance

# 真实世界 3 秒 smoke，导出报告
.\Scripts\Test\RunTests.ps1 -Game -TestFilter CosmFoundry.Performance.WorldSmoke
.\Scripts\Test\RunTests.ps1 -Game -TestFilter CosmFoundry.Performance.PQSSmoke

# 场景 runner
.\Scripts\Test\RunPerformanceTests.ps1 -Scenario PERF-000
.\Scripts\Test\RunPerformanceTests.ps1 -Scenario special -Iterations 1
.\Scripts\Test\RunPerformanceTests.ps1 -Scenario all -Iterations 3

# 基线 / 回归比较
.\Scripts\Test\NewPerformanceBaseline.ps1 -Scenario all -Runs 3 `
  -Thresholds .\Scripts\Test\Performance\Thresholds.json `
  -Output .\Tests\PerformanceBaselines\local.json
.\Scripts\Test\RunPerformanceTests.ps1 -Scenario PERF-003 `
  -Baseline .\Tests\PerformanceBaselines\local.json `
  -Thresholds .\Scripts\Test\Performance\Thresholds.json

# 既有正确性基线（不能回归）
.\Scripts\Test\RunTests.ps1 -TestFilter CosmFoundry
.\Scripts\Test\RunTests.ps1 -Game -TestFilter CosmFoundry.Baseline
.\Scripts\Test\RunTests.ps1 -Game -TestFilter CosmFoundry.Flight
```

报告目录：

```text
Saved/TestReports/Performance/<ScenarioId>/<RunId>/
  Summary.json
  Metadata.json
  Assertions.json
  Metrics.csv
  MetricSummary.csv
```

## 2. 测试 ID 与状态

| ID | 场景 | 优先级 | 状态 | 说明 |
|---|---|---|---|---|
| PERF-000 | WorldSmoke | P0 | 已实现 | 真实 Entry 世界 3 秒，验证 Time/Origin/Orbital/Vessel/PQS 链路；`PERF-001` 留给 packaged baseline |
| PERF-001 | PackagedFrameBaseline | P0 | 既有路径保留 | `RunPackagedChecks.ps1` 的 600 帧/120 warmup/中位数/P95 不改；本轮未重新打包 |
| PERF-002 | OrbitalRailsScale | P0 | 已实现（矩阵） | 1、10、50、100、500、10,000 条数据型轨道记录，分别输出批量传播耗时与近场 Actor 数量 |
| PERF-003 | TimeWarpRailsSweep | P0 | 已实现 | 1/10/100/1000/100000x；高倍率下 cap/effective 可观测 |
| PERF-004 | ManualVesselScale | P1 | 已实现（矩阵） | 1/10/50 艘 manual 船；由 runner variants 展开 |
| PERF-005 | SOITransitionStress | P1 | 已实现 | 120/240/480 m/s 进入 Dustmoon SOI，断言重根与有限状态 |
| PERF-006 | BackgroundTransferStress | P1 | 已实现 | 真实自动转移至 Dustmoon 捕获；fuel 14200 → 7521 kg |
| PERF-007 | PQSFixedLODScale | P0 | 已实现（矩阵） | 动态 + 固定 LOD 4/6；LOD 8+ 会生成过多 chunk，暂不作门禁 |
| PERF-008 | PQSDynamicLODSweep | P1 | 已实现（矩阵） | 100/50/10 km 下落，动态 LOD 变化 |
| PERF-009 | OriginRebaseStress | P1 | 已实现（矩阵） | 10/50/200 次阈值穿越 + 映射不变量 |
| PERF-010 | ColonyBuildingScale | P1 | 已实现（smoke） | 雷达殖民地 demo 后测量 build tick/建筑数 |
| PERF-011 | LongSessionSoak | P1 | 已实现（smoke） | 60 秒世界 soak；跨世界长会话仍待扩展 |
| PERF-014 | BackgroundSwarmNoSolve | P1 | 已实现（RB-P02，2026-12-24） | 10k 后台星群记录下真实手动 `AVessel` 无新增求解接触/约束行/求解迭代/活跃体；`manual_integration_ms` p95 ≤ 基线 +5%；导出 `PERF-014A/014` CSV/Summary，见 [T4 验证](../Docs/Verification/T4_RIGID_BODY_PERF_ROLLBACK_2026-12-24.md) |
| PERF-012 | SurfaceIdle | P0 | 已实现 | 主星静置，检查 PQS 和飞行休眠 |
| PERF-013 | ForestFlyover | P0 | 已实现 | 按当前种子找林地，以 140 m/s 在离地 70 m 处掠过 |
| PERF-014-entry | EntrySweep | P0 | 已实现 | 从 400 km 脚本回放到地面，命令行选择 PERF-014 |
| PERF-015 | Launch500 | P0 | 已实现 | 500 部件火箭点火、解锁和起飞 |
| PERF-016 | Stage500 | P0 | 已实现 | 500 部件飞行器分级并跟踪瞬时开销 |
| PERF-017 | SwarmMap | P0 | 已实现 | 10,000 颗卫星，全轨道显示并旋转地图 |
| PERF-018 | NodeScrub | P0 | 已实现 | 三段机动计划，连续调整首节点时间 |
| PERF-019 | Hangar10000 | P0 | 已实现 | 机库生成 10,000 个相连部件并反复选中 |
| PERF-020 | ShellZoom | P0 | 已实现 | 地图缩放往返，可固定原始网格对照 |
| PERF-021 | ViewCycle | P0 | 已实现 | 飞行、地图与机库循环，检查返回后的对象与内存 |

原先预留的资源网络和居民模拟尚无运行场景，后续分配独立编号。刚体星群基准保留 `PERF-014A` 和 `PERF-014`。再入测试使用 `PERF-014.json` 中的 `entry` 变体，基线和报告按 `PERF-014-entry` 识别。

## 3. 每个场景的最低要求

- 稳定 `scenario_id`、固定 seed、可重复的负载参数。
- `warmup_seconds` / `measure_seconds` / `iterations` 写入元数据。
- 性能指标 + 正确性断言同时存在。
- 失败时保留日志和报告，不伪造 PASS。
- 性能结果必须带机器、构建、RHI、分辨率、场景信息。

## 4. Phase 1 验收记录

| 检查 | 结果 |
|---|---|
| Editor 构建 | 通过 |
| `CosmFoundry.Performance` | 4/4 通过 |
| `CosmFoundry` 全量编辑器 | 62/62 通过 |
| `CosmFoundry.Baseline` | 17/17 通过（一次引擎 GPU Scene ensure 闪退后重试通过） |
| `CosmFoundry.Performance.WorldSmoke` | 1/1 通过，rails_update_count=6205 |
| `CosmFoundry.Performance.PQSSmoke` | 1/1 通过，quadtree/chunk build/collision 指标有值 |
| `CosmFoundry.Performance`（Game） | 2/2 通过 |
| `RunPerformanceTests.ps1 -Scenario PERF-000` | PASS，dropped=0 |
| `RunPerformanceTests.ps1 -Scenario PERF-002` | 1/10/50/100/500 records 全部 PASS |
| `RunPerformanceTests.ps1 -Scenario PERF-003` | 1/10/100/1000/100000× 全部 PASS（100000× cap 到 1000×） |
| `RunPerformanceTests.ps1 -Scenario PERF-004` | 1/10/50 manual 全部 PASS |
| `RunPerformanceTests.ps1 -Scenario PERF-005` | 120/240/480 m/s SOI 全部 PASS |
| `RunPerformanceTests.ps1 -Scenario PERF-006` | PASS，Dustmoon 捕获，fuel 14200 → 7521 kg |
| `RunPerformanceTests.ps1 -Scenario PERF-007` | dynamic + LOD4/6 全部 PASS |
| `RunPerformanceTests.ps1 -Scenario PERF-008` | 100/50/10 km 动态 LOD 全部 PASS |
| `RunPerformanceTests.ps1 -Scenario PERF-009` | 10/50/200 次 rebase 全部 PASS |
| `RunPerformanceTests.ps1 -Scenario PERF-010` | PASS |
| `RunPerformanceTests.ps1 -Scenario PERF-011` | PASS，60 s，125699 帧 |
| `CosmFoundry.Performance.BackgroundSwarmNoSolve`（PERF-014A/014） | 1/1 PASS：10,000 后台记录，`manual_integration_ms` p95 0.022702 → 0.019003 ms（预算 0.023837 ms），bodies/islands=1，contacts/rows/iters=0；见 [T4 验证](../Docs/Verification/T4_RIGID_BODY_PERF_ROLLBACK_2026-12-24.md) |
| `NewPerformanceBaseline.ps1` + `ComparePerformance.ps1` | 3 次基线 + 单次比较 PASS；合成 +50% 回归 FAIL；单次基线会因亚毫秒抖动误报，应使用 `-Runs 3` |
| `.github/workflows/performance.yml` | **PASS**：run `48301322485`，commit `6ffa0cd`；Build/API/PERF-003/Upload 全部 success |
| `ColonyPlacement`（单测） | PASS |

## 5. 已知基线问题

1. 玩法基线在本机出现过一次 `LandingAndEva` 地图重建时 exit -1；日志无测试断言失败，崩溃上下文为引擎 `GPU Scene Lights is stale`（`GPUScene.cpp:706`）的 ensure。原样重试 17/17 通过，判定为环境/引擎闪退，不是性能系统引入。后续 CI 需要重试策略或固定该引擎诊断。
2. `RunPackagedChecks.ps1` 仍把 `CosmFoundry.Baseline` 预期用例数写死为 14，当前源码是 17。性能测试不挂到 `Baseline` filter，避免扩大这个不一致。
3. 编辑器中 F10 `CosmArchTrace` 的根 operation 白名单不含 `Time/Origin/Orbit`；性能系统不依赖它来生成报告。

## 6. 下一阶段

1. 重跑 packaged 600 帧 baseline，确认既有路径与新报告链路兼容。
2. 在 self-hosted runner 上实测 `performance.yml` 与阈值稳定性。
3. 视需要扩展 PQS 固定 LOD 8（评估 chunk 数/内存）和 Colony 建筑数量阶梯。
4. 跨 `OpenLevel` 长会话 soak、peak memory、game/render thread/GPU 指标。
5. 更新模块 `TESTS.md/STATUS.md` 与 `Docs/README.md` 索引。
