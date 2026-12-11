# CosmFoundry 性能测试系统 — 交接文档

> 更新：2026-12-09；上游同步：2026-12-11<br>
> 分支：`main`（性能工作由 `feature/performance-observability` 合并；共享世界 EVA 由 `feature/shared-world-eva` 合并）<br>
> 基线：UE 5.8.3 / Windows 10/11 / MSVC 14.44<br>
> 适用范围：性能采集、场景运行、报告导出、基线比较、CI 与模块文档

> **2026-12-11 上游同步**：合入 PR #2/#3（飞行助手、RCS/对接、殖民地扩展、飞行数据/存档）；
> 已复测编辑器 83/83、玩法基线 22/22、飞行 18/18、性能 API 4/4、性能场景 26/26。
> `PERF-002` 新增 10,000 条轨道记录变体，`cosm.vessel.active_actor_count` 近场上限 8。

---

## 0. 一句话交接

性能采集、11 个性能场景、runner、同机基线比较器和模块文档索引已经完成并验证；当前剩余工作主要是 **VBox runner 修复、CI 覆盖扩展、packaged baseline 重跑、少量扩展场景和 GPU/线程指标**。

---

## 1. 当前状态

### 1.1 分支与提交

当前 `main` 已包含两条功能分支的合并提交：

```text
main
  ├── feature/shared-world-eva
  └── feature/performance-observability
```

关键提交：

| Commit | 内容 |
|---|---|
| `a200429` | 性能场景、baseline comparator、报告与文档 |
| `954dde5` | CI 自动检测 UE 5.8 根目录 |
| `8885946` | CI 改用 Windows PowerShell |
| `6ffa0cd` | CI 显式传递 scenario 参数 |
| `7dfce53` | 记录 CI run，补模块文档索引 |
| `09c6487` | 澄清 CI 执行策略 |
| `12acb6d` | merge `feature/shared-world-eva` 到 `main` |
| `ebd2e56` | merge `feature/performance-observability` 到 `main` |

工作区在 handoff 提交前应是干净的；如果后续有并行 Agent 改动，先执行：

```powershell
git status --short --branch
git log -5 --oneline
```

### 1.2 CI 实测

成功 run：

