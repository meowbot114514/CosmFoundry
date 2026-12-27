# 大气与气动拟真校核方案

> 2026-12-27 制定。依据公开标准与风洞/自由飞资料，规定大气剖面与逐部件气动在"不同大气数值"下的拟真判定方法和数值基准。
> 2026-12-27 已实施：① `CosmAtmosphere::Sample` 无量纲递减率修订；② Foundry-1 类地大气配置（含可选 `atmosphereTemperature` 解耦）。③ 外形 Cd 查表与 `ReferenceBaseline` 断言按用户意见推迟（需要更多数据综合），当前只保留基线记录。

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

`ReferenceBaseline` 目前只断言当前常量快照并通过 `AddInfo` 打印上表；模型修改后应把实验参考转为带容差的断言。

### 4.3 下一轮模型修改顺序（待确认后实施）

1. `CosmAtmosphere::Sample` 无量纲递减率与 Foundry-1 类地大气配置均已落地（§3.3–3.4）。
2. `Sphere`、`Cube` 增加按 Mach 的外形阻力表（或按外形分别给 Cd(Mach)），`Cone` 至少按半角 10°/25°/50° + 钝头比查表（TN D-3088 图 13–15）。
3. 用 TN D-4013/D-4014（Arcas）、HB-1/HB-2 与 RM-10 校核 `WingForce` 的 AR/Mach 缩放、CP 与 VAB 裕度。
4. 用 TN D-3890/D-5514/D-4185 校核 `ShieldForce` 压心偏移与 Apollo CM 的配平/L-D。
5. 热模型常数对齐 Sutton–Graves（`1.7415e-4` 对 `1.83e-4`，差 5%）另行确认。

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
