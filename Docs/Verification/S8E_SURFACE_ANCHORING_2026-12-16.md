# S8e 地表锚定：建筑随天体（第一步） · 2026-12-16

承接 [S8d 赤道语义](S8D_EQUATOR_SEMANTICS_2026-12-16.md)。S8d 把坐标系职责定死之后，
`cosm.PlanetRotation=1` 仍会让 6 个贴地表的用例失败，根因是**地表锚点没有跟着天体走**。
本轮从建筑开始把锚点改成活的。

## 1. 改动

`ACosmConstructionSite` 此前只在放置时由建造管理器算一次世界坐标，之后再也不动。
现在：

- 构造函数打开 Tick（`TG_PostPhysics`）；
- `SyncToAnchor()` 每帧把**体固连锚点**（相对天体中心的矢量，米）经行星 actor 的变换
  重新投影到世界坐标：

```text
WorldCm = PlanetTransform.TransformPosition(AnchorPositionM * 100)
```

行星 actor 的变换已经包含天体位置与自转，所以不需要再单独取星历或自转角速度。
自转关闭时该变换是纯平移，位置与旧实现逐位一致。

## 2. 约定修正

`Baseline.ColonyPlacement` 原本断言：

```text
ToUniverseM(siteLoc) - Body.UniPos  ==  anchor
```

这隐含“锚点是惯性系下的天体相对矢量”，只在自转为 0 时成立。真正的约定是
**锚点体固连**，所以期望值应为 `Body.UniPos + PlanetQuat · anchor`。断言已按此修正，
自转为 0 时与旧式等价。

## 3. 实测

| 检查 | 结果 | 日志 |
|---|---|---|
| `Baseline.ColonyPlacement`（`cosm.PlanetRotation=1`） | **通过**（本轮之前失败） | `GameplayTests-20261216-014645.log` |
| 编辑器全量（默认关闭） | 159/159 | `Tests-20261216-014740.log` |
| Baseline + Flight（默认关闭） | 50/50 | `GameplayTests-20261216-014818.log` |

## 4. 自转开启时仍失败的用例（已逐条定位）

| 用例 | 现象 | 需要的工作 |
|---|---|---|
| `Baseline.ColonyEndToEndWiring` | 手动 Solar 放置确认失败 | 幽灵体与 `ConfirmPlacement` 的校验仍在用世界坐标 |
| `Baseline.LandingAndEva` | 角色站立高度不成立 | EVA 角色位置未按体固连重投影 |
| `Flight.Landing.FromParkingOrbit` | 落点 22.5 m、触地 28 m/s | 着陆制导需要匹配**地表速度** ω×r |
| `Flight.Landing.Vacuum` | 落点 3.48 m、触地 7 m/s | 同上 |
| `Flight.PadToDustmoon` | 未能入轨 | 发射台初速与地表速度未对齐 |

其中着陆两条是**功能缺口**而非坐标 bug：自转天体上着陆必须先把水平速度降到与地面一致，
当前制导只把相对速度打到 0（相对惯性系）。这需要单独一轮：给制导加“匹配地表速度”项，
并把触地判据改成地表相对速度。

## 5. 下一步

1. 幽灵体/确认路径改用锚点（同一次改动即可）。
2. EVA 角色位置走同一套锚定。
3. 着陆制导加地表速度匹配项——这是自转默认开启的硬前置。
4. 统一地图标记与测绘航向后，用 `PlanetRotation=1`、`SurfaceCorotation=1` 重录基线，再翻默认值。

## 6. 回退点

标签 `s8e-surface-anchoring-20261216`。自转关闭时行为与改动前一致；如需回退，
把 `SyncToAnchor()` 从 Tick 里摘掉即可。
