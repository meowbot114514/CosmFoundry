# 大气与气动拟真校核方案

> 2026-12-27 制定。依据公开标准与风洞/自由飞资料，规定大气剖面与逐部件气动在"不同大气数值"下的拟真判定方法和数值基准。
> 2026-12-27 已实施：① `CosmAtmosphere::Sample` 无量纲递减率修订；② Foundry-1 类地大气配置（含可选 `atmosphereTemperature` 解耦）。③ 外形 Cd 查表与 `ReferenceBaseline` 断言按用户意见推迟（需要更多数据综合），当前只保留基线记录。
> 2026-12-28 追加 §4.4：先用已入库的 HB-2 跨声速/高超声速 Mach 效应表与 AGARD-B 跨声速表建立 `BodyForce` / `WingForce` / `Preview` 参考模型校核断言并记录差距；同日完成五轮修订（法向力、翼面升力/失速/跨声速压心、`Preview` 斜率；HB-2 M0.89 上凸；Cone 查表 + 底阻拆分 + M1.15 峰；第四轮部件刚体/建模/气动分派一致性与 Sphere/Cube 外形阻力表；第五轮 Apollo CM 防热盾迎风阻力表 `ShieldCd(M)`），§4.4 为五轮修订后的结果（第四/五轮对 HB-2/AGARD-B 数值无影响）。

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

### 4.2 参考外形基线（`CosmFoundry.AeroValidation.ReferenceBaseline`，快照断言）

当前生产常量下实测（`Cd_eff` 前体 = `(DragN − BaseDragN)/(q·底面积)`，底阻 = `BaseDragN/(q·底面积)`；`Sphere`/`Cube` 用各自发表的 `Cd(Mach)` 表，防热盾热面迎风用 Apollo CM `ShieldCd(M)` 表，其余总阻外形用 `MachCd = 1 + 0.95·exp(-((M-1.15)/0.35)²) + 0.35·clamp((M-2)/3,0,1)`；`Cone` 前体按半角/Mach 查 TN D-3088 Fig. 13，底压按 `-Cpb(M)` 表）：

| 外形（单件） | M=0.3 | M=0.8 | M=1.05 | M=2.0 | M=3.0 | M=5.0 | 实验参考 | 差距/备注 |
|---|---:|---:|---:|---:|---:|---:|---|---|
| Sphere（`SphereCd(M)` 高 Re 表） | 0.398 | 0.500 | 0.745 | 0.940 | 0.939 | 0.893 | NASA TN D-8120 表 III 高 Re 连续流 `CD,C`（M 0.1–2.0）：M 0.3 0.398、M 0.8 0.500、M 1.0 0.710、M 1.5 0.910、M 2.0 0.940；TN D-5600 图 6 读图（±0.015）：M 2.3 0.97、M 2.96 0.94、M 3.96 0.91、M 4.63 0.895、M 10.49 0.87；TN D-5600 M1.9 1.02 与 D-8120 0.94 为已知 0.08 数据源散差 | 已由表驱动，各向同性（来流方向阻力，无升力）；M<0.1 夹 0.38、M>10.49 夹 0.87；低 Re 修正未建模 |
| Cube（`CubeCd(M)` 翻滚平均表） | 1.160 | 1.770 | 2.063 | 2.240 | 1.950 | 1.620 | Holmes 2004 亚声速光滑流 1.00–1.27、随机平均 1.16；IOP 2020 图 5 面面积换算（±0.05）：M 0.8 1.77、1.15 2.18、1.5 2.26、1.9 2.30、2.0 2.24、2.4 2.06、3.0 1.95、3.6 1.89、3.8 1.90；Rees 2021 M5 CFD 1.620–1.623 | 已由表驱动（面面积口径）；M<0.3 夹 1.16、M>5 夹 1.62；薄盒体（太阳板/电池等）按同一方块表近似、M6–10 与定向分辨未建模 |
| Cone 14.04° 前体（1×1×2，查表） | 0.037 | 0.111 | 0.216 | 0.194 | 0.170 | 0.168 | TN D-3088 图 13（10°/13.3°/15°/20°/25°/30°/40°/50° 曲线；本件半角 atan(0.5/2)=14.04°，介于 13.3°/15° 间插值） | 与图 13 表在读数容差 ±0.02 内；整机验证见 §4.4 |
| Cone 14.04° 总阻力（前体+底阻） | 0.257 | 0.331 | 0.529 | 0.316 | 0.256 | 0.209 | 前体 CDf + 底压 `-Cpb(M)`（HB-2 跨声速 32 行均值 / AEDC Fig. 15c） | 底阻 0.220/0.220/0.3125/0.122/0.086/0.041 |
| Cone 反向（0.92×MachCd） | 0.922 | 1.242 | 1.726 | 0.922 | 1.027 | 1.242 | 无直接单件数据；平板/钝底法向阻力同量级 | 只用迎风底面 ReverseCd，不叠加尾流底阻（待补参考） |
| 防热盾反向（`ShieldCd(M)` 表，第五轮） | 0.860 | 1.055 | 1.250 | 1.470 | 1.470 | 1.460 | Apollo CM 干净的防热盾迎风构型（α≈170°–185°）：TN D-3890 Fig. 6(f)（NAA-TWT M0.2 0.84、M0.4 0.88）、Fig. 5(k)/(l)（Ames UPWT M0.7 1.01、M0.9 1.10、M1.1 1.30、M1.2 1.30、M1.35 1.39、M1.55 1.23、M2.0 1.47、M2.6 1.48、M3.0 1.47、M3.4 1.44，读图 ±0.03）；M≥4 接 AEDC-TR-67-238 表 III VKF α 170°–181° 组均值（M4.0 1.470、M5.92 1.452、M7.9 1.456、M11.8 1.45、M14.8 1.45、M19.8 1.47，散差 ±0.05） | 已由表驱动，替换原 1.28×MachCd（旧 M1.05 2.40、M2 1.28、M5 1.73）；不再乘 `MachDragMultiplier`；M<0.2 夹 0.84、M>20 夹 1.47；已知散差：M0.7 两风洞 1.01 vs 0.98、M1.2 1.30 vs 1.05；浅球冠本体数据与 Apollo 配平升力/Apollo CM 背壳未单独建模，L/D 配平不在本表范围 |

`ReferenceBaseline` 断言上表快照（M=2 与 M=5 的 Sphere/Cube/Cone 前体+底阻/Cone 反向/Shield 数值）并通过 `AddInfo` 打印全表；`CosmFoundry.AeroValidation.ShapeDragTables` 逐点核对 Sphere/Cube 表与参考 CSV 及球体各向同性（§4.4.1c），`CosmFoundry.AeroValidation.ApolloShield` 核对 12 个 TN D-3890 数字化节点与 17 个 Table III Mach 组（§4.4.1d），`CosmFoundry.AeroValidation.ConeForedrag` 逐点验证 8 个半角 × 22 个 Mach 节点的 Cone 查表与底阻拆分（§4.4.1b）。`CosmFoundry.Part.CatalogConsistency` 对全部 95 个目录部件逐件审计刚体/视觉/气动分派（含 2026-12-29 新增的 Aircraft 整体机分支）。整机级的 HB-2 / AGARD-B 参考模型断言见 §4.4。

### 4.3 下一轮模型修改顺序（待确认后实施）

