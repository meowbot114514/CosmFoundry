# S3b 执行机构严格模式：进展与阻塞 · 2026-12-15

本文件记录把 `cosm.ActuatorAuthority` 从“可选严格模式”推向默认的过程中做了什么、发现了什么、为什么没有把默认值翻成 1。S3 记录见 [执行机构权限](S3_ACTUATORS_2026-12-13.md)。

## 1. 已完成的改动

### 1.1 新船满电（真实 bug）

`AVessel::ApplyStats` 装配时用 `ElectricalBus.FillFraction()` 作为初始电量，而新船的电总线容量此时还是 0，于是 `ChargeEC = Capacity × 0 = 0`。后果：新下线的指令舱没有电 → `HasElectricalPower()` 为假 → SAS 与所有执行机构被电力门槛挡死。

```cpp
// A brand-new hull starts with a full battery; later assemblies keep the fill.
const double BusFill = ElectricalBus.IsInstalled() ? ElectricalBus.FillFraction() : 1.0;
ElectricalBus.Configure(*VesselDefinition, CurrentStage, BusFill);
```

分级、对接、断裂后的重建仍沿用当前电量比例，行为不变。旧档读档时由 `RestoreSystemsState` 覆盖，也不受影响。

### 1.2 权限助力系数（`cosm.ActuatorAssist`，默认 60）

真实摆角/RCS 力矩远低于游戏原先的合成手感，因此严格路径增加一个统一助力系数，只放大“可用力矩”，**电力、推进剂、动量饱和门槛一律保留**。这样严格模式可以按手感调参，而不是只能二选一。

## 2. 为什么默认值仍是 0

尝试把 `cosm.ActuatorAuthority` 默认改为 1 后，`CosmFoundry.Flight.Landing.*` 与 `Flight.VesselApproach.Docking` 失败。为区分“权限太小”与“路径本身有问题”，做了两次对照：

| 配置 | 结果 |
|---|---|
| 严格模式，助力 ×60 | `Landing.Atmosphere` 失败：`Insufficient fueled thrust for landing`，落点偏差超标 |
| 严格模式，助力 ×100000（请求倍率） | 同样失败，报错完全一致 |
| 旧合成路径（`ActuatorAuthority=0`），保留满电修复 | 通过 |

**12 月 15 日复核**　两次实验均失败，但运行路径在请求助力后又按原始权限限幅。现有对照无法区分可用力矩不足与制导耦合。先验证实际施加力矩，再决定是否调整制导。详见 [进度总览第六节](PROGRESS_2026-12-15.md)。

## 3. 验证

| 检查 | 结果 | 日志 |
|---|---|---|
| 编辑器全量（含满电修复） | 148/148 | `Saved/Logs/Tests-20261215-031753.log` |
| Baseline + Flight（`-Game`） | 50/50 | `Saved/Logs/GameplayTests-20261215-031825.log` |
| 对照：严格 ×60 | 着陆失败 | `GameplayTests-20261215-031357.log` 系列 |
| 对照：严格 ×100000 | 同样失败 | `GameplayTests-20261215-031533` 系列 |
| 对照：旧路径 + 满电 | 通过 | `Saved/Logs/GameplayTests-20261215-031702.log` |

## 4. 后续建议

1. 对比 1、60、100000 三档的最终力矩，验证断电、无推进剂和饱和保护。
2. 复跑 Landing.Atmosphere 和 VesselApproach.Docking，记录偏轴、推力和燃料。若姿态仍滞后，再评估低油门 RCS 与下降段推力分配。
3. 保持严格模式默认关闭，实飞通过后再讨论切换与重录。

## 5. 对其他积压项的影响

本轮的满电修复是后续所有“电力门槛”类改动的前提（S7c 资源容器化、PART-T18 数据包、断裂后的子船电总线都依赖它），所以先落地它是有价值的，即使严格模式没能翻默认。