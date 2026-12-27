# 大气与气动拟真校核方案

> 2026-12-27 制定。依据公开标准与风洞/自由飞资料，规定大气剖面与逐部件气动在"不同大气数值"下的拟真判定方法和数值基准。
> 2026-12-27 已实施：① `CosmAtmosphere::Sample` 无量纲递减率修订；② Foundry-1 类地大气配置（含可选 `atmosphereTemperature` 解耦）。③ 外形 Cd 查表与 `ReferenceBaseline` 断言按用户意见推迟（需要更多数据综合），当前只保留基线记录。
> 2026-12-28 追加 §4.4：先用已入库的 HB-2 跨声速/高超声速 Mach 效应表与 AGARD-B 跨声速表建立 `BodyForce` / `WingForce` / `Preview` 参考模型校核断言并记录差距；同日修订了 `BodyForce` 法向力（锥角/扩张段/高 Mach 衰减）、`WingForce` 升力曲线（跨声速上凸 + 更线性的失速）与 `Preview` 法向力斜率，第二轮补上机体法向力 M0.89 跨声速上凸与机翼跨声速压心后移；§4.4 为两轮修订后的结果。

## 1. 三层校核

| 层 | 对象 | 判定依据 | 对应测试 |
|---|---|---|---|
| L1 物理自洽与参数扫掠 | `CosmAtmosphere::Sample` | 热力学恒等式、单调性、分层连续、标高/锚点语义、参数缩放、钳制边界 | `CosmFoundry.Orbital.AtmosphereSweep`、`CosmFoundry.Orbital.AtmosphereEdges` |
| L2 真实标准大气 | `CosmAtmosphere::Sample` | USSA76 表值对照（Earth-like 参数）与误差带；冷/深大气的无量纲递减率 | `CosmFoundry.Orbital.AtmosphereUSSA76`、`CosmFoundry.Orbital.AtmosphereLapseScaling` |
| L3 不同大气数值下的气动 | `CosmVesselAero::SolveParts` + `SampleAir` | 固定 Mach/q 的无量纲一致性、密度线性、声速耦合、真空/零速、12 g 限幅；参考外形基线 | `CosmFoundry.AeroValidation.AcrossAtmospheres`、`CosmFoundry.AeroValidation.ReferenceBaseline` |

## 2. 现实材料与取用参数

| 材料 | 取用内容 | 来源 |
|---|---|---|
| U.S. Standard Atmosphere, 1976（NOAA-S/T 76-1562 / NASA TM X-74335） | `R=287.05287`、`g0=9.80665`、`γ=1.4`；各高度 T/p/ρ/a 表值；Earth-like 校准 `ρ0=1.225`、`T0=288.15 K`、`H=R·T0/g0=8434.43 m` | https://ntrs.nasa.gov/citations/19770009539 |
| NACA Report 1135（1953） | 等熵与正激波表；修正牛顿 `Cp,max`（γ=1.4：M=5 为 1.809、M=10 为 1.832、极限 1.839） | https://www.grc.nasa.gov/WWW/BGH/Images/naca1135.pdf |
| NOLTR 72-34（Krumins, 1972） | 球体 Cd–Mach×Re 推荐表（M 0.1–4.0，Re 200–10000）：Re=1000/4000/10000 在 M=0.3/0.5/0.8/1.0/1.2/1.4/1.6/2.0/3.0/4.0 的数值 | https://ntrs.nasa.gov/citations/19720017345 |
| NASA TN D-5600（Jernell, 1970） | 球体高 Re 数据（图 6）：M≈1.9–2.2 约 1.00–1.02，M≈3 约 0.94，M≈4 约 0.91，M≈10.5 约 0.87 | https://ntrs.nasa.gov/citations/19700007440 |
| NASA TN D-3088（Owens, 1965） | 尖/钝锥 M 0.5–5.0 前体阻力（图 13，d/D=0）：10° 锥约 0.10–0.17；25° 锥在 M≈1.45 峰约 0.59、M 4.5–5 约 0.43；50° 锥 M 2–5 约 1.2–1.3（牛顿理论约 1.19） | https://ntrs.nasa.gov/citations/19660002849 |
| NASA TN D-4013 / D-4014（1967） | Arcas 探空火箭 M 0.60–1.20 / 1.50–4.63，有/无尾翼与 2° 安装角，CN、CA、CP vs α、M | https://ntrs.nasa.gov/citations/19670020050 、https://ntrs.nasa.gov/citations/19670020031 |
| NACA RM A53D02；NASA TR R-100；NACA RM E50D28；RM L52J23a；AEDC-TDR-63-137（HB-1/HB-2） | 尾翼稳定细长体/回转体零升阻力、升阻与力矩；M 0.6–10 自由飞与风洞；标准高超声速标模 | https://ntrs.nasa.gov/citations/19930087740 、https://ntrs.nasa.gov/citations/19630004995 、https://ntrs.nasa.gov/citations/19930086134 、https://ntrs.nasa.gov/citations/19930090422 、https://archive.org/details/DTIC_AD0412651 |
| NASA TN D-3890 / D-5514 / D-4185；Holmes, English & Letchford（2004） | Apollo CM 稳定性（M 0.2–18.73）、压力分布（M 0.4–19）、AS-202 实飞气动；方块亚声速 Cd 表（1.00–1.27，随机平均 1.16） | https://ntrs.nasa.gov/citations/19670010564 、https://ntrs.nasa.gov/citations/19690030960 、https://ntrs.nasa.gov/api/citations/19670027745/downloads/19670027745.pdf 、https://jdhconsult.com/downloads.htm |
| Sutton–Graves（NASA TR R-376, 1971） | 驻点加热 `K=1.7415e-4`（SI）；现行热模型用 1.83e-4（高约 5%） | https://ntrs.nasa.gov/citations/19720003329 |

第二轮检索补充的可用数据（HB-2 跨声速表、AGARD-B 跨声速平均表、球体/锥体/圆柱/机翼/返回舱更多参考及机器可读 CSV）见[气动参考数据补充清单](AERO_REFERENCE_DATA.md)与 `Tools/AeroReferenceData/`。