- Workflow：`Performance Smoke`
- Run：[48301322485](https://github.com/meowbot114514/CosmFoundry/actions/runs/48301322485)
- Commit：`6ffa0cd1549e5d9f6fd361f3ff82f3379dd454c1`
- 结果：**success**
- Artifact：`performance-reports`，约 156 KB

步骤：

```text
Verify engine             success
Build editor              success
Performance API tests     success   4/4
Performance scenarios     success   PERF-003
Upload reports and logs   success
```

详细记录见 [CI.md](CI.md)。

> 重要：这次 CI 不是 VBox 内 runner 跑的。`CosmFoundry-UE58` 启动失败，错误为 VirtualBox hardening `Error -104` / `Error relaunching VirtualBox VM process: 5`。实际使用的是同机临时 self-hosted runner（labels：`self-hosted, Windows, ue5`，`UE_5_8_ROOT=E:\UE\UE_5.8`）。

---

## 2. 已完成内容

### 2.1 Core Perf API

文件：

- [CosmPerf.h](../../Plugins/CosmCore/Source/CosmCore/Public/Performance/CosmPerf.h)
- [CosmPerfTypes.h](../../Plugins/CosmCore/Source/CosmCore/Public/Performance/CosmPerfTypes.h)
- [CosmPerf.cpp](../../Plugins/CosmCore/Source/CosmCore/Private/Performance/CosmPerf.cpp)
- [CosmPerfExport.cpp](../../Plugins/CosmCore/Source/CosmCore/Private/Performance/CosmPerfExport.cpp)

能力：

- `CosmPerf::BeginRun / EndRun / Export`
- `AddCounter / SetGauge / RecordDuration / AddEvent`
- `AddAssertion / AddWarning`
- 三档模式：`Off / Counters / Trace`
- Counter/Gauge 原子聚合
- Duration/Event 线程本地 ring
- `EndRun` 等待 writer 与 frame sampler 退出后再聚合
- 131072 条/线程有界缓冲
- Duration 确定性降采样，目标 1024 samples
- `dropped_samples` 统计
- 帧采样：frame time、universe time、内存（每 30 帧）

导出的文件：

```text
Summary.json
Metadata.json
Assertions.json
Metrics.csv
MetricSummary.csv
```

报告 schema 为 1，和世界存档 schema 5 完全独立。

### 2.2 报告元数据

`FCosmPerfRunMetadata` 已包含：

- RunId、ScenarioId、Mode
- BuildConfiguration、EngineVersion、Platform
- CPU/核心数/内存/RHI/分辨率
- MapOrWorld、Seed
- GitCommit / GitBranch
- `ClockMode`、`FrameCap`、`bDeterministic`
- StartUtc、MeasureSeconds、Iterations

Runner 注入 Git 信息；C++ 不读 `.git`。

### 2.3 领域埋点

| 模块 | 主要指标 |
|---|---|
| Time | requested/effective/measured warp、cap/lock、RealDelta、UniDelta、advance cost、jump/lock/cap 事件 |
| Origin | frame drag、rebase 次数/耗时、rebase 事件/拒绝 |
| Orbital | body count、Kepler、SOI 查询、ephemeris、UpdatePositions、StateToElements |
| Vessel | Tick/Rails/Manual/SAS 耗时、manual substeps、模式/分级事件、Rails/Manual/Sleeping/Part 计数、swarm update/promotion/renderer |
| PQS | tick、quadtree、build queue、worker chunk build、upload、collision、neighbor rebuild、evict、visible chunks、display leaves、pending builds |
| Colony | Tick、building count、placement 成功/失败、construction complete |

关键文件：

- [CosmTimeSubsystem.cpp](../../Plugins/CosmCore/Source/CosmCore/Private/CosmTimeSubsystem.cpp)
- [CosmOriginSubsystem.cpp](../../Plugins/CosmCore/Source/CosmCore/Private/CosmOriginSubsystem.cpp)
- [CosmOrbitSubsystem.cpp](../../Plugins/CosmOrbital/Source/CosmOrbital/Private/CosmOrbitSubsystem.cpp)
- [CosmKepler.cpp](../../Plugins/CosmOrbital/Source/CosmOrbital/Private/CosmKepler.cpp)
- [CosmVesselActor.cpp](../../Plugins/CosmVessel/Source/CosmVessel/Private/CosmVesselActor.cpp)
- [CosmVesselSimulationSubsystem.cpp](../../Plugins/CosmVessel/Source/CosmVessel/Private/CosmVesselSimulationSubsystem.cpp)
- [CosmTerrainLODComponent.cpp](../../Plugins/CosmPlanetary/Source/CosmPlanetary/Private/CosmTerrainLODComponent.cpp)
- [CosmBuildManager.cpp](../../Plugins/CosmColony/Source/CosmColony/Private/CosmBuildManager.cpp)

### 2.4 场景与测试

测试文件：

- [CosmPerformanceTests.cpp](../../Source/CosmFoundry/Private/Tests/CosmPerformanceTests.cpp)
- [CosmPerformanceScenarios.cpp](../../Source/CosmFoundry/Private/Tests/CosmPerformanceScenarios.cpp)

API 测试：

```text
CosmFoundry.Performance.ApiLifecycle
CosmFoundry.Performance.ThreadSafety
CosmFoundry.Performance.BufferOverflow
CosmFoundry.Performance.ExportReports
```

世界场景：

| 场景 | 自动化测试 | 规模 / 内容 |
|---|---|---|
| PERF-000 | `WorldSmoke` | 3 s 真实 Entry 世界 |
| PERF-002 | `OrbitalScaleSmoke` | 1/10/50/100/500 rail records |
| PERF-003 | `TimeWarpSweep` | 1/10/100/1000/100000× |
| PERF-004 | `ManualScale` | 1/10/50 manual 船 |
| PERF-005 | `SOITransition` | 120/240/480 m/s 进入 Dustmoon SOI |
| PERF-006 | `BackgroundTransfer` | 真实自动转移至 Dustmoon 捕获 |
| PERF-007 | `PQSSmoke` | dynamic + 固定 LOD 4/6 |
| PERF-008 | `PQSSmoke` | 100/50/10 km 动态下降 |
| PERF-009 | `OriginRebase` | 10/50/200 次 rebase |
| PERF-010 | `ColonyScale` | 雷达殖民地建筑 |
| PERF-011 | `WorldSmoke` | 60 s soak |

运行结果（逐场景执行，不是一次 `all`）：

- **25/25 次场景运行 PASS**
- 全部 `dropped_samples=0`
- PERF-003 的 100000× requested 被 cap 到 effective/measured 1000×
- PERF-006 实际转移 42.4 s，fuel 14200 → 7521 kg

### 2.5 Runner

文件：

- [RunPerformanceTests.ps1](../../Scripts/Test/RunPerformanceTests.ps1)
- [Performance/README.md](../../Scripts/Test/Performance/README.md)
- [Scenarios/](../../Scripts/Test/Performance/Scenarios/)

能力：

- JSON 场景
- `-Scenario all|<id>|<path>`
- `-Iterations`
- `-BuildFirst`
- `-NoNullRHI`
- `clock_mode` / `frame_cap` / `variants`
- 自动注入 Git、scenario、seed、measure、clock、frame cap
- 检查 `TEST COMPLETE. EXIT CODE: 0` 和报告存在
- 输出 `Runner-*.csv`
- `-Baseline` / `-Thresholds` 直接触发比较

`variants` 每个点生成独立场景 ID（如 `PERF-002-n10`）和独立报告。

### 2.6 基线与回归比较器

文件：

- [NewPerformanceBaseline.ps1](../../Scripts/Test/NewPerformanceBaseline.ps1)
- [ComparePerformance.ps1](../../Scripts/Test/ComparePerformance.ps1)
- [Thresholds.json](../../Scripts/Test/Performance/Thresholds.json)
- [Tests/PerformanceBaselines/README.md](../../Tests/PerformanceBaselines/README.md)

行为：

- 从最近 N 次运行生成同机基线（建议 `-Runs 3`）
- 默认比较 P95
- 支持 `lower` / `higher` / `neutral`
- WARNING/FAIL 相对阈值
- 亚毫秒指标默认跳过（`min_absolute=0.01`）
- 机器不一致 WARNING
- `dropped_samples` WARNING
- 输出 `Compare-*.json`
- Runner 在比较 FAIL 时返回非 0

已验证：

- 3 次 `PERF-000` 基线 + 单次运行比较：PASS，0 FAIL / 0 WARNING
- 合成 `rebase_ms` +50%：FAIL
- 单次基线会因亚毫秒抖动误报，必须用 3 次以上

### 2.7 CI 与文档

CI：

- [.github/workflows/performance.yml](../../.github/workflows/performance.yml)
- 支持 `push`（feature 分支）、`workflow_dispatch`、nightly cron
- 自动检测 UE 5.8
- 使用 Windows PowerShell
- 上传日志与报告 artifact
- 可选 baseline 输入

文档：

- [SYSTEM_DESIGN.md](SYSTEM_DESIGN.md)
- [CODE_AUDIT.md](CODE_AUDIT.md)
- [CI.md](CI.md)
- [Tests/PerformancePlan.md](../../Tests/PerformancePlan.md)
- [Modules/README.md](../Modules/README.md) 的性能索引
- 模块级：01 / 02 / 05 / 07 的 TESTS 与 STATUS

---

## 3. 验证证据

| 检查 | 结果 |
|---|---|
| Editor 构建/链接 | 通过 |
| `CosmFoundry.Performance` API | 4/4 |
| `CosmFoundry` 全量编辑器 | 62/62 |
| `CosmFoundry.Baseline` | 17/17 |
| PERF-000…011 逐场景 | 25/25 PASS，dropped=0 |
| 3 次基线 + 单次比较 | PASS，0 FAIL / 0 WARNING |
| 合成 +50% 回归 | FAIL（比较器有效） |
| GitHub Actions `Performance Smoke` | success，run `48301322485` |

最新本地报告目录：

```text
Saved/TestReports/Performance/<ScenarioId>/<RunId>/
```

最近的 runner CSV：

```text
Saved/TestReports/Performance/Automation/Runner-*.csv
```

> 注意：`Saved/TestReports/Performance/PERF-007-lod8/...` 是早期 LOD 8 尝试留下的 **无效报告**（1 帧、20.6 s）。当前 LOD 门禁只包含 dynamic / LOD4 / LOD6。

---

## 4. 未完成与阻塞

### P0 — 交接后优先处理

#### 4.1 VBox self-hosted runner 不可用

- VM：`CosmFoundry-UE58`
- 启动命令：

```powershell
& "C:\Program Files\Oracle\VirtualBox\VBoxManage.exe" startvm "CosmFoundry-UE58" --type headless
```

- 实际错误：

```text
Error -104 in supR3HardenedWinReSpawn
Error relaunching VirtualBox VM process: 5
```

- 注册的 VM runner：`CosmFoundry-UE58-User`，状态 offline。
- 当前 workaround：同机临时 self-hosted runner，labels `ue5`，`UE_5_8_ROOT=E:\UE\UE_5.8`。
- 需要：修复 VirtualBox hardening（安全软件排除、Memory Integrity/Hyper-V 冲突、VBox 重装/升级、管理员权限），再把 runner 服务启动。

#### 4.2 CI 覆盖范围仍很小

当前 CI 只跑：

```text
4 个 Perf API 测试
PERF-003
```

没有跑完整 25 个场景点。建议先扩到：

```text
PERF-000 + PERF-002-n1 + PERF-003 + PERF-007-dynamic + PERF-009-n10
```

并保留完整矩阵给 nightly/手动执行。

#### 4.3 `RemoteSigned` 未复测

成功 run 的 PowerShell 执行策略是 `CurrentUser=Bypass`；之后已恢复 `RemoteSigned`，但还没有在 `RemoteSigned` 下重跑 CI。下次需要确认：

- runner 临时 `.ps1` 能被加载；
- 如果不能，使用 `powershell -ExecutionPolicy Bypass -File` 或为 runner 配置受控执行策略。

### P1 — 功能/验收缺口

#### 4.4 packaged 600 帧 baseline 未重跑

- `PERF-001 PackagedFrameBaseline` 仍由既有 `RunPackagedChecks.ps1` 承担。
- 本轮没有重新打包，也没有重跑 600 帧/120 warmup/中位数/P95。
- `PERF-000` 是 WorldSmoke，不能替代 packaged baseline。

#### 4.5 PERF-007 固定 LOD 只到 4/6

- LOD 8+ 在 10 km 下会生成过多 chunk（LOD 10/12 会卡住或产生巨量工作）。
- 当前 LOD 门禁只包含 dynamic / LOD4 / LOD6。
- 如需扩展 LOD 8，需要先评估 chunk 上限、构建队列和内存。

#### 4.6 PERF-010 仍是 smoke

- 使用雷达殖民地 demo 创建真实建筑，测量 build tick/建筑数。
- 不是 1/10/50/100 建筑数量阶梯。
- 要做规模结论，需要真正的建筑放置阶梯和清理逻辑。

#### 4.7 PERF-011 仍是 60 秒进程内 soak

- 125699 帧、dropped=0。
- 尚未验证跨 `OpenLevel` 的长会话、Run 上下文连续性、内存峰值趋势。

#### 4.8 GPU / 线程 / 峰值内存

- `game_thread_ms`、`render_thread_ms`、`gpu_frame_ms` 仍 unavailable。
- 不伪造 GPU frame time。
- 内存只有 current，没有正式 peak memory。
- 需要 RHI/RenderCore 侧来源确认，或在报告中明确标记 unavailable。

### P2 — 后续增强

#### 4.9 阈值仍单机校准

- 基线是机器本地文件。
- 当前阈值只在单机、单场景上验证。
- 多机/不同 RHI/不同分辨率下需要重新校准，或只做 WARNING。

#### 4.10 模块文档仍有未同步项

已更新：

- `Docs/Modules/README.md` 性能索引
- 01 / 02 / 05 / 07 的 TESTS 与 STATUS

仍需：

- 06 Resource / 09 Signal 的 STATUS 百分比/验证表未因性能测试改百分比；
- `Docs/Modules/*/DESIGN.md` 不包含性能采集设计（跨模块设计放在 `Docs/Performance/SYSTEM_DESIGN.md`）；
- `Docs/README.md` 已加性能入口，但其他旧索引可能仍有重复/过时描述。

#### 4.11 `RunPerformanceTests -Scenario all` 未合并执行

- 各场景/矩阵已逐项 PASS。
- 一次 `all` 会跑约 25 个点，耗时较长；handoff 时没有作为单条命令重跑。
- 建议 CI/nightly 使用明确子集，完整矩阵手动跑。

---

## 5. 已知风险与陷阱

1. **VBox hardening**：当前 VM 起不来，runner offline；不要在未确认前假设 CI 会用 VM。
2. **PowerShell 执行策略**：runner 默认可能会阻止 `.ps1`；CI 已改用 `shell: powershell`，但仍受 ExecutionPolicy 影响。
3. **`pwsh` 不存在**：当前 host 没有 `pwsh`，workflow 使用 `powershell`；如果换 runner，确认 shell 可用。
4. **单次基线噪声**：亚毫秒指标会 100% 抖动；必须 `-Runs 3`，比较器默认跳过 <0.01 ms 的指标。
5. **基线跨机器不可比**：CPU/RHI/分辨率不同会触发 WARNING；不要跨机硬门禁。
6. **`PERF-007-lod8` 是无效旧报告**：不要把它当作 LOD 8 通过证据。
7. **玩法基线偶发引擎 ensure**：`GPU Scene Lights is stale` 可能导致 exit -1；原样重试通常通过，CI 需要重试策略。
8. **并发 Agent**：本分支曾与并行 Agent 共用工作区；改动前先 `git status`，不要覆盖未提交文件。
9. **报告 schema 与存档 schema 独立**：不要为了性能报告改世界存档 schema 5。
10. **`CosmPerf` 是全局状态**：长时间多世界/跨 `OpenLevel` 的 Run 连续性还没有专门验证。

---

## 6. 复现命令

### 6.1 构建

```powershell
.\Scripts\Build\Build.ps1 -Target CosmFoundryEditor -Configuration Development -UseUBA
```

如果编辑器占用 DLL，先关闭编辑器，或使用：

```powershell
dotnet "E:\UE\UE_5.8\Engine\Binaries\DotNET\UnrealBuildTool\UnrealBuildTool.dll" `
  CosmFoundryEditor Win64 Development `
  -project="E:\uep\CosmFoundry\CosmFoundry.uproject" `
  -NoHotReloadFromIDE -NoHotReload -DisableLiveCoding -NoUBA
```

### 6.2 测试

```powershell
.\Scripts\Test\RunTests.ps1 -TestFilter CosmFoundry
.\Scripts\Test\RunTests.ps1 -TestFilter CosmFoundry.Performance
.\Scripts\Test\RunTests.ps1 -Game -TestFilter CosmFoundry.Baseline
```

### 6.3 性能场景

```powershell
# 单场景
.\Scripts\Test\RunPerformanceTests.ps1 -Scenario PERF-003

# 全部场景/矩阵（约 25 个点，耗时较长）
.\Scripts\Test\RunPerformanceTests.ps1 -Scenario all

# 指定 3 次
.\Scripts\Test\RunPerformanceTests.ps1 -Scenario PERF-009 -Iterations 3
```

### 6.4 基线 / 回归

```powershell
.\Scripts\Test\NewPerformanceBaseline.ps1 `
  -Scenario all -Runs 3 `
  -Thresholds .\Scripts\Test\Performance\Thresholds.json `
  -Output .\Tests\PerformanceBaselines\local.json

.\Scripts\Test\RunPerformanceTests.ps1 `
  -Scenario PERF-003 `
  -Baseline .\Tests\PerformanceBaselines\local.json `
  -Thresholds .\Scripts\Test\Performance\Thresholds.json
```

### 6.5 CI

```powershell
# workflow_dispatch，或 push 到 feature/performance-observability
git push origin feature/performance-observability
```

> 合并到 `main` 后，`main` 本身不会自动触发 `performance.yml`（workflow 的 push trigger 仍限定 feature 分支）；需要手动 `workflow_dispatch`，或后续把 `main` 加入 push trigger。

或手动 `workflow_dispatch`：

- `scenario`: `PERF-003`
- `baseline`: 可选基线路径

---

## 7. 下一步建议（按顺序）

1. **修 VBox runner**：让 `CosmFoundry-UE58` 能启动，`CosmFoundry-UE58-User` 上线；这是“VM 内 CI”真正完成的前提。
2. **在 `RemoteSigned` 下重跑 CI**：确认执行策略不是隐患。
3. **扩大 CI 子集**：`PERF-000 + PERF-002-n1 + PERF-003 + PERF-007-dynamic + PERF-009-n10`，保留完整矩阵给 nightly。
4. **重跑 packaged 600 帧 baseline**：确认既有路径与报告链路兼容。
5. **扩展 PERF-010 建筑阶梯**，评估 PERF-007 LOD8 的 chunk 上限。
6. **跨 `OpenLevel` soak + peak memory + GPU/线程时间**。
7. **多机阈值校准**：至少在 VM runner 和当前 host 各取 3 次基线，比较噪声带。

---

## 8. 交接检查清单

- [ ] `git status` 干净，当前 HEAD 与远端一致。
- [ ] `Build.ps1 -Target CosmFoundryEditor` 通过。
- [ ] `RunTests.ps1 -TestFilter CosmFoundry` 62/62。
- [ ] `RunTests.ps1 -Game -TestFilter CosmFoundry.Baseline` 17/17。
- [ ] `RunPerformanceTests.ps1 -Scenario PERF-003` PASS。
- [ ] 同机 3 次基线 + 单次比较 PASS。
- [ ] GitHub Actions `Performance Smoke` 最近 run 为 success。
- [ ] 确认 VBox VM 启动/runner 在线状态。
- [ ] 确认没有把 `PERF-007-lod8` 旧报告当作有效证据。
- [ ] 更新本文件顶部的日期与最新 run ID。

---

## 9. 相关文档

- [性能系统设计](SYSTEM_DESIGN.md)
- [Phase 0 审计](CODE_AUDIT.md)
- [CI 实测](CI.md)
- [性能测试计划](../../Tests/PerformancePlan.md)
- [模块文档索引](../Modules/README.md)
- [Runner 说明](../../Scripts/Test/Performance/README.md)
- [基线目录](../../Tests/PerformanceBaselines/README.md)
- [阈值配置](../../Scripts/Test/Performance/Thresholds.json)
- [CI workflow](../../.github/workflows/performance.yml)