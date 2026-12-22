# S12 P1 · 权威接头载荷与真实断裂 · 2026-12-22

P1 把 S12.3/S12.4 从“纯函数 + 影子对照”推进到权威链路：每个手动积分步由力账本构造逐部件截面载荷，按拉压/剪切/弯曲/扭转四模式利用率判断失效，所有超限主连接可在同一子步一起断开，再由剩余连接（含支撑杆）求连通分量。P0 记录见 [S12_P0_RIGID_BODY_LEDGER_2026-12-22](S12_P0_RIGID_BODY_LEDGER_2026-12-22.md)。

## 1. 实现

| 能力 | 位置 | 说明 |
|---|---|---|
| 接头容量与利用率 | `CosmStructure.h/.cpp` | 新增 `FCosmJointCapacity`、`FCosmJointUtilization`、`PartJointStrengthN`、`JointCapacityN`、`EvaluateJointUtilization`、`FindFailedPrimaryJoints`。四模式利用率取绝对值除以各自额定值，最大者决定是否失效；未定级（容量 ≤ 0）不计失效。每条边额定强度取两端部件较低值（`FCosmJoint::StrengthN`）。 |
| 权威截面载荷 | `CosmVesselDamage.cpp` | `ComputeSectionLoadsInternal` 由 `ForceLedger` 逐部件外力 + 逐部件重力 + 转动惯量需求构造 `ComputeSectionLoads` 输入；`StepAlphaLocal` 改为 `I⁻¹(τ − ω×Iω)`。另提供冲击压溃减速度场 (`ComputeImpactSectionLoads`) 与 `FindOverloadedJoints`。 |
| 闭环 / 支撑杆刚度分配 | `CosmStructure.cpp` | 新增 `FCosmEdgeLoad` 与 `ComputeSectionLoadsWithBraces`：存在 brace 时把每条主连接与支撑杆当作 6 自由度弹簧（平动 `StrengthN/L`、转动 `StrengthN`），固定根节点，解装配刚度方程得到各边载荷；主连接与支撑杆按刚度共同分担。部件数 > 128 的带杆装配回退树形求解，避免每步 O(N³)。 |
| 逐步判定 | `CosmVesselActor.cpp` | 每个手动积分步在断裂前评估所有边（含支撑杆）的四模式利用率，替代旧的 `LastAero.LoadN > MinJointStrengthN` 和 `ComputeJointLoad` 判据；`MaxJointUtilization` 写入 `CosmPerf`。热失效仅在 `HeatDamage=1` 且未断裂时触发。 |
| 多边同时失效 | `CosmVesselDamage.cpp` | `FindOverloadedJoints` 返回所有 `MaxUtilization >= 1` 的边索引；`ResolveStructuralFailure` 一次移除全部失效主连接与失效支撑杆，再按剩余主连接 + 支撑杆边求无向连通分量。 |
| 分量与支撑杆 | 同上 | 幸存分量包含原根；其余连通分量各自处理。跨越断口的支撑杆保留连通并把分支留在船体，随后提升为新的主连接（`ParentAttach=3`，从 `Braces` 移除）。支持多断口与根部件被移除（选最重分量作为幸存者）。 |
| 分量独立飞行 | 同上 | 多部件脱离分量（≥ 2 件，如整段助推器）生成独立 `AVessel`：重新映射级号、按母船各阶段填充率转移燃料与电量，设置独立 ID、速度（含绕原 COM 的 `ω×r`）与角速度，带完整可视/质量/资源/拓扑，可继续飞行或被托管。单部件脱离仍生成 `ACosmDebris`。守恒审计同时计入独立子船与碎片。`GetLastDetachedVesselCount()` 可查。 |
| 指挥舱可毁 | 同上 | 热失效选择不再跳过 `bIsCommand` 部件；若失效部件是根（无父连接），单独移除该部件并从剩余分量中选最重者。 |
| 无网格碎片 | `CosmDebris.cpp` | `InitDebris` 允许空网格：仍生成携带质量/速度/自旋的物理 `ACosmDebris`，只是隐藏渲染；断裂生成不再因缺网格回滚。 |
| 诊断 | 同上 | 失效时逐边输出 `CosmFractureEdge`（brace/edge/child/四模式载荷与利用率），保留 `CosmShadowLoads` 旧解对照、`CosmFractureConservation` 与 `GetLastFractureJointCount()`。 |

## 2. 验收证据

构建：`CosmFoundryEditor Win64 Development`（`Saved/Logs/Build-CosmFoundryEditor-Development-20261222-142909.log`）。

| 检查 | 结果 | 日志 |
|---|---|---|
| 编辑器全量 `CosmFoundry` | **173/173** | `Saved/Logs/Tests-20261222-142926.log` |
| Baseline + Flight（`-Game`） | **59/59**（原 55 + 新增 4） | `Saved/Logs/GameplayTests-20261222-143002.log` |
| `CosmFoundry.Performance.ManualScale`（`-Game`） | **1/1**，报告 `PERF-004-20261222-063754-001` | `Saved/Logs/GameplayTests-20261222-143736.log` |

