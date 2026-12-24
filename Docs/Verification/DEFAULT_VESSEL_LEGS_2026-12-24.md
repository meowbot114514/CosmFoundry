# 默认飞行器四着陆腿与着陆物理回归（2026-12-24）

> 范围：给默认飞行器（`CosmFoundryGameMode` 生成的 `Vessel_0` / `CosmVesselAssembler::CreateDemoRocket`）在助推级增加四个原版着陆腿，并修复由此暴露的着陆支腿摩擦/接触高度/着陆预测与制导问题。
> 结论：**通过**。Landing 12/12、Editor 226/226、Baseline 29/29、Flight 52/52、Rendered 8/8、VisualizationWindows 1/1、Monitor 3/3、ManualScale 1/1、AutoTransfer smoke PASS；实机 `-Scenario normal` 启动日志显示默认 `Vessel_0` 为 16 部件（4 条腿），HUD 湿质量 18 690 kg。

## 1. 实现摘要

### 1.1 默认飞行器四着陆腿

`Plugins/CosmVessel/Source/CosmVessel/Private/CosmVesselAssembler.cpp` 的 `CreateDemoRocket()` 在原有 12 个部件之后增加 4 个原版 `landing_leg`（LT-1 Landing Leg，300 mm × 1.2 m，单件 100 kg）：

- 全部为 **Stage 0**（与助推器一起分离），与油箱/发动机/尾翼一起按当前级参与质量、惯量、阻力和结构图。
- 位置：以箭体轴线为中心、半径 1.44 m 的 45° 对角方向（`(±1.018, ±1.018, -12.62) m`），避开 ±X/±Y 的四个尾翼与三台发动机。
- 高度：腿碰撞代理底部在 `z=-13.22 m`（比发动机底 `-13.20 m` 低 2 cm，使 `CrashToleranceMps=15` 生效），脚尖在 `z=-13.82 m`（比发动机底低 0.62 m）。着陆时由腿承载，支腿压缩约 0.36 m 后机腹仍有约 0.26 m 余量，重着陆时船腹多点接触作为后备。
- 结构图：16 个部件、1 个根（command_pod）、15 个接头；`CosmFoundry.Vessel.StructureDemoRocket` 新增断言：4 个 `bLandingLeg` 均在 Stage 0、总部件数 16。
- 质量：湿质量 18 290 kg → 18 690 kg（+400 kg）。

### 1.2 着陆腿摩擦锚点（消除旋转甲板横向漂移）

默认飞行器装上四腿后，`PadStability` 在旋转发射台出现横向速度/滚转约 2 倍/秒的指数增长（4 s 漂移 6.9 cm）：4 个同时无滑动软接触点与细长箭体在单遍法向/摩擦顺序冲量下过约束。修复（`AVessel::IntegrateManualFlight`）：

- `Legs` 流形仍逐脚采样真实地形法线/高度/表面速度并承担法向支撑，但腿点摩擦置 0；
- 新增 `LegAnchor` 单点流形：位于箭体原点、接触平面为 `GroundContactRadiusM + LegReachDownM`（腿下探平面），承担全部腿摩擦与一份法向；
- 腿与锚点共享同一总腿刚度（`1/(N+1)` 份），所以平衡压缩量与各脚载荷保持不变（`FourLegSupport` 仍为 0.3627 m vs 期望 0.3629 m）。

### 1.3 实际接地点与着陆预测/制导

- `AVessel::GetGroundContactReachM()`（新 public getter）：`max(GroundContactClearanceM, max_i(-LegTipZ_i))`，有着陆腿时取脚尖下探距离，否则保持旧 `GroundContactClearanceM`（含 0.5 m 车底净空）；既有 `GetGroundContactClearanceM()` 语义与测试不变。
- `CosmLandingGuidance::AdvanceLanding` 高度与 `CosmFlightSurface::PredictCoast` 改用 `GetGroundContactReachM()`，预测/制导与实际脚尖接地面一致。
- `CosmFlightSurface::PredictCoast` 修正空气相对速度：与 `IntegrateManualFlight` 一致先减去随星球自转的大气速度（受 `cosm.SurfaceCorotation` 控制）。修复前 Foundry-1 赤道下落预测 6.459 s、实际 6.692 s（提前 0.23 s）；修复后预测 6.683 s、实际 6.683 s，落点差 1.91 m（容差 14.4 m）。
- `CosmLandingGuidance::AdvanceLanding` 末段油门改用指令向量模长 `Command.Size() / (Accel * EffectiveAlignment)`，不再低估倾斜修正时的垂直推力（旧 `VerticalLift/(Accel*Alignment)` 丢失 `cos(tilt)`）；修复后 Dustmoon 动力下降（+400 kg 四腿的默认船）从 miss 11.80 m / 垂直 -2.27 m/s 变为 miss 3.31 m / 垂直 -0.99 m/s / 水平 0.80 m/s，满足 1.5 m/s 软着陆判据。

### 1.4 测试调整

