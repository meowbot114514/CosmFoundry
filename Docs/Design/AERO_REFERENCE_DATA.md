# 气动参考数据补充清单（2026-12-27）

> 配合[大气与气动拟真校核方案](AERO_VALIDATION.md)使用：本文件汇总 2026-12-27 第二轮检索得到的可用数据，重点补充"可落到表格/系数"的真实实验数据；机器可读副本放在 `Tools/AeroReferenceData/`。目前仍未改动 `Sphere/Cone/Cube` 的模型常量（第 3 项待更多数据综合后再做）。

## 1. 新增机器可读数据

| 文件 | 内容 | 来源/许可 |
|---|---|---|
| `Tools/AeroReferenceData/hb2_transonic_2025.csv` | HB-2 标准模型跨声速零攻角数据 32 行（75/100 mm 两模型 × 两套天平 × M 0.69–1.39） | Damljanović et al., *Aerospace* 2025, 12(2), 131，表 4–5；CC BY 4.0；https://doi.org/10.3390/aerospace12020131 |
| `Tools/AeroReferenceData/agardb_transonic_2020.csv` | AGARD-B 标模六风洞平均系数 146 行：阻力/升力/俯仰力矩 vs α（−2°…12°）@ M 0.77/1.0/1.17；零升前体阻力 vs Mach 0.70–1.20（含 ±1σ） | Damljanović et al., *FME Transactions* 48(4), 2020, 761–769，表 2–11；开放获取；https://doi.org/10.5937/fme2004761D |
| `Tools/AeroReferenceData/sphere_drag_reference.csv` | 球体 Cd：NOLTR 72-34 表 I（M 0.1–4.0 × Re 200/600/1000/4000/10000）与 TN D-5600 图 6 高 Re 近似点 | NTRS https://ntrs.nasa.gov/citations/19720017345 、https://ntrs.nasa.gov/citations/19700007440 |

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
| `Sphere`（0.45×MachCd） | NOLTR 表 I、TN D-5600、Miller & Bailey/开源关联式、TN D-2801 | 先建 Cd(Mach) 高 Re 表：M 0.3–0.9 约 0.4–0.5；M 1–1.4 跨声速峰约 0.9–1.0；M 2–10 约 0.87–1.0 |
| `Cone`（0.24/0.92×MachCd） | TN D-3088、TN D-2801 | 至少按 10°/25°/50° 三档给 Cd(M) 与前体/底部拆分 |
| `Cube`（0.85×MachCd） | Holmes 2004（已有）、TN 2941/圆柱（横流参考） | 亚声速 1.0–1.27；超声速仍需补方块或法向平板表格 |
| `Cylinder`/默认（0.72/0.68） | TN 2941、RM L54A14 | 横向阻力跨声速 1.2→1.9→超声速回落，M>4 近似常值 |
| `WingForce` + `BodyForce` | AGARD-B 表 2–11、L55D26、TN 3300、Arcas、RM-10 | 用 AGARD-B 表检验整机升力曲线/俯仰力矩量级（含 ±1σ 容差）；按锥/翼混合构型逐步推进 |
| `ShieldForce` | AS-202/AS-501 飞行 L/D、TN D-3890/5514 | 先校核配平 L/D≈0.27–0.31、α_total≈160° 的返回舱配平行为与压心偏移 |
| `Preview`（VAB 裕度） | HB-2 CNα≈4.7/rad（M 0.7–1.39）、HB-1/HB-2 参考汇总 | 用 HB-2 作为细长锥-柱构型的 CNα/CP 基准 |

## 8. 仍缺的数据（下一步检索/数字化方向）

1. 球体高 Re 连续流 M 0.3–6 的完整 Cd 表（Miller & Bailey 1979 原文或可数字化曲线）。
2. 锥体多锥角（10°/20°/30°/45°/60°）在空气介质中 M 0.5–8 的表格化 Cd 与 CNα。
3. 方块/法向平板的超声速 Cd（现只有亚声速与稀薄流资料）。
4. HB-2 超声速–高超声速（M 1.5–20）的表格化 CA0、CNα、CP（目前只有图 8–11 与 1963/1964 报告图）。
5. Apollo CM 连续流 M 0.5–20 的 CD/CN/Cm 数值表（现有为稳定性/压力/飞行 L/D 资料）。
