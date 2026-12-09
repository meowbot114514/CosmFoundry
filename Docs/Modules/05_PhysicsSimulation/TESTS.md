# 05 · Physics & Simulation — 测试用例

> 当前：4 项轨道自动化、1 项同帧映射回归、1 项自动转移 smoke

## 1. 自动化

| ID | 测试 | 覆盖 | 状态 |
|---|---|---|---|
| SIM-A01 | `CosmFoundry.Orbital.KeplerRoundTrip` | 圆/椭圆状态→根数→传播 | PASS |
| SIM-A02 | `CosmFoundry.Orbital.HyperbolicRoundTrip` | 双曲状态→根数→传播 | PASS |
| SIM-A03 | `CosmFoundry.Orbital.LambertTransfer` | 四分之一轨道 Lambert 到达 | PASS |
| SIM-A04 | `CosmFoundry.Orbital.SoiRerootMath` | 绝对→新 SOI 相对状态/双曲判定 | PASS |
| SIM-A05 | `CosmFoundry.Sim.RailsManualHysteresis` | 模式切换阈值/滞回 | TODO |
| SIM-A06 | `CosmFoundry.Sim.FiniteBurnDv` | 有限点火 Δv/时长/质量流率 | TODO |
| SIM-A07 | `CosmFoundry.Sim.GroundContact` | 弹簧接触稳定/不穿地 | TODO |
| SIM-A08 | `CosmFoundry.Sim.Determinism` | 固定步长可重放 | TODO |
| SIM-A09 | `CosmFoundry.Core.PlanetFrameAlignment` | 天体位置、SOI 锚点与行星 Actor 的同帧映射 | PASS |
| SIM-A10 | `CosmFoundry.Performance.SOITransition` | 120/240/480 m/s 进入 Dustmoon SOI，重根与有限状态 | PASS |
| SIM-A11 | `CosmFoundry.Performance.BackgroundTransfer` | 真实自动转移至 Dustmoon 捕获，燃料消耗 | PASS |
| SIM-A12 | `CosmFoundry.Performance.TimeWarpSweep` / `OriginRebase` | 1/10/100/1000/100000× warp；10/50/200 次 rebase | PASS |

本轮变更后出发段 smoke 通过，见 `Saved/Logs/AutoTransferSmoke-20261204-004259.log`。编辑器和打包版的 104 km 投放记录见 [Planet & Terrain 验收](../02_PlanetTerrain/TESTS.md)。

## 2. 无渲染 smoke

```powershell
.\Scripts\Test\RunAutoTransferSmoke.cmd
```

通过条件：

```text
CosmSmoke: AutoTransfer PASS target=Dustmoon phase=1
```

覆盖：

- 启动路径（无 `-ExecCmds`，控制器 timer）。
- 目标选择/路线步骤。
- 本地 Lambert 出发节点。
- 阶段 1 出发。

未覆盖：

- 日心滑行、捕获椭圆、圆轨的完整往返。
- 有限点火在真实帧率下的超调/闭环。

## 3. 手工验收

| ID | 场景 | 步骤 | 期望 |
|---|---|---|---|
| SIM-M01 | 圆轨稳定 | 160 km 圆轨 rails 1000× | 高度/速度不漂移 |
| SIM-M02 | SOI 交班 | 月球转移跨 SOI | 轨道连续；无瞬移 |
| SIM-M03 | 再入 | 从轨道再入 | 热/过载可观测；不解体异常 |
| SIM-M04 | 着陆 | PQS 山坡着陆 | 接触稳定；不穿地/不弹飞 |
| SIM-M05 | 节点 | 创建/执行节点 | 预测轨道与实际接近 |
| SIM-M06 | 自动转移 | 7 键自动转移 | 有限点火；到达目标 SOI |
| SIM-M07 | 高倍速安全 | 近地加速 | warp cap 生效；不穿大气 |

## 4. 日志断言

| 关键字 | 用途 |
|---|---|
| `CosmAuto: start` | 自动转移开始/路线 |
| `CosmAuto: local lambert node dV=` | 出发节点 |
| `CosmSmoke: AutoTransfer PASS` | smoke 通过 |
| `CosmTouchdown: PQS landing` | 着陆 |
| `CosmVis` | 高度/块数/层状态 |

## 5. 缺口

1. 没有 rails/manual 切换的自动化测试。
2. 没有有限点火时长/Δv 的数学测试。
3. 没有地面接触/穿地回归。
4. 没有完整 Foundry-1 → Ceria → Foundry-1 的端到端自动转移测试。
5. 没有确定性/回放测试。
