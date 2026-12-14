# S8a 星体自转与固连坐标系 · 2026-12-14

本文件记录 S8 的第一部分：把“行星自转”从视觉开关补成可验证的坐标系基础——角速度、固连/惯性互转、表面拖曳速度，并在自转开启时让停泊船随地表同转。自转仍默认关闭，因此不改变任何既有基线。S7b 记录见 [资源守恒](S7B_RESOURCE_CONSERVATION_2026-12-14.md)。

## 1. 实现

新增 `Plugins/CosmPlanetary/.../Public/CosmBodyFrame.h` + `Private/CosmBodyFrame.cpp`：

| 函数 | 语义 |
|---|---|
| `AngularVelocityRadPerSec(Period, Tilt)` | 宇宙系自转角速度 `axis * 2π/T`，轴按倾角绕局部 +X 旋转，与 `FCosmBodyRotation` 同一约定 |
| `SurfaceVelocityMps(Pos, Center, Omega)` | 固连点的速度 `ω × r`；极点为零、赤道为 `ωR` |
| `ToBodyFixed` / `ToInertial` | 用 `FCosmBodyRotation::Evaluate` 做固连↔惯性互转 |
| `TurnsIn(Elapsed, Period)` | 周期内圈数，负数时间归一到 `[0,1)` |

接入：

- `UCosmPlanetSceneSubsystem::GetEffectiveAngularVelocity(World, Body)`：自转关闭或天体静止时返回零，否则按该天体定义给出角速度。
- `UCosmPlanetSceneSubsystem::PushBodySpinToVessels`：绑定到星历更新，把当前参考天体的角速度推给所有已提升的 `AVessel`（数据型 swarm 记录不参与）。
- `AVessel` 新增 `SetBodyAngularVelocityRadPerSec` / `GetBodyAngularVelocityRadPerSec`。
- `AVessel` 停泊休眠分支：`cosm.SurfaceCorotation=1` 时，静止船的速度取 `ω × r` 而不是零，从而真正“贴着地表随星体转动”；默认 0 保持历史行为。
- `CosmVessel` 模块依赖新增 `CosmPlanetary`（只用到纯函数，不引入循环依赖）。

## 2. 验证证据

构建：`CosmFoundryEditor Win64 Development`（`Saved/Logs/Build-CosmFoundryEditor-Development-20261214-230105.log`）。

| 检查 | 结果 | 日志 |
|---|---|---|
| `Planetary.BodyFrame` + `Planetary.BodyRotation` | 2/2 | `Saved/Logs/Tests-20261214-225220.log` |
| 编辑器全量 `CosmFoundry` | 142/142 | `Saved/Logs/Tests-20261214-230150.log` |
| Baseline + Flight（`-Game`） | 50/50 | `Saved/Logs/GameplayTests-20261214-230223.log` |
| 星历/太阳复测 | 4/4 | `Saved/Logs/GameplayTests-20261214-225810.log` |
| 地表保存 / 恢复 | 1/1、1/1 | `GameplayTests-20261214-225827.log`、`-225846.log` |
| 渲染复测 4 场景 | 4/4 | `Saved/Logs/RenderedGameplayTests-20261214-225904.log` |
| Mod 保存 / 恢复 / 缺包拒绝 | 1/1 ×3 | `Saved/Logs/GameplayTests-20261214-225947.log`、`-230008.log`、`-230028.log` |

夹具数值（周期 86 400 s、半径 2 000 km）：

```text
Omega:               (0, 0, 7.272e-05) rad/s
Equator surface speed: 145.4 m/s
Tilted omega (23.4°):  (0, -2.888e-05, 6.674e-05)
Numeric 0.1958 m/s vs analytic 0.1958 m/s   （60 s 内位移与 ω×r 一致）
```

## 3. 过程中发现并修掉的问题

`FVector::IsNearlyZero()` 的默认容差是 1e-4，而行星自转约 7.3e-5 rad/s，会被直接判成零——这正是“表面速度恒为 0”的根因。改为精确零判定后，赤道速度恢复为 145.4 m/s。这个坑值得记录：任何以 rad/s 为单位的量都不能用默认 `IsNearlyZero`。

## 4. 边界与后续

- **自转仍默认关闭**（`cosm.PlanetRotation=0`）：开启会改变起飞几何与所有已录飞行基线，需要一次专门的基线重录。
- 同转只覆盖“停泊休眠”分支；起飞瞬间是否继承地表速度、大气是否随星体共转、地图/建筑朝向、地面站坐标都还没接。
- 卫星轨道目前仍定义在惯性面；改为行星赤道面是 S8b 的核心议题（会影响月球捕获与旧档迁移）。
- 候选 B 星系参数（恒星引力、卫星距离、SOI）与旧档保护策略未动。
- 下一步 S8b 建议顺序：
  1. 起飞继承 + 大气共转（自转开启时）；
  2. 卫星根数定义面切换 + 旧档迁移；
  3. 候选 B 参数捕获复测与长等待手动→解析切换的速度跳变复现。