1. `CosmAtmosphere::Sample` 无量纲递减率与 Foundry-1 类地大气配置均已落地（§3.3–3.4）。
2. `Sphere`、`Cube` 增加按 Mach 的外形阻力表（或按外形分别给 Cd(Mach)），`Cone` 至少按半角 10°/25°/50° + 钝头比查表（TN D-3088 图 13–15）。**2026-12-28：已实施尖锥 d/D=0、10°–50° 的 TN D-3088 Fig. 13 查表（±0.02 数字化）与底阻拆分（第三轮）；第四轮已实施 `Sphere`（TN D-8120 + TN D-5600 高 Re 表）与 `Cube`（Holmes + IOP 2020 + Rees 2021）的 Cd(M) 表及部件分派一致性修订（§4.4.5 第 8–9 条）；第五轮已实施 Apollo CM 防热盾迎风阻力表 `ShieldCd(M)`（§4.4.1d、§4.4.5 第 10 条）。仍待后续：钝头 d/D=0.4/0.8 锥表、`Cylinder` 横向 Cd(M) 表（TN 2941/RM L54A14 目前只有文字趋势）、浅球冠本体数据与法向平板超声速表。**
3. 用 TN D-4013/D-4014（Arcas）、HB-1/HB-2 与 RM-10 校核 `WingForce` 的 AR/Mach 缩放、CP 与 VAB 裕度。**2026-12-28：HB-2 / AGARD-B 校核断言落地（§4.4）；同日模型修订已实施锥角/扩张段法向力、高 Mach 衰减、`WingForce` 跨声速升力上凸/失速曲线与 `Preview` 法向斜率。**
4. 用 TN D-3890/D-5514/D-4185 校核 `ShieldForce` 压心偏移与 Apollo CM 的配平/L-D。**2026-12-28：已完成 Apollo CM 防热盾迎风阻力表与 Table III 残差校核（§4.4.1d）；`ShieldForce` 压心偏移符号/阻尼仍由 `Part.Aero.Geometry` 检验，但对称浅球冠模型不产生配平升力，Apollo CM 配平 α/L/D 数值未直接复现，列为后续背壳/非对称建模任务。**
5. 热模型常数对齐 Sutton–Graves（`1.7415e-4` 对 `1.83e-4`，差 5%）另行确认。

### 4.4 参考模型校核与模型修订：HB-2 与 AGARD-B（2026-12-28）

把已入库的 HB-2 跨声速表 / Mach 效应表与 AGARD-B 跨声速表作为断言输入（`Tools/AeroReferenceData/`），用生产部件（`Cone` / `Cylinder`+`Frustum` / `Wing`）装配参考外形，调用生产 `CosmVesselAero::SolveParts` / `Preview` 校核 `BodyForce`、`WingForce` 与静稳定裕度。测试位于 `Source/CosmFoundry/Private/Tests/CosmAeroReferenceModelTests.cpp`：`CosmFoundry.AeroValidation.ConeForedrag`、`HB2Transonic`、`AgardBTransonic`、`StaticMarginPreview`。

时间线：
- **首轮校核（提交 `5aae870`）**：只建断言固定生产基线并记录差距（HB-2 CNα 仅实测 29%、AGARD-B 12° 升力仅实测 0.64–0.69 等），未改运行时模型；首轮数值见 `Docs/Verification/AERO_REFERENCE_VALIDATION_2026-12-28.md`。
- **模型修订（第一轮）**：按 §4.4.5 的确认意见修订了 `CosmVesselAero.cpp` 的三处模型（`BodyForce` 法向力、`WingForce` 升力曲线与 Mach 缩放、`Preview` 法向力斜率），并同步更新 §4.4 的试验件机翼原点约定（生产 `Wing` 部件以几何盒中心为原点，即外露翼根弦盒中心 43.75% MAC）。
- **模型修订（第二轮，同日）**：补上 `BodyForce` 法向力的 M0.88–0.90 跨声速上凸（拟合 HB-2 32 行 CNα）与 `WingForce` 跨声速压心后移（拟合 AGARD-B Cmα/CP，作用于翼力作用点）。
- **模型修订（第三轮，同日）**：轴向阻力/底阻/Cone 查表——TN D-3088 Fig. 13 数字化 CSV 驱动尖锥前体查表；Frustum 扩张肩部按同表扩张角处理；前飞暴露底面加入 `-Cpb(M)` 底压阻力；`MachDragMultiplier` 峰位 1.05→1.15；`Wing` 边阻 `AxialCd/ReverseCd` 0.28→0.12 拟合 AGARD-B 零升前体阻力；`FCosmAeroResult` 新增 `BaseDragN`，测试按 `DragN−BaseDragN` 对参考 CDf 比较。
- **模型修订（第四轮，同日）**：目录全部 94 件的刚体/建模/气动一致性审计与修订（§4.4.1c）——圆台肩部优先于尖锥分支并使用扩张半角×暴露环面；发动机/降落伞包/圆台不再误用尖锥查表，发动机统一 0.84、伞包统一 0.72，圆台系数与 `AeroShape` 标签解耦；尖锥/球体侧投影改用真实轮廓（尖锥 `SideCd` 0.40→0.80 保持按真实三角形面积的横向系数，球体各向同性无升力）；`Sphere`/`Cube` 改用发表的高 Re/翻滚平均 `Cd(M)` 表。第四轮保持 HB-2/AGARD-B 数值不变（等价横向系数抵消侧投影修正）。
- 以下为**四轮修订后**的实测结果与剩余差距（第三轮细节见 `Docs/Verification/AERO_AXIAL_DRAG_2026-12-28.md`，第四轮见 `Docs/Verification/PART_MODEL_CONSISTENCY_2026-12-28.md`）。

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

注：AGARD-B 原文的 `forebody drag` 指“总阻力 − 实测底部压力换算的底阻”，**包含机翼**，不是仅机身阻力（原文：“CDf obtained by subtracting, from the total measured drag CD, the base drag CDb computed from the measured base pressure on the model”）；第三轮修订后模型前飞也有了独立底阻项 `BaseDragN`，因此测试用 `(DragN − BaseDragN)/(q·Sref)` 与之比较，并另行报告模型底阻/总阻力。参考压心后移（32.8%→41.1% MAC）是表值本身的跨声速特征。

#### 4.4.1b Cone 查表与底压数据自检（第三轮新增）

- `Tools/AeroReferenceData/cone_foredrag_tn_d3088_fig13.csv`：NASA TN D-3088（Owens 1965，Fig. 13，d/D=0）8 个半角（10°/13.3°/15°/20°/25°/30°/40°/50°）× 22 个 Mach 节点（M 0–5），`CDf = CDt − CDb`，基于底径面积 πD²/4，含波阻与摩阻；原文整流数据精度 ±0.01，读图取 ±0.02（跨声速细角曲线密集处 ±0.02–0.03），M<0.5 及 M4.75–5 沿曲线平滑外推。`ConeForedrag` 测试逐点用生产 `Cone` 部件探测 8×21 非零速节点：`(DragN−BaseDragN)/(q·A)` 与表值最大偏差 <0.00001（表内插值与 C++ 表逐点一致）；峰值核对：10° ≈0.165 @M1.2、25° ≈0.587 @M1.3、50° ≈1.262 @M3.0。
- 底压表 `BasePressureCdAbs(M)`（代码内，`AERO_REFERENCE_DATA.md` §9.5）：M 0.69–1.39 取 HB-2 2025 表 32 行 `Cpb0` 均值（约 −0.22 → −0.33 @M1.1 → −0.28 @M1.39）；M 1.5–10.1 取 AEDC-TDR-64-137 Fig. 15c `CAb/2.56`（0.135 @M1.5 → 0.122 @M2 → 0.086 @M3 → 0.041 @M5 → 0.0023 @M10.1）。**两源在 M1.39→1.5 相差约 2×（−0.28 vs −0.135），表在 1.39–1.5 线性过渡**；这是已知数据冲突，HB-2 每行 `Cpb0` 还随直径/天平散开（模型平均底阻/单行参考 0.826–1.243×）。
- 禁用底阻的形状：`Sphere`/`Cube`/`Wing` 的标称 Cd 已是总阻力口径，`BaseDragScale=0`；`Cone`/`Cylinder`/`Frustum`/发动机/防热盾等 `BaseDragScale=1`，仅在 D.Z>0 且底面暴露时加底阻，并随 12 g 限幅同比缩放。

#### 4.4.1c 部件一致性审计与外形阻力表（第四轮新增）

