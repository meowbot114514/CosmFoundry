# T4 刚体性能断言与统一回滚矩阵验证（2026-12-24）

> 范围：按[刚体物理测试设计](../Design/RIGID_BODY_TEST_DESIGN.md) T4 阶段实现 RB-P02 10k 后台 Swarm 无求解性能断言（`CosmFoundry.Performance.BackgroundSwarmNoSolve`，性能场景 ID `PERF-014A/PERF-014`）与 `CosmPerf` 活跃物理体/岛指标，补齐 `RunRigidBodyRollback.ps1` 统一回滚矩阵（`FixedStep=0`、`Solver=0`、`DamageWindow=0` 及基线对照），并完成最终全量回归、CSV/报告与文档更新。
> 关联：[T1 验证](T1_RIGID_BODY_CORE_TESTS_2026-12-24.md)、[T2 验证](T2_RIGID_BODY_GAMEPLAY_2026-12-24.md)、[T3 验证](T3_RIGID_BODY_LAB_2026-12-24.md)、[S27 验证](S27_DAMAGE_FRACTURE_HANDOFF_PERSISTENCE_2026-12-23.md)。
> 结论：**通过**（RB-P02 1/1 PASS 且 p95 优于 +5% 预算；统一回滚矩阵 4/4 行、8/8 + 2/2 + 2/2 + 6/6 全 PASS；最终全量回归见第 4 节）。

## 1. 实现摘要

### 1.1 活跃物理体/岛 `CosmPerf` 指标（`Plugins/CosmVessel/Source/CosmVessel/Private/CosmVesselActor.cpp`）

- `FVesselPerfMetrics` 新增两个 `Gauge`（`count`，`Physics` 类别）：
  - `cosm.physics.bodies`
  - `cosm.physics.islands`
- 在 `AVessel::IntegrateManualFlight` 入口（与 `manual_integration_ms` 同一作用域）仅对实际进入手动积分的活跃船体设置 `bodies=1`、`islands=1`；后台 Swarm 记录不是 `AVessel` Actor，不会调用手动积分，因此不增加上述计数。
- `contacts`、`constraint_rows`、`solver_iterations` 沿用单刚体路径既有 Gauge 值（无接触/无求解行时保持 0），与后台记录数量解耦；不改变默认玩法物理行为或公共 API。

### 1.2 RB-P02 `CosmFoundry.Performance.BackgroundSwarmNoSolve`（`Source/CosmFoundry/Private/Tests/CosmPerformanceScenarios.cpp`）

- 场景步骤：
  1. 在真实游戏世界生成一艘真实 `AVessel`（火箭样船、Foundry-1 低轨圆轨道），`ToggleManual()` 离开 rails 进入手动飞行。
  2. 运行 `PERF-014A` 基线采样（默认 4 s，可用 `-CosmPerfMeasureSeconds=` 覆盖），记录 `manual_integration_ms` 与物理 Gauge；导出 `Saved/TestReports/Performance/PERF-014A/<RunId>/{Metrics,MetricSummary}.csv`、`Summary.json` 等。
  3. 通过 `ACosmPlayerController::CosmSignalSatelliteStress(10000)` 创建 **10,000** 条后台星群记录（非 Actor），断言记录数为 10000 且 `AVessel` Actor 总数保持不变。
  4. 运行 `PERF-014` 后台 Swarm 采样（默认 4 s），断言：
     - 样本数 > 0；
     - `contacts`、`constraint_rows`、`solver_iterations` 均不超过基线 `+0.01`（实测两边均为 0）；
     - `bodies > 0 && bodies <= baseline + 0.01`，`islands > 0 && islands <= baseline + 0.01`（仅活跃手动船计 1）；
     - 后台 Swarm 后 `AVessel` Actor 数不变；
     - `manual_integration_ms` 的 `p95 <= baseline.p95 * 1.05 + 1e-6`。
  5. 清理：销毁测试船并调用 `ClearStressRecords()` 清除 10k 记录，避免污染后续测试。
