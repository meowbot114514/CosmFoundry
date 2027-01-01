# 气动参考数据补充清单（2026-12-27）

> 配合[大气与气动拟真校核方案](AERO_VALIDATION.md)使用：本文件汇总 2026-12-27 起的参考数据检索，重点补充"可落到表格/系数"的真实实验数据；机器可读副本放在 `Tools/AeroReferenceData/`。2026-12-28 起已把 TN D-3088 Fig. 13 尖锥前体阻力表、HB-2 底压数据、TN D-8120/D-5600 球体表、Holmes/IOP 2020/Rees 2021 方块表与 Apollo CM 防热盾迎风阻力表用于 `CosmVesselAero.cpp`；`Cylinder` 横向 Cd(M)、钝头锥与法向平板表仍待后续（见 `AERO_VALIDATION.md` §4.2/§4.4.5）。

## 1. 新增机器可读数据

| 文件 | 内容 | 来源/许可 |
|---|---|---|
| `Tools/AeroReferenceData/hb2_transonic_2025.csv` | HB-2 标准模型跨声速零攻角数据 32 行（75/100 mm 两模型 × 两套天平 × M 0.69–1.39） | Damljanović et al., *Aerospace* 2025, 12(2), 131，表 4–5；CC BY 4.0；https://doi.org/10.3390/aerospace12020131 |
| `Tools/AeroReferenceData/agardb_transonic_2020.csv` | AGARD-B 标模六风洞平均系数 146 行：阻力/升力/俯仰力矩 vs α（−2°…12°）@ M 0.77/1.0/1.17；零升前体阻力 vs Mach 0.70–1.20（含 ±1σ）；表 11 的 Mach 在 `mach` 列（2026-12-28 修正列位，数值未改） | Damljanović et al., *FME Transactions* 48(4), 2020, 761–769，表 2–11；开放获取；https://doi.org/10.5937/fme2004761D |
| `Tools/AeroReferenceData/sphere_drag_reference.csv` | 球体 Cd：NOLTR 72-34 表 I（M 0.1–4.0 × Re 200/600/1000/4000/10000）与 TN D-5600 图 6 高 Re 近似点 | NTRS https://ntrs.nasa.gov/citations/19720017345 、https://ntrs.nasa.gov/citations/19700007440 |
| `Tools/AeroReferenceData/sphere_tn_d8120_continuum.csv` | 球体高 Re 连续流 `CD,C`(M) 表（M 0.1–2.0，29 点）：0.380（0.1）→0.500（0.8）→0.710（1.0）→0.940（2.0） | NASA TN D-8120（Walsh 1976）表 III，https://ntrs.nasa.gov/citations/19760010241 |
| `Tools/AeroReferenceData/cube_supersonic_iop_2020.csv` | 方块碎片超声速/高超声速阻力（M 0.8–3.8，9 个读图近似点）：Cx(等体积球截面) 1.46–1.90；换算面基面积 ×1.209 | Gerasimov et al., IOP Conf. Ser. MSE 896 (2020) 012127，图 5；CC BY 3.0；doi:10.1088/1757-899X/896/1/012127 |

## 2. HB-2 标准高超声速标模（跨声速表）

- 几何：25° 半锥角钝锥头 + 圆柱 + 10° 尾扩张（HB-2；HB-1 无扩张），长 4.9D，力矩参考点在距头部 1.95D。
- 定义：`CA0` 为零升总轴向力系数，`CAf0` 为前体（不含底阻）轴向力系数，`Cpb0` 为底部压力系数，`CNα` 为法向力斜率（1/rad），参考面积为最大横截面积 `πD²/4`。
- 节选（75 mm，Able Mk18；完整见 CSV）：

| M | CA0 | CAf0 | Cpb0 | CNα (1/rad) |
|---:|---:|---:|---:|---:|
| 0.70 | 0.759 | 0.143 | −0.241 | 4.74 |
| 0.79 | 0.810 | 0.199 | −0.239 | 4.96 |
| 0.90 | 0.986 | 0.325 | −0.258 | 5.53 |
| 1.00 | 1.541 | 0.647 | −0.349 | 4.78 |
| 1.10 | 1.833 | 0.833 | −0.391 | 4.79 |
| 1.19 | 1.716 | 0.820 | −0.350 | 4.76 |
| 1.28 | 1.650 | 0.843 | −0.316 | 4.69 |
| 1.39 | 1.575 | 0.850 | −0.283 | 4.66 |

  100 mm 模型数据趋势一致（M=1.00：CA0=1.27/1.253，CNα=4.76/4.74；M=1.38–1.39：CA0≈1.55，CNα≈4.60–4.66）。
- 交叉核对：论文图 8–11 汇总了 HB-2 的 CA0、Cpb0、CAf0、CNα vs Mach 的多来源参考数据（含超声速至高超声速，M 1.5–20）。
- 用途：直接校核 `BodyForce` 的轴向阻力、底阻概念、`Preview` 的静稳定裕度（CNα 与压心）；`CNα≈4.7/rad` 也可作为火箭类构型法向力斜率的量级基准。

## 3. AGARD-B 标模（跨声速平均表）

- 构型：简单翼-体组合（细长机身 + 三角翼，外形近似高速三角翼飞机；跨声速 AGARD-B 标模；六座 1.2–1.5 m 风洞、四个模型的数据平均）。
- 表 11（零升前体阻力系数 vs Mach，含 ±1σ）：

| M | C_D,fore,0 | σ |
|---:|---:|---:|
| 0.70 | 0.0127 | 0.0015 |
| 0.75 | 0.0123 | 0.0015 |
| 0.80 | 0.0124 | 0.0014 |
| 0.85 | 0.0123 | 0.0014 |
| 0.90 | 0.0124 | 0.0012 |
| 0.95 | 0.0140 | 0.0007 |
| 1.00 | 0.0204 | 0.0007 |
| 1.05 | 0.0269 | 0.0033 |
| 1.10 | 0.0297 | 0.0035 |
| 1.15 | 0.0302 | 0.0026 |
| 1.20 | 0.0298 | 0.0024 |

- 表 2–10（`agardb_transonic_2020.csv`）给出 M=0.77、1.0、1.17 在 α=−2°…12°（步长 1°）的平均前体阻力、升力、俯仰力矩系数及 ±1σ。示例（α=0°）：升力≈0.001/0.006/0.000，俯仰力矩≈0.0016/0.0012/0.0005；M=0.77 时 CL 从 α=2° 的 0.097 到 α=12° 的 0.641，M=1.0 时 0.108→0.698，M=1.17 时 0.106→0.632（失速/非线性明显）。
- 用途：校核翼-体组合的升力线斜率与配平/压心（`WingForce` + `BodyForce`）；这是比单件外形更接近"整机"的公开实验数据，且带跨风洞离散度可直接设测试容差。
- 口径说明（2026-12-28 校核时核对原文与文件）：
  - 原文 §5.1 的 "forebody drag" `CDf` 是**总阻力减去由实测底部压力换算的底阻**（*"CDf obtained by subtracting, from the total measured drag CD, the base drag CDb computed from the measured base pressure on the model"*），包含机翼，不是仅机身（锥+柱）阻力；`CL` 同样是前体（模型本体）升力。模型前飞没有底阻项，因此校核时用整机模型阻力对比 `forebody_drag`。
  - 表 11 原先误把 Mach 数值放在 `alpha_deg` 列（`mach` 列为空），与文件头注释相反；2026-12-28 已把 11 行的 Mach 移到 `mach` 列、`alpha_deg` 留空（数值未改；测试 `CosmFoundry.AeroValidation.AgardBTransonic` 会校验该列位）。表 2–10 的列位不变。
  - 俯仰力矩参考点为 50% MAC（对称面内）；由表 2–10 的 α=−2°…12° 拟合得到 `Cmα` 为正（抬头），即压心在 50% MAC 参考点之前、静不稳定（M0.77：CP≈32.8% MAC；M1.0/1.17：≈41% MAC）；静稳定裕度（以 50% MAC 为参考）为负。

