# S6a 分段开伞与伞具状态 · 2026-12-15

S6 回收链的第一块。此前开伞是**一次性**事件：`bParachutesDeployed` 一个布尔，
伞面积瞬间从 0 跳到额定值，F6 再按没有反应。

## 1. 模型

`CosmRecovery` 新增两级伞状态机：

| 阶段 | 面积 | 开启条件 |
|---|---|---|
| `Stowed` | 0 | — |
| `Drogue` | 额定 × 0.18 | 下降率 > 5 m/s、高度 ≤ 3 km、动压 ≤ 40 kPa |
| `Main` | 额定（引导伞仍在，面积叠加） | 引导伞已稳定 0.8 s、下降率 > 3 m/s、高度 ≤ 900 m、动压合规 |

两条约束是这次的重点：

- **不再瞬间满面积**：伞衣按 1.5 s 线性充气，`ChuteAreaM2(phase, rated, secondsInPhase)` 给出当前面积；
- **主伞不追引导伞**：`DrogueSettleSec = 0.8 s`，否则两次充气叠成一次冲击。

主伞打开时引导伞不收起，面积从 18% 连续长到 100%，不是跳变。

## 2. 接入

| 位置 | 行为 |
|---|---|
| `AVessel::DeployParachutes` | 每拉一次开下一级：Stowed → Drogue → Main；Main 之后返回 false |
| `AVessel::AdvanceChuteDeployment` | 每步跑状态机，按高度/下降率/动压自动升级 |
| 阻力积分 | 用 `GetEffectiveParachuteAreaM2()`，即含充气过程的实时面积 |
| HUD | `CHUTE 45 m2 DROGUE` / `CHUTE 250 m2 MAIN`，显示的是**当前有效面积** |
| 存档 | `FCosmVesselSystemsState.ChutePhase`（0/1/2）随档保存；旧档只有布尔量，读入时按“主伞已开”处理 |

## 3. 验证

| 检查 | 结果 | 日志 |
|---|---|---|
| `CosmFoundry.Vessel.RecoveryMath`（含状态机与充气曲线） | 通过 | `Tests-20261215-230946.log` |
| `CosmFoundry.Vessel.RecoveryCache`（含两次拉伞与存档往返） | 通过 | 同上 |
| 编辑器全量 | **157/157** | `Tests-20261215-231016.log` |
| Baseline + Flight | **50/50** | `GameplayTests-20261215-231055.log` |

断言的数值：引导伞 18%（250 m² 额定 → 45 m²）、主伞叠加回 250 m²、
充气 0 s 面积为 0、0.75 s 时小于满值、动压 60 kPa 时保持收拢、
引导伞刚开 0.3 s 时主伞不动、1.0 s 且高度 600 m 时升级。

## 4. 未完成

- 伞衣**冲击载荷**没有进结构：开伞瞬间的减速力仍只作用于整体阻力，没有传给关节动载；
- 伞具逐件状态（哪一顶伞、是否撕裂）仍未保存，目前只存阶段；
- 烧蚀与隔热质量损失、多点着陆腿缓冲与动画属于 S6 后续；
- 伞衣外观/动画未接。

## 5. 回退点

标签 `s6a-staged-chutes-20261215`。要退回一次性开伞，把 `DeployParachutes` 直接置
`Main` 并把 `ChuteAreaM2` 的充气斜坡设为 0 即可。