## 3. 大气方案（修正后的参数语义）

### 3.1 语义

| 配置字段 | 快照字段 | 含义 |
|---|---|---|
| `atmosphereDensity` | `AtmosphereDensityKgM3` | 基准球 **0 m** 处的密度锚点（不是海平面密度） |
| `baseTemperature` | `SeaTemperatureK`（默认） | 行星气候基准温度（`BaseTemperatureC`，赤道海平面，用于生物群系）；未写 `atmosphereTemperature` 时同时作为海平面气温 `T0` |
| `atmosphereTemperature`（可选） | `SeaTemperatureK` | 海平面 `SeaLevelM` 处的空气温度 `T0`（°C）。Foundry-1 用它把气候基准（22 °C）与 ISA 海平面气温（15 °C）解耦；缺省回落到 `baseTemperature` |
| `atmosphereScaleHeight` | `AtmosphereScaleHeightM` | **海平面处压强标高** `H = -p / (dp/dz)`；等价有效重力 `g_eff = R·T0/H` |
| `atmosphereTop` | `AtmosphereTopM` | 层顶（基准球高度）；`alt >= Top` 为真空、3 K |
| `seaLevel` | `SeaLevelM` | 海平面高度，钳制 `[0, min(Top, 10H)]` |

构造恒等式（`CosmAtmosphere::Sample` 当前实现即满足，测试逐点校验）：

- `p = ρ R T`（`R = 287.05`）、`a = sqrt(γ R T)`（`γ = 1.4`）；
- 静力一致：`d ln p / dz = -(T0/H) / T(z)`，海平面处 `= -1/H`；
- 层结：对流层 `-6.5 K/km` 至 `min(1.25H, 0.28T0/0.0065)`，等温至 `2.2H`，回升 `+1.5 K/km` 至 `5.5H`，再降 `-2.0 K/km` 延续 `min(3H, 0.125T0/0.002)` 后等温；
- 层顶最后 5% 用 `SmoothStep` 渐隐到零；`T0` 钳制 `[80, 1500] K`；`H >= 1 m`；基准球以下密度保持锚点值。

### 3.2 Earth-like 校准与 USSA76 对照

Earth-like 基准：`ρ0=1.225 kg/m³`、`T0=288.15 K`（`baseTemperature=15 °C`）、`H=R·T0/g0=8434.425364 m`、`Top=100 km`、`SeaLevel=0`。

`CosmFoundry.Orbital.AtmosphereUSSA76` 的 18 个表值点与当前公式偏差（最大绝对相对误差）及测试容差：

| 高度段 | T 实测/容差 | p 实测/容差 | ρ 实测/容差 | a 实测/容差 |
|---|---|---|---|---|
| 0–10 km（含） | ≈0% / 0.25% | ≈0% / 0.25% | ≈0% / 0.25% | ≈0% / 0.25% |
| 10–20 km | 2.37% / 2.6% | 2.10% / 3.0% | 1.31% / 2.0% | 1.18% / 1.4% |
| 20–30 km | 4.47% / 5.0% | 7.45% / 8.0% | 2.85% / 3.5% | 2.21% / 2.6% |
| 30–50 km | 6.10% / 6.8% | 12.00% / 13.0% | 15.34% / 16.5% | 3.10% / 3.6% |
| 50–70 km | 5.90% / 6.5% | 3.66% / 4.5% | 10.16% / 11.0% | 2.99% / 3.5% |
| 70–80 km | 14.60% / 16.0% | 11.75% / 13.0% | 2.48% / 4.0% | 7.05% / 8.0% |

结论：当前三段线性近似在 0–10 km 与 USSA76 完全重合，20 km 内 <2.5%，50 km 内密度最大偏差 15.3%；要收紧到 14 km 以下 <0.5%、20–50 km <2%，需要后续换成 USSA76 真实分层（见 3.4）。

### 3.3 当前配置与自发校准规则

- `H` 的物理自洽值应由天体表面重力反推：`H = R·T0/g`。Foundry-1 已于 2026-12-27 改为 Earth-like 大气配置（`Config/CosmSystem.json`）：`atmosphereTemperature=15.0 °C`（海平面气温 `T0=288.15 K`）、`atmosphereScaleHeight=8434.43 m`（`R·T0/g0`，对应有效重力 9.8067 与行星 `gravity=9.81` 差 0.03%）、`atmosphereDensity=1.41229`（**基准球 0 m 锚点**：因 `seaLevel=1200 m`，海平面密度 `1.41229·exp(-1200/8434.43)=1.2250 kg/m³`）、`atmosphereTop=100000 m`。海平面（1200 m）`: T=288.15 K、p≈101324 Pa、a≈340.29 m/s`；海平面以上 0–80 km 与 USSA76 分带误差同 3.2（由 `CosmFoundry.AeroValidation.FoundryAtmosphereConfig` 锁定）。
- `baseTemperature` 保持 `22.0 °C` 不变：它同时是行星气候模型的赤道海平面基准温度（`BaseTemperatureC - 55·sin²纬度 - 0.0065·海拔 + 噪声`），降到 15 °C 会令赤道失去热带雨林/稀树草原（`CosmFoundry.PlanetLab.StockClimate` 会失败）。因此新增可选字段 `atmosphereTemperature`（`FCosmAtmosphereParams::bOverrideSeaLevelTemperature` / `SeaLevelTemperatureC`），仅在写出的星球定义中覆盖 `SampleAir` 的海平面气温；未写时仍用 `baseTemperature`，旧配置与预设不受影响。
- 变更前的 Foundry-1 配置（`ρ0=1.0`、`H=9000`、`T0=295.15 K`、`baseTemperature=22 °C`）对应 `g_eff=9.41 m/s²`（比 9.81 低 4.1%），海平面密度 0.875 kg/m³；相对 USSA76 0 km：T +2.4%、p −16.4%、ρ −18.4%、a +1.2%；30 km：p +13.3%、ρ +8.2%；50 km：ρ +31.9%、p +29.5%；70 km：ρ +38.6%、p +46.3%。已废弃。
- Ceria 现配置为 `ρ0=1.225`（模式默认）、`H=8500`、`T0=243.15 K`（`-30 °C`）、`Top=60 km`，是一个可用的冷行星预设（未改）。