新增/更新的测试：

- `CosmFoundry.Vessel.JointUtilization`（编辑器）：四模式容量与利用率、最坏模式判定、未定级保护、`FindFailedPrimaryJoints` 单边与多边同时失效。
- `CosmFoundry.Vessel.BraceLoadSharing`（编辑器）：三点带支撑杆模型，树形根关节承载 6000 N；刚度求解后主根关节 4488.9 N + 支撑杆 1511.1 N = 6000 N，发动机关节 488.9 N + 支撑杆 1511.1 N = 2000 N，验证闭环按刚度分配与静力平衡。
- `CosmFoundry.Flight.StructuralLoads`（玩法）：
  - 真空自由落体 0.25 s 后权威截面载荷：最大内力 **0.00 N**、最大内力矩 **0.00 N·m**（重量 164610 N），无失效；
  - 50% 油门点火后：推力 480000 N，最大截面力 148189 N、最大弯矩 107437 N·m、最大利用率 **0.002**，不误断。
- `CosmFoundry.Flight.CommandOverheat`（玩法）：`HeatDamage=1` 下指挥舱 `probe_octo` 作为最低温度上限部件被移除，幸存者只剩 `tank_s_short`，无指令模块不可操作，碎片存在，质量/动量误差 0。
- `CosmFoundry.Flight.BraceRetainsBranch`（玩法）：主连接失效但支撑杆跨越断口，三分量保持连通、提升为新的主连接、无碎片生成。
- `CosmFoundry.Flight.FractureFleetRoundTrip`（玩法）：85 m/s 硬着陆产生母船 + 独立脱离子船（2 艘船）；保存后重载，母船与脱离子船的拓扑、部件数、质量与身份均保持；日志 `Restored fleet: 2 vessel(s)`。
- `CosmFoundry.Flight.LocalFracture`（既有）：热断裂仍只移除最弱伞，存读档保持。
- `CosmFoundry.Flight.Landing.HardContact`（既有）：85 m/s 硬着陆同时断 **3 条主连接**（`upper_tank` / `upper_engine` / `booster_tank`），最坏利用率 18–32（取决于撞击帧），脱离的 10 个部件组成 1 艘独立 `AVessel`（`GetLastDetachedVesselCount()==1`，带自身拓扑与质量），质量误差 0、动量误差 `1e-10` 量级、角动量误差 `1e-11` 量级；`RepeatImpact` 复测通过。

监测样本（PERF-004，10 艘手动轨道船，5 s）：

```text
cosm.vessel.manual_integration_count = 130559
cosm.physics.ledger_rows               count 130559  min 1  median 1  max 13
cosm.physics.max_joint_utilization     count 130559  min 2.97e-16  median 2.13e-14  max 0.0210
```

## 3. 行为影响

- 失效判据从“最低强度且超过旧等效载荷”的单个关节，变为“所有主连接与支撑杆按四模式利用率超过 1 一起失效”；旧 `ComputeJointLoad` 只保留在 `CosmStructure` 纯函数测试、HUD 与 `CosmShadowLoads` 日志对照中。
- 带支撑杆的装配不再只把杆当“断后改接”的连通备份：正常飞行时按刚度与主连接共同承载，支撑杆自身过载也会失效；超过 128 件的超大型带杆装配回退树形求解并保留连通规则。
- 多部件脱离分量作为独立 `AVessel` 继续物理/轨道模拟，燃料按级填充率转移、电量按当前比例转移，并参与质量/动量/角动量守恒审计；单件脱离仍为 `ACosmDebris`。
- 正常上升、轨道、月球转移与着陆基线全部通过；`PadToDustmoon` 未触发任何误断。

## 4. 尚未完成 / 下一步

- **失效时间窗与损伤累积**：当前按单步利用率 ≥ 1 立即断裂，尚未实现持续载荷窗口、接头疲劳/损伤累积与冲击吸能标定；冲击仍用压溃减速度场代入截面载荷，未接入接触冲量/吸能与实际压溃行程。
- **指挥舱冲击损毁**：热失效路径已验证指挥舱可毁；冲击路径只能断有父连接的分量，根指挥舱本身仍不会被撞击单独移除。
- **接头参数标定**：容量仍为“两端较弱部件干质量 + 发动机 1.2 倍”的旧额定值和固定 1 m 等效力臂；`bStrutsEnabled` 仍以全局 2.6 倍乘子作用于所有主连接，未按实际支撑杆数量/接头面积缩放；刚度模型的平动/转动刚度比例待材料数据标定。
- **超大型带杆装配**：> 128 部件时不运行刚度求解，只保留树形载荷 + 支撑杆连通/提升规则；完整柔性约束与大规模并行求解属于 S12.5。
- **逐部件热 (S13)**：热失效仍用全船单一 `HeatTempK`，逐部件温度/热流/烧蚀待 S13。
