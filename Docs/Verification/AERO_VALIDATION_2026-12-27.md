# 大气与气动拟真校核记录 · 2026-12-27

环境 Win64、UE 5.8、CosmFoundryEditor Development；基线为 `main` 的 `f89c1af`（合并 `feature/aerolab` 后的提交）。方案、参考材料与容差见[大气与气动拟真校核方案](../Design/AERO_VALIDATION.md)。

初版（提交 `09a7df8`）只新增校核方案文档与自动化测试，未改动任何运行时模型代码（`CosmAtmosphere::Sample`、`CosmVesselAero`、`Config/CosmSystem.json` 与存档格式保持原样）。随后按确认追加两项修订：Foundry-1 类地大气配置（提交 `0045f44`）与 `CosmAtmosphere::Sample` 无量纲递减率（见文末）；第 3 项（外形 Cd 查表与断言）暂缓。

## 新增测试

- `Plugins/CosmOrbital/Source/CosmOrbital/Private/Tests/CosmAirReferenceTest.cpp`
  - `CosmFoundry.Orbital.AtmosphereUSSA76`：Earth-like 参数（`ρ0=1.225`、`T0=288.15 K`、`H=R·T0/g0=8434.425364 m`、`Top=100 km`）对 USSA76 的 18 个表值与分带容差（见方案 §3.2）。
  - `CosmFoundry.Orbital.AtmosphereSweep`：8 组大气预设（EarthLike、Foundry1、Ceria、MarsLike、VenusLike、EarthSea1500、HotThin、ColdDense）的热力学恒等式、400 点单调、层界连续、局部压强标高、锚点、层顶真空、`ρ0`/`T0`/`H` 缩放与 `SeaLevelM` 偏移关系。
  - `CosmFoundry.Orbital.AtmosphereEdges`：无大气、`T0` 钳制 `[80,1500]`、基准球以下锚定、退化 `H` 的有限性与非增性。
  - `CosmFoundry.Orbital.AtmosphereColdLimit`：记录固定 `-6.5 K/km` 递减率在 Titan-like 参数（`T0=94 K`、`H=20000 m`）下的密度倒置：`T0/H=0.0047 K/m < 0.0065 K/m`，`ρ(0)=5.300`、`ρ(3000 m)=5.6525`。方案 §3.4 给出无量纲递减率修订，落地后该测试改为断言单调。
- `Source/CosmFoundry/Private/Tests/CosmAeroValidationTests.cpp`
  - `CosmFoundry.AeroValidation.AcrossAtmospheres`：四件组合（圆筒+锥头+单尾翼+防热盾）经 `BuildParts` 构建；在 8 组由 `SampleAir` 生成的大气上检查固定 Mach（0.5/1.05/2.0）与固定动压（20/60 kPa）下正/反 12° 攻角的 DragN/LiftN/InducedDragN/Torque/CP 与 Earth 基准一致（1e-9 相对）；密度 ×3 线性；冷/热声速耦合（M=1.05 对亚声速）；层顶以上/零速零载荷；Earth-like 12/16 km 等温层归一化阻力与密度比；12 g 限幅在 Earth 与 Mars-like 下一致。
  - `CosmFoundry.AeroValidation.ReferenceBaseline`：经生产 `BuildParts` 的外形常量快照（Sphere/Cone/Cube/HeatShield 在 M=0.3/0.8/1.05/2/3/5 的有效 Cd）并用 `AddInfo` 打印实验参考。

## 实测记录

| 检查 | 结果 | 日志（`Saved/Logs/`） |
|---|---|---|
| 编辑器构建 | 成功 | `Build-CosmFoundryEditor-Development-20261227-191900.log` |
| 大气参考/扫掠/边界/冷限（`-TestFilter "CosmFoundry.Orbital.Atmosphere"`） | **4/4 通过** | `Tests-20261227-191907.log` |
| 气动跨大气/参考基线（`-TestFilter "CosmFoundry.AeroValidation"`） | **2/2 通过** | `Tests-20261227-192038.log` |
| 编辑器全量（含既有 264 项 + 新增 6 项） | **270/270 通过** | `Tests-20261227-191928.log` |
| 玩法基线（`-Game -TestFilter "CosmFoundry.Baseline.Vab+CosmFoundry.Baseline.LegacyCraft+CosmFoundry.Flight.RigidBody.AdapterCompound"`） | **4/4 通过** | `GameplayTests-20261227-192005.log` |

说明：`Tests-20261227-191738.log` 为首次全量运行（同为 270/270）；清理一处未使用局部变量后重新构建，上表为最终代码对应的日志。

`Tests-20261227-191907.log`（ColdLimit 输出）：

```
ColdLimit: T0/H=0.0047 K/m vs fixed lapse 0.0065 K/m; rho(0)=5.3000, rho(3000 m)=5.6525, inverted=1
```

`Tests-20261227-192038.log`（ReferenceBaseline 输出的节选，当前有效 Cd）：