### 3.4 跨大气数值的通用化修订（已实施）

修订前固定递减率 `-6.5 K/km` 隐含要求 `T0/H > 0.0065 K/m`，否则对流层 `d ln ρ/dz = -(T0/H - 0.0065)/T` 变正（密度随高度上升）；Titan-like 数值（`T0=94 K`、`H=20000 m`、`ρ0=5.3`）下 `T0/H=0.0047 K/m` 时 0→3 km 密度从 5.30 升到 5.65 kg/m³ 的倒置。

现行实现（`Plugins/CosmCore/.../CosmAtmosphere.cpp`）：

- 令 `T/T0 = f(Z/H)`，三段递减率 `L = Λ · T0/H`，按 Earth-like 校准 `Λ_trop=0.0065·H_E/T_E=0.190261`、`Λ_warm=0.0015·H_E/T_E=0.0439064`、`Λ_cool=0.0020·H_E/T_E=0.0585419`（`T_E=288.15 K`、`H_E=R·T_E/g0=8434.425 m`；地球参数下即 6.5、1.5、2.0 K/km）；
- 层边界 `1.25H / 2.2H / 5.5H / 5.5H + min(3H, 0.125T0/L_cool)` 与 0.125 的降幅保持无量纲同形；
- `d ln ρ/dz = -(1 - Λ_trop)/(H(1 - Λ_trop Z/H)) < 0` 对任意 `T0/H` 成立；Earth-like 参数下结果与修订前完全一致（USSA76 误差带不变）；
- 验证：`TitanLike` 并入 `CosmFoundry.Orbital.AtmosphereSweep`（9 组预设全通过）；`CosmFoundry.Orbital.AtmosphereLapseScaling` 校验 Titan-like 密度/压力随高度下降，并校验 `(T0,H)` 与 `(2T0,2H)` 在相同 `Z/H` 下具有相同的 `T/T0`、`p/p0`、`ρ/ρ0`（1e-12）。

### 3.5 不同大气数值的验证矩阵（当前代码）

| 预设 | ρ0 (kg/m³) | H (m) | T0 (K) | Top (m) | SeaLevel (m) | `AtmosphereSweep` |
|---|---:|---:|---:|---:|---:|---|
| EarthLike（USSA76 校准） | 1.225 | 8434.425 | 288.15 | 100000 | 0 | 通过 |
| Foundry1Config（已校准 Earth-like） | 1.41229 | 8434.43 | 288.15 | 100000 | 1200 | 通过 |
| Ceria（现配置） | 1.225 | 8500 | 243.15 | 60000 | 0 | 通过 |
| MarsLike | 0.020 | 11100 | 210.0 | 80000 | 0 | 通过 |
| VenusLike | 65.0 | 15900 | 737.0 | 200000 | 0 | 通过 |
| EarthSea1500（海平面偏移） | 1.225 | 8434.425 | 288.15 | 100000 | 1500 | 通过 |
| HotThin | 0.05 | 6000 | 500.0 | 50000 | 0 | 通过 |
| ColdDense | 2.5 | 7600 | 200.0 | 90000 | 0 | 通过 |
| TitanLike（冷/深大气） | 5.3 | 20000 | 94.0 | 600000 | 0 | 通过 |

每个预设检查：`p=ρRT`、`a=√(γRT)`、整层 400 点严格递减、层界 ±1 mm 连续、任意高度的局部压强标高关系、0 m 基准密度/海平面温度/声速锚点、层顶与以上真空、`ρ0` 加倍只缩放 p/ρ、`T0` 升温提高全柱温度与声速、`H` 增大提高高空密度、海平面偏移按 `exp(-Sea/H)` 缩放且温度剖面平移。

参数缩放与偏移检查只在 `EarthLike`、`ColdDense`（另加 `EarthSea1500`、`T0×1.1` 的声速 `sqrt` 关系）上执行；`AtmosphereEdges` 检查无大气、`T0` 钳制、基准球以下锚定与退化 `H` 的有限性/非增性。

## 4. 气动方案（不同大气数值下的判据）

### 4.1 已生效的无量纲不变量（`CosmFoundry.AeroValidation.AcrossAtmospheres`）

测试构型为圆筒 + 锥头 + 单尾翼 + 防热盾四件组合；每个大气样本由 `FCosmBodyInfo::SampleAir` 产生（Earth-like 0/10/30 km、Foundry-1、Ceria、Mars-like、Venus-like 50 km、ColdDense）：

1. **固定 Mach 与 q**：对 `M∈{0.5, 1.05, 2.0}`、`q∈{20, 60} kPa`，按 `V=M·a`、`ρ=2q/V²` 配平后，正/反 12° 攻角下 DragN、LiftN、InducedDragN、Torque、CenterOfPressure 与 Earth 基准一致（相对 1e-9）；结果报告 `Mach` 与 `DynamicPressurePa` 等于请求值。
2. **密度线性**：固定 T、V，密度 ×3 使全部力、力矩、动压 ×3，Mach 不变。
3. **声速耦合**：固定 ρ、V，冷空气（M=1.05）阻力大于热空气（同 V 下降为亚声速）。
4. **边界**：层顶以上/无大气/零速载荷为零。
5. **Earth-like 高度扫描**：12 km 与 16 km 等温层同 V 同 Mach，归一化阻力 `DragN/q` 相等，原始阻力比等于密度比；海平面温度不同则归一化阻力不同（Mach 改变）。
6. **12 g 限幅**：同 Mach、q 下 Earth 与 Mars-like 的限幅结果一致，合力模长等于 `MaxForceN`。

### 4.2 参考外形基线（`CosmFoundry.AeroValidation.ReferenceBaseline`，仅记录）

当前生产常量下实测（`Cd_eff = DragN / (q · 迎风面积)`，所有外形共用 `MachCd = 1 + 0.95·exp(-((M-1.05)/0.35)²) + 0.35·clamp((M-2)/3,0,1)`）：