## 4. 球体阻力补充

- NOLTR 72-34 表 I 与 TN D-5600 已录入 `sphere_drag_reference.csv`（详见校核方案 §4.2）。
- **NASA TN D-2801（Hunt, 1965）**《Aerodynamic Force and Moment Characteristics of Spheres and Cones at Mach 7.0 in Methane-Air Combustion Products》，https://ntrs.nasa.gov/citations/19650014088 —— 表 I 球体（d=0.5/1.0/1.5 in）在 M≈6.9–7.1、不同总温/Re 下 Cd≈0.93–0.96。注意试验气体为甲烷-空气燃烧产物（非标准空气，γ/R 与空气有差异），适合作高超声速球体阻力量级/趋势参考，不宜当作精确空气数据。
- **Miller & Bailey（1979）**，*J. Fluid Mech.* 93(3):449–464，doi:10.1017/S0022112079002597 —— M 0.3–2.0、Re 接近 10⁷ 的球体阻力（自由飞/历史炮击数据）。全文付费墙；曲线被后续文献与开源实现引用。
- **Bailey & Hiatt（1972）**，*AIAA J.* 10(11):1436–1440，doi:10.2514/3.50387 —— M 0.1–6.0 自由飞球体阻力；付费墙。
- **开源关联式**：A.R. Collins 的 *Cannonball Aerodynamic Drag*（https://www.arc.id.au/CannonballDrag.html）公开了 `SphereDrag(v,d)` 源码：Morrison（2010）球体阻力关联式 + 按 Miller & Bailey（1979）拟合的 Mach 混合函数，适用大球 M 0.2–1.5；可直接作为 `Sphere` 调参起点或旁证（注意其引用与拟合误差）。

## 5. 锥体 / 细长体 / 圆柱 / 机翼补充

- **NASA TN D-2801** 表 II：10°、20°（以及 20°/10°）钝锥/尖锥在 M≈7 的 CN、CA、Cm、CL、CD、L/D（α≈0.3°–20°）。同样为燃烧产物试验气体。
- **NASA TN D-3088**（已有）：尖/钝锥 M 0.5–5.0 前体阻力、CNα、压心。
- **NACA TN 2941（Welsh, 1953）**《The Drag of Finite-Length Cylinders Determined from Flight Tests at High Reynolds Numbers for a Mach Number Range from 0.5 to 1.3》，https://ntrs.nasa.gov/citations/19930083676 （及 RM L52C31：https://ntrs.nasa.gov/citations/19930087263）—— 有限长圆柱自由飞；横流阻力带在 M=0.7 约 1.2、M=0.95 约 1.9，随后随超声速下降；对圆柱/默认外形跨声速 Cd 很有用（`Cylinder` 现用固定 0.72/0.68）。
- **NACA RM L54A14（Penland, 1954）**《Aerodynamic Characteristics of a Circular Cylinder at Mach Number 6.86 and Angles of Attack up to 90°》，https://ntrs.nasa.gov/citations/19930093717 —— 圆柱 M=6.86：法向阻力系数在 M>4 近似常值，修正牛顿理论对压力分布预测良好；含横流阻力 vs 横流 Mach 对比。
- **NACA RM L55D26（Mueller, 1955）**，https://ntrs.nasa.gov/citations/19930088683 —— 3% 厚对称双楔三角翼（半顶角 30°/35°/40°），M=1.62/1.94/2.41，不同最大厚度位置，升力/阻力/俯仰力矩；最大 L/D=10.8，厚度位置对最小阻力影响可达 50%。
- **NACA TN 3300（Bromm, 1954）**，https://ntrs.nasa.gov/citations/19930084038 —— AGARD Calibration Model B（60° 三角翼-体组合）M=1.62/1.94/2.41 升力、阻力、俯仰力矩（AGARD-B 的超声速数据来源之一）。
- **HB-2 高攻角超声速**（M 1.5–4，α 至 30°–40°，75/100 mm 模型，VTI T-38）：
  - Damljanović & Vuković, EUCASS 2017-213，https://eucass.eu/doi/EUCASS2017-213.pdf （含试验矩阵与不确定度表，结果为曲线）；
  - Damljanović et al., ICAS 2014-0162，http://icas.org/icas_archive/ICAS2014/data/papers/2014_0162_paper.pdf ；
  - Vuković & Damljanović, *Chinese J. Aeronaut.* 32(7):1565–1576, 2019（doi:10.1016/j.cja.2019.03.022）。
- 既有资料：NASA TR R-100（130+ 回转构型自由飞零升阻力，https://ntrs.nasa.gov/citations/19630004995）、NACA RM A53D02、NACA RM E50D28、RM L52J23a、NASA TN D-4013/D-4014（Arcas）。

## 6. Apollo 返回舱补充

- **NASA TN D-4185（Hillje, 1967）AS-202 实飞**（https://ntrs.nasa.gov/api/citations/19670027745/downloads/19670027745.pdf）关键数值：
  - 再入初始（M≈28）配平总攻角约 162.5°，总升阻比约 0.27；风洞预测的 L/D 高 0.05（18%）。
  - M=6.0 时总攻角约 160.3°，总 L/D 约 0.31；风洞高 2%。
  - M≈23 至 1.35 区间飞行 L/D 在预飞不确定度 ±0.04 内；M 6→1.35 一致性约 ±12%，M≈1.35–0.6 最差。
- **NASA TN D-...（Hillje, 1969）Apollo 4（AS-501）月返再入气动**，https://ntrs.nasa.gov/citations/19690029435 —— 月返高能再入的飞行反演 L/D 与攻角。
- **NASA TN D-3890**（M 0.2–18.73 静/动稳定性）、**TN D-5514**（M 0.4–19 压力分布，α 0–180°）已有。
- **NASA/NTRS 20060020180**《DSMC Simulations of Apollo Capsule Aerodynamics for Hypersonic Rarefied Conditions》—— 高超声速稀薄过渡区 Apollo 胶囊 DSMC 气动数据（连续流模型的适用边界参考）。

## 7. 与当前模型的对应和建议