| M | Sphere | Cone 前向 | Cone 反向 | Cube | 防热盾反向 |
|---:|---:|---:|---:|---:|---:|
| 0.30 | 0.4543 | 0.2423 | 0.9289 | 0.8582 | 1.2923 |
| 0.80 | 0.7067 | 0.3769 | 1.4447 | 1.3348 | 2.0101 |
| 1.05 | 0.8775 | 0.4680 | 1.7940 | 1.6575 | 2.4960 |
| 2.00 | 0.4503 | 0.2401 | 0.9206 | 0.8505 | 1.2808 |
| 3.00 | 0.5025 | 0.2680 | 1.0273 | 0.9492 | 1.4293 |
| 5.00 | 0.6075 | 0.3240 | 1.2420 | 1.1475 | 1.7280 |

## 结论

1. 当前大气剖面在 Earth-like 参数下对 USSA76 的误差与方案 §3.2 一致：0–10 km 完全重合，20 km 内 T ≤2.37%/ρ ≤1.31%，50 km 内密度最大偏差 15.34%，80 km T 偏差 14.60%；测试按分带容差通过。
2. 8 组跨大气数值预设（Earth-like、Foundry-1、Ceria 现配置、Mars/Venus-like、海平面偏移、热稀薄、冷稠密）通过全部物理自洽与参数缩放检查。
3. 冷/深大气（Titan-like `T0/H=0.0047 K/m`）暴露固定 6.5 K/km 递减率的密度倒置，已由 `AtmosphereColdLimit` 记录并给出无量纲递减率修订方案（离线原型在 9 组大气上密度/压力均单调，Earth-like USSA76 误差带不变）。
4. 气动求解器在不同大气数值下严格按 (Mach, q) 归一并保持密度线性、声速耦合、真空/零速与 12 g 限幅边界一致；参考外形当前与实验的主要差距（球体超声速低估约 2×、锥体峰位与锥角依赖、方块亚声速偏低 15–25%、防热盾待 Apollo 数据核对）仅记录不改模型，详见方案 §4.2–4.3。

## 追加：Foundry-1 类地大气配置（第 2 项）

变更：`Config/CosmSystem.json` 中 Foundry-1：

| 字段 | 旧值 | 新值 | 说明 |
|---|---:|---:|---|
| `baseTemperature` | 22.0 | **22.0（不变）** | 行星气候基准温度（赤道），保持雨林/稀树草原等生物群系 |
| `atmosphereTemperature` | — | **15.0** | 新增可选字段：海平面（1200 m）空气温度 288.15 K |
| `atmosphereDensity` | 1.0 | **1.41229** | 基准球 0 m 锚点密度；`seaLevel=1200 m`，海平面密度 `1.41229·exp(-1200/8434.43)=1.2250 kg/m³` |
| `atmosphereScaleHeight` | 9000.0 | **8434.43** | `R·T0/g0`，对应有效重力 9.8067 与行星 9.81 差 0.03% |
| `atmosphereTop` | 100000.0 | 100000.0（不变） | — |

海平面（1200 m）：`ρ=1.2250 kg/m³`、`T=288.15 K`、`p≈101324 Pa`、`a≈340.29 m/s`；海平面以上 0–80 km 与 Earth-like 校准（`CosmFoundry.Orbital.AtmosphereUSSA76`）一致（相对差 < 3.3e-6）。

代码：
- `Plugins/CosmPlanetary/.../CosmPlanetTypes.h`：`FCosmAtmosphereParams` 新增可选 `bOverrideSeaLevelTemperature` / `SeaLevelTemperatureC`；
- `Source/CosmFoundry/Private/CosmSystemLoader.cpp`：存在 `atmosphereTemperature` 时启用覆盖；
- `Source/CosmFoundry/Private/CosmFoundryGameMode.cpp`：注册天体时优先用覆盖值，否则回落 `BaseTemperatureC`（旧配置/预设行为不变）；
- `CosmFoundry.AeroValidation.FoundryAtmosphereConfig` 通过真实系统加载器锁定上述数值与海平面/0–80 km 对照。

过程记录：首次直接把 `baseTemperature` 改为 15.0 后，`CosmFoundry.PlanetLab.StockClimate` 失败（Foundry-1 的 `rainforest`、`savanna` 计数变为 0，赤道气候整体降 7 K）；因此改为新增可选 `atmosphereTemperature` 解耦“气候基准温度（22 °C）”与“ISA 海平面气温（15 °C）”。