- `CosmFoundry.Part.CatalogConsistency` 对目录 **95 件**逐件通过 `CosmPartCatalog::CreatePart` + `BuildParts` + `SolveParts` 探测，日志分派计数：`SphereTable=4`（pod_mk1、antenna_dish、antenna_optical、goo）、`CubeTable=15`、`CylinderBody=36`、`Aircraft=1`（f35a，单独由 `CosmFoundry.Part.F35A.*` 校核）、`Engine=13`、`SharpCone=9`（nose_cone/nose_cone_l/nose_cone_s/nose_cone_xl、cfp-000045/46/47 整流罩头锥、pod_mk3、antenna）、`Frustum=3`（adapter/adapter_s/adapter_l）、`Wing=5`、`Parachute=6`、`HeatShield=3`，合计 95。
- 刚体/建模/视觉：95 件全部 `Visual.MeshScaleM == Physics.SizeM`、`Visual.Shape == Physics.AeroShape`、质量 > 0、上下连接节点位于 ±Z/2 且方向 ±Z；91 件盒代理部件 COM=0 且惯量为尺寸的实心盒公式（与 Chaos 焊接盒密度分布一致），3 件圆台使用精确实心圆台 COM（偏向 −Z 大端）与惯量，1 件 Aircraft（`f35a`）使用显式 35% MAC 重心与干/湿惯量（`CosmFoundry.Flight.RigidBody.AdapterCompound` 与 `CosmFoundry.AeroLab.ReducerPhysics` 已锁定圆台）。唯一非轴对称的“圆形”部件是 `cfp-000048`（ATL-1 着陆腿 1.5982×0.5×2.8656，按椭圆截面柱近似，审计日志显式列出）。
- 气动分派修正：
  1. 圆台判断先于尖锥分支：目录圆台此前因 `AeroShape=Cone` 进入尖锥分支，按底径半角 `atan(0.5·D/L)`（adapter 46.2°、adapter_s 24.1°、adapter_l 49.5°）查表；现统一用扩张半角 `atan((D下−D上)/(2L))`（27.5°/12.6°/21.3°）× 暴露环面 `1−(D上/D下)²`（0.75/0.75/0.556），与 HB-2 圆台试验件口径一致。圆台默认 `ReverseCd=0.92/SideCd=0.68` 与 `AeroShape` 标签无关。
  2. 发动机（13 件，11 件 Cone + 2 件 SRB Cylinder）不再因 `AeroShape=Cone` 进入尖锥查表；前/后向一律 0.84×MachCd（`HasEngine` 覆盖生效），基准单件探测 M1.15 前体 Cd=1.638。降落伞包（6 件，3 件 Cone + 3 件 Cylinder）统一 0.72×MachCd、侧向 0.68，不再因 Cone 标签被当作尖锥（旧 M0.3 下 32° 伞包 Cd≈0.15 而非机体 0.72）。
  3. 侧投影面积按轮廓：尖锥 ½·D·L（旧 D·L 为 2×），球/椭球 π/4·D·L（旧 D·L 对球为 4/π 倍）；圆柱 D·L 与圆台梯形不变。尖锥 `SideCd` 由 0.40 改为 0.80，使其按真实三角形面积的横向阻力与旧“0.40×外接矩形”等效——HB-2/AGARD-B 校准数值因此保持不变（HB-2 CNα 均值仍 4.852/rad、AGARD-B CP 35.8/42.0/40.1% MAC 等）。
  4. 球体改为各向同性阻力：`BodyForce` 对 `bSphereDrag` 直接沿 −D 施加 `Q·SphereCd(M)·DragScale·投影椭圆面积·Exposure`，在 20° 攻角 + 15° 侧滑下升力 <1e-6·阻力；非球形 `Sphere` 部件（天线碟 1.2×1.2×0.5）用三轴投影椭圆面积混合。
- 外形 `Cd(M)` 表（未新增拟合参数，节点间线性插值、端点钳制）：
  - `SphereCdTable`（34 节点，M 0.10–10.49）：M 0.10–2.00 取 TN D-8120 表 III `CD,C`（29 个精确表值，0.380→0.940）；M 2.30–10.49 取 TN D-5600 图 6 读图（2.30 0.97、2.96 0.94、3.96 0.91、4.63 0.895、10.49 0.87，±0.015）。`ShapeDragTables` 对照 `sphere_highre_0.3_6.csv` 31 个有效行 + `sphere_tn_d8120_continuum.csv` 低 Mach 4 行，max |模型−表|=0.0049（来自 Hodges M4.0 比较点 0.914 与线性插值 0.909）；TN D-5600 M1.9 的 1.02 与 D-8120 0.94 差 0.08 按已注明散差单列。端点夹 0.38/0.87。
  - `CubeCdTable`（11 节点，M 0.30–5.00）：M 0.30/0.50 以下 1.16（Holmes 2004 随机平均，光滑流 1.00–1.27）；M 0.80–3.80 取 IOP 2020 图 5 面面积值（1.77/2.18/2.26/2.30/2.24/2.06/1.95/1.89/1.90，±0.05）；M 5.00 取 Rees 2021 CFD 1.620（表 5 为 1.620–1.623）。`ShapeDragTables` 与 IOP CSV 9 行逐点一致（max 偏差 0.00000），M5 与 Rees 差 0.003；M<0.3 夹 1.16、M>5 夹 1.62。
  - 参考基线变化（§4.2）：Sphere M0.3 0.451→0.398、M0.8 0.607→0.500、M1.05 0.844→0.745、M2 0.451→0.940、M3 0.503→0.939、M5 0.608→0.893；Cube M0.3 0.852→1.160、M0.8 1.147→1.770、M1.05 1.594→2.063、M2 0.852→2.240、M3 0.949→1.950、M5 1.148→1.620。半球/方块不再乘 `MachCd`，也不加底阻；`AxialCd` 名义字段保留 0.45/0.85 作兼容快照。
- 审计同时确认的近似（记录不掩盖）：圆截面非圆台部件仍用外接盒碰撞代理与实心盒惯量（统一约定，改精确凸包会改动地面接触与 Chaos 路径，留待单独评估）；`Cone` 标签的薄杆天线（antenna 7.1° 钳到 10°）与 `pod_mk3`（51.3° 钳到 50°）仍走尖锥表；薄盒体（太阳板 1.2×1.2×0.1 等）按方块翻滚平均表各向近似；`Cylinder` 横向 Cd 仍 0.68×MachCd；防热盾反向当时仍 1.28×MachCd（第五轮已替换为 Apollo CM 表，见 §4.4.1d）。

#### 4.4.1d Apollo CM 防热盾迎风阻力表（第五轮新增）

- 数据来源与数字化：`Tools/AeroReferenceData/apollo_cm_cd_shield_forward_tn_d3890.csv`（12 行，M 0.2–3.4，参考面积 πD²/4，干净 Apollo CM、无突出物、防热盾迎风 α≈170°–185° 平台）：
  - M 0.2/0.4：NASA TN D-3890（Hillje 1967，NTRS 19670010564）Fig. 6(f) CD–α（NAA-TWT，M 0.2–3.5，Re_d 2.2×10⁶–16.2×10⁶），0.84/0.88。
  - M 0.7–3.4：同报告 Fig. 5(k)/(l) CD–α（Ames UPWT，M 0.7–3.4，Re_d 5.0×10⁶–2.7×10⁶）：M0.7 1.01、M0.9 1.10、M1.1 1.30、M1.2 1.30、M1.35 1.39、M1.55 1.23、M2.0 1.47、M2.6 1.48、M3.0 1.47、M3.4 1.44。
  - 方法：将扫描页旋正为 300 dpi 图（PDF 页 47/48/54），以行/列投影定出各页重零线（每行偏移 0.5 CD）、主网格间距（≈371/373/346.5 px 每单位 CD）与 α 标定（≈9.31 px/°）；用形态学开运算去除网格线后提取 α≈165°–190° 平台符号连通域，取各行符号簇的 y 中心换算 CD。读图容差 **±0.03**（个别行 ±0.02–0.04）。
  - 已知数据散差/冲突：M0.7 Ames 1.01 对 NAA-TWT 0.98（3%）；M1.2 Ames 1.30 对 NAA-TWT 约 1.05（约 20%，未采用 NAA-TWT 的 M1.2 值）；M1.35→M1.55→M2.0 非单调（1.39→1.23→1.47）为原图平台读数，保留不抹平。
  - M≥4 续接：`apollo_cm_aedc_tr67_238_tableIII.csv` 中 α 168°–181° 的 VKF-A/B/C/F 行按 Mach 分箱取 `-CA` 均值（排除低密度 VKF-L M10.15 的 1.77 离群行）：M2.08 1.466、M2.98 1.509、M4.0 1.470（I 1.442–II 1.500）、M5.92 1.452、M7.94/7.99 1.454–1.458、M11.76/11.88 1.441–1.462、M14.76/14.8 1.435–1.460、M17.8–20.3 1.435–1.507；M19.83 α=180 单行 1.472。
