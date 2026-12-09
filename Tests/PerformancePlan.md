# CosmFoundry 性能测试计划

> 状态：Phase 1 可执行；Phase 2/3 待实施。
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
| PERF-001 | PackagedFrameBaseline | P0 | 既有路径保留 | `RunPackagedChecks.ps1` 的 600 帧/120 warmup/中位数/P95 不改 |
| PERF-001-WORLD-SMOKE | WorldSmoke | P0 | 已实现 | 真实 Entry 世界 3 秒，验证 Time/Origin/Orbital 链路 |
| PERF-002 | OrbitalRailsScale | P0 | 待实现 | 复用 `CosmSignalSatelliteStress` 的真实 AVessel 生成；埋点已就绪 |
| PERF-003 | TimeWarpRailsSweep | P0 | 待实现 | 1×/10×/100×/1000×/100000×，分离 requested/effective/measured |
| PERF-004 | ManualVesselScale | P1 | 待实现 | 多 Manual 船，warp ≤4×；埋点已就绪 |
| PERF-005 | SOITransitionStress | P1 | 待实现 | 边界穿越与连续性断言 |
| PERF-006 | BackgroundTransferStress | P1 | 阻塞 | 现有 AutoTransfer smoke 在当前分支失败（target=Ember） |
| PERF-007 | PQSFixedLODScale | P0 | 部分实现 | `PQSSmoke` 已覆盖 10km 动态 PQS；固定 LOD 扫描待实现 |
| PERF-008 | PQSDynamicLODSweep | P1 | 待实现 | 渲染/离屏模式 |
| PERF-009 | OriginRebaseStress | P1 | 待实现 | 复用 `EphemerisAndRebase` 不变量 |
| PERF-010 | ColonyBuildingScale | P1 | 待实现 | 只测已实现建筑/施工路径 |
| PERF-011 | LongSessionSoak | P1 | 待实现 | 需要跨世界 Run 上下文 |
| PERF-012 | ResourceNetworkStress | P2 | 不做 | 等资源系统 |
| PERF-013 | ColonyAgentStress | P2 | 不做 | 等 Agent/居民模拟 |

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
| `CosmFoundry.Baseline` | 17/17 通过 |
| `CosmFoundry.Performance.WorldSmoke` | 1/1 通过，生成报告 |

## 5. 已知基线问题

1. 玩法基线在本机出现过一次 `LandingAndEva` 地图重建时 exit -1；日志无测试断言失败，崩溃上下文为引擎 `GPU Scene Lights is stale`（`GPUScene.cpp:706`）的 ensure。原样重试 17/17 通过，判定为环境/引擎闪退，不是性能系统引入。后续 CI 需要重试策略或固定该引擎诊断。
2. `RunAutoTransferSmoke.ps1` 在当前分支失败：
   `CosmSmoke: AutoTransfer FAIL target=Ember phase=0 status=AUTO TRANSFER: OFF`。
   这是既有问题，不是性能系统引入；`PERF-006` 依赖它，实施前要先决定修复或降级。
3. `RunPackagedChecks.ps1` 仍把 `CosmFoundry.Baseline` 预期用例数写死为 14，当前源码是 17。性能测试不挂到 `Baseline` filter，避免扩大这个不一致。
4. 编辑器中 F10 `CosmArchTrace` 的根 operation 白名单不含 `Time/Origin/Orbit`；性能系统不依赖它来生成报告。

## 6. 下一阶段

1. Phase 2：Vessel、PQS、Colony 埋点。
2. Phase 3：`RunPerformanceTests.ps1` + JSON 场景 + 统一 RunId/元数据。
3. Phase 5：同机基线比较、阈值配置、CI 评估。
4. 文档：更新 `Docs/Modules/01_CoreFramework/{TESTS,STATUS}.md` 与 `02_PlanetTerrain`、`05_PhysicsSimulation`。