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
| 严格模式，助力 ×100000（等于不限幅） | 同样失败，报错完全一致 |
| 旧合成路径（`ActuatorAuthority=0`），保留满电修复 | 通过 |

结论：**不是力矩不够**。即使给到几乎无限的控制力矩，着陆制导仍判“燃料不足以完成动力下降”。差异只可能来自严格路径改变了力矩的施加方式（逐轴钳制 + 反作用轮动量记账 + `LastAttitudeTorqueLocalNm`），使下降段的姿态/推力耦合与原先不同，进而多耗燃料。

要把这条路径变成默认，需要重做着陆制导的姿态/推力分配（属于飞控与制导模块，不只是参数），并重录整套着陆基线。这超出“开关翻转”的范围，因此保留默认 0，并在文档记录证据。

## 3. 验证

| 检查 | 结果 | 日志 |
|---|---|---|
| 编辑器全量（含满电修复） | 148/148 | `Saved/Logs/Tests-20261215-031753.log` |
| Baseline + Flight（`-Game`） | 50/50 | `Saved/Logs/GameplayTests-20261215-031825.log` |
| 对照：严格 ×60 | 着陆失败 | `GameplayTests-20261215-031357.log` 系列 |
| 对照：严格 ×100000 | 同样失败 | `GameplayTests-20261215-031533` 系列 |
| 对照：旧路径 + 满电 | 通过 | `Saved/Logs/GameplayTests-20261215-031702.log` |

## 4. 后续建议

1. 先做“严格模式下的着陆制导”：把下降段的姿态目标与推力需求解耦，让姿态滞后不再额外烧燃料；
2. 给参考箭补 RCS 块（当前只有摆角 + 舱载反作用轮），提升低油门段的姿态权限；
3. 上述两项完成后再翻默认值，并重录 `Flight.Landing.*`、`Flight.VesselApproach.Docking` 与 Baseline 全套。

## 5. 对其他积压项的影响

本轮的满电修复是后续所有“电力门槛”类改动的前提（S7c 资源容器化、PART-T18 数据包、断裂后的子船电总线都依赖它），所以先落地它是有价值的，即使严格模式没能翻默认。