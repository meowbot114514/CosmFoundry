# 严格执行机构：根因、修复与剩余阻塞 · 2026-12-15

承接 [S3b 严格状态](S3B_STRICT_STATUS_2026-12-15.md) 与 [着陆燃料去向](LANDING_FUEL_TRACE_2026-12-15.md)。
前两轮都在猜“力矩够不够”，本轮把力矩、权限、倾斜角和电源全部打成数字，结论与之前不同。

## 1. 新增诊断开关

| 开关 | 默认 | 作用 |
|---|---|---|
| `cosm.ActuatorTrace` | 0 | 每秒一行：请求/实际力矩、三路权限（摆发/RCS/轮）、原始输入、姿态误差、机体倾角、角速度、惯量、推力、燃料、供电 |
| 测试脚本 `-Cvar` | 无 | `RunTests.cmd -Cvar "cosm.ActuatorAuthority 1, cosm.ActuatorTrace 1"`，把控制台变量插到 `Automation RunTests` 之前 |

`-Cvar` 用的是逗号分隔。`ExecCmds` 只认逗号作分隔符，用分号会把后面的自动化命令并进上一个变量赋值里，
表现是“编辑器起来了但一个测试都没跑”，本轮踩过一次。

另有两处一次性诊断，用于判断“到底卡在哪一步”：

- `CosmActuatorCache`：装配后打印每个部件的推力、摆角、轮力矩、喷口数（受 `cosm.ActuatorTrace` 控制）。
- `CosmBurnArm` / `CosmBurnAlign` / `CosmWarpReq`：节点点火前的等待、轨上状态和 5° 对齐门限。对齐卡住原本是完全静默的。

## 2. 定位一：默认飞船根本没有执行机构

严格模式下着陆用例的原始输出：

```text
CosmActuatorTrace: Vessel_0 strict=1 req=0 applied=0 cap=0 gimbal=0 rcs=0 wheel=0
  inThrust=94108 inGimbalDeg=0.00 inJets=0 inArm=6.13 inWheelCap=0
  err=33.02 tilt=0.00 rate=35.000 inertia=400368 thr=0.10 fuel=10985 pow=1
```

姿态误差 33°、请求角速度 35°/s、权限精确为 0；`tilt=0.00` 说明机体从未转过。

装配缓存把范围缩小到部件：

```text
CosmActuatorCache: Vessel_0 parts=12 gimbalDeg=0.00 wheelNm=0 wheelCap=0
CosmActuatorCache: part PartDefinition_1 stage=1/0 thrust=90000 gimbalDeg=0.00 wheelNm=0
```

原因：[CosmVesselAssembler](../../Plugins/CosmVessel/Source/CosmVessel/Private/CosmVesselAssembler.cpp)
的演示火箭用 `NewObject<UPartDefinition>` 手工建件，只写了质量、推力、容积，
从未写入摆角、反作用轮或喷口——而目录里的同款部件是有 5°/3° 摆角和 5000 Nm 轮的。
严格模式因此在这艘船上是“零权限”，与制导、助力倍率、二次限幅都无关。

**修复**：演示装配器按目录口径补齐执行机构（发动机 5°/8°/s，指令舱按干重 0.4–4 倍配 5000 Nm 轮）。
旧合成路径不读这些字段，所以手感与既有基线不变。

修复后的同一用例：

```text
cap=3585346 gimbal=3285346 wheel=300000 inGimbalDeg=5.00 ... tilt=24.15
CosmLanding: Vessel_0 on Foundry-1 miss=0.00 m vertical=-0.42 m/s horizontal=0.00 m/s
```

- 权限 3.59 MNm（助力 ×60 后），请求 340 kNm 全部生效；
- 机体实际倾转 24–32°（此前恒为 0）；
- `CosmFoundry.Flight.Landing` 五个用例在 `cosm.ActuatorAuthority=1` 下全部通过，落点误差 0.00 m。

这直接推翻了上一轮“主下降段正常、只是触地后复飞烧油”的结论：那次的横向漂移是零权限造成的。

## 3. 定位二：长滑行把电瓶烧干，姿态彻底失效

严格模式跑完整玩法套件 49/50，唯一失败是 `CosmFoundry.Flight.InterplanetaryWindow`：
等待点火 180 s 超时，燃料一克未动。

诊断显示飞船到了节点、在轨上、正在对齐，但权限为 0：

```text
CosmBurnAlign: Vessel_0 align=0.6596 need=0.9962 rails=0 sas=8 thr=0.00 pow=0
CosmActuatorTrace: ... cap=0 gimbal=0 rcs=0 wheel=0 inThrust=0 inWheelCap=200 ... pow=0
```

对齐阶段油门为 0，摆发不产生力矩；只剩反作用轮，而轮需要供电。
探针核心自带 100 EC，待机功耗 0.004 EC/s，去 Ceria 要滑行 209 615 s ≈ 838 EC。电瓶早就在滑行中放空。

这是**正确**的物理结果，不是控制律缺陷：真实探测器必须带电源。用例里的探针此前既无太阳翼也无大电瓶，
只是旧合成路径不看电量所以从未暴露。已在 `CosmFlightAssistantTests` 的探针上补 `solar_l` + `battery_l`，
并在注释里写明原因。

## 4. 定位三：反作用轮动量与船体惯量不匹配（已修）

补上电源后仍超时，但这次是另一个原因：轮子饱和后死锁。

```text
CosmBurnAlign: align=0.6596 ... cap=640 → 1104 → 1724   (轮权限随饱和一路衰减)
```