- 模型表 `ShieldCdTable`（18 节点，M 0.20–20.0，线性插值、端点钳制 0.84/1.47）：`(0.20,0.84)(0.40,0.88)(0.70,1.01)(0.90,1.10)(1.10,1.30)(1.20,1.30)(1.35,1.39)(1.55,1.23)(2.00,1.47)(2.60,1.48)(3.00,1.47)(3.40,1.44)(4.00,1.47)(6.00,1.45)(8.00,1.46)(12.00,1.45)(15.00,1.45)(20.00,1.47)`。`ShieldForce` 在 `bHeatShield && D.Z<0` 时用 `ShieldCd(Mach)·DragScale` 取代原 `1.28·MachCd`，保留浅球冠压心偏移/阻尼与边缘横向项；防热盾前飞仍走 Cylinder 机体 0.72×MachCd + 底阻。
- 测试 `CosmFoundry.AeroValidation.ApolloShield`：12 个 TN D-3890 节点逐点探测（±0.002）；端点钳制 M0.05→0.84、M25→1.47；M1.1 1.30（旧 2.50）、M0.3 0.86（旧 1.30）；前飞前体 0.72×MachCd+底阻 0.122；Table III 17 个 Mach 分箱均值与表值最大差 **0.046**（容差 0.07），M19.83 α180 行 1.472 对表值 1.469（±0.02）。
- 参考基线变化（§4.2，M0.3/0.8/1.05/2/3/5）：旧 `1.283/1.727/2.401/1.283/1.429/1.728` → 新 **`0.860/1.055/1.250/1.470/1.470/1.460`**。`CatalogConsistency` 中 3 件 heat_shield 的防热盾分支同步改探 M1.1/2/5 = 1.30/1.47/1.46。
- 未做/残余：本表是**完整 Apollo CM（含背壳）**的轴向力系数，游戏以“防热盾件 + 被其遮挡的返回舱”组合近似，不使用背壳升力；`ShieldForce` 仍按法向速度平方缩放（α=160° 时比 Table III 的约 0.93× 低约 5%）；对称浅球冠模型没有配平升力，Apollo CM 的配平 α≈160°–162°、L/D≈0.27–0.31 无法用本模型复现（TN D-3890/D-4185 的配平/升阻数据保留为后续非对称/背壳建模参考）；M<0.2 与 M>20 仅夹端点；浅球冠本体单独的风洞数据仍缺。

#### 4.4.2 试验件构造

- **HB-2**：25° 半角锥头（长 1.072D）+ 圆柱（2.126D）+ 10° 尾扩张（1.701D，`CollisionProxy=Frustum`、`TopDiameterM=1.0D`，底部 1.6D），总长 4.9D，参考面积 πD²/4；质量 14/56/30 kg 使 COM 在 z=2.976D（距头部 1.924D，接近 1.95D 力矩参考点）。
- **AGARD-B**：3D 尖拱头用生产 `Cone` 代替（同长 3D、同底径 D；模型无尖拱外形）+ 5.5D 圆柱；理论三角翼 Sref=4√3D²=6.928D²、展长 4D、根弦 2√3D=3.464D、MAC=4/√3D=2.309D，翼根前缘在机身表面（y=0.5D）距头 4.5D，理论顶点 3.634D、后缘 7.098D、MAC 前缘 4.789D、25% MAC 5.366D、50% MAC 5.943D（z=2.557D）。三角翼拆为左右两片外露半翼：`WingForce` 用 `Dims.Y²/WingAreaM2` 算展弦比，为使拆分不改变全翼 AR=4/√3，每片面积 Sref/2=3.464D²、等效展长 √(AR·Sref/2)=2√2D≈2.828D，内缘在 y=0.5D（中心 y=±1.914D），`LiftCoefficient=0.40`。弦长盒与部件原点取**外露翼根弦**（机身表面 4.5D 到后缘 7.098D，长 1.5√3D=2.598D）的盒中心 x=5.799D、z=2.701D（=43.75% MAC），对应生产 `Wing` 部件以几何盒中心为原点、在部件原点施加翼力的约定；若按理论顶点延伸的整根弦盒放置则原点在 25% MAC（会把模型压心整体再前移约 19% MAC）。质量 头 5 / 机身 55 / 两翼各 20 kg → COM z=2.943D（距头 5.557D = 33.27% MAC）。`BuildParts` 把翼厚下限钳到 0.05D，边阻按 0.05D 计。
- 遮挡断言：HB-2 锥头前面暴露=1、圆柱前后封闭、扩张段前面暴露=1−(1/1.6)²=0.609375、底面开放；AGARD-B 两半翼 AR 与总面积精确匹配（1e-9）。

#### 4.4.3 HB-2 校核结果（BodyForce / SolveParts / Preview）

| 量 | 参考（32 行） | 模型（第三/四轮修订后） | 差距/备注 |
|---|---:|---:|---|
| CNα (1/rad) | 4.55–5.53（均值 4.833） | 4.669–5.478（均值 4.852） | 模型/参考 0.927–1.048（均值 1.004）；M=1.00：4.827 vs 4.78（+1.0%）；最大偏差 −7.3% 在 100 mm M0.79 |
| CNα 随 Mach 变化 | 4.55–5.53（峰/谷 1.215×） | 4.669–5.478（1.173×） | 线性项乘 M0.89 上凸（×1.17）+ 二次横流随 `MachCd`，复现参考 M0.88–0.90 峰（模型 5.48 vs 参考 5.49–5.53） |
| CA0（总阻力 = 前体+底阻） | 0.705–1.841（均值 1.289） | 0.848–1.647（均值 1.313） | 模型/参考逐行 0.854–1.258、均值 1.02×；M=1.00：1.325 vs 1.541（0.86×）；M=1.10：1.572 vs 1.833（0.86×）；模型峰 1.639 @M1.19 |
| CA0 跨声速升幅（75 mm Able） | 0.759→1.833（2.415×，峰 M=1.10） | 0.856→1.639（1.915×，峰 M=1.19） | 峰位由旧 M1.0/1.05 移到 1.19（参考 1.10，差 +0.09）；幅值由 1.43× 提到 1.92× |
| CAf / CAb 拆分（75 mm Able M=1.00） | CAf 0.647 / CAb 0.893 | CAf 0.575 / CAb 0.750 | 均低于该行（分口径散差）；逐行 CAb 为均值表的 0.826–1.243×，CAf 0.867–2.88×（低 Mach 薄前体参考 CAf 很小，模型前体偏高被平均底压表部分抵消） |
| 跨声速法向力压心 xcp/l | —（见下 AEDC） | 0.478–0.480（M1.0 为 0.479） | 纯法向力压心（逐件力账本投影到升力方向求加权点） |
| M 1.5–10.1 CNα (1/rad) | 4.555→2.693 | 4.696→2.674（每行误差 ≤7.4%） | 锥角/扩张段斜率 × 高 Mach 衰减；模型/参考 0.956–1.074，随实测下降 |
| M 1.5–10.1 xcp/l | 0.469–0.560 | 0.477–0.481 | 与 AEDC 每行差 −0.009…+0.081L（最大绝对 0.081L，M4–5 略靠前） |
| M 1.5–10.1 总 CA0 | 1.155→0.564 | 1.155→0.575 | 每行模型/参考 0.925–1.019；M1.5 CAf/CAb 0.809/0.346 vs 0.810/0.345；M10.1 0.569/0.006 vs 0.558/0.006 |
| Preview 裕度（M 0.30，D=1.6D） | — | +0.419 D（COM 2.9764D，CP 2.3053D，xcp/l 0.5295） | `bRocket=true`、`bHasPressure=true` |
| Preview CP vs 纯法向力 CP | — | 0.5295 vs 0.4794（+0.0501L） | 升力斜率用法向投影；剩余偏移来自斜流轴向/底阻的物理力矩；两者均在 AEDC 区间 [0.469,0.560] 内 |

