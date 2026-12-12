# S0 正确性与自动化可信度 · 2026-12-13

本文件记录 [交接文档](../DEVELOPMENT_HANDOFF_2026-12-13.md) 中 S0a–S0c 的执行结果：改动范围、复现证据、测试命令与实际通过数。后续接手先看本文件的“剩余问题”。

## 1. 分支与提交

| 项目 | 值 |
|---|---|
| 工作树 | `C:\Users\meowb\.codex\worktrees\pr5-current-dev\CosmFoundry` |
| 工作分支 | `s0/correctness-20261213-042954` |
| 基线快照 | `5383729` backup: 2026-12-13 handoff baseline before S0 correctness work |
| S0a | `2804d69` fix(orbital): key the ephemeris cache by body id and exact time bits |
| S0b | `902406c` test(vessel): fail the solar fleet tests when their fixture is missing |
| 回退方式 | `git checkout 5383729` 回到本轮开始前的完整状态；或使用 `E:\cf-backups\pr5-20261213-042857-baseline.zip` |

基线快照把交接时的 74 个修改、2 个删除和 30 个未跟踪文件一次性提交，后续两个提交只包含本轮修复，便于对照复核。

## 2. S0a 星历缓存键

### 缺陷

`UCosmOrbitSubsystem::GetBodyInfoAtTime` 在 `BeginEphemerisCache`/`EndEphemerisCache` 之间缓存 `(天体, 时刻)` 采样。旧键把天体编号左移 32 位后与时间位异或：

```cpp
return (static_cast<uint64>(static_cast<uint32>(Handle.Handle)) << 32) ^ TimeBits;
```

于是 `(天体 2, 2097152 s)` 与 `(天体 7, 2097162 s)` 同为 `0x4140000200000000`。命中后直接返回另一天体的位置、速度与历元。

### 修复

- `FCosmEphemerisKey { int32 BodyId; uint64 TimeBits; }`，两个字段都参与 `operator==` 与 `GetTypeHash`（`HashCombine`）。
- 缓存类型改为 `TMap<FCosmEphemerisKey, FCosmBodyInfo>`，读写使用同一复合键。

### 复现与验证

新增 `CosmFoundry.Orbital.EphemerisCacheKey`（`Source/CosmFoundry/Private/Tests/CosmOrbitEphemerisCacheTest.cpp`）：

1. 取两个已注册天体。用 `TimeBits_B = TimeBits_A ^ ((idA ^ idB) << 32)` 构造一对在旧键下必然碰撞的时刻。
2. 在同一缓存生命周期内按 A→B、B→A 两种顺序查询，再加一次重复查询验证真实命中。
3. 逐项核对天体句柄、采样历元、位置、速度与无缓存参考值；不同样本必须产生 0 次命中。

失败证据（保留旧键、只加测试）：`Saved/Logs/GameplayTests-20261213-043831.log`，结果 `EXIT CODE: -1`，报错为天体互换、历元 2097158 变 2097152、位置/速度不符、命中数 1≠0。

修复后：

```powershell
.\Scripts\Test\RunTests.cmd -EngineRoot E:\UE\UE_5.8 -Game -TestFilter 'CosmFoundry.Orbital.EphemerisCacheKey'
```

`Saved/Logs/GameplayTests-20261213-043940.log`：4/4 通过（含 BackgroundSolarOrbit、SolarCacheMixed、SolarFleet）。日志内可见 `Reference A: body 1 (Foundry) epoch 2097152` 与 `Reference B: body 2 (Ember) epoch 2097158`，两种顺序结果一致。

## 3. S0b 自动化可信度

三个太阳翼/电量测试原先在世界、子系统、母天体或记录缺失时只写 `AddInfo` 并 `return true`，环境损坏会被计为成功。

- 新增共享夹具 `ResolveSolarFixture`：依次校验 game world、轨道/飞船/时间子系统与 `Foundry-1`，返回具体缺失项。
- `SolarFleet`、`BackgroundSolarOrbit`、`SolarCacheMixed` 改为 `AddError` 并返回 false。
- 新增样本断言：查询数与命中数（无缓存必须 0 命中）、每船记录数、后台参考采样 0 失败、充电总量为正、参考圈内存在阴影。
- 新增负例 `CosmFoundry.Vessel.SolarFixtureGuard`（编辑器上下文，无需游戏世界）：空世界必须被夹具拒绝并给出包含 “game world” 的原因，证明“缺环境=成功”的路径已关闭。

验证：`Saved/Logs/Tests-20261213-043722.log`（1/1）；`Saved/Logs/GameplayTests-20261213-043940.log`（4/4）。

样本数据（同次运行）：

```text
SolarFleet 1000: cache on 13.51 ms (queries 480007, hits 479580) | off 58.82 ms (hits 0)
BackgroundSolarOrbit: charge 25156.1, reference 25155.9, period 3499 s, samples 34988, failures 0
SolarCacheMixed: 100 ships, total 438855.0 EC, mismatches 0 | on 48007/47580 hits, off 0 hits
```

## 4. S0c 交付基线

构建：`CosmFoundryEditor Win64 Development` 成功（`Saved/Logs/Build-CosmFoundryEditor-Development-20261213-043906.log`）。

| 检查 | 结果 | 日志 |
|---|---|---|
| 编辑器自动化 `CosmFoundry` | 126/126 | `Saved/Logs/Tests-20261213-044016.log` |
| Baseline + Flight（`-Game`） | 50/50（28+22） | `Saved/Logs/GameplayTests-20261213-044050.log` |
| 渲染复测（4 场景） | 4/4 | `Saved/Logs/RenderedGameplayTests-20261213-044634.log` |
| 地表存档保存/恢复 | 1/1、1/1 | `Saved/Logs/GameplayTests-20261213-044550.log`、`-044609.log` |
| `Test-ModuleDocs.ps1` | 9 模块 × 5 文档 | 控制台 |
| `TestPackagedTestInventory.ps1` | 8 组、6 个拒绝用例 | 控制台 |
| `git diff --check` | 无输出 | 控制台 |

编辑器通过数比交接记录多 1，来自新增的 `SolarFixtureGuard`。

本轮未重新打包 Win64 成品，出厂包验收仍需单独执行 `Scripts/Build/Package.ps1` 后启动安装包复测（见交接文档 P1）。

## 5. 剩余问题

- 星历缓存另有 `EphemerisQueries`/`EphemerisCacheHits` 全局计数，测试串行运行无影响；并行测试会话需要按世界隔离。
- `SolarFleet` 的命中率与耗时只代表本机 24 核、`-nullrhi`、100/1000 船场景，不作为低端机承诺。
- 世界存档、Mod 包与旧配方兼容性本轮未改动，S1 会改部件定义字段，需同步核对 `CosmContentCatalog` 的 JSON 键与 `SAVE_AND_CRAFT_FORMATS.md`。
- 下一阶段按交接文档 S1：部件模型与物理解耦；先用一套对称装配与一套偏心装配锁定质量、惯量、挂点与接地间隙，再替换外观配置。