| 当前模型 | 可用新数据 | 建议 |
|---|---|---|
| `Sphere`（已改用 `SphereCd(M)` 高 Re 表） | NOLTR 表 I、TN D-8120、TN D-5600、TN D-2801 | 已实施：M 0.10–2.00 用 TN D-8120 表 III `CD,C`（29 点），M 2.30–10.49 接 TN D-5600 图 6 读图（2.30 0.97、2.96 0.94、3.96 0.91、4.63 0.895、10.49 0.87），端点钳制 0.38/0.87；球体阻力各向同性（无升力）。缺口：低 Re/稀薄修正、M 6–10 的更高精度原始表 |
| `Cone`（TN D-3088 Fig. 13 前体查表 + 底阻） | TN D-3088、TN D-2801 | 已实施尖锥前体按半角/Mach 查表（10°–50°、M 0–5，d/D=0）与暴露底面底压阻力表；仍有缺口：钝头 d/D=0.4/0.8 未表、细长头锥 <10° 钳制到 10°、M>5 沿用 M5 端点、低 Mach 薄前体模型前体略高（由底阻高估/lookup 拟合抵消） |
| `Cube`（已改用 `CubeCd(M)` 翻滚平均表） | Holmes 2004、IOP 2020、Rees 2021 | 已实施：M≤0.5 1.16（Holmes 随机平均），M 0.8–3.8 用 IOP 2020 图 5 面面积换算（1.77–2.30–1.90），M5 用 Rees 2021 CFD 1.62，端点钳制 1.16/1.62；按投影面面积各向同表。缺口：M 6–10、定向分辨、薄平板侧向 |
| `Cylinder`/默认（0.72/0.68） | TN 2941、RM L54A14 | 横向阻力跨声速 1.2→1.9→超声速回落、M>4 近似常值仍只有文字趋势，尚无数字化 Cd(M) 表，暂保持 0.68×MachCd |
| `WingForce` + `BodyForce` | AGARD-B 表 2–11、L55D26、TN 3300、Arcas、RM-10 | 用 AGARD-B 表检验整机升力曲线/俯仰力矩量级（含 ±1σ 容差）；按锥/翼混合构型逐步推进 |
| `ShieldForce`（已改用 `ShieldCd(M)` 迎风表） | TN D-3890 Fig. 5/6、AEDC-TR-67-238 表 III、AS-202/AS-501 飞行 L/D | 已实施：M0.2–3.4 用 TN D-3890 数字化 12 点（NAA-TWT/Ames UPWT，±0.03），M≥4 接 AEDC Table III α170°–181° 组均值（1.45–1.51），端点夹 0.84/1.47，替代 1.28×MachCd；压心偏移/阻尼由 `Part.Aero.Geometry` 检验。缺口：浅球冠本体数据、Apollo CM 配平升力/背壳建模（对称帽无配平 L/D）、M<0.2 数据 |
| `Preview`（VAB 裕度） | HB-2 CNα≈4.7/rad（M 0.7–1.39）、HB-1/HB-2 参考汇总 | 用 HB-2 作为细长锥-柱构型的 CNα/CP 基准 |

## 8. 第三轮追加（2026-12-27）

### 8.1 球体高 Re 连续流 Cd 表（NASA TN D-8120，Walsh 1976）
- 来源：NASA TN D-8120《Influence of Particle Drag Coefficient on Particle Motion in High-Speed Flow with Typical Laser Velocimeter Applications》，表 III 的 `CD,C` 列（大 Re 极限的连续流球体阻力，取自 Bailey & Hiatt 1972 的高 Re 数据）：https://ntrs.nasa.gov/citations/19760010241 。
- 已录入 `Tools/AeroReferenceData/sphere_tn_d8120_continuum.csv`（M 0.1–2.0，29 点）。代表值：M=0.1：0.380；0.3：0.398；0.5：0.426；0.7：0.466；0.8：0.500；0.9：0.540；0.95：0.600；1.0：0.710；1.1：0.780；1.2：0.820；1.3：0.860；1.4：0.890；1.5：0.910；1.6：0.920；1.8：0.940；2.0：0.940。
- 注意：TN D-8120 表 I（refs 4/5 的旧表达式）在 M 1.0 为 0.712、M 2.0 为 0.971；表 II（ref 10，Korkan 等）在 M 1.0 为 0.820、M 2.0 为 1.045。三套高 Re 极限值在 M 0.5–2 的差异约 0.02–0.10，反映数据来源/拟合方法差异；做断言时建议给 ±0.08 或按实验原始散点定容差。
- 同报告还给出低 Re/稀薄流修正公式的参数（Table III 的 CD,FM、A、N 列），用于球体颗粒轨迹（低 Re）。Palmer et al. 2022（NASA NTRS 20220007039）综述了 Henderson 1976 与 Loth 2008/2021 球体阻力关联式（基于 Bailey & Hiatt 的 M 0.13–7 弹道靶数据），可作低 Re/跨流域模型参考。

### 8.2 方块碎片超声速/高超声速阻力（IOP 2020）
- 来源：Gerasimov et al., “Experimental and computational research of supersonic and hypersonic flow around cube shaped fragments in the air”, IOP Conf. Ser.: Mater. Sci. Eng. 896 (2020) 012127（CC BY 3.0，开放获取）：https://doi.org/10.1088/1757-899X/896/1/012127 。
- 8 mm 立方体、8.7 g，弹道靶自由飞（M 0.8–3.8，实测 2σ ≤ 2%），并与球体（10.4 mm）对照；实验表明立方体阻力系数在 M 0.8–3.8 与初始朝向无关（翻滚平均）。
- 图 5 读图近似（详见 `cube_supersonic_iop_2020.csv`；定义注意：Cx 参考面积为“等体积球的迎风面积”，= 1.209 × 立方体面面积）：

| M | Cx（等体积球截面） | 换算到面面积 Cx |
|---:|---:|---:|
| 0.8 | 1.46 | 1.77 |
| 1.15 | 1.80 | 2.18 |
| 1.5 | 1.87 | 2.26 |
| 1.9 | 1.90 | 2.30 |
| 2.4 | 1.70 | 2.06 |
| 3.0 | 1.61 | 1.95 |
| 3.8 | 1.57 | 1.90 |

- 对照：当前 `Cube` 有效 Cd = `0.85 × MachCd`（M 0.8 → 1.33，M 1.05 → 1.66，M 2 → 0.85，M 3 → 0.95）；若按面面积口径，实测值约 1.77–2.30，当前在超声速段明显偏低（与球体/锥体的偏低方向一致）。
- 另可参考：Rees et al., “Experimental characterization of the hypersonic flow around a cube”, *Exp. Fluids* 61 (2020)（Mach 5 方块，见 https://doi.org/10.1007/s00348-020-02975-x ）。

### 8.3 Apollo CM 数值表（AEDC-TR-67-238 / DTIC AD0666927）
- 来源：Griffith & Boylan, “Postflight (AS-202) Apollo Command Module Aerodynamic Simulation Tests”, AEDC-TR-67-238（1968），DTIC AD0666927：https://archive.org/details/DTIC_AD0666927 （OCR 文本 https://archive.org/download/DTIC_AD0666927/DTIC_AD0666927_djvu.txt ）。
- 表 III 给出了 Apollo CM 缩比模型在多个风洞（VKF-A/B/C/F 等）的表格化数据：`M, Re_d, Re_2d, α(150°–180°), -CA, CN, Cm_cg, L/D`，马赫覆盖 M≈3、4、6、8、12、14.6、19–20（由表 III 各段与表 I/II 可知）。这是目前找到的最完整的 Apollo CM 连续流数值表；OCR 文本有少量识别噪声，建模前可按 PDF 页逐行核对。
- 节选（VKF-A，Model II，M=2.98，Re_d≈868×10³）：

