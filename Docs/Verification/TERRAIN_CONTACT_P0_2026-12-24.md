# S28 地形接触 P0 验证（2026-12-24）

> 范围：[S28 地形接触材质与多点船底接触设计](../Design/S28_TERRAIN_CONTACT_MATERIALS.md) 的 P0 实现：部件接触材质、船底代理多点支撑与真实地形法线、着陆腿接触材质、中心摩擦锚点、船腹接触力台账合并、`cosm.Contact.MultiPointHull` 回退开关。
> 结论：**通过**。Landing **12/12**、Editor **226/226**、Baseline **29/29**、Flight **52/52**、Rendered **8/8**、VisualizationWindows **1/1**、Monitor **3/3**、ManualScale **1/1**、AutoTransfer smoke **PASS**。
> 边界：不改变存档主 schema、craft JSON、`AVessel` 既有 public 签名；`FCosmPartPhysicsSpec` 只新增可选字段（默认值保持旧行为）。

## 1. 实现摘要

- `FCosmPartPhysicsSpec` 新增可选字段：`ContactFrictionStatic = 0.8`、`ContactFrictionDynamic = 0.8`、`ContactRestitution = 0.0`（`CosmVesselTypes.h`）。
- `AVessel` 新增：
  - `RebuildRecoveryCache()` 生成当前级非腿部件碰撞代理盒的 8 个定向角点 `HullContactCornersLocalM`，并用 4 个对角支撑方向选出最多 4 个船底支撑点 `HullContactPointsLocalM`（`FeatureId=100000+i`，按局部坐标排序稳定暖启动映射）；
  - `HullContactMarginM = max(0, GroundContactClearanceM + LowestCornerZ)`：无腿时保持历史 0.5 m 净空，使 `GetGroundContactClearanceM()` 与既有生成/存档/着陆高度约定兼容；有腿时船腹备用接触不再额外加余量，避免与腿抢载；
  - 平均部件接触材质 `HullContactMaterial`（非腿件）与 `LegContactMaterial`（腿件），`MakeSoftMaterial` 用 `CosmContact::CombineMaterials` 与默认地形材质（0.8/0.8/0.0）组合；
  - public getter：`GetHullContactPointsLocalM()`、`GetHullContactMaterial()`、`GetLegContactMaterial()`、`GetLastContactPointCount()`。
- `IntegrateManualFlight()` S25 求解器路径：
  - 无腿/非发射台的常规船底使用 `cosm.Contact.MultiPointHull`（默认 1）：
    - **支撑流形**：4 个支撑点（无腿时局部 Z 下移 `HullContactMarginM`），`Belly.Material` 无摩擦，`Belly.SampleFloor = SampleLegFloor`，每个点独立经 `CosmFlightSurface::SampleFloor` 采样 PQS/海洋/甲板高度、真实地形法线与表面速度；总刚度/阻尼按 `1/(N+1)` 分摊；
    - **中心摩擦锚点**：位于 root 平面的单点流形，承担全部法向/摩擦；材质带 `HullContactMaterial` 摩擦/恢复参数；软接触刚度/阻尼份额 `1/(N+1)`。这样既保留多点法向支撑与真实地形法线，又避免把 4 个无滑动摩擦点同时放进单次求解器时细长箭体的横向/角向指数不稳定；
    - **力台账**：多个船腹/锚点接触点的力在同一子步内求和后记为一条 hull-level `Contact` 记录（沿用旧单点“每步至多一条 Contact 行”的契约，`LaunchPadCoRotation` 断言 `supportRows <= 1`）；求解器内部仍把逐点法向/摩擦冲量施加到体线/角速度与角动量；
  - 着陆腿：`Legs.Material` 改用 `LegContactMaterial` 组合材质，逐腿 `SampleFloor` 不变；
  - 发射台支撑（`bHasLaunchPadSupport`）保持旧单点 root 平面，不改变 VAB 发射/释放半径语义；
  - `ObserveContact` 的首次接触点统一取 `PointWorldM - Normal*SeparationM`；
  - `cosm.Contact.MultiPointHull=0` 恢复旧版单点径向船腹平面。
- 回归测试：
  - `PadStability` 增加持久断言：`GetHullContactPointsLocalM().Num() >= 4` 且 `GetLastContactPointCount() >= 4`（实际 5 个点：4 支撑 + 1 锚点）；
  - 新增 `CosmFoundry.Flight.Landing.HullContactMaterial`：验证非腿/腿部件接触材质分别平均到 `HullContactMaterial`/`LegContactMaterial`、代理盒 4 个船底支撑点坐标、与默认地形材质按几何平均组合的结果。

## 2. 自动化结果

