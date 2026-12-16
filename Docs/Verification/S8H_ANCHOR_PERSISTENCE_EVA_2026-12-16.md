# S8h 锚点入档与 EVA 随转 · 2026-12-16

按 5 → 3 → 4 → 2 的顺序推进 S8f 的收尾清单。

## 1. 第 5 项：锚点入档（完成）

`FCosmVesselSave` 新增两个可选字段（schema 6 追加，旧档默认 `false`）：

```cpp
UPROPERTY() bool bHasSurfaceAttachment = false;
UPROPERTY() FCosmSurfaceAttachment SurfaceAttachment;
```

保存写 `Vessel.GetSurfaceAttachment()`，读档在 `SetLandedSleep` 之后调
`RestoreSurfaceAttachment`。顺序很关键：先恢复休眠再恢复锚点，否则休眠分支会按当前
惯性状态就地重捕获，长时滑行后与地面错位。旧档没有锚点字段时退回“就地捕获”，
与改动前一致。

## 2. 第 3 项：EVA 角色随天体转（完成）

EVA 的行走状态 `Motion.PositionM` 是**宇宙轴**的天体相对位置，此前每帧只按天体平移
写回 Actor，天体自转时角色会在地面上“往西滑”。

现在每步开始先按行星 actor 的旋转增量把位置与地表基（`SurfaceUp`/`SurfaceForward`）一起转：

```cpp
const FQuat Delta = SpinNow * SurfaceQuat.Inverse();
Motion.PositionM = Delta.RotateVector(Motion.PositionM);
```

用 actor 四元数而不是配置里的自转周期，所以 `cosm.PlanetRotation` 关闭时增量为单位阵，
默认路径逐位不变。

## 3. 验证

| 检查 | 结果 | 日志 |
|---|---|---|
| 编辑器全量 | **160/160** | `Tests-20261216-040439.log` |
| Baseline + Flight | **50/50** | `GameplayTests-20261216-040515.log` |
| 存档 → 恢复（含锚点字段） | 1/1 + 1/1 | `GameplayTests-20261216-041028.log`、`-041047.log` |

## 4. 第 4 项：幽灵体/确认（未完成，已定性）

`Baseline.ColonyEndToEndWiring` 在自转下仍失败于 “Confirm a manual Solar placement”（已把测试的合成命中改成按当前姿态从体固连采样重建，仍未通过，说明校验链里还有别的世界坐标，需要单独排查）。
读代码后可以确定**产品路径已经正确**：幽灵体走 `SetSurfaceAnchor` + S8e 的每帧重投影，
校验用的是 `Planet->GetActorQuat().UnrotateVector(...)` 得到的体固连位置。

失败点在**测试构造的合成命中**：它把夹具时刻的 `LandWorldCm` / `LandNormal` 存下来，
之后直接塞进 `FHitResult`。天体转过之后那个世界点已经不在同一块地形上，落点落在
district 之外 → 校验判无效 → 确认失败。

因此第 4 项要么把测试改成按当前姿态重算命中点，要么给建造管理器加一个“按体固连坐标
直接放置”的入口。前者是测试维护，后者是接口扩展，需要单独一轮。

## 5. 第 2 项：发射继承 `ω × r`（部分）

- **休眠唤醒路径已经继承**：休眠期间 `UniVelMps = ω × r`，油门唤醒后积分器直接以它为初值，
  起飞不会丢自转速度；
- **常速（≤4×）停在地面/发射台时不会共转**：手动接触模型的静止状态是相对惯性系的，
  要让常速停放也共转，等于把整个接触与物理解算换到旋转系——这会改变所有已录基线，
  属于独立的一轮工作，不能顺手做。

`Flight.PadToDustmoon` 在自转下失败，根因就在第二条。

## 5.1 第 2 项尝试过的做法与回退

曾试过“自转天体上只要静止就立即休眠”，想在常速下也拿到体固连锚点。
结果 `PadToDustmoon` 的“起飞无位置/速度跳变”断言失败：休眠态报的是 `ω × r`，
唤醒瞬间积分器拿到的初值与上一采样点差出上百 m/s，测试的连续性上限（`150·dt + 5`）容不下。

这不是测试太严，而是说明**常速共转不能靠“让静止船休眠”绕过**：
一旦休眠，状态表示就从“积分解”换成“锚点解”，两者在切换点必然有一步不连续。
正确做法是把常速接触解算整体放进旋转系（或让接触模型直接以地表相对速度为零为静止条件），
那是影响全部基线的独立一轮。该改动已回退，默认行为不变。

## 5.2 第 4 项：已修复（2026-12-16 续）

给幽灵体校验加了逐条诊断后，拒绝原因直接打了出来：