| α (deg) | -CA | CN | Cm_cg | L/D |
|---:|---:|---:|---:|---:|
| 154.0 | 1.345 | 0.0925 | 0.0088 | 0.404 |
| 158.6 | 1.406 | 0.0682 | -0.0001 | 0.337 |
| 162.6 | 1.447 | 0.0509 | -0.0097 | 0.275 |
| 166.6 | 1.478 | 0.0373 | -0.0188 | 0.211 |
| 170.6 | 1.504 | 0.0274 | -0.0285 | 0.147 |

  VKF-C，Model I，M=11.76，α=160.1°：-CA=1.322，CN=0.0702，Cm=-0.0024，L/D=0.302；α=164.3°：-CA=1.380，CN=0.0528，Cm=-0.0121，L/D=0.241；α=172.2°：-CA=1.441，CN=0.0224，Cm=-0.0312，L/D=0.121；α=180.3°：-CA=1.450，CN=-0.0007，Cm=-0.0480，L/D=-0.005。
- 与 AS-202 实飞（TN D-4185）一致：高 Mach 时配平 α≈162.5°、L/D≈0.27；M=6 时 α≈160.3°、L/D≈0.31。
- Apollo 4（AS-501）月返飞行（NASA TN D-…19690029435）：高超声速段最低飞行导出 (L/D)_R = **0.360**（数据散点省略）。

### 8.4 锥体/锥柱补充
- **NACA RM A52A14b**（Seiff & Sommer, 1952），https://ntrs.nasa.gov/citations/19930087044 —— 30°、60°、90° 锥-柱（细长比 2.07 等）自由飞总阻力 M 1.5–8.2；结论：Taylor–Maccoll 理论对 60° 锥在 M 2–8 的波阻准确；60° 锥-柱底阻在 M 2–4.5 由总阻力推算。（数据为图版。）
- **NASA TN D-…（Intrieri, 1966）**，https://ntrs.nasa.gov/citations/19660005467 —— 30° 半锥角尖锥与钝锥在空气 M 11.5、19.5、34（速度约 4/6.7/8.5 km/s，Re 8–17 万）的静/动稳定性与阻力：阻力系数随攻角增大，随马赫数基本不变；钝锥阻力比尖锥高约 8%。表 I 含逐次飞行数据（表格式，OCR 可读）。
- **NASA TN D-2801**（已在 §4/§5）表 II：10°/20° 锥 M≈7 的 CN、CA、Cm、CL、CD、L/D（甲烷-空气燃烧产物，非空气）。
- **NACA RM A52A13 / A52B13** 等尖/钝锥前体阻力（M 1.2–7.4，已在第一轮资料）。

### 8.5 仍缺数据（更新）

1. 球体 M 2–10 的高 Re 精确表：TN D-8120 只到 M 2.0；M 1.9–10.5 目前仅有 TN D-5600 图 6 读图值（0.94→0.87），可数字化 PDF 曲线更精确取点。
2. 锥体多锥角（10°/15°/25°/40°/50°）在空气介质 M 0.5–8 的表格化 Cd/CNα：仍以 TN D-3088 图 13–15 与 TN D-2801 表 II（燃烧产物）为主，需要从 PDF 图版数字化或查找带表的报告。
3. 方块 M 0.8–3.8 已有读图近似（±0.05），M>4 及法向平板超声速表格仍缺；方块 M=5 实验见 Rees 2020（可能需原文/图版数字化）。
4. HB-2 超声速–高超声速（M 1.5–20）的表格化 CA0/CNα/CP 仍未找到；目前跨声速表（2025）可直接用，超声速仅图 8–11 与 AEDC 报告图版。
5. Apollo CM：已定位 AEDC-TR-67-238 表 III（M 3–20、α 150°–180° 的 -CA/CN/Cm/L-D），需从扫描 PDF/OCR 逐行清洗成 CSV；AS-202/AS-501 飞行 L/D 数值已有。

## 9. 第四轮追加（2026-12-28）：HB-2 马赫效应、Apollo CM 表 III、球体高 Re 扩展、方块 M=5

### 9.1 HB-2 超声速–高超声速马赫效应（AEDC-TDR-64-137，Gray 1964）
- 来源：J. D. Gray, *Summary Report on Aerodynamic Characteristics of Standard Models HB-1 and HB-2*, AEDC-TDR-64-137（1964-07），DTIC AD0602769；archive.org 全文 PDF https://archive.org/details/DTIC_AD0602769 （公有领域）。报告汇总 HB-1/HB-2 在 M≈1.5–20 的试验结果（正文 M 16.5/20 见压力与阻力图版）。
- 新文件 `Tools/AeroReferenceData/hb2_mach_effects_aedc_tdr64_137.csv`（图版读图近似，见文件头注明的容差）：
  - Fig. 15a/b/c（最大 Re 点，M 1.5–10.1）：`CNalpha_per_deg`（转每弧度）、`xcp_over_l`（自机头，长 4.9D）、零升前体轴力 `CAf` 与底阻 `CAb`（`CA0_sum = CAf + CAb`）。
  - Fig. 12b（M 16.5 与 18.1–19.9，ONERA/VKF，`CAb` 假设为 0）：前体轴力在低 Re 粘性干扰下由 0.60 升到 0.79。
- 代表值（HB-2）：M 1.5：CNα=4.56/rad，xcp/l=0.469，CAf=0.81，CAb=0.345；M 3：4.61/rad，0.527，0.652，0.220；M 5：3.81/rad，0.560，0.576，0.104；M 8：3.00/rad，0.532，0.566，0.026；M 10.1：2.69/rad，0.489，0.558，0.006。
- 与 §2 跨声速表衔接：2025 表在 M 1.39 给出 CNα≈4.66–4.74/rad、CAf0=0.85；本表 M 1.5 的 4.56/rad 与 0.81 趋势一致。注意本报告 Fig. 15c 的 `CAb` 与 2025 论文按 `Sb/Sref=(1.6)^2=2.56` 换算的底阻口径/模型底区不同，`CA0_sum` 仅作同一图内趋势参考（2025 表 M 1.39 总阻 1.575）。
- 仍缺：M 10.1–20 的 CNα 与 CP 数值（Fig. 15 曲线止于 M 10.1；M 16.5/20 只有 Fig. 12b 前体轴力、Fig. 17/18 压力分布及文字描述）。

### 9.2 Apollo CM —— AEDC-TR-67-238 表 III 清洗
- 新文件 `Tools/AeroReferenceData/apollo_cm_aedc_tr67_238_tableIII.csv`：从 DTIC AD0666927 的 OCR 文本（`archive.org/details/DTIC_AD0666927`）顺序解析表 III，共 **141 行**（第五轮补入 VKF-F M 17.8–20.4 与 VKF-L），覆盖 VKF-A（35 行，M 2.08–5.92）、VKF-B（29 行，M 7.88–7.99）、VKF-C（29 行，M 11.76–11.88）、VKF-L 低密度（15 行，M 9.37/10.15）、VKF-F（33 行，M 14.55–20.42），α 150°–180.6°，字段 `facility, model, mach, re_d_k, re_2d_k, alpha_deg, neg_CA, CN, Cm_cg, L_over_D, ocr_line`（`re_*_k` 为原表 `×10⁻³` 数值，`model` I–IV 由 OCR 上下文标注，个别页眉/模型归属需对 PDF 核对）。
- 例：VKF-A Model II M=2.98（Re_d=868k）α=154°：-CA=1.345、CN=0.0925、Cm=0.0088、L/D=0.404；与 §8.3 节选完全一致。VKF-F M≈19.6–20.4 补充了表 III 的 M 20 行（如 α=165°：-CA=1.430、CN=0.0633、Cm=-0.0163、L/D=0.221）。
- OCR 噪声导致部分行/段（VKF-B 部分低 Re、VKF-F 中段其他构型）未纳入；可用 PDF 页逐行核对后补全。
- 仍缺：M 0.5–2.0 数值表。NASA TN D-3890（1967）与 TN D-4688（1968，Ames UPWT M 0.5–3.0）均为图版；AS-202/AS-501 实飞 L/D 已见 §6。Block/数字化的低 Mach 表留待下一轮。