要点：

- `BodyForce` 线性法向力：锥头斜率系数 `0.40 + 4.39·sin(半锥角)`（HB-2 25° 为 2.255，旧值 0.85），扩张段在环形面积变化 `Shoulder·AxialArea` 上取 1.44（旧值 0.20），线性项乘跨声速上凸 `1 + 0.17·exp(−((M−0.89)/0.07)²)`（复现 HB-2 M0.88–0.90 的 CNα 峰）与高 Mach 衰减 `1 − 0.45·clamp((M−2)/8, 0, 1)`（拟合 AEDC Fig. 15a）。HB-2 线性项合计 CNα≈4.50，加上 ±2° 二次横流项后得到 4.67–5.48/rad；压心在 xcp/l≈0.48（AEDC M1.5 0.469、M2 0.474、M10.1 0.489）。跨声速 2025 表未列 `xcp`，压心对照只用 AEDC M 1.5–10.1 行。
- 剩余差距：M4–8 压心仍比 AEDC 实测靠前约 0.05–0.08L（M10.1 只差 +0.008L）；跨声速 M1.0/M1.10 的 CA0 比高阻力行低约 14%（模型底压用 32 行均值，未区分 75/100 mm 与天平散差）；低 Mach M0.69–0.90 薄前体 CAf 偏高（0.285–0.450 vs 参考 0.099–0.361），由底阻表部分抵消，总 CA0 仍在 0.85–1.26×。
- **第三轮轴向/底阻模型**：尖锥前体用 TN D-3088 Fig. 13 查表 `CDf(半角, M)`（10°–50°、M0–5，钳制边界；乘 `DragScale` 保留 `DragCoefficient` 授权缩放），不再乘 `MachCd`；HB-2 10° 扩张段肩部用同一表按扩张半角 `atan((D_b−D_t)/(2L))` 乘暴露环形投影面积；前飞暴露底面加 `-Cpb(M)·A_base·D.Z²`（`BaseDragScale`，Sphere/Cube/Wing 关闭），并计入 12 g 限幅缩放；`FCosmAeroResult::BaseDragN` 单独导出。效果：HB-2 总 CA0 均值 2.264→1.313（参考 1.289），M10.1 由 1.840 降到 0.575（参考 0.564），M1.5 1.155 对参考 1.155；扩张段肩部不再按 `0.72×MachCd` 放大。
- 底压数据注意：M1.39 前用 HB-2 2025 的 `Cpb0` 均值、M1.5 起用 AEDC Fig. 15c 的 `CAb/2.56`，两源在 1.39→1.5 不连续（−0.28 vs −0.135），模型线性过渡；因此 HB-2 跨声速/超声速衔接之处的底阻不是单一连续实验曲线，引用时需注明。
- `Preview` 改用各探针法向投影求升力斜率后，第三轮因斜流轴向/底阻力矩减小，HB-2 裕度由 +0.548D 变为 +0.419D；有效 CP 0.5295 比纯法向力 CP 0.4794 靠后 0.0501L，二者均落在 AEDC 区间 [0.469, 0.560] 内。

#### 4.4.4 AGARD-B 校核结果（BodyForce / WingForce / SolveParts / Preview）

**阻力（模型前体 `(DragN−BaseDragN)/(q Sref)` 对参考 CDf；第三轮已改轴向/底阻与 Cone 查表）**

| M | 参考 CDf(0°) | 模型前体 CD(0°) | 模型底阻 CD | 模型总 CD(0°) | 前体/参考 | 参考 CDf(12°) | 模型前体 CD(12°) | 前体/参考 | 0→12° 增幅（模型 / 参考） |
|---:|---:|---:|---:|---:|---:|---:|---:|---:|---|
| 0.77 | 0.0127 | 0.0132 | 0.0249 | 0.0381 | 1.04× | 0.1386 | 0.1457 | 1.05× | 11.05× / 10.9× |
| 1.00 | 0.0205 | 0.0229 | 0.0332 | 0.0562 | 1.12× | 0.1595 | 0.1942 | 1.22× | 8.46× / 7.8× |
| 1.17 | 0.0297 | 0.0279 | 0.0372 | 0.0651 | 0.94× | 0.1564 | 0.1948 | 1.25× | 6.98× / 5.3× |

- 表 11 零升前体阻力（M 0.70→1.20 共 11 点）：模型/参考比值 0.90（M0.70，0.0115/0.0127）→1.46 最大（M0.95）→1.12（M1.00，0.0229/0.0204）→0.93（M1.05，0.0251/0.0269）→0.92（M1.15）→0.95（M1.20，0.0282/0.0298）；模型峰值 0.0282 @ M1.20、参考峰值 0.0302 @ M1.15（峰位差 0.05 Mach，峰高 0.93×）；模型 M1.05→1.20 上升 12.4%（0.0251→0.0282），与参考上升 10.8% 一致。旧模型为 2.4–5.6×、峰位 1.05、M1.05→1.20 下降 8.1%。
- 阻力构成（α=0）：隔离锥+柱前体为 0.0069/0.0142/0.0184（占整机前体 52%/62%/66%），其余来自两片三角翼边阻（`Wing` 厚 0.05D、`AxialCd/ReverseCd` 0.28→0.12，`WingForce` 边阻乘 `MachCd`，峰位 1.15）；参考细长尖拱机身+三角翼零升 CDf 0.0127–0.0297。AGARD-B 试验件的圆柱底面暴露产生底阻 0.0249–0.0372（不计入参考 CDf，模型测试单独扣除后比较）。
- 12° 时模型前体阻力为参考的 1.05–1.25×：升力匹配后机翼诱导阻力与侧面积横流增大，0→12° 增幅 11.05/8.46/6.98× 已与实测 10.9/7.8/5.3× 同量级；M1.00/M1.17 仍高约 22–25%，主要来自高攻角非诱导阻力/诱导阻力分配，未再单独调参。注意本试验件机头用 9.46° 半角生产 `Cone`（查表钳制到 10°）代替 3D 尖拱，属于已知外形差异（偏保守高估）。

**升力（含隔离 `WingForce` 小攻角斜率）**

| M | 参考 CLα 拟合 | 模型 CLα 拟合（比） | 模型整机初始 CLα（相对参考拟合） | CL(2°) 模型/参考（比） | CL(12°) 模型/参考（比） | CL(12°)/(6·CL(2°)) 模型 / 参考 |
|---:|---:|---:|---:|---:|---:|---:|
| 0.77 | 3.024 | 3.089（1.022） | 3.033（1.003） | 0.107 / 0.097（1.099） | 0.640 / 0.641（0.998） | 1.00 / 1.10 |
| 1.00 | 3.316 | 3.425（1.033） | 3.319（1.001） | 0.117 / 0.108（1.083） | 0.711 / 0.698（1.019） | 1.01 / 1.08 |
| 1.17 | 3.030 | 3.136（1.035） | 3.002（0.991） | 0.106 / 0.106（1.000） | 0.653 / 0.632（1.033） | 1.03 / 0.99 |

- “整机初始 CLα”为 ±0.5° 差分；“参考/模型 CLα 拟合”为 α=−2°…12° 最小二乘。隔离机翼（仅两半翼）小攻角斜率算得 2.897 / 3.178 / 2.863 /rad，与修订后的解析式 `LiftCoeff·LiftScale·(2/0.285)`（含跨声速上凸因子）一致（差 −0.0%），证明二分半翼与 `WingForce` 公式实现自洽。
- `WingForce` 升力斜率新增跨声速上凸因子 `1 + 0.15·exp(−((M−1.02)/0.16)²)`：整机初始 CLα 3.033 / 3.319 / 3.002 与参考拟合 3.024 / 3.316 / 3.030 相差 ≤1%，M1.00 的峰值已复现（首轮为 0.867×）。
- 失速曲线由 `2U/(1+U²)` 改为 `2U/(1+U¹²)`（`U=sinα/0.285`）：12° 内近似线性（CL(12°)/(6·CL(2°))=1.01–1.02，旧 0.72–0.74），峰值移到约 13.5° 后快速下降；CL(12°) 为实测的 1.01–1.03×。CL(2°) 略高 0–10%（参考自身在小攻角低于其线性拟合），−2°…12° 线性拟合 CLα 高 3–4%。

