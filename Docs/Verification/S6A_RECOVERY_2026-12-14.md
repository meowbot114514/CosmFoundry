# S6a 回收链：伞、腿、隔热 · 2026-12-14

本文件记录 S6 的第一部分：W2 的 8 件回收/防热零件进入目录，并给 `ParachuteDragAreaM2`、`bLandingLeg`、耐温字段补上真正的消费方。S5a 记录见 [W1 目录](S5A_W1_CATALOG_2026-12-14.md)。

## 1. 数据（W2 8 件）

目录 69 → **77 件**：

| ID | 类别 | 干重 | 关键值 |
|---|---|---|---|
| `heat_shield_s` / `heat_shield_m` / `heat_shield_xl` | Structure | 280 / 1 000 / 2 200 kg | 1.25 / 2.5 / 3.75 m，`MaxTemperatureK = 2200`，`bHeatShield` |
| `parachute_s` / `parachute_l` / `parachute_xl` | Utility | 60 / 300 / 600 kg | 阻力面积 250 / 3 500 / 6 000 m² |
| `landing_leg_m` / `landing_leg_xl` | Utility | 250 / 500 kg | 抗撞 18 / 22 m/s，`bLandingLeg` |

种子结构新增 `ParachuteAreaM2`、`CrashToleranceMps`、`bHeatShield` 三个字段；旧零件取默认值，行为不变（现有伞仍是 50 m²，见 §5）。

## 2. 消费方

新增纯函数模块 `CosmRecovery`：

| 函数 | 行为 |
|---|---|
| `ShouldDeployParachutes` | 下降速度 > 5 m/s、AGL < 2 500 m、动压 < 40 kPa 时开伞 |
| `ChuteDragN` | `0.5 ρ v² A × 1.2` 的伞阻力 |
| `HeatFluxScale` | 隔热覆盖率每 1.0 削减 65% 驻点热流 |
| `LegSpringScale` / `LegDampingScale` | 有腿时接触弹簧 ×0.45、阻尼 ×1.35 |

接入 `AVessel`：

- `RebuildRecoveryCache` 在每次装配/分级后汇总当前级的伞面积、腿数量、隔热覆盖率与允许温度；伞全部被抛掉时自动收起部署状态。
- `SampleAeroAcceleration` 在原有阻力/升力之外叠加伞阻力，并写回 `LastAero` 的阻力与载荷，热流/结构载荷使用同一份结果。
- `IntegrateManualFlight` 在低空下降且动压安全时自动开伞（也可调用 `DeployParachutes()`）；HUD 打印开伞面积。
- 地面接触弹簧/阻尼按是否有腿缩放，腿的抗撞值来自零件（18/22 m/s）。
- 驻点热流乘以 `HeatFluxScale`，过热阈值从固定 1500 K 改为“至少 1500 K，装了隔热则取隔热件的 2200 K”。

## 3. 验证

构建：`CosmFoundryEditor Win64 Development`（`Saved/Logs/Build-CosmFoundryEditor-Development-20261214-121228.log`）。

| 检查 | 结果 | 日志 |
|---|---|---|
| `Vessel.RecoveryMath` + `Part.W2Recovery` + `Vessel.RecoveryCache` | 3/3 | `Saved/Logs/Tests-20261214-121239.log` |
| 编辑器全量 `CosmFoundry` | 137/137 | `Saved/Logs/Tests-20261214-121308.log` |
| Baseline + Flight（`-Game`） | 50/50 | `Saved/Logs/GameplayTests-20261214-121339.log` |
| 星历/太阳复测 | 4/4 | `Saved/Logs/GameplayTests-20261214-121836.log` |
| 地表保存 / 恢复 | 1/1、1/1 | `GameplayTests-20261214-121854.log`、`-121914.log` |
| 渲染复测 4 场景 | 4/4 | `Saved/Logs/RenderedGameplayTests-20261214-121931.log` |
| Mod 保存 / 恢复 / 缺包拒绝 | 1/1 ×3 | `Saved/Logs/GameplayTests-20261214-122016.log`、`-122036.log`、`-122056.log` |

夹具数值：

```text
Chute drag at 50 m/s, 250 m2: 459375.0 N
Recovery cache: chute 250 m2, legs 1, shield coverage 1.00
```

## 4. 行为影响

- 带伞的飞船在 2 500 m 以下、下降超过 5 m/s 会自动开伞，阻力随面积立即生效；Baseline/Flight 50 项仍全绿，说明现有着陆场景未受破坏。
- 带隔热大底的飞船在再入时热流最多降到 35%，过热阈值抬到 2 200 K；没有隔热的飞船保持原 1 500 K 判定。
- 带着陆腿的飞船接触弹簧更软、阻尼更大，落地峰值减速度下降；腿的抗撞值高于普通结构件。

## 5. 边界与下一步

- **现有伞仍是 50 m²**：ROSTER §4.3 要求把 `parachute*` 调到 120/1 200/1 800，这会改变现有再入/着陆基线，留到“载人舱完整再入→开伞→软着陆”验收一起做。
- 开伞只有“开/关”两态，没有引导伞→主伞分段、半开过程与开伞过载。
- 手动开伞键未绑定，目前只有自动开伞与 API；按键属于输入/控制器阶段。
- 伞的部署状态没有写入存档；读档后需要在空中重新满足条件才会开伞。
- 隔热只有热流折减与温度阈值，没有烧蚀质量损失、没有逐面朝向权重；降落腿没有动画/压缩行程与多点接触。
- W3 的 2 件（`battery_l`、`solar_l`）仍未实现。