### 9.3 球体高 Re 连续流（M 0.3–6+）
- 新文件 `Tools/AeroReferenceData/sphere_highre_0.3_6.csv`：
  - M 0.30–2.00：沿用 NASA TN D-8120 表 III `CD,C`（精确表值，25 行）。
  - M 1.9–4.63 与 10.49：NASA TN D-5600（Jernell 1970）图 6 “Sphere, present data”（Re_d=2.0×10⁶；10.49 为 0.97×10⁶）读图：1.9→1.02、2.3→0.97、2.96→0.94、3.96→0.91、4.63→0.895、10.49→0.87（±0.015）。
  - Hodges 1957（J. Aeronaut. Sci. 24(10):755-758，即 TN D-5600 引文 8）：M 4–10 近常值，按原文 `K_D=0.359`（以 ρV²d² 定义）换算面面积 Cd=0.359×8/π=0.914。
- 说明：TN D-5600 在 M≈1.9–2.3 给出 ~1.0，而 TN D-8120 连续流拟合在 M 1.8–2.0 为 0.94；两者为不同数据源/拟合方法，做断言时 M 2–4 建议带宽 0.90–1.03。
- 未录入但已定位：Bailey & Hiatt, *AIAA J.* 10(11):1436–1440, 1972（doi:10.2514/3.50387）及 AEDC-TR-70-291（AD721208, 1971，0.1<M<6、20<Re<1e5 弹道靶，98 页）；受限/未获取全文。NASA TM 109016（Spearman & Braswell 1993，NTRS 19940008699，M 0.6–10.5 球/扁球体，图版）给出风洞尺寸/壁面反射对 Cd 的影响，可作高 Re 数据评审参考。

### 9.4 方块与法向平板
- 新文件 `Tools/AeroReferenceData/cube_m5_rees_2021.csv`：M=5、5° 入射角立方体（30 mm，Re_L=79.5k/109k/148k）的 DLR-TAU CFD 结果 CD=1.620–1.623、CL≈0.062（面面积口径；0° 修正牛顿对照 1.4）——Rees, Bruce, Fisher, Quinn, Merrifield, *Acta Astronautica* 183 (2021) 75–88, Table 5（Imperial Spiral 预印本开放获取；doi:10.1016/j.actaastro.2021.02.033）。衔接 IOP 2020 的 M 3.8→面面积 Cx≈1.90 与 M 5 CFD 的 1.62；同组 M=5 自由飞实验存在（Seltner, Willems, Gülhan, *J. Spacecr. Rockets* 56(6):1725–1734, 2019, doi:10.2514/1.A34345，DLR H2K），但 DLR 全文仅内网可见，未录入。
- **法向平板超声速 Cd 数值表仍未找到可靠原始表**：Hoerner 等只给常规 1.17/1.28 定值（无 Mach 分辨）；NTRS 以 flat plate normal/perpendicular/90° + Mach 检索未命中；需后续查 Hoerner 扫描本或 AEDC/NACA 图版（本轮未编造数据）。

### 9.5 锥体（TN D-3088 图版复核）

- 复核 NASA TN D-3088（Owens 1965，NTRS 19660002849）PDF：Fig. 13（d/D=0，尖锥）、Fig. 14（d/D=0.4）、Fig. 15（d/D=0.8）给出 ε=10°/13.3°/15°/20°/25°/30°/40°/50° 的前体阻力 `CDf–Mach`（M 0.4–4.9，空气，14×14 in NASA MSFC 风洞；图例区分 Ref. 3 曲线、稀薄激波限制包络、修正牛顿理论等），另含底阻/稳定性图。
- **2026-12-28 已数字化 Fig. 13（d/D=0）**：`Tools/AeroReferenceData/cone_foredrag_tn_d3088_fig13.csv`（22 个 Mach 节点 × 8 个半角，`mach,cd_10,cd_13_3,cd_15,cd_20,cd_25,cd_30,cd_40,cd_50`）。定义：`CDf = CDt − CDb`，基于底径面积 A=πD²/4，含波阻+摩阻；原文估计整流数据精度 `CDf=±0.01`，本表从 300 dpi 扫描按局部网格线（每 0.1 网格与 0.2 Mach 线）标定后逐曲线读数，标称读数容差 **±0.02**（低 Mach 细角曲线密集处取 ±0.02–0.03）；solid 曲线覆盖 M≈0.5–4.75，M<0.5 的虚线/外推段与 M 4.75–5 沿原曲线平滑外推并取整，M>5 查表时钳制到 M=5 端点。Fig. 14（d/D=0.4）与 Fig. 15（d/D=0.8）仅复核未数字化；M 5–8 与钝头表仍缺（NACA RM A52A14b 30/60/90° 锥柱 M 1.5–8.2、TN D-2801 燃烧产物表 II 为旁证）。
- 同时从 2025 HB-2 跨声速表（32 行 `Cpb0` 均值）与 AEDC-TDR-64-137 Fig. 15c（`CAb / 2.56`）整理零升底压系数 `-Cpb(M)` 表（写在 `CosmVesselAero.cpp`，并在 `AERO_VALIDATION.md` §4.4.3 记录）：两源在 M1.39→1.5 存在不连续（`Cpb` 约 −0.28 与 −0.135），模型在 1.39 前用 2025 均值、1.5 起用 AEDC，并在 1.39–1.5 线性过渡；这是已知数据冲突，不应当作单一连续实验曲线引用。

### 9.6 仍缺数据（第四轮更新）

1. HB-2：M 10.1–20 的 CNα 与 CP 表格化仍缺（M 1.5–10.1 已满足 Fig. 15 读图精度；M 16.5/18–20 仅前体 CAf）。
2. Apollo CM：M 0.5–2.0 数值表仍缺（M 2.08–20.42 表 III 已清洗 141 行）。
3. 法向平板：超声速 Cd–Mach 数值表未找到；方块已有 M 0.8–3.8（读图）与 M 5（CFD）。
4. 锥体：尖锥 d/D=0 的 8 个半角 M 0–5 前体阻力已数字化（`cone_foredrag_tn_d3088_fig13.csv`，读数容差 ±0.02）；仍缺 M 5–8、钝头 d/D=0.4/0.8 的表格化、以及更低/更高半角的原始曲线。
5. 球体：M 0.3–6 已给出高 Re 表（TN D-8120 + TN D-5600 读图 + Hodges 均值）；M 6–10 与更高精度原始表（Bailey & Hiatt 1972 / AEDC-TR-70-291）未录入。

### 9.7 第五轮补充与核查记录（2026-12-28 续）