**俯仰力矩 / 压心 / 静稳定裕度（绕 50% MAC 参考点）**

| M | 参考 Cmα | 模型 Cmα（比） | 参考 xcp | 模型 xcp | 参考裕度 | 模型裕度 | Cm(12°) 模型 / 参考 |
|---:|---:|---:|---:|---:|---:|---:|---:|
| 0.77 | +0.520 | +0.473（0.91×） | 32.8% MAC | 34.7% MAC | −17.2% MAC（−0.397D） | −15.3% MAC（−0.354D） | +0.1010 / +0.1133 |
| 1.00 | +0.296 | +0.274（0.93×） | 41.1% MAC | 42.0% MAC | −8.9% MAC（−0.206D） | −8.0% MAC（−0.184D） | +0.0611 / +0.0667 |
| 1.17 | +0.271 | +0.309（1.14×） | 41.0% MAC | 40.1% MAC | −9.0% MAC（−0.207D） | −9.9% MAC（−0.228D） | +0.0689 / +0.0584 |

- 翼部件原点按生产约定放在外露翼根弦盒中心（43.75% MAC），`WingForce` 在部件原点施加升力，并叠加跨声速压心后移 `0.10·Dims.Z·exp(−((M−1.08)/0.22)²)`（沿部件局部 −Z，即弦向后方；在 M 0.55–1.60 之外用平滑窗归零，亚声速与超声速力矩不变）。`BodyForce` 法向力集中在锥头，机头锥/肩部前体阻力与底阻力矩也参与俯仰力矩。
- 结果：模型 CP 34.7 / 42.0 / 40.1% MAC 对参考 32.8 / 41.1 / 41.0% MAC（分别差 +1.9 / +0.9 / −0.9% MAC，最大 1.9% MAC；旧模型为 0.4–2.5% MAC 靠前）；Cmα +0.473 / +0.274 / +0.309 对参考 +0.520 / +0.296 / +0.271（0.91 / 0.93 / 1.14×）；绕 50% MAC 裕度 −0.354 / −0.184 / −0.228 D 对参考 −0.397 / −0.206 / −0.207 D（相差 ≤0.043 D）；Cm(12°) 在 0.0123 内（0.1010/0.0611/0.0689 vs 0.1133/0.0667/0.0584）。
- 残余：模型 CP 由旧版略靠前改为 +1.9/+0.9/−0.9% MAC（M0.77 受前体/底阻比例影响略靠后），Cmα 偏差 −9%/+7%/−14%，均在 0.05 D 裕度内，未再单独调参。

**Preview（M 0.30，2° 两轴探针，D=1.0D，COM 33.27% MAC）**

- 俯仰轴（Axis=X，机翼升力面）：复算 CP z=2.8848D（x=5.6152D = 35.79% MAC），相对 COM 偏置 −0.0581D，裕度 +0.0581D；与跨声速实测 CP（32.8/41.1/41.0% MAC）相差 +2.99 / −5.31 / −5.21% MAC。对 33.27% MAC 的 COM，实测隐含裕度 −0.011 / +0.181 / +0.178 D，模型 +0.058D 在 0.069 / 0.123 / 0.120 D 内（第三轮前为 +0.025D）。
- 偏航轴（Axis=Y，沿翼展方向）：`WingForce` 只在局部 X–Z 截面产生升力/边阻，流向沿翼展时只剩 0.05D×弦长的微小边阻；AGARD-B 无垂尾，机头侧力使该轴偏置 +3.5650D、裕度 −3.5650D。`Preview` 取两轴较小值，返回 `Margin = −3.5650D`、`PressureM` z=6.5079D（x=1.9921D，−121.09% MAC）。测试用 `PreviewAxisOffsetM` 独立复算两轴并验证 `Preview` 的取小与 `Margin = (COM−CP)/D` 内部关系；单标量 `Margin` 在此类有翼无垂尾构型上由偏航轴主导，不能直接与俯仰 Cm 表对照。

#### 4.4.5 模型修订（已实施）与剩余差距

**已实施（`Plugins/CosmVessel/Source/CosmVessel/Private/CosmVesselAero.cpp` / `CosmVesselAero.h`，五轮）**

1. `BodyForce` 法向力：锥头线性斜率系数 `0.40 + 4.39·sin(半锥角)`（半锥角由 `atan2(0.5·Dims.X, Dims.Z)` 取，钳制 0–75°）；Frustum 的环形面积变化 `Shoulder·AxialArea` 用系数 1.44（其它外形保持 0.20）；线性项乘跨声速上凸 `1 + 0.17·exp(−((M−0.89)/0.07)²)`（HB-2 M0.88–0.90 CNα 峰）与高 Mach 衰减 `1 − 0.45·clamp((M−2)/8, 0, 1)`。标定依据：HB-2 25° 锥 + 10° 扩张的 CNα（4.55–5.53/rad，含 M0.89 峰）与压心（AEDC 0.469–0.56L）、高 Mach CNα 衰减（4.78→2.69/rad），以及 AGARD-B 的整机初始 CLα（3.02/3.32/3.03/rad）。二次侧面积横流项与轴向阻力公式未改。
2. `WingForce` 升力曲线：`LiftScale` 乘跨声速上凸 `1 + 0.15·exp(−((M−1.02)/0.16)²)`（标定 AGARD-B CLα 峰值在 M1.00）；失速曲线 `2U/(1+U²)` → `2U/(1+U¹²)`（`U=sinα/0.285`），12° 内近似线性、峰值约 13.5° 后快速衰减。AR 缩放、诱导阻力、边阻与横流项未改。
3. `Preview` 斜率：不再用 `DF = Plus.TotalN − Minus.TotalN`（含阻力矢量转动），改为把两探针合力投影到各自法向 `∓Axis·cosβ + Up·sinβ` 求法向力斜率 `−(N₊+N₋)`；力矩差 `DT` 保留（含斜流轴向阻力的物理力矩）。测试 `PreviewAxisOffsetM` 与实现一致。
4. 机翼跨声速压心后移：`SolveParts` 对翼部件把力作用点沿局部 −Z 后移 `0.10·Dims.Z·exp(−((M−1.08)/0.22)²)`，M 0.55–1.60 之外用平滑窗归零（标定 AGARD-B Cmα/CP：M0.77→1.00/1.17 压心后移）。亚声速/超声速力矩与 `Preview`（M0.30）不受影响。
5. **Cone 前体查表与扩张肩部**（第三轮）：`ConeForedragCd(半角, Mach)` 内嵌 TN D-3088 Fig. 13 的 8 半角×22 Mach 表（与 `Tools/AeroReferenceData/cone_foredrag_tn_d3088_fig13.csv` 同步；半角钳制 10°–50°、Mach 钳制 0–5，角度/Mach 双线性插值），`P.bCone` 前飞用 `CDf·AxialArea·D.Z²·DragScale`（不再乘 `MachCd`）；`TopDiameterM>0 && Dims.X>TopDiameter` 的 Frustum 扩张肩部按 `atan((D_b−D_t)/(2L))` 查同一张表并乘暴露环形投影面积（替代原 `0.72×MachCd` 钝面 Cd）；`ConeForedrag` 测试逐节点验证（8 个半角 × 21 个非零速 Mach 节点与 CSV 一致，最大偏差 0.00000）。
6. **底阻拆分**（第三轮）：`FCosmAeroPart::BaseDragScale`（Cone/Cylinder/Frustum/发动机/防热盾=1；Sphere/Cube/Wing=0，因标称 Cd 已是总阻力）、`FCosmAeroPart::DragScale`（`DragCoefficient/0.30` 授权缩放）；前飞 `D.Z>0` 且 `Exposure(−AxisZ)>0` 时按 `Q·A_base·D.Z²·(-Cpb(M))·BaseDragScale·DragScale` 加在 `-D` 方向，并计入 12 g 限幅；`FCosmAeroResult::BaseDragN` 公开且随限幅缩放。`BasePressureCdAbs(M)` 表：M0.4–1.39 用 HB-2 2025 的 32 行 `Cpb0` 均值，M1.5–10.1 用 AEDC Fig. 15c 的 `CAb/2.56`，1.39–1.5 线性过渡（两源冲突已在 §4.4.1b 注明）；低 Mach/高 Mach 端点钳制。
7. **`MachDragMultiplier` 峰位与机翼边阻**（第三轮）：峰位 1.05→1.15（宽 0.35、幅 0.95，高 Mach 平台 0.35 未变，故 M2/M5 的 Sphere/Cube/Shield 基线基本不变）；`Wing` 的 `AxialCd/ReverseCd` 0.28→0.12（`SideCd` 0.12 不变），与 Cone 查表/底阻拆分共同将 AGARD-B 零升前体阻力从 2.4–4.6× 降到 0.90–1.46×、峰位 M1.05→M1.20 附近（参考 M1.15）。
8. **外形驱动分派与圆台/发动机/伞包统一**（第四轮）：`BuildParts` 新增 `bSharpCone`（仅真尖锥：`Cone` 且非发动机/伞包/圆台）、`bSphereDrag`、`bCubeDrag`；`BodyForce` 圆台肩部优先于尖锥，使用扩张半角并保留暴露环面；圆台默认系数（Reverse 0.92、Side 0.68）与 `AeroShape` 标签无关；发动机统一 0.84×MachCd、伞包统一 0.72×MachCd；尖锥/球体侧投影面积分别改为 0.5·D·L 与 π/4·D·L，尖锥 `SideCd` 0.40→0.80（真实三角形口径，等效旧外接矩形 0.40）；球体在 `BodyForce` 开头按投影椭圆面积施加沿 −D 的纯阻力（各向同性、无升力）。HB-2/AGARD-B 数值不变。
9. **Sphere/Cube 外形 Cd(M) 表**（第四轮）：`SphereCdTable`（TN D-8120 29 精确点 + TN D-5600 5 读图点，M 0.10–10.49）与 `CubeCdTable`（Holmes 1.16 + IOP 2020 9 点 + Rees 2021 M5 1.62，M 0.30–5.00）内嵌于 `CosmVesselAero.cpp`，替代 `0.45×MachCd`/`0.85×MachCd`，各向按投影面面积、不叠底阻、端点钳制；`ReferenceBaseline` 快照与 §4.2 表更新，`ShapeDragTables` 对照参考 CSV 逐点验证。
10. **Apollo CM 防热盾迎风阻力表**（第五轮）：`ShieldCdTable`（18 节点，M0.20–20.0：TN D-3890 Fig. 5(k)/(l) + Fig. 6(f) 12 个数字化点，M≥4 接 AEDC Table III α170°–181° 组均值；夹端点 0.84/1.47）内嵌于 `CosmVesselAero.cpp`，`ShieldForce` 在 `bHeatShield && D.Z<0` 时用 `ShieldCd(Mach)·DragScale` 取代 `1.28·MachCd`；压心偏移/阻尼与 Rim 侧阻公式不变；`ReferenceBaseline` 防热盾快照与 §4.2 表更新（0.860/1.055/1.250/1.470/1.470/1.460），新增 `ApolloShield` 测试（§4.4.1d）。

