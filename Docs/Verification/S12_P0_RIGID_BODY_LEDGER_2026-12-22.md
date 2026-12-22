# S12 P0 · 刚体核心与权威力账本 · 2026-12-22

P0 的目标是把整船物理从“多个并行的加速度/力矩累加器”收敛到一个可验证的刚体核心：每个手动积分步生成一份权威力账本，平动、转动与后续结构/热消费都从同一份数据读取。本轮不改玩法调参，不改旧档格式。

## 1. 实现

| 能力 | 位置 | 说明 |
|---|---|---|
| 陀螺项与姿态联合积分 | `FCosmVesselDynamics::AdvanceRotation`（`CosmVesselDynamics.h/.cpp`） | 新增“惯量张量 + 逆张量”重载：`I ω̇ + ω×(Iω) = τ`，RK4 同时积分局部角速度与四元数增量；气动阻尼与 1.8 rad/s 上限保留在步末。原逆张量重载与对角重载保留为旧数值基线。 |
| 权威力账本 | `CosmStructure::FCosmForceLedger`（`CosmStructure.h/.cpp`） | 每行记录 `PartIndex/InstanceId/Source/Point/Force/PureTorque/MassKg/CenterOfMass/MassFlowKgPerSec`；`SumAbout(COM)` 给出总力与总力矩。新增 `Gravity`、`Control` 来源。 |
| 平动改读账本 | `AVessel::IntegrateManualFlight`（`CosmVesselActor.cpp`） | 重力、发动机、RCS、气动、支腿、腹部接触全部写入账本；基础加速度由账本总力除以质量得到，每个接触子步只叠加当步接触。腹部接触账面点取质心，保持旧零力矩行为。 |
| 转动改读账本 | 同上 | 接触力矩不再单独加到角速度；姿态控制力矩以纯力偶行入账，最终转动输入为整步账本总力矩。 |
| 逐部件/逐喷口质量流 | 同上、`CosmVesselRcs.cpp` | 发动机按推力份额、RCS 按喷口份额记录质量流（kg/s，流出为正）；无限燃料作弊下为 0。 |
| 诊断与监测 | `FVesselPerfMetrics`、`CosmPerformanceScenarios.cpp` | 新增 `cosm.physics.ledger_rows/ledger_force_n/ledger_torque_nm/contact_impulse_ns/contact_legs` 五个 gauge；`ManualScale` 场景断言账本行数与合力非零，并随 `Summary.json` 导出。`DumpShadowSectionLoads` 改读账本行。 |

## 2. 验收证据

构建：`CosmFoundryEditor Win64 Development`（`Saved/Logs/Build-CosmFoundryEditor-Development-20261222-121055.log`）。

| 检查 | 结果 | 日志 |
|---|---|---|
| 编辑器全量 `CosmFoundry` | **171/171**（原 168 + 新增 3） | `Saved/Logs/Tests-20261222-121240.log` |
| Baseline + Flight（`-Game`） | **55/55** | `Saved/Logs/GameplayTests-20261222-121315.log` |
| `CosmFoundry.Vessel.RigidBodyGyroscopic` | PASS | `Saved/Logs/Tests-20261222-115255.log` |
| `CosmFoundry.Vessel.ContactConvergence` | PASS | 同上 |
| `CosmFoundry.Vessel.ForceLedger` | PASS | 同上 |
| `CosmFoundry.Performance.ManualScale`（`-Game`） | **1/1**，写入 `PERF-004-20261222-042127-001` | `Saved/Logs/GameplayTests-20261222-122054.log` |

关键数值：

```text
无力矩不对称体 (I=1,2,3; ω0=0.1,0.5,1.0; 10 s)：
  120 Hz  dL/L=4.058e-11  dE/E=1.094e-12
  240 Hz  dL/L=2.542e-12  dE/E=8.376e-14
四腿吊舱倾斜落地（1 m 跌落，4 s，120/240 Hz）：
  120 Hz 压缩 0.3624 m  法向冲量 40225.1 N·s
  240 Hz 压缩 0.3624 m  法向冲量 40225.2 N·s
PERF-004（10 艘手动轨道船，5 s）：
  cosm.vessel.manual_integration_count = 138512
  cosm.physics.ledger_rows        min 1 / median 1 / max 13
  cosm.physics.ledger_force_n     min 118911.9 / median 148285.5 / max 2160343.6 N
```

## 3. 行为影响

- 对称装配在主轴自旋时陀螺项为零；不对称或带横向角速度的组合体开始按完整欧拉方程进动，无力矩角动量在 120 Hz 下的相对误差从旧显式欧拉的量级（约 0.7%/10 s）降到 RK4 截断误差（实测 4.1e-11）。
- 气动力矩改由逐部件气动行求和得到，与旧“合力 × 压心”在未触发 12 g 加速度上限时等价；触发上限时力矩与实际施力一致。推力的账面力矩与旧 `StageThrustCenterLocalM` 估计一致，RCS、支腿逐行力矩与旧解等价；55 项玩法基线全部通过，`PadToDustmoon` 未触发失败或调参。
- `StepForceRecords` 的旧引用改为账本视图 `ForceLedger.Rows`；新增重力/控制等整船行（`PartIndex = INDEX_NONE`），旧消费方按来源过滤不受影响。

## 4. 尚未完成 / 下一阶段

- `Tick` 仍会在整步 `1/120 s` 之外立即积分不足一步的余数；帧率无关的严格定步长累加器与渲染插值留给 S12.5/S12.6 求解器工作。
- 正常 Tick 每个积分调用不超过 `1/120 s`（翻译子步为 1）；若直接以更大 `DeltaSeconds` 调用 `IntegrateManualFlight`，转动仍在该调用末尾统一积分，尚未按接触子步同步推进。
- 摩擦与穿透位置修正仍是速度/位置约束，不经过账本；逐件质量流已记账但阶段燃料仍按填充率共享，供给图与逐箱质量流属于 P1。
- 腹部接触尚未归属到具体部件、力臂取质心；逐部件热（S13）与由账本驱动的权威接头载荷/多边断裂（P1）待接。