目录给的轮是 5000 Nm / 500 Nms（按干重 0.4–4 倍缩放），而探针惯量约 47 888 kg·m²。
把它转到 0.25 rad/s 需要约 12 000 Nms 的角动量，是轮容量的 60 倍。
一旦 `|L|` 顶到容量，`Free = 1 - |L|/cap` 变成 0，轮在任何方向都不再出力——包括把它自己转回来的方向，
只能等每秒 10% 的缓慢泄放。

试过两个补丁，都撤回：

1. 让助力倍率同时放大轮容量 → 仍会在指令角速度 35°/s 下瞬间饱和。
2. 再按 `容量/惯量` 限制指令角速度 → 探针能转，但重型船体（惯量 400 000）的着陆反而燃料耗尽：
   角速度被压到 2°/s，制导只能一边歪着一边烧油。严格模式着陆从 5/5 掉到 3/5，已回退。

结论：**轮子的力矩与角动量必须随船体惯量定级**，靠两个控制侧补丁压不住。

### 4.1 轮定级（本轮实现）

`RebuildActuatorCache` 在装轮时按船体惯量给整套轮定级，目录数值退化为下限：

```cpp
const double HullInertiaKgM2 = InertiaDiagonalLocalKgM2.GetAbsMax();
CachedWheelTorqueNm    = max(目录值, HullInertiaKgM2 * 6.0);   // 6 rad/s^2
CachedWheelMomentumNms = max(目录值, HullInertiaKgM2 * 1.0);   // 1 rad/s
```

同时把角速度指令限制在轮能持续保持的一半，留出刹车余量；否则轮顶到容量后仍会在所有方向失去力矩：

```cpp
const double HoldableRate = CachedWheelMomentumNms / HullInertiaKgM2;
MaxRateRadPerSec = min(Demand.MaxRate, 0.5 * HoldableRate);
```

`cosm.ActuatorAssist` 默认值由 60 降回 1：轮已经按惯量定级，再乘 60 只会把轮瞬间打饱和。
6 rad/s² / 1 rad/s 相对旧合成路径的 100 rad/s² 是 6%，即严格模式刻意比街机手感“重”一档。

| 例 | 惯量 kg·m² | 轮力矩 Nm | 轮容量 Nms | 指令角速度上限 |
|---|---|---|---|---|
| 演示火箭 | 400 000 | 2.4 M | 400 k | 0.5 rad/s（28.6°/s） |
| 跨行星探针 | 47 888 | 287 k | 47.9 k | 0.5 rad/s |

## 5. 当前状态

严格模式已成为默认（`cosm.ActuatorAuthority=1`）。

| 场景 | 结果 | 日志 |
|---|---|---|
| 编辑器全量 | **150/150** | `Tests-20261215-214811.log` |
| Baseline + Flight | **50/50** | `GameplayTests-20261215-214227.log` |
| 渲染玩法四例 | **4/4** | `RenderedGameplayTests-20261215-214934.log` |
| 存档往返（保存/恢复） | 1/1 + 1/1 | `GameplayTests-20261215-215112.log`、`-215135.log` |
| 严格模式着陆五例 | **5/5，落点 0.00 m** | `GameplayTests-20261215-212814.log` |
| 严格模式跨行星窗口 | **通过** | `GameplayTests-20261215-213236.log` |

既有基线数值在严格模式下仍然成立，没有改 `CosmGameplayBaselineTests` 的期望值：
这些断言是远地点、高度和时间量，对姿态差异不敏感。真正需要重录的是“手感”，
而那由 `cosm.ActuatorAuthority=0` 的回退开关保留，随时可以对照。

## 6. 后续（不阻塞默认切换）

1. 摆动发动机权限随推力骤降：小油门时摆发力矩几乎消失，深空姿态主要靠轮。
   可以给“可用推力比例”一个下限，或让摆发在零推力时保留少量 RCS 权限。
2. 对齐门限仍是固定 5°。角速度现在被轮容量约束，重船体在低推力段可能等较久，
   可以把门限改成“角速度低于阈值且误差单调收敛”而不是固定角度。
3. 指令舱没有内置电池：无电源的船在严格模式下无法调姿，界面上要能看出来。
4. 旧合成路径保留为回退开关，但不再有测试覆盖其手感，长期应删除或标注为兼容模式。

## 7. 验证记录

| 检查 | 结果 | 日志 |
|---|---|---|
| 严格模式着陆五例（轮定级后） | 5/5 | `GameplayTests-20261215-212814.log` |
| 严格模式跨行星窗口（轮定级后） | 通过 | `GameplayTests-20261215-213236.log` |
| 严格模式全玩法（显式 `-Cvar`） | 50/50 | `GameplayTests-20261215-213323.log` |
| 严格模式为默认，玩法 | 50/50 | `GameplayTests-20261215-214227.log` |
| 严格模式为默认，编辑器 | 150/150 | `Tests-20261215-214811.log` |
| 严格模式为默认，渲染 | 4/4 | `RenderedGameplayTests-20261215-214934.log` |
| 严格模式对齐诊断（探针无电） | `pow=0 cap=0` | `GameplayTests-20261215-202636.log` |
| 严格模式对齐诊断（轮未定级，饱和） | `cap` 640→1724 衰减 | `GameplayTests-20261215-203959.log` |

## 8. 回退点

- 代码提交：`s3c-actuator-root-cause-20261215`（零权限修复与诊断）、`s3c-strict-default-20261215`（轮定级与默认切换）。
- 只想恢复旧手感而不回退代码：`cosm.ActuatorAuthority 0`。
- 只想恢复旧轮尺寸：`cosm.ActuatorAssist` 与 `RebuildActuatorCache` 的两个常数（6.0 / 1.0）是唯一入口。