| 外形 | M=0.3 | M=1.05 | M=2.0 | M=3.0 | M=5.0 | 实验参考 | 差距 |
|---|---:|---:|---:|---:|---:|---|---|
| Sphere（0.45×） | 0.454 | 0.878 | 0.450 | 0.503 | 0.608 | NOLTR 72-34 表 I（Re 1e3–1e4）：M 1.0 0.710–0.928，M 2.0 0.978–1.080，M 3.0 1.000–1.130，M 4.0 1.040–1.180；TN D-5600 图 6（高 Re）：M 1.9–2.2 ≈1.00–1.02，M≈3 ≈0.94，M≈4 ≈0.91，M≈10.5 ≈0.87 | 超声速低估约 2× |
| Cone 前向（0.24×） | 0.242 | 0.468 | 0.240 | 0.268 | 0.324 | TN D-3088 图 13：10° 锥 0.10–0.17；25° 锥峰 ≈0.59（M≈1.45）、M 4.5–5 ≈0.43；50° 锥 M 2–5 ≈1.2–1.3 | 峰位（1.05）早于实测（≈1.45）；不随锥角变化 |
| Cone 反向（0.92×） | 0.929 | 1.794 | 0.921 | 1.027 | 1.242 | 无直接单件数据；平板/钝底法向阻力同量级 | 待补参考 |
| Cube（0.85×） | 0.858 | 1.658 | 0.851 | 0.949 | 1.148 | Holmes 等 2004 表 1（亚声速光滑流）：1.00–1.27，随机平均 1.16 | 亚声速低 15–25%；超声速无该资料直接数据 |
| 防热盾反向（1.28×） | 1.292 | 2.496 | 1.281 | 1.429 | 1.728 | 修正牛顿 `Cp,max`：M=5 为 1.809、M=10 为 1.832；Apollo CM 风洞/飞行数据（TN D-3890/D-5514/D-4185） | 需用 Apollo 数据进一步核对 |

`ReferenceBaseline` 目前只断言当前常量快照并通过 `AddInfo` 打印上表；模型修改后应把实验参考转为带容差的断言。整机级的 HB-2 / AGARD-B 参考模型断言见 §4.4；球形/锥/方块/防热盾的逐外形实验断言仍待模型修改轮。

### 4.3 下一轮模型修改顺序（待确认后实施）

1. `CosmAtmosphere::Sample` 无量纲递减率与 Foundry-1 类地大气配置均已落地（§3.3–3.4）。
2. `Sphere`、`Cube` 增加按 Mach 的外形阻力表（或按外形分别给 Cd(Mach)），`Cone` 至少按半角 10°/25°/50° + 钝头比查表（TN D-3088 图 13–15）。**2026-12-28：未动；轴向阻力/底阻与外形 Cd 查表留待下一轮。**
3. 用 TN D-4013/D-4014（Arcas）、HB-1/HB-2 与 RM-10 校核 `WingForce` 的 AR/Mach 缩放、CP 与 VAB 裕度。**2026-12-28：HB-2 / AGARD-B 校核断言落地（§4.4）；同日模型修订已实施锥角/扩张段法向力、高 Mach 衰减、`WingForce` 跨声速升力上凸/失速曲线与 `Preview` 法向斜率。**
4. 用 TN D-3890/D-5514/D-4185 校核 `ShieldForce` 压心偏移与 Apollo CM 的配平/L-D。
5. 热模型常数对齐 Sutton–Graves（`1.7415e-4` 对 `1.83e-4`，差 5%）另行确认。

### 4.4 参考模型校核与模型修订：HB-2 与 AGARD-B（2026-12-28）

把已入库的 HB-2 跨声速表 / Mach 效应表与 AGARD-B 跨声速表作为断言输入（`Tools/AeroReferenceData/`），用生产部件（`Cone` / `Cylinder`+`Frustum` / `Wing`）装配参考外形，调用生产 `CosmVesselAero::SolveParts` / `Preview` 校核 `BodyForce`、`WingForce` 与静稳定裕度。测试位于 `Source/CosmFoundry/Private/Tests/CosmAeroReferenceModelTests.cpp`：`CosmFoundry.AeroValidation.HB2Transonic`、`AgardBTransonic`、`StaticMarginPreview`。

时间线：
- **首轮校核（提交 `5aae870`）**：只建断言固定生产基线并记录差距（HB-2 CNα 仅实测 29%、AGARD-B 12° 升力仅实测 0.64–0.69 等），未改运行时模型；首轮数值见 `Docs/Verification/AERO_REFERENCE_VALIDATION_2026-12-28.md`。
- **模型修订（第一轮）**：按 §4.4.5 的确认意见修订了 `CosmVesselAero.cpp` 的三处模型（`BodyForce` 法向力、`WingForce` 升力曲线与 Mach 缩放、`Preview` 法向力斜率），并同步更新 §4.4 的试验件机翼原点约定（生产 `Wing` 部件以几何盒中心为原点，即外露翼根弦盒中心 43.75% MAC）。
- **模型修订（第二轮，同日）**：补上 `BodyForce` 法向力的 M0.88–0.90 跨声速上凸（拟合 HB-2 32 行 CNα）与 `WingForce` 跨声速压心后移（拟合 AGARD-B Cmα/CP，作用于翼力作用点）。
- 以下为**两轮修订后**的实测结果与剩余差距。轴向阻力/底阻与外形 Cd 查表未动，相关差距保留；`Preview` 在 M0.30 的压心/裕度不受第二轮影响（压心后移窗在 M≥0.55 才开启，M0.30 移位为 0）。

#### 4.4.1 参考表自检

