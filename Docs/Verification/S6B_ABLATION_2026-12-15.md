# S6b 烧蚀与隔热质量损失 · 2026-12-15

S6 回收链第二块。此前隔热罩只有“折减热流”一个作用：罩子再热也不掉质量、不掉覆盖，
飞船质量在整个再入过程中恒定。

## 1. 模型

`CosmRecovery::AblationFractionPerSec(FluxWm2)`：

```text
通量 ≤ 2e6 W/m²   → 0（只熏黑，不掉料）
通量  > 2e6 W/m²   → (通量 - 2e6) × 1e-4 / 1e6  每秒烧掉剩余罩体的比例
```

于是烧蚀速率与**超出阈值的通量**成正比：6e6 W/m² 是 4e6 的两倍快。
典型再入（~5e7 W/m²）约每秒掉 0.8% 罩体，百秒量级吃掉大半。

## 2. 接入

| 位置 | 行为 |
|---|---|
| `AVessel::ApplyAblation(FluxWm2, Dt)` | 覆盖按剩余比例衰减，`HeatShieldCoverage -= Coverage × Fraction` |
| 质量 | `HeatShieldMassKg` 逐件累加（S6a 的回收缓存里新增），烧掉的质量记入 `AblatedMassKg` |
| 湿质量 | `GetWetMassKg()` 减去 `AblatedMassKg`，掉料之后加速度、TWR、接触都跟着变 |
| 热步 | 算出 `HeatFluxWm2` 后立即调用，罩子越烧越薄、热流折减也随之变差（正反馈） |
| 存档 | `FCosmVesselSystemsState.AblatedMassKg`；读档时按剩余比例重算覆盖率 |
| 新船 | `ApplyCraftDefinition` 清零，装配改级别不清零（半途烧掉的料不会自己长回来） |

## 3. 验证

| 检查 | 结果 | 日志 |
|---|---|---|
| `CosmFoundry.Vessel.RecoveryMath`（阈值、线性、冷罩不烧） | 通过 | `Tests-20261215-232124.log` |
| `CosmFoundry.Vessel.RecoveryCache`（烧蚀→覆盖下降→质量下降→读档保持） | 通过 | 同上 |
| 编辑器全量 | **157/157** | `Tests-20261215-232155.log` |
| Baseline + Flight | **50/50** | `GameplayTests-20261215-232233.log` |

断言：1e6 W/m² 不烧、3e6 开始烧、6e6 恰好是 4e6 的两倍速率；
船体在 5e7 W/m² 下 2 s 后覆盖率下降且湿质量减少；随后 1e6 W/m² 不再变化；
读档后 `AblatedMassKg` 保留、覆盖率反映已烧掉的部分。

## 4. 已知近似

- 烧蚀只改**总质量**，没有把损失摊到惯量分布上：质心与惯量仍按未烧蚀的部件质量计算，
  极端情况下（罩体占干重很大）姿态响应会略偏“重”；
- 没有烧蚀产物（尾迹、等离子体）与外观变化；
- 伞衣开伞冲击载荷仍未进关节动载。

## 5. 回退点

标签 `s6b-ablation-20261215`。把 `AblationFractionPerSec` 的增益设为 0 即可关闭烧蚀，
存档字段保留不影响旧档。