| 套件 | 命令 | 结果 | 日志 |
|---|---|---|---|
| Landing 全量 | `Scripts\Test\RunTests.cmd -Game -TestFilter CosmFoundry.Flight.Landing` | **12/12 PASS** | `Saved\Logs\GameplayTests-20261224-185640.log` |
| LaunchPadCoRotation 回归 | `Scripts\Test\RunTests.cmd -Game -TestFilter CosmFoundry.Flight.LaunchPadCoRotation` | **1/1 PASS** | `Saved\Logs\GameplayTests-20261224-190036.log` |
| Editor 全量 | `Scripts\Test\RunTests.cmd` | **226/226 PASS** | `Saved\Logs\Tests-20261224-190916.log` |
| Baseline 全量 | `Scripts\Test\RunTests.cmd -Game -TestFilter CosmFoundry.Baseline` | **29/29 PASS** | `Saved\Logs\GameplayTests-20261224-190957.log` |
| Flight 全量 | `Scripts\Test\RunTests.cmd -Game -TestFilter CosmFoundry.Flight` | **52/52 PASS** | `Saved\Logs\GameplayTests-20261224-190104.log` |
| Rendered | `Scripts\Test\RunTests.cmd -RenderedGame -TestFilter CosmFoundry.Rendered` | **8/8 PASS** | `Saved\Logs\RenderedGameplayTests-20261224-191220.log` |
| VisualizationWindows | `Scripts\Test\RunTests.cmd -RenderedGame -TestFilter CosmFoundry.Flight.VisualizationWindows` | **1/1 PASS** | `Saved\Logs\RenderedGameplayTests-20261224-191347.log` |
| Monitor | `Scripts\Test\RunTests.cmd -Game -TestFilter CosmFoundry.Monitor` | **3/3 PASS** | `Saved\Logs\GameplayTests-20261224-191122.log` |
| ManualScale | `Scripts\Test\RunTests.cmd -Game -TestFilter CosmFoundry.Performance.ManualScale` | **1/1 PASS** | `Saved\Logs\GameplayTests-20261224-191151.log` |
| AutoTransfer smoke | `Scripts\Test\RunAutoTransferSmoke.cmd` | **PASS**（`CosmSmoke: AutoTransfer PASS`） | `Saved\Logs\AutoTransferSmoke-20261224-191422.log` |

### 2.1 Landing 12 项明细（2026-12-24 18:56–19:00）

- `PadStability`：`Pad stability: 240 samples, 0.0018 cm maximum drift, 1 contacts`，5 个激活接触点，漂移 <1 cm、最大帧步 <0.1 cm、`CanRecover` 为真。
- `HullContactMaterial`：部件材质 `0.25/0.36/0.5` 进入船腹材质、腿部材质 `0.09/0.16/0.1` 进入腿材质；`pod_mk1` 代理盒底部 4 个支撑点位于 `z=-0.85 m`；与地形 0.8/0.8/0 组合为 `sqrt(0.2)=0.4472` / `sqrt(0.288)=0.5367` / 恢复 0。
- `FourLegSupport`：`Gear compression 0.3627 m, expected 0.3629 m`，4 个脚独立受载、船腹不抢载。
- `SlopeSupport`：坡面上先上坡脚、后下坡脚受载顺序保持。
- `TouchdownTakeoff`：非发射台软触地（接触 1 次，径向 -0.762 m/s）→ 静止可回收 → 按住 W 1.77 s 上升 25.71 m。
- `GuidedTouchdownTakeoff`：L 动力下降 `miss=6.54 m / 垂直 -0.36 m/s / 水平 0.07 m/s` → Landed → W 1.48 s 上升 20.23 m。
- `CoastForecast`、`RepeatImpact`、`HardContact`、`Atmosphere`、`Vacuum`、`FromParkingOrbit` 全通过。

### 2.2 首轮全量 Flight 暴露的台账回归

首轮全量 Flight 中 `LaunchPadCoRotation` 失败：`No duplicate contact/gear support rows`（`MaxSupportRows > 1`）。原因是多点船腹每个接触点都调用一次 `RecordVesselForce(Contact, ...)`，每步产生多条 hull-level Contact 记录；旧单点平面每组流形只有一个点，契约是“每步至多一条船腹 Contact 行”。修复为同一步内把非腿流形的接触力求和后只记一条 `Contact` 行（腿部仍逐脚记 `Gear` 行）。修复后 `RBTest:Flight:RB-T10` 两段均 `supportRows=1`、`contacts=1`、漂移 `0.0004/0.0000 cm`，并通过全量 Flight。

## 3. 已知问题与后续

- P0 期间实测发现：
  - 初版把 4 个船底角点放进**同一含摩擦软接触流形**在细长演示箭体（三台发动机成一线、底部约 4.2 m × 1.3 m、质心高出接触面约 7 m）上产生横向/角速度约 2 倍/秒的指数增长（PadStability 漂移 3–20 cm），增加求解迭代 6→64、关闭暖启动均不改变；关闭摩擦或回退单点漂移立即消失；改用“无摩擦多点支撑 + root 高度中心摩擦锚点”后漂移 0.0018 cm。
  - 有腿载具的船腹接触若沿用无腿 0.5 m 净空会提前触地抢载，使四腿压缩量减半（0.1816 m vs 0.3629 m）；有腿时船腹改用代理真实底面（`bGear ? 0 : HullContactMarginM`）后恢复。
- 仍待 P1/P2：逐点/逐生物群系地形材质（冰/沙/海面/甲板混凝土）、软接触恢复系数、部件凸包–高度场窄相、独立刚体物理气泡（可选局部 Chaos）、残骸–地形碰撞；详见 [S28 设计](../Design/S28_TERRAIN_CONTACT_MATERIALS.md)。
