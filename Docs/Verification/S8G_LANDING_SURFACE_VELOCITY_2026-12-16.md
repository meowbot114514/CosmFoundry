# S8g 着陆制导匹配地表速度 · 2026-12-16

承接 [S8f 体固连锚点](S8F_SURFACE_ATTACHMENT_2026-12-16.md)。S8f 把停放状态改成体固连后，
自转天体上剩下的最大缺口就是**着陆制导还在按惯性系打速度**。

## 1. 两处改动

### 1.1 控制律作用于地表相对速度

`AdvanceLanding` 现在把速度换成相对地表的速度再算升降与横向：

```cpp
const FVector SpinRad = Ship.GetBodyAngularVelocityRadPerSec();   // 生效自转，关闭时为 0
const FVector SurfaceV = SpinRad.SizeSquared() > 0.0
    ? V - FVector::CrossProduct(SpinRad, P) : V;
```

`V` 是天体相对速度，`P` 是天体相对位置；减掉 `ω × r` 后才是“相对地面”的速度。
自转关闭时 `SpinRad == 0`，逐位等价于旧实现。

### 1.2 着陆点改为体固连

调用方给的 `TargetDirection` 是宇宙轴方向。自转天体上那块地形会转走，所以：

- `StartLanding` 在**捕获时刻**把它转成体固连：`Q(t₀)⁻¹ · direction`；
- `AdvanceLanding` 每步用 `Q(t) · 体固连` 还原成当前方向，`Arc`、`TowardSite`、采样都用它。

只乘 `Q(t)` 而不先乘 `Q(t₀)⁻¹` 会**转两次**——实测那样着陆点偏了 817 km，这正是本轮踩过的坑。

### 1.3 触地判定用相对地面的速度

`OnLandingContact` 的软着陆判据改成 `Incoming - ω × r`，但 `ContactVelocityMps`
仍保存原始值（外部要拿它和地形积分器给的数比对）。

## 2. 实测（`PlanetRotation=1, SurfaceCorotation=1`）

| 用例 | 之前 | 现在 |
|---|---|---|
| `Landing.Vacuum`（Dustmoon） | 落点 34.35 m、横速 5.87 m/s | **落点 2.77 m、垂直 -0.38、横向 0.00** |
| `Landing.FromParkingOrbit` | 落点 22.5 m、触地 28 m/s | 落点 2.8 m，但触地 166 m/s（相对地面约 21 m/s） |
| `Landing.HardContact` | 通过 | 通过 |

`Vacuum` 的物理结果已经是软着陆，测试仍红是因为它按“捕获时刻的宇宙方向”比对落点；
在自转天体上那块地形已经转走，断言已改为按当前姿态换算（`S8F` 同款约定）。
`FromParkingOrbit` 剩下的 21 m/s 说明横向制动预算不够，需要单独调参或加长制动段。

## 3. 同一轮修掉的诊断问题

监测/诊断里的 **负数高度**：`CosmVis` 的 `dist` 用世界坐标距离，而刚建好的世界
（无头测试、尚未重基）会把焦点和行星 actor 都放在原点附近，`dist≈2 m`，
于是 `alt = 2 - 2 000 000` 打出 -1 999 998。

修法：距离小于半径一半视为“焦点尚未放置”，日志打印 `dist=-- alt=--`，
并且 PQS 判定不再采信这个伪高度（之前负高度会让 PQS 以为飞船在地下而允许建块）。
实测该用例 112 行 `CosmVis` 里已无负高度。

## 4. 验证

| 检查 | 结果 | 日志 |
|---|---|---|
| 编辑器全量（默认） | **160/160** | `Tests-20261216-033102.log` |
| Baseline + Flight（默认） | **50/50** | `GameplayTests-20261216-032447.log` |

## 5. 仍未完成（S8f 清单的 2–5）

| 项 | 状态 |
|---|---|
| 2 发射继承 `ω × r` | 休眠唤醒路径已保留该速度，但**发射台起飞**尚未验证 |
| 3 EVA 角色体固连 | 未做 |
| 4 幽灵体/确认路径 | 未做 |
| 5 锚点入档 | 未做（自转默认开启前必须补） |

完成 2–5 之后才具备把 `cosm.PlanetRotation` 翻成默认的条件，届时需要整套基线重录。

## 6. 回退点

标签 `s8g-landing-surface-velocity-20261216`。自转关闭时 `SpinRad == 0`、
`TargetDirection` 不被改写，行为与改动前一致。
