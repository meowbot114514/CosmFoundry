# S8d 赤道坐标语义 · 2026-12-16

承接 [S8b 赤道面轨道](S8B_EQUATOR_FRAME_2026-12-15.md)。S8b 把赤道面轨道做成了开关，
但实现里混进了自转相位：`cosm.EquatorFrame=1` 会把母体相对状态按**当时的自转角**旋转，
并补上 `ω × r`。结果是“只是想把根数按赤道面定义”，却顺带得到了每日相位和表面速度。
本轮把三种坐标系各自的职责定死。

## 1. 三个坐标系，各管一段

| 坐标系 | 生命周期 | 用途 | 是否含自转 |
|---|---|---|---|
| 惯性系（宇宙系） | 永久 | 轨道状态、积分、存档、星历 | 否 |
| 赤道**定义**系 | 常量 | 根数的参考平面（倾角/升交点） | **否**，只有轴向倾角 |
| 固连系 | 随时间 | 地表站点、大气共转、着陆、地图 | 是 |

关键决定：**赤道面是“参考平面的常量倾斜”，不是“随时间旋转的相位”**。
`FCosmBodyRotation::Tilt(AxialTiltDeg)` 是新增的纯函数，只做轴向倾角的常量旋转；
`Evaluate = Tilt * Spin` 保持不变，仍供固连系使用。

## 2. 改动

`UCosmOrbitSubsystem::ResolveBodyState`：

```cpp
// 旧：按自转相位旋转 + 补 ω×r
const FQuat Spin = FCosmBodyRotation::Evaluate(period, tilt, t);
const FVector RotatedPos = Spin.RotateVector(State.PosM);
Vel = Spin.RotateVector(State.VelMps) + ω × RotatedPos;

// 新：只做常量倾角，不加任何相位或速度项
const FQuat Tilt = FCosmBodyRotation::Tilt(tilt);
Pos = ParentPos + Tilt.RotateVector(State.PosM);
Vel = ParentVel + Tilt.RotateVector(State.VelMps);
```

同时去掉“母体自转周期 ≥ 1 s 才生效”的条件——参考平面不该取决于母体转不转。
倾角为 0 时 `Tilt` 返回单位四元数，整段退化为原路径。

## 3. 验证

| 检查 | 结果 | 日志 |
|---|---|---|
| `CosmFoundry.Orbital.*`（9 例，含重写的 `EquatorFrameMath`） | 9/9 | `Tests-20261216-012344.log` |
| 单例复测：`PlanetRotation=1` 下的着陆 | 通过，落点 0.00 m | `GameplayTests-20261216-012422.log` |

`EquatorFrameMath` 新断言：零倾角即惯性系、倾角非零才生效、**同一个点在任意时刻的
赤道系结果完全相同**（旧实现会随自转漂移）、作者化只改方向不改速度大小（无 `ω×r`）、
半径保持、往返精确、固连系助手仍然随时间旋转。

## 4. 默认开关的实测结论

两个开关**仍然默认关闭**，原因不是语义，而是下游还没统一：

- `cosm.PlanetRotation=1` 跑完整玩法套件：**6 例失败**
  （`Baseline.ColonyEndToEndWiring`、`Baseline.ColonyPlacement`、`Baseline.LandingAndEva`、
  `Flight.Landing.FromParkingOrbit`、`Flight.Landing.Vacuum`、`Flight.PadToDustmoon`）。
  这些正好都是**贴着地表**的用例：殖民地摆放、地表 EVA、着陆、发射台。
  它们失败说明地图标记、建筑朝向、地面站坐标、测绘航向仍在混用惯性/固连系，
  与 S8b 第 4 节最后一条一致。
- `cosm.EquatorFrame=1` 会把所有根数按天体倾角旋转（Foundry-1 是 23.4°），
  现有存档与基线都是惯性系写的，打开等于把整张星图转一圈。它只适合“根数本来就是按赤道面写”的内容。

所以顺序是：**先统一地表坐标系，再翻自转默认值**；赤道定义系作为内容侧选择保留。

## 5. 下一步

1. 把地图标记、建筑朝向、地面站、测绘航向统一到固连系（这是翻 `cosm.PlanetRotation` 的唯一前置）。
2. 统一后以 `PlanetRotation=1`、`SurfaceCorotation=1` 重录整套玩法基线。
3. 新内容若按赤道面编写根数，再考虑把 `EquatorFrame` 默认打开；旧档需要一次性迁移或写保护。

## 6. 回退点

标签 `s8d-equator-semantics-20261216`。语义改动只影响 `cosm.EquatorFrame=1` 的路径，
默认关闭时逐位等价于旧行为；`Tilt` 是纯函数，不写存档。
