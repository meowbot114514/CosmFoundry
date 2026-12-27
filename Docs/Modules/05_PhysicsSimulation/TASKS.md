# 05 · Physics & Simulation — 开发任务

> 状态：TODO / DOING / DONE / BLOCKED

## 1. 已完成

| ID | 任务 | 优先级 | 状态 | 证据 |
|---|---|---|---|---|
| SIM-T01 | 天体注册/SOI/重力 | P0 | DONE | `CosmOrbitSubsystem` |
| SIM-T02 | Kepler 椭圆/双曲 | P0 | DONE | `CosmKepler` + 2 项测试 |
| SIM-T03 | Lambert | P0 | DONE | `CosmLambert` + 测试 |
| SIM-T04 | rails/manual 双模式 | P0 | DONE | `AVessel` |
| SIM-T05 | 体相对 manual 积分 | P0 | DONE | `ManualRelPosM` / `ManualRelVelMps` |
| SIM-T06 | SOI 重根 | P0 | DONE | `AVessel::UpdateModes` + 测试 |
| SIM-T07 | 机动节点/节点链 | P0 | DONE | `FCosmManeuverNode` |
| SIM-T08 | 有限点火 | P0 | DONE | `UpdateNodeBurn` |
| SIM-T09 | 自动转移 + smoke | P0 | DONE | `RunAutoTransferSmoke` |
| SIM-T10 | 气动/再入热/结构近似 | P1 | DONE | `CosmVesselAero`、`AVessel` |
| SIM-T11 | PQS 地面接触弹簧 | P0 | DONE | `SetGroundContact` |

## 2. 进行中 / 下一步

| ID | 任务 | 优先级 | 状态 | 依赖 | 验收 |
|---|---|---|---|---|---|
| SIM-T12 | n-body 可选求解器 | P2 | TODO | SIM-T01 | 不改变现有 SOI 消费者接口 |
| SIM-T13 | 固定步长/可重放 manual | P2 | TODO | 无 | 同输入同状态；可录制回放 |
| SIM-T14 | 分离/对接约束 | P1 | TODO | 04 分离拓扑 | 子级独立轨道/相对状态正确 |
| SIM-T15 | 热模型分层/烧蚀 | P2 | PARTIAL | [逐件热力与烧蚀](../../Design/VESSEL_HEAT.md) | 防热盾差异可观测，材料分层另计 |
| SIM-T16 | 气动跨音速/激波 | P2 | TODO | 无 | 跨音速阻力峰合理 |
| SIM-T17 | 自动转移闭环修正 | P1 | TODO | SIM-T08 | 到达误差收敛；不 teleport |
| SIM-T18 | 碰撞/接触回归 | P1 | TODO | 02 PQS | 高速/斜坡着陆不穿地/不弹飞 |
| SIM-T19 | 整箭力矩操控 P0：抽出姿态纯函数 + 单测 | P0 | DONE | 无 | `CosmAttitude.h/.cpp` + 5 项测试；现有手感不变 |
| SIM-T20 | 整箭力矩操控 P1：合成力矩走完整管线 | P0 | DONE | SIM-T19 | `StepAttitudeControl`；行为等价；SAS 关后无残留角速度 |
| SIM-T21 | 整箭力矩操控 P2：摆角/CMG/RCS 真实权限 | P1 | TODO | SIM-T20 | R1–R3 参考箭可转向；无权限不转 |
| SIM-T22 | 整箭力矩操控 P3：调参/基线重录 | P2 | TODO | SIM-T21 | 手工飞完 M0–M4 |

方案见 [整箭力矩操控](ATTITUDE_CONTROL.md)。

## 3. 节点/自动转移约束

自动转移实现必须满足：

1. 只通过 `FCosmManeuverNode` 和有限推力改变速度。
2. 不调用 `UCosmTimeSubsystem::SetUniverseTime`。
3. 不直接写 `AVessel` 的最终轨道/位置（交接点除外，且要有明确记录）。
4. 每个阶段有 Δv/时间/目标轨道断言。
5. smoke 日志必须出现 `AutoTransfer PASS`。

## 4. 风险

- n-body 会与现有“最深 SOI 重力”契约冲突；建议作为可选求解器，不替换默认。
- 固定步长会改变现有手感/性能；先做诊断模式，再决定是否默认。
- 精确碰撞/分离约束会显著增加物理成本；需要 LOD/睡眠策略。
- 自动转移在低推重比/长点火下容易超调；闭环修正优先于更复杂的规划。