- 命名使用新场景 ID `PERF-014A/PERF-014`（`PERF-011` 已分配给既有 `LongSessionSoak`，不冲突）；CSV 已归档：[基线 PERF-014A](T4_PERF-014A_MetricSummary.csv)、[Swarm PERF-014](T4_PERF-014_MetricSummary.csv)。

### 1.3 统一回滚脚本 `Scripts/Test/RunRigidBodyRollback.ps1`

- 参数：`-EngineRoot`、`-BuildFirst`。
- 四行矩阵（每一步独立进程/日志；失败复制 `Saved/Logs/RigidBodyRollback-failure-<stamp>.log` 并以非零退出）：
  1. 基线：`FixedStep=1, Solver=1, DamageWindow=1`（不传 CVar），8 项 = `Landing.PadStability` + `Landing.FourLegSupport` + `Landing.HardContact` + `Landing.RepeatImpact` + `LocalFracture` + `BraceRetainsBranch` + `FractureFleetRoundTrip` + `StructuralLoads`。
  2. `-Cvar "cosm.RigidBody.FixedStep 0"`：`Landing.PadStability+Landing.FourLegSupport`（2 项）。
  3. `-Cvar "cosm.RigidBody.Solver 0"`：`Landing.PadStability+Landing.FourLegSupport`（2 项）。
  4. `-Cvar "cosm.RigidBody.DamageWindow 0"`：`HardContact+RepeatImpact+LocalFracture+BraceRetainsBranch+FractureFleetRoundTrip+StructuralLoads`（6 项，覆盖 RB-D13 全量损伤/断裂测试）。
- 脚本校验每行 `TESTS PASSED: N` 的 N 与预期一致（8/2/2/6），并在汇总日志记录每行 `GameplayTests-*.log` 文件名。

## 2. RB-P02 实测结果

- 测试日志：`Saved\Logs\GameplayTests-20261224-031356.log`（`CosmFoundry.Performance.BackgroundSwarmNoSolve` 1/1 PASS）。
- 关键日志行：
  `PERF-014 BackgroundSwarmNoSolve: records=10000 actors=2->2 baseline(mean=0.01254 p95=0.02270 p99=0.03050 n=29092 bodies=1 islands=1 contacts=0 rows=0 iters=0) swarm(mean=0.01169 p95=0.01900 p99=0.02700 n=14520 bodies=1 islands=1 contacts=0 rows=0 iters=0) p95Budget=0.02384`