**仍存在的差距（下一轮）**

1. **其余外形阻力表**：`Sphere`（TN D-8120 + TN D-5600）、`Cube`（Holmes + IOP 2020 + Rees 2021）与防热盾迎风（Apollo CM TN D-3890 + Table III）已按表驱动；仍待后续的是 `Cylinder` 横向 Cd(M)（TN 2941/RM L54A14 只有文字趋势，尚无数字化 CSV）、浅球冠本体单独数据与 Apollo CM 配平升力/背壳建模（对称帽无配平 L/D）、TN D-3088 Fig. 14/15 钝头 d/D=0.4/0.8 表、法向平板超声速表格与方块 M6–10；`Wing` 边阻 0.12、发动机 0.84 仍是半经验常数。
2. **第三轮引入/暴露的轴向阻力残余**：HB-2 低 Mach 薄前体 `CAf` 偏高（M0.69–0.90 模型 0.285–0.450 vs 逐行参考 0.099–0.361，最高 2.88×，来自 Cone/肩部查表低 Mach 段与缺少蒙皮摩擦项），由 32 行平均底压表部分抵消后总 `CA0` 仍在 0.85–1.26×；HB-2 跨声速峰 M1.19 vs 参考 M1.10、M1.0/M1.10 CA0 比高阻力行低约 14%；HB-2 底压表在 M1.39→1.5 两源不连续（线性过渡）且未区分 75/100 mm 天平散差；AGARD-B 零升前体阻力在 M0.85–0.95 仍 1.29–1.46×，12° 前体阻力高 5–25%（高攻角非诱导阻力/诱导阻力分配），9.46° 尖拱头用 10° 锥查表代替的几何差异未消除。
3. **小残差**：HB-2 M4–8 压心比 AEDC 靠前 0.05–0.08L（模型 0.48L vs 0.53–0.56L）；HB-2 CNα 最大偏差 −7.3%（100 mm M0.79）；AGARD-B 三 Mach 的 CP 为 +1.9/+0.9/−0.9% MAC（旧版 −0.4…−2.5% MAC）、Cmα 0.91/0.93/1.14×、50% MAC 裕度在 0.043D 内。
4. **`Preview` 单标量裕度**：仍取 pitch/yaw 较小值；对无垂尾有翼构型被偏航轴主导（AGARD-B −3.565D vs 俯仰轴 +0.058D），建议后续评估分别输出两轴裕度/压心（需同步 UI/AeroLab/Aero Monitor）；HB-2 Preview 有效 CP 0.5295（纯法向力 0.4794，+0.050L）已在 AEDC 区间内。
5. **参考数据缺口**：HB-2 M>10.1 的 CNα/CP、Apollo CM M<0.2 与浅球冠本体/配平升力数据、TN D-3088 钝头 d/D=0.4/0.8 与 M>5 锥表、法向平板超声速 Cd、方块 M6–10（见 `AERO_REFERENCE_DATA.md` §9）。

### 4.5 CFD 拟真第一/二/四阶段（2026-12-29）

实施顺序与边界见 [AERO_CFD_ROADMAP.md](AERO_CFD_ROADMAP.md)；运行时仍是降阶模型（ROM），离线 `Tools/AeroCfd` 管线负责表格/CFD 算例。新增 `cosm.Aero.Model`（默认 1，0 回退旧路径）。

**Phase 1：局部倾角横流 + 翼面条带 + 中高攻角阻力分解**

- 修正牛顿局部压力 `Cp_max(M)`（NACA 1135 正激波总压，γ=1.4：M1 1.2756 / M5 1.8088 / M∞ 1.8393）；圆截面与防热盾边缘的二次横流系数在 M1.0→1.8 smoothstep 从 `SideCd×MachDragMultiplier` 过渡到圆柱积分 `Cd_cross=(2/3)Cp_max(M)`；离线同源表 `Tools/AeroReferenceData/generated/cylinder_crossflow_modnewtonian.csv`（20 节点）由 `LocalPressureModel` 逐点核对（M≥1.8 最大偏差 <0.001）。
- `BodyNormalMachFactor` 高 Mach 衰减由 0.45 调到 0.465 补偿牛顿横流增量：HB-2 AEDC 超/高超声速 CNα 2.668→4.733/rad（旧 2.674→4.696），逐行比值 0.973–1.079（<1.10），压心 0.479–0.485L；HB-2 跨声速 32 行基线均值 CNα 4.846/CA0 1.313 保持（原 4.852/1.313）。
- 翼面 4×2 条带积分：每条带用 `VelocityAtMps(panelPoint)` 的局部速度、局部 Mach 与同一 `WingForce` 截面律（面积比例 1/8）并积分；纯平移时升力/诱导阻力与旧单点模型等价（`WingStrips` 误差 <1e-6）；角速度产生分布阻尼；`PointM` 用加权压心并在净力不接近抵消时叠加垂直力偶偏移（避免纯力偶除零放大）。`WingForce` 附着流横流系数由 1.14 标定为 0.74，并在 `sinα=sin14°→sin34°` smoothstep 恢复 1.14 作为失速分离阻力。
- AGARD-B 12° 前体阻力与参考比由旧 1.22–1.25× 降为 **0.89 / 1.02 / 1.03×**（M0.77/1.00/1.17；模型 0.1233/0.1632/0.1607 对参考 0.1386/0.1595/0.1564），6° 为 1.03/1.11/1.00×，0→12° 增幅 9.34/7.13/5.76×（参考 10.9/7.8/5.3×）。升力、CLα、CP、Cmα、50% MAC 裕度等原断言保持通过。
- `CosmFoundry.AeroLab.Loads` 的 Release 测试：新翼面条带改变单尾翼试件俯仰动力学；单尾翼前有油箱（偏航中性不稳定）时四元数舍入种子在 5 s 内增长到 0.0036° 侧滑，阈值由 0.001° 放宽到 0.01° 并在测试内注明，不掩盖实际侧向力错误。

