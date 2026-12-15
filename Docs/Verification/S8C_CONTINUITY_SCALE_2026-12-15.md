# S8c 连续性、尺度档案与固连帧一致性 · 2026-12-15

> **集成复核**　当前 B 档将所有非根天体的半长轴乘 3，只有显式正值 SOI 覆盖参数直接乘 1.5。长步数学用例不覆盖实际手动飞行交接。 见 [进度总览](PROGRESS_2026-12-15.md)。

本文件记录 S8 收尾的三项：长步连续性回归、B 尺度档案与存档守卫、两套自转入口的一致性。S8b 记录见 [赤道面轨道与大气共转](S8B_EQUATOR_FRAME_2026-12-15.md)。

## 1. ① 长步连续性（速度跳变类问题的回归保护）

字段报告的故障是“长时间等待后从手动转解析轨道出现速度跳变”。它有两个可能来源：解析状态落后于宇宙时钟（已由 `LeaveRailsNow` 先 `AdvanceRails` 修过），以及长步后重建圆锥曲线的精度损失。

`CosmFoundry.Orbital.TransitionContinuity` 锁定第二个来源：24 组随机根数（近地点 7000–9000 km、偏心率 0–0.35、六组倾角/升交点/近点幅角/平近点角）× 3 个步长（60 s、48 196 s、250 000 s），比较“直接传播到 T+Δt”与“T 处解状态 → 重建根数 → 传播到 T+Δt”，要求位置误差 < 1 km、相对速度误差 < 1e-6。

```text
Continuity: 72 cases, worst position 0.000 m, worst relative velocity 1.14e-12
```

结论：重建路径本身不会注入速度跳变。若现场再复现，问题只能在时钟/历元同步一侧，本测试可作为“不是轨道数学”的排除证据。

## 2. ② B 尺度档案与旧档保护

新增 `Source/CosmFoundry/Public/CosmWorldScale.h` + `Private/CosmWorldScale.cpp`：

| 档案 | Id | 恒星 GM | 卫星距离 | SOI |
|---|---|---|---|---|
| A（默认，出厂） | `A` | ×1.0 | ×1.0 | ×1.0 |
| B（候选真实尺度） | `B` | ×2.0 | ×3.0 | ×1.5 |

- 由命令行 `-CosmScale=A|B` 选择，缺省或未知一律回退 A。
- `ApplyToBody` 在世界创建注册天体时应用：根天体乘恒星 GM；非根天体乘半长轴；显式 SOI 半径乘系数。A 档案是恒等变换，出厂数值逐位不变。
- **旧档保护**：存档头新增 `ScaleProfile`（默认 `"A"`，旧档反序列化后即为 A）；保存写当前档案，读档若与当前档案不一致则报错拒绝：

```text
Save '<slot>' was authored with world scale 'B' but this build runs 'A'
```

这样 B 档案不会静默把旧档的每个天体位置、SOI 与转移窗口全部改写。

## 3. ③ 两套自转入口的一致性

行星 Actor 用 `FCosmBodyRotation::Evaluate` 摆姿态，飞船用 `FCosmBodyFrame::AngularVelocityRadPerSec` 随地表同转。两者若不一致，自转开启后飞船会相对地面漂移。

`CosmFoundry.Planetary.FrameConsistency` 断言：

1. 四元数路径的数值速度与 `ω × r` 一致（0.05 s 探针，误差 0.000529 m/s）；
2. 固连点在 1 s / 600 s / 1 天 / 3 天后仍回到同一局部坐标（1e-6）；
3. 静止且无倾角的世界保持单位四元数与零角速度。

> 记录一个测试自身的陷阱：最初用 120 s 的欧拉弦去比四元数弧，得到 15 245 m 的“漂移”——那是弦与弧的几何差（`r(1−cos θ)`），不是代码错误。改用短步数值微分后误差降到 5e-4 m/s。

## 4. 验证证据

构建：`CosmFoundryEditor Win64 Development`（`Saved/Logs/Build-CosmFoundryEditor-Development-20261215-021246.log`）。

| 检查 | 结果 | 日志 |
|---|---|---|
| `Orbital.TransitionContinuity` + `World.ScaleProfile` + `Planetary.FrameConsistency` | 3/3 | `Saved/Logs/Tests-20261215-021255.log` |
| 编辑器全量 `CosmFoundry` | 146/146 | `Saved/Logs/Tests-20261215-021326.log` |
| Baseline + Flight（`-Game`） | 50/50 | `Saved/Logs/GameplayTests-20261215-021358.log` |
| 星历/太阳复测 | 4/4 | `Saved/Logs/GameplayTests-20261215-021852.log` |
| 地表保存 / 恢复 | 1/1、1/1 | `GameplayTests-20261215-021910.log`、`-021929.log` |
| 渲染复测 4 场景 | 4/4 | `Saved/Logs/RenderedGameplayTests-20261215-021947.log` |
| Mod 保存 / 恢复 / 缺包拒绝 | 1/1 ×3 | `Saved/Logs/GameplayTests-20261215-022029.log`、`-022049.log`、`-022109.log` |

## 5. 边界

- B 档案的系数是**候选值**（2×/3×/1.5×），只用于验证“档案机制 + 存档守卫”，没有做过捕获、转移窗口与旧档迁移的实测标定；采用前需要一轮专门的 B 星系任务复测，并决定是否重录根数。
- 存档守卫只比较档案 Id，不提供自动迁移；从 A 迁到 B 需要显式迁移工具（把根数按系数缩放并写回）。
- 连续性测试覆盖的是重建路径，不含真实帧调度与时钟滞后；后者需要现场日志复现。
- 固连帧统一只做了一致性验证；地图标记、建筑朝向、地面站坐标仍是各自实现，尚未统一到 `FCosmBodyFrame`。
- 自转仍默认关闭，所以“自转开启的整套基线”仍未重录。

## 6. 下一步

1. 用 `-CosmScale=B` 跑一次捕获与转移，决定是否采用 B 参数；
2. 若采用，写 A→B 的根数迁移工具并更新旧档策略；
3. 把地图/建筑/地面站坐标切到固连帧，然后重录自转开启基线。