- HB-2 跨声速表 32 行（75/100 mm × 两套天平 × 8 个 Mach，M 0.69–1.39）：`CNα` 4.55–5.53/rad（均值 4.833）、`CA0` 0.705–1.841（均值 1.289）、`CAf0` 0.099–0.870、`Cpb0` −0.402…−0.194；按 `CA0 = CAf0 − 2.56·Cpb0`（底部面积比 1.6²）闭合，32 行最大误差 0.0144（<0.02 读数容差）。
- HB-2 Mach 效应表 9 行（M 1.5–10.1，AEDC-TDR-64-137 Fig. 15 读图）：`CNα` 4.555→2.693/rad，`xcp/l` 0.469–0.560，`CA0 = CAf+CAb` 1.155→0.564；M 16.5/18–20 仅前体 `CAf` 的行不参与 `CNα`/`xcp` 断言。
- AGARD-B 表 146 行 = 表 2–10（3 个 Mach × 3 个系数 × 15 个攻角）+ 表 11（11 个 Mach）；抽检表 11 的 0.0127（M0.70）/0.0204（M1.00）/0.0298（M1.20）与表 2–10 的 `CL(12°,M0.77)=0.641`、`CDf(0°,M0.77)=0.0127`、`Cm(−2°,M0.77)=−0.0148`。表 11 原先误把 Mach 写在 `alpha_deg` 列，已按文件头约定移到 `mach` 列（数值未改，见 `AERO_REFERENCE_DATA.md` §3）。
- 由 AGARD-B 表 2–10 在 α=−2°…12° 最小二乘拟合得到参考斜率，以及 50% MAC 参考点的静稳定裕度（`Cm>0` 为抬头，正 `Cmα` 表示压心在参考点之前、静不稳定）：

| M | CLα (1/rad) | Cmα (1/rad) | xcp (% MAC) | 50% MAC 处静稳定裕度 |
|---:|---:|---:|---:|---:|
| 0.77 | 3.024 | +0.520 | 32.8 | −17.2% MAC（−0.397 D） |
| 1.00 | 3.316 | +0.296 | 41.1 | −8.9% MAC（−0.206 D） |
| 1.17 | 3.030 | +0.271 | 41.0 | −9.0% MAC（−0.207 D） |

注：AGARD-B 原文的 `forebody drag` 指“总阻力 − 实测底部压力换算的底阻”，**包含机翼**，不是仅机身阻力（原文：“CDf obtained by subtracting, from the total measured drag CD, the base drag CDb computed from the measured base pressure on the model”）；模型前飞没有底阻项，因此用整机模型 `DragN` 与之比较。参考压心后移（32.8%→41.1% MAC）是表值本身的跨声速特征。

#### 4.4.2 试验件构造

- **HB-2**：25° 半角锥头（长 1.072D）+ 圆柱（2.126D）+ 10° 尾扩张（1.701D，`CollisionProxy=Frustum`、`TopDiameterM=1.0D`，底部 1.6D），总长 4.9D，参考面积 πD²/4；质量 14/56/30 kg 使 COM 在 z=2.976D（距头部 1.924D，接近 1.95D 力矩参考点）。
- **AGARD-B**：3D 尖拱头用生产 `Cone` 代替（同长 3D、同底径 D；模型无尖拱外形）+ 5.5D 圆柱；理论三角翼 Sref=4√3D²=6.928D²、展长 4D、根弦 2√3D=3.464D、MAC=4/√3D=2.309D，翼根前缘在机身表面（y=0.5D）距头 4.5D，理论顶点 3.634D、后缘 7.098D、MAC 前缘 4.789D、25% MAC 5.366D、50% MAC 5.943D（z=2.557D）。三角翼拆为左右两片外露半翼：`WingForce` 用 `Dims.Y²/WingAreaM2` 算展弦比，为使拆分不改变全翼 AR=4/√3，每片面积 Sref/2=3.464D²、等效展长 √(AR·Sref/2)=2√2D≈2.828D，内缘在 y=0.5D（中心 y=±1.914D），`LiftCoefficient=0.40`。弦长盒与部件原点取**外露翼根弦**（机身表面 4.5D 到后缘 7.098D，长 1.5√3D=2.598D）的盒中心 x=5.799D、z=2.701D（=43.75% MAC），对应生产 `Wing` 部件以几何盒中心为原点、在部件原点施加翼力的约定；若按理论顶点延伸的整根弦盒放置则原点在 25% MAC（会把模型压心整体再前移约 19% MAC）。质量 头 5 / 机身 55 / 两翼各 20 kg → COM z=2.943D（距头 5.557D = 33.27% MAC）。`BuildParts` 把翼厚下限钳到 0.05D，边阻按 0.05D 计。
- 遮挡断言：HB-2 锥头前面暴露=1、圆柱前后封闭、扩张段前面暴露=1−(1/1.6)²=0.609375、底面开放；AGARD-B 两半翼 AR 与总面积精确匹配（1e-9）。

#### 4.4.3 HB-2 校核结果（BodyForce / SolveParts / Preview）

| 量 | 参考（32 行） | 模型（第二轮修订后） | 差距/备注 |
|---|---:|---:|---|
| CNα (1/rad) | 4.55–5.53（均值 4.833） | 4.693–5.511（均值 4.856） | 模型/参考 0.933–1.041（均值 1.005）；M=1.00：4.848 vs 4.78（+1.4%）；最大偏差 −6.7% 在 100 mm M0.79 |
| CNα 随 Mach 变化 | 4.55–5.53（峰/谷 1.215×） | 4.693–5.511（1.174×） | 线性项乘 M0.89 上凸（×1.17）+ 二次横流随 `MachCd`，复现参考 M0.88–0.90 峰（模型 5.51 vs 参考 5.49–5.53） |
| CA0（阻力，本轮未改） | 0.705–1.841（均值 1.289） | 1.813–2.632（均值 2.264） | M=1.00：2.632 vs 1.541（1.71×）；M=1.10 参考峰 1.833 vs 模型 2.632（缺口保留） |
| CA0 跨声速升幅（75 mm Able） | 0.759→1.833（2.415×，峰 M=1.10） | 1.840→2.632（1.431×，峰 M=1.00/1.10） | 模型跨声速放大不足、阻力峰更平（缺口保留） |
| 跨声速法向力压心 xcp/l | —（见下 AEDC） | 0.4781–0.4799（M1.0 为 0.4799） | 纯法向力压心（逐件力账本投影到升力方向求加权点） |
| M 1.5–10.1 CNα (1/rad) | 4.555→2.693 | 4.671→2.674（每行误差 ≤7.4%） | 锥角/扩张段斜率 × 高 Mach 衰减；模型/参考 0.956–1.074，随实测下降 |
| M 1.5–10.1 xcp/l | 0.469–0.560 | 0.477–0.481 | 与 AEDC 每行差 −0.009…+0.081L（最大绝对 0.081L，M4–5 略靠前） |
| M 1.5–10.1 总 CA0（本轮未改） | 1.155→0.564 | 1.611→1.840 | 1.39×（M1.5）→ 3.26×（M10.1）（缺口保留） |
| Preview 裕度（M 0.30，D=1.6D） | — | +0.548 D（COM 2.9764D，CP 2.0998D，xcp/l 0.5715） | `bRocket=true`、`bHasPressure=true` |
| Preview CP vs 纯法向力 CP | — | 0.5715 vs 0.4799（+0.0916L） | 升力斜率已改为法向投影；剩余偏移来自斜流轴向阻力的物理力矩（净效应把等效压心后移） |

