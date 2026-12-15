# 着陆制导解耦：进度与剩余阻塞 · 2026-12-15

响应复核表「下一步做着陆段姿态/推力解耦」这一条。S3b 的默认化依赖它，所以先做这一层。

## 1. 改了什么

`CosmLandingGuidance::AdvanceLanding` 里有两处“姿态没对准就关油门”的二元判断，它们让跟踪较慢的飞船在姿态过渡期自由下落，随后要用更大的制动冲量补回来——这正是严格模式烧空燃料的机制。

| 位置 | 原来 | 现在 |
|---|---|---|
| 轨道制动段（Height > 250） | `Alignment > 0.94 ? Size/Accel : 0` | `Clamp(Size / (Accel * max(Alignment, 0.6)), 0, 1)` |
| 末段下降 | `NoseUp > 0.25 ? VerticalLift/(Accel*NoseUp) : 0` | `Clamp(VerticalLift / (Accel * max(NoseUp, 0.35)), 0, 1)` |

两处都改成“按当前对准度折算、但绝不直接砍到零”：姿态越差，所需油门越高（有上限 1.0），而不是零推力自由下落。

## 2. 效果

- **旧合成路径（默认）**：`CosmFoundry.Flight.Landing` 5/5 通过，整仓 149/149、Baseline+Flight 50/50、渲染 4/4——解耦没有改变已录基线。
- **严格模式**：着陆仍然失败，诊断依旧是 `stage fuel 0.0 kg`。也就是说这两处二元门不是唯一原因，燃料在更早的阶段就被烧光了。

## 3. 未隔离的部分

已排除：力矩上限（助力二次限幅已修）、末段油门门、制动段油门门。
待查：燃料究竟在哪个阶段耗尽。需要按阶段（Coast / Approach / 制动 / 下降）记录“剩余燃料 + 高度 + 姿态对准度”的时间序列，才能定位。诊断日志已经把失败瞬间的三要素打出来了，下一步应把它扩展成逐阶段采样。

我倾向于问题出在**姿态过渡期间推力方向长期偏斜**：即使油门不再归零，`max(Alignment, 0.6)` 这类折算仍假设推力可以按比例使用，而真实情况是推力的水平分量在做无用功。要彻底解决，应改为“先摆正、再下降”的分段状态机（alignment-first descent），而不是在同一个控制器里连续折算。

## 4. 验证

| 检查 | 结果 | 日志 |
|---|---|---|
| `Flight.Landing`（默认路径，解耦后） | 5/5 | `Saved/Logs/GameplayTests-20261215-182654.log` |
| 编辑器全量 | 149/149 | `Saved/Logs/Tests-20261215-182847.log` |
| Baseline + Flight | 50/50 | `Saved/Logs/GameplayTests-20261215-182921.log` |
| 渲染复测 4 场景 | 4/4 | `Saved/Logs/RenderedGameplayTests-20261215-183456.log` |
| 严格模式对照 | 仍燃料耗尽 | `GameplayTests-20261215-182546` 系列 |

## 5. 下一步

1. 在 `AdvanceLanding` 加逐阶段遥测（燃料/高度/对准度），用一次严格模式运行定位耗尽点；
2. 按定位结果改成分段控制：`AlignmentFirst`（只摆正、维持高度）→ `Brake` → `Terminal`；
3. 通过后再翻 `cosm.ActuatorAuthority=1`，复测着陆、对接并重录基线。