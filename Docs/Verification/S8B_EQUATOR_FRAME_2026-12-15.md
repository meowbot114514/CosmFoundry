# S8b 赤道面轨道与大气共转 · 2026-12-15

> **集成复核**　数学用例通过，但实际星系初始化仍缺周期和倾角赋值。开启开关后的端到端行为未验收。 见 [进度总览](PROGRESS_2026-12-15.md)。

本文件记录 S8 的第二部分：把“卫星根数以惯性面还是行星赤道面为基准”做成可选实现，并让大气在自转开启时随地表共转。两项都由开关控制，默认关闭，因此既有基线不变。S8a 记录见 [星体自转与固连帧](S8A_BODY_FRAME_2026-12-14.md)。

## 1. 赤道面轨道（`cosm.EquatorFrame`，默认 0）

数据层：`FCosmBodySpec` / `FCosmBodyInfo` 新增 `RotationPeriodSec`、`AxialTiltDeg`，`RegisterBody` 透传。默认 0 表示不自转，等价于旧行为。

求解层：`UCosmOrbitSubsystem::ResolveBodyState` 在开关打开且母天体自转时，把母体相对状态按母体自旋转到惯性系，并补上旋转速度项：

```text
RotatedPos = Spin(t) * Pos
RotatedVel = Spin(t) * Vel + ω × RotatedPos
```

其中 `Spin` 来自 `FCosmBodyRotation::Evaluate`，`ω` 来自 `FCosmBodyFrame::AngularVelocityRadPerSec`，与 S8a 的固连帧同一套约定。

默认关闭时完全走旧路径（`Pos`、`Vel` 原样相加），所以月球捕获、转移与旧档都不受影响。开启后旧存档的根数会被解释为赤道面根数——这是**语义切换**，需要配合一次旧档迁移与基线重录，当前只在调试与专项测试中启用。

## 2. 大气共转（`cosm.SurfaceCorotation`，默认 0）

`IntegrateManualFlight` 在计算气动前把来流速度改为相对大气的速度：

```text
AirVel = RelVel - ω × r
```

自转关闭或 `ω = 0` 时 `AirVel == RelVel`，与历史行为逐位一致。开启后，停在地表的飞船不再被“自己制造的风”吹动，上升段的气动角也与地面坐标系一致。

起飞继承：停泊分支在 S8a 已把静止速度设为 `ω × r`；解除休眠后 `ManualRelVelMps` 继续作为积分初值，所以离地瞬间自然继承地表速度，无需额外代码。

## 3. 验证证据

构建：`CosmFoundryEditor Win64 Development`（`Saved/Logs/Build-CosmFoundryEditor-Development-20261215-020003.log`）。

| 检查 | 结果 | 日志 |
|---|---|---|
| `Orbital.EquatorFrameMath` + `Planetary.BodyFrame` | 2/2 | `Saved/Logs/Tests-20261215-015034.log` |
| 编辑器全量 `CosmFoundry` | 143/143 | `Saved/Logs/Tests-20261215-020017.log` |
| Baseline + Flight（`-Game`） | 50/50 | `Saved/Logs/GameplayTests-20261215-020049.log` |
| 星历/太阳复测 | 4/4 | `Saved/Logs/GameplayTests-20261215-015623.log` |
| 地表保存 / 恢复 | 1/1、1/1 | `GameplayTests-20261215-015641.log`、`-015700.log` |
| 渲染复测 4 场景 | 4/4 | `Saved/Logs/RenderedGameplayTests-20261215-020541.log` |
| Mod 保存 / 恢复 / 缺包拒绝 | 1/1 ×3 | `Saved/Logs/GameplayTests-20261215-015851.log`、`-015912.log`、`-015931.log` |

`EquatorFrameMath` 断言：赤道点获得 `ωr` 的速度增量、极点不获得、固连↔惯性往返精确、静止母体不做任何变换。

## 4. 边界

- 两个开关默认关闭；开启 `cosm.EquatorFrame` 会把旧档的惯性面根数重新解释为赤道面根数，需要迁移策略才能作为默认。
- 大气共转只影响前台的 `SampleAeroAcceleration`；后台舰队模拟没有气动，因此无需处理。
- 尚未做：候选 B 星系参数捕获复测、长等待后手动→解析轨道的速度跳变复现、以及自转开启后的完整基线重录。
- 地图标记、建筑朝向、地面站坐标、测绘航向仍按惯性/固连混合处理，未统一。

## 5. 下一步

1. 在候选 B 星系复现长等待后的速度跳变（交接文档 3.3 第一条）。
2. 决定是否采用 B 参数；若采用，同步调整恒星引力、卫星距离与半径、SOI，并给旧档写保护策略。
3. 统一地图/建筑/地面站到固连帧，然后重录自转开启的整套基线。