要点：

- `BodyForce` 线性法向力：锥头斜率系数 `0.40 + 4.39·sin(半锥角)`（HB-2 25° 为 2.255，旧值 0.85），扩张段在环形面积变化 `Shoulder·AxialArea` 上取 1.44（旧值 0.20），线性项乘跨声速上凸 `1 + 0.17·exp(−((M−0.89)/0.07)²)`（复现 HB-2 M0.88–0.90 的 CNα 峰）与高 Mach 衰减 `1 − 0.45·clamp((M−2)/8, 0, 1)`（拟合 AEDC Fig. 15a）。HB-2 线性项合计 CNα≈4.50，加上 ±2° 二次横流项 ≈0.20–0.26 后得到 4.69–5.51/rad；压心移到 xcp/l≈0.48（AEDC M1.5 0.469、M2 0.474、M10.1 0.489）。跨声速 2025 表未列 `xcp`，压心对照只用 AEDC M 1.5–10.1 行。
- 剩余差距：M4–8 压心仍比 AEDC 实测靠前约 0.05–0.08L（M10.1 只差 +0.008L）。
- 轴向阻力与底阻本轮未改：扩张段前面因圆柱遮挡投影只露 0.609，按整段底面积 2.01D² 与圆柱 Cd 0.72 计阻，导致低 Mach CA0 偏高（M0.70：1.840 vs 0.759）；实测底阻可由 `Cpb0` 换算（M1.10：−Cpb·2.56=1.00，占总 CA0 1.833 的 55%），模型无底阻项；高 Mach 又靠 `MachDragMultiplier` 的 0.35 平台维持 CA0=1.840（参考 M10.1 0.564）。
- `Preview` 改用各探针法向投影求升力斜率后，HB-2 裕度由 +0.415D 变为 +0.548D；有效 CP 0.5715 比纯法向力 CP 0.4799 靠后 0.0916L（斜流中机头锥阻力的抬头力矩与机尾扩张段阻力的低头力矩净效应使等效压心后移），比 AEDC 上限 0.560 超出 0.012L；纯法向力压心 0.480 落在 AEDC 区间 [0.469, 0.560] 内。

#### 4.4.4 AGARD-B 校核结果（BodyForce / WingForce / SolveParts / Preview）

**阻力（整机模型 CD 对参考 CDf；本轮未改轴向阻力，缺口保留）**

| M | 参考 CDf(0°) | 模型 CD(0°) | 比值 | 参考 CDf(12°) | 模型 CD(12°) | 比值 | 0→12° 增幅（模型 / 参考） |
|---:|---:|---:|---:|---:|---:|---:|---|
| 0.77 | 0.0127 | 0.0580 | 4.57× | 0.1386 | 0.2001 | 1.44× | 3.45× / 10.9× |
| 1.00 | 0.0205 | 0.0746 | 3.64× | 0.1595 | 0.2513 | 1.58× | 3.37× / 7.8× |
| 1.17 | 0.0297 | 0.0713 | 2.40× | 0.1564 | 0.2306 | 1.47× | 3.24× / 5.3× |

- 表 11 零升阻力（M 0.70→1.20 共 11 点，未受本轮修订影响）：模型/参考比值 4.11（M0.70）→ 5.58（M0.90 最大）→ 3.66（M1.00）→ 2.80（M1.05）→ 2.32（M1.20）；模型峰值 0.0753 @ M1.05、参考峰值 0.0302 @ M1.15（早约 0.10 Mach）；模型 M1.05→1.20 下降 8.1%（0.0753→0.0692），参考仍上升 10.8%（0.0269→0.0298）。
- α=0 时模型阻力 70% 来自 `Cone`（`AxialCd=0.24` 固定，隔离锥+柱 CD=0.0408/0.0525/0.0502）、30% 来自机翼边阻（`BuildParts` 把翼厚钳到 0.05D × 2.828D × Cd 0.28 × 2 片）。参考细长尖拱机身+三角翼的零升阻力 0.0127–0.0297 远低于此。
- 12° 时模型总阻力为参考的 1.44–1.58×：升力匹配后机翼诱导阻力增大（12° 机翼 CL≈0.58–0.63，诱导阻力系数约 0.056–0.066），但锥体固定 Cd、机翼边阻与侧面积横流仍使非诱导阻力偏高；0→12° 增幅 3.24–3.45× 仍低于实测 5.3–10.9×。轴向阻力/底阻与 `MachDragMultiplier` 峰位（1.05 vs 1.15）留待下一轮。

**升力（含隔离 `WingForce` 小攻角斜率）**

| M | 参考 CLα 拟合 | 模型 CLα 拟合（比） | 模型整机初始 CLα（相对参考拟合） | CL(2°) 模型/参考（比） | CL(12°) 模型/参考（比） | CL(12°)/(6·CL(2°)) 模型 / 参考 |
|---:|---:|---:|---:|---:|---:|---:|
| 0.77 | 3.024 | 3.115（1.030） | 3.035（1.004） | 0.107 / 0.097（1.101） | 0.646 / 0.641（1.008） | 1.006 / 1.101 |
| 1.00 | 3.316 | 3.442（1.038） | 3.319（1.001） | 0.117 / 0.108（1.083） | 0.715 / 0.698（1.024） | 1.019 / 1.077 |
| 1.17 | 3.030 | 3.123（1.031） | 3.001（0.991） | 0.106 / 0.106（0.999） | 0.650 / 0.632（1.028） | 1.022 / 0.994 |