- **Apollo CM 表 III 扩充**：修正 OCR 解析对前导 `+` 号与低 Re（VKF-F Re_d 可低至 0.3×10³、VKF-L 0.2×10³）的支持，CSV 由 122 行增至 **141 行**：新增 VKF-F M 17.81–20.42（如 M 17.81、Re_d=11.6k：α=170°、-CA=1.507、CN=0.0640、Cm=-0.0257、L/D=0.1282）与 VKF-L M 9.37/10.15（低密度，如 M 10.15、Re_d=0.31k：α=155°、-CA=1.520、CN=0.310、Cm=+0.0059、L/D=0.2396）。VKF-L 低 Re 下 CN 明显增大（粘性/稀薄效应）。
- **Apollo CM 低 Mach 数据源定位**：NASA TN D-3890（1967）Fig. 5（Ames UPWT，M 0.7–3.40，无突出物 Apollo CM 的 Cm apex/c.g.、CN、CA、CL、CD，分 M 0.7–1.35 与 1.55–3.40 两页）与 Fig. 7（NAA-TWT，M 0.2–3.5）为连续曲线图版；NASA TM X-604（Pearson 1961，M 0.30–1.20）与 TM X-603 未在 NTRS 检索到（当时标注为内部/受限报告），因此 M 0.5–2.0 仍需从 TN D-3890/D-4688 图版数字化；AS-202 实飞 L/D（M 6→1.35 约 0.31→±12%）见 §6。
- **锥体 TN D-3088 数字化尝试**：已渲染 300 dpi 全页（`d3088_fig13_300.png`、`d3088_fig14_300.png`）并尝试按网格投影自动扫描各 Mach 竖线上的曲线簇。扫描能识别 8 条曲线的相对次序（50/40/30/25/20/15/13.3/10°），但扫描件局部倾斜/文字与符号（空心圆、方块、三角）叠加使自动读数不稳定（±0.03–0.05），且 10°/13.3°/15°/20° 在跨声速段曲线相互靠近，角度归属需人工核对。本轮**未写入 CSV**；图版与脚本中间结果保留在临时目录，下一轮改用手工标定或更高分辨率逐段数字化后再录入。（后续同日已按 §9.5 完成 Fig. 13 局部网格标定 + 逐曲线校核的 CSV，标称 ±0.02。）
- **其他已核查但未取得全文/数据的来源**：
  - Bailey & Hiatt 1972（AIAA J 10(11):1436–1440）与 AEDC-TR-70-291（DTIC AD721208，1971，98 页）——付费/受限，未获取；其高 Re 极限值已通过 TN D-8120 表 III 间接覆盖 M 0.1–2.0。
  - MDPI 2025（Damljanović et al., *Aerospace* 12(2):131）Fig. 8–11 的 HB-2 参考数据汇总仅到 M≈4.5，未提供 M>10 的 CNα/CP；HB-2 M 10.1–20 仍缺。
  - Seltner, Willems, Gülhan 2019（立方体自由飞，DLR H2K，doi:10.2514/1.A34345）：DLR eLib 预印本仅内网可见（129273），未获取；M=5 已有 Rees & Bruce 2021 CFD 点。
  - Sandia SC-R-64-1311（锥体数据汇编，UNT 数字图书馆）下载返回 403，未获取。
  - Hoerner *Fluid-Dynamic Drag* 扫描 PDF 已下载（无 OCR 文本层），法向平板 M 分辨数据未能提取；常规值 1.17/1.28 仍未找到超声速原始表。
  - NASA TN D-3088 正文确认试验矩阵（4 个锥角族 10°/13.3°/25°/50° × d/D=0/0.4/0.8，M 0.5–5.0，14×14 in MSFC 风洞与 7×7 in 超声速风洞），图 13–17 给出 CDf、底阻与 CNα 图版。
- **第六轮续查（同日）**：
  - 锥体自动读数第二轮：把网格线检测改为局部水平网格（阈值/邻域加宽）并在每个 Mach 取多条列合并，0.5–2.5 区间可稳定读出 4–8 条曲线簇，但 3.0 以上细线漏检、50° 曲线与顶框/注释线混淆，且 10°/13.3°/15°/20° 曲线在跨声速段贴近；仍**未写入 CSV**，避免不可靠数据。图版与中间脚本保留在临时目录（`d3088_fig13_300.png`、`d3088_fig14_300.png` 同样图版）。
  - 交叉核对提示：AEDC-TDR-64-137 Fig. 15a 读出的 HB-2 CNα 在 M 1.5 为 0.0795/deg（4.56/rad），而 Damljanović et al. 2025（MDPI）Fig. 11 中 AEDC VKF 序列在 M≈1.5–2 约为 5.0–5.1/rad（0.087–0.089/deg）；两处均为图版读数，差异可能来自所选模型/天平与读图，使用 `hb2_mach_effects_aedc_tdr64_137.csv` 时 M 1.5–2 建议给 ±10% 不确定度。MDPI Fig. 10/11 仅到 M 4.5，仍不能补 M>10。
  - Apollo CM：确认 NASA TN D-3890 PDF 共 108 页，Fig. 5（p.29–40）、Fig. 7（p.41–48）为图版；低 Mach M 0.5–2.0 表格化需从这些页手工/半自动数字化，尚无现成数值表。NASA TM X-604/TM X-603 在 NTRS 无条目。
  - 结论：本轮（第五/六轮）新增可交付数据为 Apollo CM 表 III 扩充（141 行）；其余缺口按上表保留。

### 9.8 2026-12-28 模型使用记录：Sphere/Cube 表与部件一致性

- `SphereCdTable`（34 节点）与 `CubeCdTable`（11 节点）已内嵌于 `CosmVesselAero.cpp`，分别由 `sphere_highre_0.3_6.csv`（TN D-8120 表 III M 0.3–2.0 + TN D-5600 图 6 M>2 读图；低 Mach 0.10–0.25 另取自 `sphere_tn_d8120_continuum.csv`）与 `cube_supersonic_iop_2020.csv`（面面积列）+ `cube_m5_rees_2021.csv`（1.620–1.623，表取 1.62）+ Holmes 2004 亚声速随机平均 1.16 驱动；逐点核对见 `CosmFoundry.AeroValidation.ShapeDragTables`（球体高/低 Mach 全表与 CSV 最大偏差 0.0049，Cube IOP 行 0.00000、Rees 差 0.003）。
- 已知散差处理：TN D-5600 M1.9 的 1.02 与 TN D-8120 的 0.94 相差 0.08，表在 M≤2.0 取 TN D-8120 并在 M≥2.3 接 TN D-5600；Hodges M4.0 的 0.914 是单点比较值，模型在 3.96–4.63 间线性插值得 0.909。
- 同步修正的部件分派（`AeroShape=Cone` 的发动机/伞包/圆台不再误用尖锥查表；尖锥/球体侧投影面积改用真实轮廓；尖锥 SideCd 0.40→0.80 等效真实三角形口径）记录于 `AERO_VALIDATION.md` §4.4.1c 与 `Docs/Verification/PART_MODEL_CONSISTENCY_2026-12-28.md`。
- 尚未表化：Cylinder 横向 Cd(M)（TN 2941/RM L54A14 无表格）、钝头锥 Fig. 14/15、法向平板超声速表；上述缺口继续保留，不用拟合值冒充测试数据。

### 9.9 2026-12-28 模型使用记录：Apollo CM 防热盾迎风阻力表（第五轮）