**Phase 2：并集遮挡、尾流阴影、底压闭合**

- `FPartRegions::FaceOcclusion` 对每件每轴收集全部上游遮挡件并做投影矩形精确并集（扫描线面积），替代只取最强单件；单遮挡件与原解析重叠率一致（`Part.Aero.Geometry` 0.75/0/1 通过），两块并排半遮挡件由 0.5 暴露修正为 0（`AssemblyInterference`）。
- `AnalyzeWakeAndBase` 在 BuildParts 末尾计算 `WakeForward/WakeBackward`（仅开放底面按投影重叠、间隙与等效底径衰减，上限亏损 0.65、下限因子 0.25）与 `BaseClosure`（下游部件进入 2Db 闭合区，底压阻力系数 1→0.15）；`SolveParts` 按 `1-(1-WakeAxial)·Uz²` 只衰减轴向流分量并乘到局部动压与底阻。串列圆柱/球测试验证尾流比与解析因子一致、上游底阻下降 <45%；连续贴合堆叠（HB-2/AGARD-B 等）底面被覆盖、因子为 1，既有标定不变；`cosm.Aero.Model=0` 可复现未衰减路径。
- `CosmFoundry.Part.AeroThermalScale`（本机）：20/100/500/10000 件 setup 0.056/0.169/2.55/194.8 ms（旧 10k 22 ms，含并集+尾流树一次性构建）；求解+热 P99 0.0028/0.050/0.171/3.38 ms（万件预算 16.67 ms，余量充足）。

**Phase 4：离线管线（当前环境可执行层）**

- `Tools/AeroCfd/aero_cfd_pipeline.py`：`generate` 写入 `Tools/AeroReferenceData/generated/`（圆柱牛顿横流 20 行、法向平板 20 行、VLM 7 个展弦比 AR 1–6，VLM 对 Helmbold 偏差 ≤5.36%，附 Prandtl 对比）；`validate` 全部通过（含 5 份风洞参考行数/表头核对）；`su2 --generate-configs` 按 12 类规范算例生成 165 个 `.cfg` 模板。
- 本机已找到 SU2 v8.6.0（`D:\SU2_v8.6.0_win64-omp`，OpenMP 无 MPI）并用自生成 2D 圆柱/3D 球体粗网格完成最小烟测与性能基准（不是生产验证数据）：`su2 --run` 在缺网格时返回退出码 4 并列出缺失网格，`--su2-exe`/`--threads` 可用；3D 138k hex 8 线程约 138 ms/iter 边际、峰值 919 MiB，2D 65k quad 8 线程 100 步 4.76 s、峰值 292 MiB。3D 网格预算、超声速高 CFL 发散观察与后续 12 类生产网格/收敛/风洞对照、C++ 侧控制面/稀薄流/多方向波瓣留待 Phase 3，见 `Docs/Verification/AERO_CFD_SU2_SMOKE_2026-12-29.md`。离线 CFD 可视化数据（`Tools/AeroReferenceData/cfd/*.cfd.json`，M0.3/M2.0 圆柱 RANS）与 Aero Lab `CFD VIEW`、Aero Monitor `CFD / SU2 离线参考` 视图已接入（`Docs/Verification/AERO_CFD_VIEW_2026-12-29.md`），仍属粗网格参考展示，不是收敛/风洞验证结果。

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
| `CosmFoundry.AeroValidation.ReferenceBaseline` | 当前外形系数基线快照与参考数据 `AddInfo`（第五轮后新基线：Sphere/Cube/Shield `Cd(M)` 表、Cone 前体/底阻拆分） |
| `CosmFoundry.AeroValidation.ApolloShield` | Apollo CM 防热盾迎风阻力表：12 个 TN D-3890 数字化节点逐点探测、端点钳制、M1.1/M0.3 跨声速/亚声速值、前飞 Cylinder 法则、AEDC Table III 17 个 Mach 分箱均值与 α=180 行核对（§4.4.1d） |
| `CosmFoundry.AeroValidation.FoundryAtmosphereConfig` | 现 `Config/CosmSystem.json` 中 Foundry-1 的 Earth-like 大气数值、海平面（1200 m）密度/压力/声速及 0–80 km 与类地校准一致 |
| `CosmFoundry.AeroValidation.ConeForedrag` | TN D-3088 Fig. 13 CSV 的 8 个半角 × 22 Mach 节点对生产 `Cone` 部件逐点探测（前体/底阻拆分、边界钳制、峰值、Sphere 底阻关闭）（§4.4.1b） |
| `CosmFoundry.AeroValidation.ShapeDragTables` | Sphere（`sphere_highre_0.3_6.csv` 31 行 + TN D-8120 低 Mach 4 行，M 0.1–10.49）与 Cube（IOP 2020 9 行 + Rees 2021 M5）Cd(M) 表逐点核对、端点钳制、插值、球体 20°/15° 各向同性无升力、方块横向/反向等面（§4.4.1c） |
| `CosmFoundry.Part.CatalogConsistency` | 目录全部 94 件逐件审计：刚体/视觉元数据、盒代理/圆台 COM 与惯量、轮廓面积、9 类气动分派与实际前体 Cd 探测（尖锥/圆台/发动机/伞包/球/方块/圆柱/翼/防热盾）（§4.4.1c） |
| `CosmFoundry.AeroValidation.HB2Transonic` | HB-2 跨声速表（32 行，含 M0.89 CNα 上凸）+ AEDC Mach 效应表（M 1.5–10.1）对 `BodyForce` 的 `CNα`/`xcp/l`、`CA0` 前体+底阻（均值/逐行/匹配）与 `Preview` 裕度（§4.4.3） |
| `CosmFoundry.AeroValidation.AgardBTransonic` | AGARD-B 表 2–11 对 `BodyForce`+`WingForce` 的升力、零升/12° 前体阻力（12° 0.89/1.02/1.03×、6° 1.03/1.11/1.00×，2026-12-29 标定后）、俯仰力矩/压心（2% MAC 内）与 50% MAC 静稳定裕度（0.043D 内、隔离机翼斜率）（§4.4.4、§4.5） |
| `CosmFoundry.AeroValidation.StaticMarginPreview` | 独立复算 `Preview` 法向投影两轴探针与 COM/CP/Margin 内部一致性；HB-2 轴对称、AGARD-B 俯仰/偏航两轴分别对比参考压心与裕度（§4.4.3–4.4.4） |
| `CosmFoundry.AeroValidation.LocalPressureModel` | 离线 `cylinder_crossflow_modnewtonian.csv` 20 节点对照：M≥1.8 生产圆柱纯横流 Cd 与 `(2/3)Cp_max(M)` 误差 <0.001、无升力、前飞底阻保留（§4.5） |
| `CosmFoundry.AeroValidation.WingStrips` | 4×2 翼面条带：纯平移升力/诱导阻力与旧单点一致、附着流阻力低于旧 1.14 项、带基础升力的滚转角速度产生反向阻尼力矩、失速后阻力增长（§4.5） |
| `CosmFoundry.AeroValidation.AssemblyInterference` | 并集遮挡（两半遮挡件→0 暴露）、尾流因子与运行时下游力缩放比一致、底压闭合使上游底阻降到 <45%、`cosm.Aero.Model` 回退（§4.5） |
