# 审查响应：助力二次限幅与自转注册 · 2026-12-15

响应 [进度总览](PROGRESS_2026-12-15.md) 与 [交接文档](../DEVELOPMENT_HANDOFF_2026-12-13.md) 复核表的两条 P1：S3b 的助力二次限幅、S8b 的自转周期与倾角注册。

## 1. S3b：助力被第二次限幅吃掉（审查发现属实）

复核指出“不能用现有倍率实验排除力矩不足”。核对后确认了根因：

```cpp
Authority.MaxTorqueNm = LastActuatorAuthority.MaxTorqueNm * Assist;   // 第一次：放大
...
CosmActuators::ClampTorque(LastActuatorAuthority, RequestedTorque, WheelTorque); // 第二次：用原始权限再夹一次
```

第二处仍传入**未放大**的 `LastActuatorAuthority`，把结果夹回真实力矩，所以 ×60 与 ×100000 表现完全一致——这也解释了上一轮“放大到 1e5 仍失败”的异常现象。

修复方式：把放大后的权限做成一份 `Assisted`，第一次限幅与 `ClampTorque` 共用同一份，助力只作用一次。

### 修复后的实测

| 配置 | 结果 |
|---|---|
| 严格模式、助力 60 | 着陆仍失败 |
| 严格模式、助力 1000 | 着陆仍失败 |

新增诊断日志（`CosmLanding: insufficient thrust - stage fuel 0.0 kg, thrust 960000 N, mass 7290 kg, accel 0.00 vs gravity 9.80 m/s^2`）给出了确定原因：**推进剂在触地前耗尽**（当前级燃料 0.0 kg），不是力矩不足、也不是 TWR 不足。

所以复核的第一条意见修正了上一轮的结论（“瓶颈是力矩施加方式”）——准确说法是：**下降段姿态跟踪偏差导致燃料提前烧完**。下一步必须做的是着陆段的姿态/推力分配（让姿态滞后不额外耗燃料），而不是继续调倍率。

默认值仍为 0；`cosm.ActuatorAssist` 默认 60，等待着陆制导改造后再翻。

## 2. S8b：自转周期与倾角没有注册（审查发现属实）

`FCosmBodySpec` 已有 `RotationPeriodSec`/`AxialTiltDeg`，但**世界创建时从未从 `UPlanetDefinition` 拷贝**，所以星球注册表里所有天体都是静止的，`cosm.EquatorFrame` 与表面同转永远看到零角速度。

修复：`ACosmFoundryGameMode` 注册天体时补两行：

```cpp
Spec.RotationPeriodSec = Definition->RotationPeriodSec;
Spec.AxialTiltDeg = Definition->AxialTiltDeg;
```

新增 `CosmFoundry.Orbital.RotationRegistration`（游戏上下文）实测：

```text
Registered bodies: 7, spinning: 5, tilted: 5
Home spin: 7.272e-05 rad/s (period 86400 s)
```

7 个天体里 5 个带周期与倾角，主星（恒星）与一个无定义天体保持静止——符合预期。

## 3. 验证

| 检查 | 结果 | 日志 |
|---|---|---|
| `Orbital.RotationRegistration` | 1/1 | `Saved/Logs/GameplayTests-20261215-180151.log` |
| 编辑器全量 `CosmFoundry` | 149/149 | `Saved/Logs/Tests-20261215-181034.log` |
| Baseline + Flight（`-Game`） | 50/50 | `Saved/Logs/GameplayTests-20261215-181110.log` |
| 严格模式诊断（默认值未翻） | 燃料耗尽证据 | `GameplayTests-20261215-181045.log` 系列 |
| 星历/太阳 | 4/4 | `Saved/Logs/GameplayTests-20261215-181654.log` |
| 地表保存 / 恢复 | 1/1、1/1 | `GameplayTests-20261215-181713.log`、`-181735.log` |
| 渲染复测 4 场景 | 4/4 | `Saved/Logs/RenderedGameplayTests-20261215-181759.log` |
| rails 分级 | 1/1 | `Saved/Logs/GameplayTests-20261215-181936.log` |

## 4. 对复核表其余条目的处置

| 复核项 | 本轮处置 |
|---|---|
| P1 S3b 助力二次限幅 | 已修复并留下燃料耗尽证据；默认值待着陆制导改造 |
| P1 S8b 自转注册 | 已修复并加回归测试 |
| P2 S8c/S2 B 档范围、完整惯量 | 未动；B 档仍需分层标定 |
| P2 S4–S7 连接图、载荷、开伞分段、容器化 | 未动 |
| 发布前 Win64 包与 CI | 未动 |

## 5. 下一步建议

1. 着陆制导：把“姿态目标”与“推力需求”解耦（下降段优先保证推力沿反速度方向，姿态允许滞后），使严格模式不再额外耗燃料；
2. 给参考箭补 RCS 块，低油门段提供姿态权限；
3. 上述完成后翻 `cosm.ActuatorAuthority=1`，复测着陆/对接并重录基线。