- 新文件 `Tools/AeroReferenceData/apollo_cm_cd_shield_forward_tn_d3890.csv`：干净 Apollo CM（无突出物）防热盾迎风 α≈170°–185° 平台 CD，参考面积 πD²/4，12 个 Mach 节点：
  - M 0.2、0.4 取 NASA TN D-3890（Hillje 1967，NTRS 19670010564）Fig. 6(f)（NAA-TWT，M0.2–3.5）：0.84、0.88；
  - M 0.7–3.4 取同报告 Fig. 5(k)/(l)（Ames UPWT，M0.7–3.4）：1.01、1.10、1.30、1.30、1.39、1.23、1.47、1.48、1.47、1.44。
  - 读图方法：300 dpi 旋正扫描页（PDF 页 47/48/54），按行/列投影标定重零线（每 Mach 行偏移 0.5 CD）、网格（≈371/373/346.5 px 每 CD）与 α（≈9.31 px/°），形态学去网格后取 α 165°–190° 平台符号连通域中心；容差 **±0.03**。
  - 已知散差：M0.7 Ames 1.01 对 NAA-TWT 0.98（3%）；M1.2 Ames 1.30 对 NAA-TWT 约 1.05（约 20%，模型采用较高 Re 的 Ames 值）；Fig. 5(l) 的 M1.35→1.55→2.0 为 1.39→1.23→1.47 非单调，保留原读数。
- M≥4 续接 `apollo_cm_aedc_tr67_238_tableIII.csv`：α 168°–181° 的 VKF-A/B/C/F 行按 Mach 分箱均值（排除低密度 VKF-L M10.15 的 1.77 离群行）：M2.08 1.466、M2.98 1.509、M4.0 1.470、M5.92 1.452、M7.9 1.456、M11.8 1.45、M14.8 1.45、M17.8–20.3 1.44–1.51；M19.83 α=180 单行 1.472。模型表节点 M4.0 1.47、M6 1.45、M8 1.46、M12 1.45、M15 1.45、M20 1.47，端点 M<0.2 夹 0.84、M>20 夹 1.47。
- 测试 `CosmFoundry.AeroValidation.ApolloShield` 核对 12 个 TN D-3890 节点（±0.002）、端点/跨声速值（M1.1 1.30、M0.3 0.86）、前飞 0.72×MachCd 与 Table III 17 个 Mach 分箱（最大差 0.046，容差 0.07；α=180 行 1.472 对模型 1.469）。
- 缺口：TN D-3890/D-4185 的配平 α≈160°–162°、L/D≈0.27–0.31 需要非对称/背壳升力，本对称浅球冠模型不复现（仅保留恢复力矩与阻尼）；浅球冠本体与 M<0.2 的独立阻力数据未找到；NAA-TWT 的 M1.2 数据点与 Ames 差 20%，仅作散差记录不参与节点。

### 9.10 2026-12-29 离线管线与生成的降阶表（Phase 4）

- 管线：`Tools/AeroCfd/aero_cfd_pipeline.py`（纯 Python 标准库）；`generate` 写入 `Tools/AeroReferenceData/generated/`，`validate` 核对公式/表/风洞参考/SU2 矩阵，`su2 --generate-configs` 写 12 类规范算例的 SU2 `.cfg` 模板（165 个，含 boundary marker；本机已找到 SU2 v8.6.0 并用 `smoke_cylinder2d.py`/`smoke_sphere3d.py` 完成最小烟测与性能基准，`--run` 在缺网格时返回 4 并列出缺失文件，不伪造结果）。详见 [AeroCfd README](../../Tools/AeroCfd/README.md) 与 [SU2 烟测记录](../Verification/AERO_CFD_SU2_SMOKE_2026-12-29.md)。
- `generated/cylinder_crossflow_modnewtonian.csv`：20 个 Mach 节点（M 1.0–20.0），`mach,cp_max,cd_cross_newtonian`；`cp_max` 为 NACA Report 1135（γ=1.4）正激波后总压系数（M1 1.2756 / M5 1.8088 / M100 1.8393），`cd_cross_newtonian=(2/3)cp_max`（迎风半圆积分，参考 D·L）。来源为公开公式解析计算而非风洞/CFD 读数；运行时 `CosmVesselAero.cpp` 在 M1.0→1.8 平滑混入该值，`CosmFoundry.AeroValidation.LocalPressureModel` 在 M≥1.8 逐行核对（容差 0.001，含无升力校验）。
- `generated/flat_plate_normal_modnewtonian.csv`：同一 20 个 Mach 节点的法向平板 `cd_normal_plate=Cp_max(M)`（Newtonian 解析），作为 Phase 3/4 钝面/平板对照候选，尚未接入运行时。
- `generated/wing_vlm_cl_alpha_incompressible.csv`：自写矩形翼马蹄涡 VLM（24 展向条带、1/4 弦束缚涡 + 3/4 弦配置点、远尾涡 60c）对 AR 1/1.5/2/2.309/3/4/6 的升力线斜率，对照 Helmbold 近似（最大偏差 5.36%）、Prandtl `2πAR/(AR+2)` 与自写 VLM 值；属离线面板求解，不是风洞实验数据，供 Phase 3 翼面/下洗标定。
- `generated/provenance.json`：记录生成器、`method=modified Newtonian + horseshoe VLM`、`kind=reduced-order offline engineering data, NOT full RANS/LES CFD`、γ=1.4 与各表容差。
- `cfd/`（2026-12-29 追加，供 Aero Lab / Aero Monitor 的离线 CFD 参考视图）：`cylinder_m03.cfd.json`（SU2 v8.6.0 RANS SST，M0.30，16384 四边形 O 网格 128×128，远场 15D，ROE MUSCL CFL5，3000 步非定常涡脱落快照，CD=0.365，Cp −2.223…+0.999，场 Mach 0.003…0.544）与 `cylinder_m2.cfd.json`（同网格，M2.00，AUSM MUSCL CFL2，8000 步，CD=1.4719（末 2000 步 1.47±0.03），Cp −0.345…+1.742，场 Mach 0.110…3.740）。由 `Tools/AeroCfd/export_cfd_view.py` 从 SU2 `surface.csv`/`vol_solution.vtk`/`history.csv` 后处理生成（格式 `cosmfoundry.cfd.view.v1`：73×65 场网格含 NaN 机身掩码、128 表面点、5–6 条 Mach 等值线、水平切线 Mach 与 CD–迭代曲线）；是粗网格有限迭代的工程可视化参考，**不是网格收敛/风洞验证数据**，来源与限制见 `Docs/Verification/AERO_CFD_VIEW_2026-12-29.md`。
- SU2 算例矩阵 `Tools/AeroCfd/su2/cases.json`：12 类规范原形/代表装配（圆柱横流、法向平板、TN D-3088 钝头锥 d/D=0.4/0.8、球、方块、Apollo 浅球冠/完整返回舱、AGARD-B 三角翼、串联圆柱、并联助推器、翼身干扰），含 Mach/攻角列表、参考面积/长度、网格拓扑说明；网格须按 `mesh` 字段外部生成，不随仓库提交，也不以未运行结果冒充数据。
- 缺口与计划：真实 SU2 网格运行/网格收敛、与风洞逐点对照、Cylinder 横向 Cd(M)（TN 2941/RM L54A14 无表格）、钝头锥 Fig. 14/15、法向平板实验表、方块 M6–10 与 Apollo 背壳/配平升力仍属 Phase 3/后续；本轮不以解析/估算值冒充实验数据。