- 报告目录：
  - 基线 `PERF-014A-20261223-191412-001`：`Saved\TestReports\Performance\PERF-014A\PERF-014A-20261223-191412-001\`
  - Swarm `PERF-014-20261223-191416-002`：`Saved\TestReports\Performance\PERF-014\PERF-014-20261223-191416-002\`

| 指标 | 基线（无后台） | 10k 后台 Swarm | 判据 | 结果 |
|---|---:|---:|---|---|
| 后台星群记录 | 0 | 10000 | 实际创建 10000 条非 Actor 记录 | PASS |
| `AVessel` Actor 数 | 2 | 2 | 不新增 Actor | PASS |
| `manual_integration_ms` count | 29092 | 14520 | >0 | PASS |
| mean ms | 0.012540 | 0.011692 | — | — |
| median ms | 0.009298 | 0.009403 | — | — |
| p95 ms | 0.022702 | 0.019003 | ≤ 基线×1.05 = **0.023837** | PASS（低 16.3%） |
| p99 ms | 0.030499 | 0.027001 | — | — |
| max ms | 0.437200 | 0.256699 | — | — |
| `cosm.physics.bodies` (last) | 1 | 1 | >0 且不高于基线 +0.01 | PASS |
| `cosm.physics.islands` (last) | 1 | 1 | >0 且不高于基线 +0.01 | PASS |
| `cosm.physics.contacts` | 0 | 0 | 不高于基线 +0.01 | PASS |
| `cosm.physics.constraint_rows` | 0 | 0 | 不高于基线 +0.01 | PASS |
| `cosm.physics.solver_iterations` | 0 | 0 | 不高于基线 +0.01 | PASS |

> 说明：10k 后台记录使固定 4 s 窗口内实际模拟帧/固定步减少（样本数 29092→14520），但 `manual_integration_ms` 是每次手动积分的归一化耗时；Swarm 下 p95 低于基线且满足 +5% 预算，活跃 bodies/islands 恒为 1、求解接触/行/迭代恒为 0。

## 3. 统一回滚矩阵实测结果

- 运行：`powershell -NoProfile -ExecutionPolicy Bypass -File Scripts\Test\RunRigidBodyRollback.ps1`（最终代码，`-nullrhi -Game`）。
- 汇总日志：`Saved\Logs\RigidBodyRollback-20261224-031434.log`（4/4 行 PASS）。
- 结果：**RIGID BODY ROLLBACK PASSED (4/4 matrix rows)**。

| 行 | 配置 | 测试过滤 | 预期/实测 | 独立日志 |
|---|---|---|---:|---|
| 1 | 基线（默认 `FixedStep=1/Solver=1/DamageWindow=1`） | `Landing.PadStability+FourLegSupport+HardContact+RepeatImpact+LocalFracture+BraceRetainsBranch+FractureFleetRoundTrip+StructuralLoads` | 8/8 PASS | `Saved\Logs\GameplayTests-20261224-031434.log` |
| 2 | `cosm.RigidBody.FixedStep 0` | `Landing.PadStability+FourLegSupport` | 2/2 PASS | `Saved\Logs\GameplayTests-20261224-031509.log` |
| 3 | `cosm.RigidBody.Solver 0` | `Landing.PadStability+FourLegSupport` | 2/2 PASS | `Saved\Logs\GameplayTests-20261224-031534.log` |
| 4 | `cosm.RigidBody.DamageWindow 0` | `Landing.HardContact+RepeatImpact+LocalFracture+BraceRetainsBranch+FractureFleetRoundTrip+StructuralLoads` | 6/6 PASS | `Saved\Logs\GameplayTests-20261224-031559.log` |

- 回滚语义确认：`FixedStep=0` 回到 legacy 变步长手动积分，同时保持发射台稳定/四腿支撑通过；`Solver=0` 回到旧弹簧/速度后处理接触路径并通过相同两站；`DamageWindow=0` 回到旧单步断裂路径，6 项接触/重复冲击/局部断裂/支撑臂保留/断裂船队往返/结构载荷全部通过且无残留损伤/缓存串扰（各测试在独立游戏进程运行）。

## 4. 最终全量回归（T4 代码）

| 检查 | 结果 | 日志/报告 |
|---|---|---|
| Editor 构建 | **BUILD SUCCEEDED** | `Saved\Logs\Build-CosmFoundryEditor-Development-20261224-031321.log` |
| 编辑器全量 `CosmFoundry` | **223/223 PASS** | `Saved\Logs\Tests-20261224-032457.log` |
| 玩法 `CosmFoundry.Baseline+CosmFoundry.Flight` | **74/74 PASS** | `Saved\Logs\GameplayTests-20261224-031632.log` |
| RenderedGame `VisualizationWindows+TransferPlannerWindow+PorkchopPlot+RigidBodyLab` | **4/4 PASS** | `Saved\Logs\RenderedGameplayTests-20261224-032538.log` |
| 玩法性能 `CosmFoundry.Performance.ManualScale` | **1/1 PASS** | `Saved\Logs\GameplayTests-20261224-032623.log`；报告 `PERF-004-20261223-192639-001` |
| 纯核心 `CosmFoundry.Multibody.ScalePerformance`（20/100/500 部件） | **PASS**（p99 0.0552 / 0.2654 / 1.3517 ms ≤ 0.50 / 2.00 / 8.00 ms） | `Saved\TestReports\Performance\S27_MultibodyScale_20261224-032715.csv`（T4 Lab 脚本核心 77 项内） |
| RB-P02 `CosmFoundry.Performance.BackgroundSwarmNoSolve` | **1/1 PASS** | `Saved\Logs\GameplayTests-20261224-031356.log`；报告 `PERF-014A-20261223-191412-001` / `PERF-014-20261223-191416-002` |
| 统一回滚矩阵 `RunRigidBodyRollback.ps1` | **4/4 行 PASS**（8+2+2+6） | `Saved\Logs\RigidBodyRollback-20261224-031434.log` |
| Lab 脚本 `RunRigidBodyLab.ps1 -Station all` | **核心 77/77 + 渲染 1/1 PASS + 9 张截图** | `Saved\Logs\RigidBodyLab-20261224-032652.log`；核心 `Saved\Logs\Tests-20261224-032653.log`；渲染 `Saved\Logs\RenderedGameplayTests-20261224-032720.log` |
| 自动转移 smoke | **PASS** | `Saved\Logs\AutoTransferSmoke-20261224-032800.log` |
| 桌面监测 `Tools\FlightMonitor\Test.ps1` | **PASS** | `Saved\Tools\Test-4e681a6a37f548088cab894a8fca7038` |

`ManualScale` 最终指标（`PERF-004-20261223-192639-001`，`cosm.vessel.manual_integration_ms`）：count=131758，mean=0.008001，median=0.008501，p95=0.011299，p99=0.024099，max=1.399100 ms；新增的 `cosm.physics.bodies/islands` 在真实手动轨道船采样中 `last=1`，相对 T3（p95=0.011399）无回归。

## 5. 已知边界

1. RB-P02 的基线/后台两段为同机同进程顺序采样（各 4 s，可用 `-CosmPerfMeasureSeconds` 调整 1–10 s）；p95 预算为基线×1.05（+1e-6 浮点容差），不把跨宿主机/不同负载下的绝对毫秒作为门禁。10k 后台记录会降低窗口内实际模拟步数，因此样本数不同，比较的是每次手动积分的耗时分位数。
2. `cosm.physics.bodies/islands` 当前按“活跃手动积分船体”发布 Gauge（本场景恒为 1），不是全场景多岛累加器；后台星群记录与休眠船不进入手动积分路径。若后续需要多手动船聚合岛计数，需要新增累加语义而不是修改本断言。
3. 统一回滚脚本每行使用独立 `RunTests.cmd` 进程与独立日志，避免 CVar/缓存状态跨行串扰；矩阵默认以 `-Game -nullrhi` 运行，不启动渲染或 Lab；`-BuildFirst` 只在第一行前触发一次构建。`DamageWindow=0` 行覆盖 6 项 RB-D13 测试，较 T2 阶段的 4 项扩展了 `BraceRetainsBranch` 与 `FractureFleetRoundTrip`。
4. RB-P03（Lab 60 帧渲染/物理步开销采样）不在 T4 阶段验收项内；Rigid Body Lab 仅在显式测试/脚本场景运行，不进入 `ManualScale` 或默认玩法路径。后续可在 `CosmRigidBodyLabTests.cpp` 中复用 `CosmPerf` 增加可选采样。
5. 性能报告导出的 `Metadata.rhi` 在 `-Game -nullrhi` 自动化下为 `NullRHI`；`PERF-014A/014` 使用真实游戏世界与真实 `AVessel` 手动路径，而非渲染管线。性能场景 ID 避开既有 `PERF-011 LongSessionSoak`。

## 6. 结论

T4 阶段完成：RB-P02 10k 后台 Swarm 无求解断言在真实手动 `AVessel` 上通过（10k 记录不新增 Actor/接触/约束行/求解迭代，活跃 bodies/islands 保持 1，`manual_integration_ms` p95 0.022702→0.019003 ms，低于 0.023837 ms 预算）；统一回滚脚本覆盖基线 8/8、`FixedStep=0` 2/2、`Solver=0` 2/2、`DamageWindow=0` 6/6；最终全量回归（含 20/100/500 纯核心 p99 0.0552/0.2654/1.3517 ms 与 ManualScale p95 0.011299 ms）与 CSV/验证文档齐备。