| 检查 | 结果 | 日志（`Saved/Logs/`） |
|---|---|---|
| 编辑器构建 | 成功 | `Build-CosmFoundryEditor-Development-20261227-194243.log` |
| `CosmFoundry.Orbital.Atmosphere` | **4/4 通过** | `Tests-20261227-194532.log` |
| `CosmFoundry.AeroValidation`（含 FoundryAtmosphereConfig） | **3/3 通过** | `Tests-20261227-194553.log` |
| `CosmFoundry.PlanetLab.StockClimate` | **1/1 通过**（雨林/稀树草原恢复） | `Tests-20261227-194614.log` |
| 编辑器全量 | **271/271 通过** | `Tests-20261227-194647.log` |
| 离屏（AeroLab + VabEditor） | **2/2 通过** | `RenderedGameplayTests-20261227-194731.log` |
| 玩法基线 | **4/4 通过** | `GameplayTests-20261227-194808.log` |

## 追加：`CosmAtmosphere::Sample` 无量纲递减率（第 1 项）

变更：`Plugins/CosmCore/Source/CosmCore/Private/CosmAtmosphere.cpp`：

- 温度剖面改为无量纲 `T/T0 = f(Z/H)`：`LapseScale = (T0/H)·(H_E/T_E)`，`H_E = R·288.15/g0 = 8434.425 m`、`T_E = 288.15 K`；
- 对流速递减率 `TropLapse = 0.0065·LapseScale`、回升 `WarmLapse = 0.0015·LapseScale`、冷却 `CoolLapse = 0.0020·LapseScale`；层界与 0.125·T0 的冷却幅度仍按 `T0/Lapse` 自动同形；
- Earth-like 参数下 `LapseScale = 1`，与原公式逐点一致（`AtmosphereUSSA76`、`FoundryAtmosphereConfig` 与 `AtmosphericLayers` 中 Earth-like 期望不变）；
- Titan-like（`T0=94 K`、`H=20000 m`，`T0/H=0.0047 K/m`）密度改为单调下降：`ρ(0)=5.3000`、`ρ(3000 m)=4.6855 kg/m³`（修订前为 5.6525 的倒置）。

测试：
- `CosmFoundry.Orbital.AtmosphereSweep` 加入 `TitanLike`（9 组预设全部通过）；
- `CosmFoundry.Orbital.AtmosphereColdLimit`（记录旧限制）替换为 `CosmFoundry.Orbital.AtmosphereLapseScaling`：校验 Titan-like 密度/压力随高度下降，以及 `(T0,H)` 与 `(2T0,2H)` 在相同 `Z/H` 下 `T/T0`、`p/p0`、`ρ/ρ0` 一致（1e-12）；
- `CosmFoundry.Orbital.AtmosphericLayers`：自定义 295.15 K / 9000 m 的近地递减率期望改为 `0.0065·(H_E/T_E)·(T0/H)`（288.9105 K @ 2200 m）；
- `CosmFoundry.Flight.AscentPlanner`：Foundry-1 海平面气温期望由 295.15 K 改为 288.15 K（新配置 `atmosphereTemperature=15 °C`）。

| 检查 | 结果 | 日志（`Saved/Logs/`） |
|---|---|---|
| 编辑器构建 | 成功 | `Build-CosmFoundryEditor-Development-20261227-195215.log` |
| `CosmFoundry.Orbital.Atmosphere` | **4/4 通过** | `Tests-20261227-195334.log` |
| `CosmFoundry.Orbital.AtmosphericLayers` | **1/1 通过** | `Tests-20261227-195426.log` |
| `CosmFoundry.AeroValidation` | **3/3 通过** | `Tests-20261227-195354.log` |
| 编辑器全量 | **271/271 通过** | `Tests-20261227-195511.log` |
| 离屏（AeroLab + VabEditor） | **2/2 通过** | `RenderedGameplayTests-20261227-195550.log` |
| 玩法（AscentPlanner、CF25RAscentToOrbit、CF25RPathfinder、ThermalEntry、ReentryProbe、Baseline.Vab、LegacyCraft、AdapterCompound） | **9/9 通过** | `GameplayTests-20261227-195621.log` |

关键输出（`Tests-20261227-195334.log`）：

```
LapseScaling: T0/H=0.0047 K/m vs old fixed 0.0065 K/m; rho(0)=5.3000, rho(3000 m)=4.6855
```

## 复测命令

```powershell
./Scripts/Build/Build.cmd
./Scripts/Test/RunTests.cmd -TestFilter "CosmFoundry.Orbital.Atmosphere"
./Scripts/Test/RunTests.cmd -TestFilter "CosmFoundry.AeroValidation"
./Scripts/Test/RunTests.cmd
```

注：该工作树的缓存共享 PCH 由 `D:\CosmFoundry-RunnerTransfer\Engine` 生成，构建/测试前需设置 `UE_5_8_ROOT=D:\CosmFoundry-RunnerTransfer`（默认 `E:\UE\UE_5.8` 会因引擎路径不一致触发 PCH 重定义错误）。

后续：2026-12-28 HB-2 / AGARD-B 参考模型校核记录见 [AERO_REFERENCE_VALIDATION_2026-12-28.md](AERO_REFERENCE_VALIDATION_2026-12-28.md)。
