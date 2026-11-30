# 08 · Agent & Evaluation — 测试用例

> 当前：0 项（模块未实现）

## 1. 自动化

| ID | 测试 | 覆盖 | 状态 |
|---|---|---|---|
| AGT-A01 | `CosmFoundry.Agent.ObservationSchema` | 字段/单位/序列化/版本 | TODO |
| AGT-A02 | `CosmFoundry.Agent.ActionSchema` | 限幅/边沿触发/非法动作 | TODO |
| AGT-A03 | `CosmFoundry.Agent.ResetStep` | Reset/Step 返回结构 | TODO |
| AGT-A04 | `CosmFoundry.Agent.Determinism` | 同种子/动作一致 | TODO |
| AGT-A05 | `CosmFoundry.Agent.Replay` | 记录/重放一致 | TODO |
| AGT-A06 | `CosmFoundry.Agent.OrbitTask` | 入轨成功/失败 | TODO |
| AGT-A07 | `CosmFoundry.Agent.LandTask` | 着陆成功/坠毁 | TODO |
| AGT-A08 | `CosmFoundry.Agent.Headless` | `-nullrhi` 启动/退出/结果文件 | TODO |

## 2. 任务验收

### `orbit_insertion`

- 初始：地面或低空。
- 动作：油门/姿态/分级。
- 成功：近地点 > 大气顶，`e < 0.1`，存活。
- 失败：坠毁、燃料耗尽、超时。
- 记录：时间、燃料、最终轨道。

### `land_site`

- 初始：近地轨道/下降段。
- 成功：接地速度 < 阈值、位置误差 < 阈值、姿态在容差内。
- 失败：坠毁、翻倒、超时。
- 记录：接地速度、位置误差、剩余燃料。

### `transfer_to_moon`

- 成功：进入目标 SOI，捕获后 `e < 1`。
- 失败：逃逸、撞击、超时。
- 记录：出发 Δv、到达 Δv、总时间。

## 3. Headless 运行

```powershell
UnrealEditor-Cmd.exe <project> -game -nullrhi -unattended `
  -ExecCmds="CosmAgent.Run Task=orbit_insertion Seed=1; Quit" `
  -abslog=Saved/Logs/Agent-orbit.log
```

检查：

- 进程退出码 0。
- 结果文件包含 `task/seed/success/score/time/fuel`。
- 无 UI/HUD 依赖错误。

## 4. 回放

- 记录 `header + frames`。
- 重放时逐步比较观测（容差 1e-6 或任务定义）。
- 事件（分级/SOI/着陆/失效）必须一致。

## 5. 缺口

1. 模块未实现，所有测试为 TODO。
2. 没有协议版本/兼容测试。
3. 没有多环境隔离/并行测试。
4. 没有 cheat/越权动作审计测试。