- “整机初始 CLα”为 ±0.5° 差分；“参考/模型 CLα 拟合”为 α=−2°…12° 最小二乘。隔离机翼（仅两半翼）小攻角斜率算得 2.897 / 3.178 / 2.863 /rad，与修订后的解析式 `LiftCoeff·LiftScale·(2/0.285)`（含跨声速上凸因子）一致（差 −0.0%），证明二分半翼与 `WingForce` 公式实现自洽。
- `WingForce` 升力斜率新增跨声速上凸因子 `1 + 0.15·exp(−((M−1.02)/0.16)²)`：整机初始 CLα 3.035 / 3.319 / 3.001 与参考拟合 3.024 / 3.316 / 3.030 相差 ≤1%，M1.00 的峰值已复现（首轮为 0.867×）。
- 失速曲线由 `2U/(1+U²)` 改为 `2U/(1+U¹²)`（`U=sinα/0.285`）：12° 内近似线性（CL(12°)/(6·CL(2°))=1.01–1.02，旧 0.72–0.74），峰值移到约 13.5° 后快速下降；CL(12°) 为实测的 1.01–1.03×。CL(2°) 略高 0–10%（参考自身在小攻角低于其线性拟合），−2°…12° 线性拟合 CLα 高 3–4%。

**俯仰力矩 / 压心 / 静稳定裕度（绕 50% MAC 参考点）**

| M | 参考 Cmα | 模型 Cmα（比） | 参考 xcp | 模型 xcp | 参考裕度 | 模型裕度 | Cm(12°) 模型 / 参考 |
|---:|---:|---:|---:|---:|---:|---:|---:|
| 0.77 | +0.520 | +0.549（1.06×） | 32.8% MAC | 32.4% MAC | −17.2% MAC（−0.397D） | −17.6% MAC（−0.407D） | +0.1172 / +0.1133 |
| 1.00 | +0.296 | +0.351（1.19×） | 41.1% MAC | 39.8% MAC | −8.9% MAC（−0.206D） | −10.2% MAC（−0.235D） | +0.0774 / +0.0667 |
| 1.17 | +0.271 | +0.358（1.32×） | 41.0% MAC | 38.5% MAC | −9.0% MAC（−0.207D） | −11.5% MAC（−0.265D） | +0.0787 / +0.0584 |

- 翼部件原点按生产约定放在外露翼根弦盒中心（43.75% MAC），`WingForce` 在部件原点施加升力，并叠加跨声速压心后移 `0.10·Dims.Z·exp(−((M−1.08)/0.22)²)`（沿部件局部 −Z，即弦向后方；在 M 0.55–1.60 之外用平滑窗归零，亚声速与超声速力矩不变）。`BodyForce` 法向力集中在锥头（x≈1.5D，约 −142% MAC），机头锥阻力矩也略微前移压心。
- 结果：模型 CP 32.4 / 39.8 / 38.5% MAC 对参考 32.8 / 41.1 / 41.0% MAC（最大差 2.5% MAC，首轮为 11–31%）；Cmα +0.549 / +0.351 / +0.358 对参考 +0.520 / +0.296 / +0.271（1.06 / 1.19 / 1.32×）；绕 50% MAC 裕度 −0.407 / −0.235 / −0.265 D 对参考 −0.397 / −0.206 / −0.207 D（相差 ≤0.06 D）；Cm(12°) 在 0.03 内（0.117/0.077/0.079 vs 0.113/0.067/0.058）。
- 残余：模型 CP 仍略靠前 0.4–2.5% MAC（Cmα 高 6–32%），在 0.06 D 裕度内，未再单独调参。

**Preview（M 0.30，2° 两轴探针，D=1.0D，COM 33.27% MAC）**

- 俯仰轴（Axis=X，机翼升力面）：复算 CP z=2.9183D（x=5.5817D = 34.34% MAC），相对 COM 偏置 −0.0246D，裕度 +0.0246D；与跨声速实测 CP（32.8/41.1/41.0% MAC）相差 −1.5 / +6.8 / +6.7% MAC。对 33.27% MAC 的 COM，实测隐含裕度 −0.011 / +0.181 / +0.178 D，模型 +0.025D 在 ±0.16D 内。
- 偏航轴（Axis=Y，沿翼展方向）：`WingForce` 只在局部 X–Z 截面产生升力/边阻，流向沿翼展时只剩 0.05D×弦长的微小边阻；AGARD-B 无垂尾，机头侧力使该轴偏置 +4.2523D、裕度 −4.2523D。`Preview` 取两轴较小值，返回 `Margin = −4.2523D`、`PressureM` z=7.1951D（x=1.3049D，−150.85% MAC）。测试用 `PreviewAxisOffsetM` 独立复算两轴并验证 `Preview` 的取小与 `Margin = (COM−CP)/D` 内部关系；单标量 `Margin` 在此类有翼无垂尾构型上由偏航轴主导，不能直接与俯仰 Cm 表对照。

#### 4.4.5 模型修订（已实施）与剩余差距

**已实施（`Plugins/CosmVessel/Source/CosmVessel/Private/CosmVesselAero.cpp`，两轮）**