## 10. 2026-12-31 第七轮：AGARD-B 超声速参考与 F-35A 公开包线资料

### 10.1 NACA TN 3300：AGARD-B 超声速数据（新增机器可读表）

- 来源：August F. Bromm, Jr., *Investigation of Lift, Drag, and Pitching Moment of a 60° Delta-Wing-Body Combination (AGARD Calibration Model B) in the Langley 9-Inch Supersonic Tunnel*, NACA TN 3300, September 1954（公有领域）。NTRS 记录号 `19930084038`；由于 NTRS 下载端点本机返回 403，实际下载使用 UNT Digital Library 的同一扫描件：https://digital.library.unt.edu/ark:/67531/metadc57292/m2/1/high_res_d/19930084038.pdf （19 页，1401×1673/150 dpi 渲染页用于读图）。
- 新文件 `Tools/AeroReferenceData/agardb_supersonic_tn3300_1954.csv`（3 行，M 1.62 / 1.94 / 2.41；空气，Re_L≈3.0×10⁶，干净模型，零底阻条件 `CDb=0`，力矩参考点 50% MAC）：

| M | CLα (1/rad) | CLα (1/deg) | CD0（前体，零底阻） | K = ΔCD/CL² | (L/D)max | xcp/D（自机头） |
|---:|---:|---:|---:|---:|---:|---:|
| 1.62 | 2.64 | 0.0460 | 0.0255 | 0.35 | 4.85 | 5.70 |
| 1.94 | 2.35 | 0.0410 | 0.0238 | 0.46 | 4.75 | 5.65 |
| 2.41 | 1.95 | 0.0340 | 0.0235 | 0.62 | 4.20 | 5.45 |

- 读图来源：CLα 与 Cmα 取 Fig. 4（M=1.62/1.94/2.41 的干净模型空心圆，CLα 纵轴 0–0.08/deg）；CD0 取 Fig. 9 零升阻力曲线（干净模型 M1.62≈0.0255、M1.94≈0.0235、M2.41≈0.0233）；K 取 Fig. 8 的 ΔCD/CL² 曲线（拟合 α≈±6° 内的 CD–CL² 斜率）；(L/D)max 取 Fig. 7；xcp 取 Fig. 5（以机头为原点、机身直径 D 为单位，8.5D 长机身）。图 3(a)/(b)/(c) 的 CL/CD/Cm–α 扫描曲线用于交叉核对（M1.62 CL 在 2°≈0.09、6°≈0.27；M1.94 在 2°≈0.08、6°≈0.23；CD 低谷与 CD0 读图一致）。
- 标称不确定度（300 dpi 扫描 + 图版读数）：CLα ±0.03/rad、CD0 ±0.002、K ±0.02、(L/D)max ±0.10、xcp ±0.10D。这是图版数字化值，不是报告表格值；不得把它当作比 ±0.02 更精确的实验表。原报告精度声明：CL ±0.0004、CD ±0.001、CDb ±0.002、Cm ±0.0005、α ±0.1°、M ±0.01。
- 与已有 `agardb_transonic_2020.csv` 的关系：同一 AGARD-B 标模（60° 三角翼、4% 双凸翼型、8.5D 旋成体）在 M 0.70–1.20 的六风洞平均表 + M 1.62/1.94/2.41 的 Langley 9 英寸超声速风洞数据，覆盖亚/跨/超声速；注意口径差异：TN 3300 的 `CD` 是零底阻前体阻力（实测底压修正），与 2020 表的 “forebody drag = 总阻力 − 由底压换算的底阻” 口径一致；TN 3300 表中 K 按 `CD–CL²` 斜率拟合，已包含该模型的全部升致阻力（含黏性/横流贡献），不只是涡诱导阻力。
- 用途：`CosmFoundry.AeroValidation.AgardBSupersonic` 用生产 `WingForce`/`BodyForce` 重建 AGARD-B 标模，逐 Mach 核对 CLα、K、CD0、最佳 L/D 和 CLα 衰减（M1.62→2.41 的 0.739 倍）及 K 增长（1.77 倍）。模型修订（2026-12-31）依据：`WingForce` 的超声速升力斜率衰减 `1−0.088(M−1.2)²` 与升致阻力下限 `K_sup=0.20√(M²−1)`；F-35A 分布部件模型使用同一升力斜率衰减散度思路，但采用全 Ackeret 平板下限 `0.25√(M²−1)`（因机翼部件在附着流没有横流阻力项）。

### 10.2 公开 F-35A 包线/性能资料（背景与边界条件，不作逐点系数拟合）

- **Lockheed Martin F-35A 规格页**（官方公开 PDF，2019-09 版）：https://www.lockheedmartin.com/content/dam/lockheed-martin/aero/documents/F-35/f35A.pdf — 长度 15.7 m、翼展 10.7 m、机翼面积 42.7 m²、最大速度 Mach 1.6；与目录 `f35a` 几何/面积一致。
- **DOT&E FY2012 F-35 JSF 年度报告**（公开 PDF）：https://www.dote.osd.mil/Portals/97/pub/reports/FY2012/dod/2012f35jsf.pdf — F-35A 试飞于 2012-03 达到 700 KCAS / Mach 1.6、2012-11 达到 50,000 ft 设计升限；同报告记录 0.8→1.2 Mach 加速指标由 55 s 放宽到 63 s（+8 s）。这只用于包线边界（最高 Mach、升限）与后续加速/推力标定背景，本轮不据此改发动机模型。
- **AIAA 2018-3679《F-35 Aerodynamic Performance Verification》**（公开批准发布号 JSF18-500；公开托管副本 https://www.aibslong.com/uploads/files/F-35%E8%B5%84%E6%96%99.pdf ，DOI 10.2514/6.2018-3679）：约 50,000 小时风洞试验（15 个模型、23 座风洞）；飞行试验在 36,089 ft、M0.85 得到干净构型升力曲线/阻力极曲线（Fig. 11–12），并用 250→450 microinch 表面粗糙度修正与 0.0005 CD（1 drag count）量级评估数据库；文中未公开可直接用于表格拟合的超声速逐点 F-35A 系数。
- **Virginia Tech / W. H. Mason 公开 F-35 设计分析讲义**（https://archive.aoe.vt.edu/mason/Mason_f/F35ASpr11.pdf 等）：给出 AR≈2.68、最大速度 M1.6、非超巡；其 CD0/L/Dmax 为概念设计估算而非官方试验数据，仅用于交叉核对量级（不作为标定来源）。
- 结论与缺口：F-35A 的公开超声速风洞/CFD 逐点部件系数仍不可得；本轮不编造 F-35A 专用超声速表。超声速升力面衰减和升致阻力采用 TN 3300 AGARD-B 公开实验标定，F-35A 仅沿用其形状（升力斜率衰减由现有 F-35A `AircraftLiftMachFactor` 表控制，超声速升致阻力用全 Ackeret 下限），并以公开包线（Mach 1.6、实用升限 15–17 km）做合理性边界。后续若取得公开的 F-35A 超声速风洞/CFD 数据，应新增独立 CSV 并逐点校核，而不是改写成看似来自 F-35A 的拟合表。