```text
Colony ghost rejected: cell=34245 cellOk=1 footprintOk=1 defOk=0 dir=(...) District is not part of a colony
```

`cellOk` 与 `footprintOk` 都通过，说明坐标没算错，是**殖民地登记的格子不对**：
测试用 `GetTileIdAtDir(Planet, Surface.BodyRelativeM, ...)` 把宇宙轴方向传给了
**行星本地**的六边形网格，自转时算出的格子和随后放置用的格子不是同一个。

同一处还有第二个混用：`(ToUniverseM(actor) - Home.UniPos).Equals(AnchorM)` 把
体固连锚点和宇宙位置直接比较。

两处都改成显式换算后 `Baseline.ColonyEndToEndWiring` 在自转下**通过**。
顺带保留了新的诊断日志——它把一个“看起来像内容问题”的失败变成了一行可读的原因。

## 5.3 第 2 项：接触摩擦已按地表速度（2026-12-16 续）

静止判据与摩擦目标都改成“相对地面”：

```cpp
const FVector SurfaceVelMps = ω × RelPosM;              // 生效自转，关闭时为 0
FVector Tangential = (RelVelMps - SurfaceVelMps) - Up * RadialVel;
RelVelMps = SurfaceVelMps + Up * RadialVel + Tangential;
```

于是停在地面的飞船会自然地随地面共转，起飞时把 `ω × r` 带进积分，不需要额外的休眠技巧。
自转关闭时 `SurfaceVelMps == 0`，与旧实现逐位等价（默认 50/50 已验证）。

但自转开启时**上升段用例反而失败**：飞船现在以 145 m/s 的东向速度起飞，
而上升制导仍按惯性系瞄准轨道，把这部分速度当成误差抵消掉了。
这是制导语义问题（着陆已在 S8g 修过，上升还没做），不是坐标系问题。

## 5.4 第 2 项的后续：休眠唤醒 bug（2026-12-16 续）

改了静止判据之后，`AssemblyLaunch` 在自转下超时“等待起飞烧油升高”。诊断发现两件事：

1. `CosmPqs` 显示 `speed=145 thr=0.00` —— 飞船在发射台上被判定为静止（地表相对速度 0），
   进入休眠；而**休眠期间积分器不跑，油门值也就永不上升**，玩家按住 W 无法唤醒它；
2. `AdvanceAscent` 因此从未执行。

修法：休眠分支把“按住油门轴”（`VirtualThrottleAxis`）也当作唤醒条件，
不再只等 `Throttle` 已经大于阈值。这条同时修好了默认玩法中“高倍率下按 W 不动”的潜在问题。

修后 `Baseline.AssemblyLaunch` 在自转下通过。

## 5.5 自转下的损伤判定（2026-12-16 续）

接触事件里的 `ApplyContactDamage` 原本把**天体相对速度**当撞击速度。自转天体上
停放的飞船本来就带 `ω × r`（约 100–145 m/s），于是**一触地就被判成撞击损坏**——
这解释了为什么着陆类用例在自转下大面积失败：不是落不准，是落地即判坠毁。

现在损伤判定用相对地面的速度（`Incoming - ω × r`），而 `LastTerrainContactMps`
仍存原始值，保证“接触记录 == 地形事件”的比对不变。修后 `Flight.Landing.FromParkingOrbit`
在自转下通过。

## 5.6 当前自转开启的剩余失败（2026-12-16 收尾）

| 用例 | 具体原因 |
|---|---|
| `Baseline.AssemblyLaunch` | 停在发射台上的飞船沉到地面以下（`agl=-5.4 m`），油门不上升；休眠判定与垫面接触半径不一致 |
| `Baseline.LandingAndEva` | 触地超时（同一垫面/着陆场景） |
| `Flight.Landing.CoastForecast` | 预测落点与实测落点差 46 m，超出 12 m 容差；弹道预测未考虑自转下的地形位移 |
| `Flight.PadToDustmoon` | 已入轨，但前往 Dustmoon 的转移超时 |

其余 46 条在自转+共转下通过，其中包括着陆三例、殖民地两例、`HardContact`。

## 6. 结论与后续

S8f 清单：1 ✓（S8g）、3 ✓（本轮）、5 ✓（本轮）、4 已定性待测试改造、2 部分。

翻 `cosm.PlanetRotation` 默认值之前还差的：
1. 第 4 项的放置入口或测试改造；
2. 第 2 项的常速共转（影响全部基线，需要一次完整的重录）；
3. `LandingAndEva` 的触地超时——它和着陆制动预算同源。

## 7. 回退点

标签 `s8h-anchor-persist-eva-20261216`。存档字段是追加的可选字段，旧档不受影响；
EVA 的自转增量在自转关闭时为单位阵。