1. `BodyForce` 法向力：锥头线性斜率系数 `0.40 + 4.39·sin(半锥角)`（半锥角由 `atan2(0.5·Dims.X, Dims.Z)` 取，钳制 0–75°）；Frustum 的环形面积变化 `Shoulder·AxialArea` 用系数 1.44（其它外形保持 0.20）；线性项乘跨声速上凸 `1 + 0.17·exp(−((M−0.89)/0.07)²)`（HB-2 M0.88–0.90 CNα 峰）与高 Mach 衰减 `1 − 0.45·clamp((M−2)/8, 0, 1)`。标定依据：HB-2 25° 锥 + 10° 扩张的 CNα（4.55–5.53/rad，含 M0.89 峰）与压心（AEDC 0.469–0.56L）、高 Mach CNα 衰减（4.78→2.69/rad），以及 AGARD-B 的整机初始 CLα（3.02/3.32/3.03/rad）。二次侧面积横流项与轴向阻力公式未改。
2. `WingForce` 升力曲线：`LiftScale` 乘跨声速上凸 `1 + 0.15·exp(−((M−1.02)/0.16)²)`（标定 AGARD-B CLα 峰值在 M1.00）；失速曲线 `2U/(1+U²)` → `2U/(1+U¹²)`（`U=sinα/0.285`），12° 内近似线性、峰值约 13.5° 后快速衰减。AR 缩放、诱导阻力、边阻与横流项未改。
3. `Preview` 斜率：不再用 `DF = Plus.TotalN − Minus.TotalN`（含阻力矢量转动），改为把两探针合力投影到各自法向 `∓Axis·cosβ + Up·sinβ` 求法向力斜率 `−(N₊+N₋)`；力矩差 `DT` 保留（含斜流轴向阻力的物理力矩）。测试 `PreviewAxisOffsetM` 与实现一致。
4. 机翼跨声速压心后移：`SolveParts` 对翼部件把力作用点沿局部 −Z 后移 `0.10·Dims.Z·exp(−((M−1.08)/0.22)²)`，M 0.55–1.60 之外用平滑窗归零（标定 AGARD-B Cmα/CP：M0.77→1.00/1.17 压心后移）。亚声速/超声速力矩与 `Preview`（M0.30）不受影响。

**仍存在的差距（下一轮）**

1. **轴向阻力、底阻与 `MachDragMultiplier`（§4.3 第 2 项）**：HB-2 CA0 水平/跨声速升幅与高 Mach 偏高（M10.1：1.84 vs 0.564；实测底阻约占总 CA0 55%）；AGARD-B 零升阻力 2.4–4.6×、峰值 M1.05 vs 1.15，M≥2 的 0.35 平台偏高；`Cone` 固定 `AxialCd=0.24` 对细长前体偏高。需要 `Cone` 按半角/钝头比查表（TN D-3088 图 13–15 表格化）与底阻模型/外形阻力表，涉及 `ReferenceBaseline` 基线表更新。
2. **小残差**：HB-2 M4–8 压心比 AEDC 靠前 0.05–0.08L（模型 0.48L vs 0.53–0.56L）；AGARD-B 三 Mach 的 CP 仍靠前 0.4–2.5% MAC（Cmα 高 6–32%，50% MAC 裕度在 0.06D 内）；HB-2 M1.0 CNα +1.4%。
3. **`Preview` 单标量裕度**：仍取 pitch/yaw 较小值；对无垂尾有翼构型被偏航轴主导（AGARD-B −4.25D vs 俯仰轴 +0.025D），建议后续评估分别输出两轴裕度/压心（需同步 UI/AeroLab/Aero Monitor）；HB-2 有效 CP 仍受斜流轴向阻力矩影响（+0.0916L）。
4. **参考数据缺口不变**（HB-2 M>10.1 的 CNα/CP、Apollo CM M<2、锥体多角度表格、法向平板超声速 Cd、方块 M6–10，见 `AERO_REFERENCE_DATA.md` §9）。

## 5. 自动化测试与复测

```powershell
./Scripts/Build/Build.cmd
./Scripts/Test/RunTests.cmd -TestFilter "CosmFoundry.Orbital.Atmosphere"
./Scripts/Test/RunTests.cmd -TestFilter "CosmFoundry.AeroValidation"
./Scripts/Test/RunTests.cmd   # 编辑器全量
```

| 测试 | 内容 |
|---|---|
| `CosmFoundry.Orbital.AtmosphereUSSA76` | Earth-like 参数对 USSA76 18 个表值与分带容差 |
| `CosmFoundry.Orbital.AtmosphereSweep` | 9 组大气预设（含 TitanLike）的恒等式、单调、连续、标高、锚点、缩放与偏移 |
| `CosmFoundry.Orbital.AtmosphereEdges` | 无大气、`T0` 钳制、基准球以下、退化 `H` |
| `CosmFoundry.Orbital.AtmosphereLapseScaling` | Titan-like 冷/深大气单调，及 `(T0,H)`/`(2T0,2H)` 无量纲相似性 |
| `CosmFoundry.AeroValidation.AcrossAtmospheres` | 8 组大气 × 固定 Mach/q 的气动一致性及密度/声速/边界/高度/限幅 |
| `CosmFoundry.AeroValidation.ReferenceBaseline` | 当前外形系数基线与参考数据 `AddInfo` |
| `CosmFoundry.AeroValidation.FoundryAtmosphereConfig` | 现 `Config/CosmSystem.json` 中 Foundry-1 的 Earth-like 大气数值、海平面（1200 m）密度/压力/声速及 0–80 km 与类地校准一致 |
| `CosmFoundry.AeroValidation.HB2Transonic` | HB-2 跨声速表（32 行，含 M0.89 CNα 上凸）+ AEDC Mach 效应表（M 1.5–10.1）对 `BodyForce` 的 `CNα`/`xcp/l`（匹配）、`CA0` 轴向阻力缺口与 `Preview` 裕度（§4.4.3） |
| `CosmFoundry.AeroValidation.AgardBTransonic` | AGARD-B 表 2–11 对 `BodyForce`+`WingForce` 的升力（匹配）、阻力缺口、俯仰力矩/压心（含跨声速压心后移，0.03 内）与 50% MAC 静稳定裕度（0.06D 内、隔离机翼斜率）（§4.4.4） |
| `CosmFoundry.AeroValidation.StaticMarginPreview` | 独立复算 `Preview` 法向投影两轴探针与 COM/CP/Margin 内部一致性；HB-2 轴对称、AGARD-B 俯仰/偏航两轴分别对比参考压心与裕度（§4.4.3–4.4.4） |