- `CosmFoundry.Vessel.StructureDemoRocket`：断言默认船 4 个 Stage 0 着陆腿、16 部件、单根 15 接头。
- `CosmFoundry.Flight.Landing.PadStability`：断言默认船 4 个脚尖；腿式起落架前几秒压缩约 0.36 m，改为在 t=4 s 起测 2 s 窗口，并断言 `GetLastContactPointCount() >= 4`（实际 5 个接触点：4 脚法向 + 1 腿锚点）。
- `CosmFoundry.Flight.Landing.HullContactMaterial`、`FourLegSupport`、`SlopeSupport`、`TouchdownTakeoff`、`GuidedTouchdownTakeoff`、`CoastForecast`、`Vacuum`、`Atmosphere`、`HardContact`、`RepeatImpact`、`FromParkingOrbit` 全部使用带四腿默认船回归。
- `CosmFoundry.Flight.LaunchPadCoRotation`：腿式起落架前 4 s 压缩，改为 t=4 s 起测 2 s 再触发 rebase；支持行上限从 1 改为 `1 + 腿数`（4 条逐脚 `Gear` 行 + 1 条 `Contact` 行，rotation=1/0 均 `supportRows=5`）。
- 测试夹具统一用 `GetGroundContactReachM()` 计算摆位高度；`BackgroundGroundContactRestore` 改为采样真实地形并按脚尖接触高度摆放背景船。

## 2. 自动化与实机结果

| 套件 | 命令 | 结果 | 日志 |
|---|---|---|---|
| Landing 全量 | `Scripts\Test\RunTests.cmd -Game -TestFilter CosmFoundry.Flight.Landing` | **12/12 PASS** | `Saved\Logs\GameplayTests-20261224-205550.log` |
| Editor 全量 | `Scripts\Test\RunTests.cmd` | **226/226 PASS** | `Saved\Logs\Tests-20261224-210929.log` |
| Baseline 全量 | `Scripts\Test\RunTests.cmd -Game -TestFilter CosmFoundry.Baseline` | **29/29 PASS** | `Saved\Logs\GameplayTests-20261224-210743.log` |
| Flight 全量 | `Scripts\Test\RunTests.cmd -Game -TestFilter CosmFoundry.Flight` | **52/52 PASS** | `Saved\Logs\GameplayTests-20261224-212727.log` |
| LaunchPadCoRotation（定向） | `Scripts\Test\RunTests.cmd -Game -TestFilter CosmFoundry.Flight.LaunchPadCoRotation` | **1/1 PASS**（rotation=1/0 漂移 0.1445/0.1509 cm，supportRows=5） | `Saved\Logs\GameplayTests-20261224-212140.log` |
| Rendered | `Scripts\Test\RunTests.cmd -RenderedGame -TestFilter CosmFoundry.Rendered` | **8/8 PASS** | `Saved\Logs\RenderedGameplayTests-20261224-212215.log` |
| VisualizationWindows | `Scripts\Test\RunTests.cmd -RenderedGame -TestFilter CosmFoundry.Flight.VisualizationWindows` | **1/1 PASS** | `Saved\Logs\RenderedGameplayTests-20261224-212445.log` |
| Monitor | `Scripts\Test\RunTests.cmd -Game -TestFilter CosmFoundry.Monitor` | **3/3 PASS** | `Saved\Logs\GameplayTests-20261224-212525.log` |
| ManualScale | `Scripts\Test\RunTests.cmd -Game -TestFilter CosmFoundry.Performance.ManualScale` | **1/1 PASS** | `Saved\Logs\GameplayTests-20261224-212605.log` |
| AutoTransfer smoke | `Scripts\Test\RunAutoTransferSmoke.cmd` | **PASS**（`CosmSmoke: AutoTransfer PASS`） | `Saved\Logs\AutoTransferSmoke-20261224-212641.log` |

### 2.1 Landing 12 项明细（2026-12-24 20:55）

- `PadStability`：`Pad stability: 120 samples, 0.1376 cm maximum drift, 1 contacts`，默认船 4 个脚尖、5 个激活接触点，`CanRecover` 为真。
- `HullContactMaterial`：部件材质平均/组合与代理盒 4 个船底支撑点断言保持通过。
- `FourLegSupport`：`Gear compression 0.3627 m, expected 0.3629 m, root above ground 1.8373 m`，4 脚独立受载、船腹不抢载。
- `CoastForecast`：预测与实际接触历元一致（6.683 s），落点差 1.91 m。
- `Vacuum`：Dustmoon 动力下降 `miss=3.31 m / 垂直 -0.99 m/s / 水平 0.80 m/s`，软着陆。
- `TouchdownTakeoff`、`GuidedTouchdownTakeoff`、`SlopeSupport`、`Atmosphere`、`HardContact`、`RepeatImpact`、`FromParkingOrbit` 全通过。

### 2.2 实机启动验证

- 命令：`Scripts\Test\RunGame.ps1 -Scenario normal -Width 1600 -Height 900`（`UnrealEditor PID 58588`，窗口保留供手动测试）。
- 启动日志 `Saved\Logs\Launch-normal-20261224-213745.log`：`CosmSystem: space world ready` 后 `CosmVessel: assembled 'Vessel_0' stage=0 parts=16 meshes=16`（修复前为 12 部件）；HUD `DESIGN stage 1/2 mass 18690 kg ... TWR 5.24`，确认四腿已计入默认飞行器质量与外观（箭体底部可见 4 个着陆腿）。
- 实机截图：`Saved\Screenshots\DefaultVesselLegs_Live_20261224.png`。

## 3. 边界

- 本轮修改的是默认**飞行**飞行器（`CreateDemoRocket` / 默认 `Vessel_0`）；VAB 里点 `NEW` 生成的 `Foundry Launch Vehicle`（`FCosmVabConfig` 3 级 catalog 火箭 + 仪器）未改动。
- 腿锚点与船腹锚点一样经历单点摩擦近似，不提供逐脚摩擦力矩；支腿在斜坡上的摩擦仍按径向腿下探平面而非逐点地形切向；逐点材质/真实凸包碰撞仍属于 S28 P1/P2。
