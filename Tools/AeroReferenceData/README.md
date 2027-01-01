# AeroReferenceData

气动校核用参考数据（机器可读 CSV）。来源、许可与使用说明见 [气动参考数据补充清单](../../Docs/Design/AERO_REFERENCE_DATA.md)。

| 文件 | 内容 | 来源 |
|---|---|---|
| `hb2_transonic_2025.csv` | HB-2 标准模型跨声速零攻角数据（32 行）：`model_diameter_mm, balance, mach, CA0, CAf0, Cpb0, CNalpha`（`CNalpha` 单位 1/rad） | Damljanović et al., *Aerospace* 2025, 12(2), 131，原表 4–5；CC BY 4.0；doi:10.3390/aerospace12020131 |
| `agardb_transonic_2020.csv` | AGARD-B 标模跨声速平均系数（146 行）：`table, coefficient, mach, alpha_deg, average, std_dev, overall_std_dev`（表 2–10：M 0.77/1.0/1.17，α −2°…12°；表 11：零升前体阻力 vs M 0.70–1.20，Mach 在 `mach` 列、`alpha_deg` 空；"forebody drag" = 总阻力减底阻，含机翼） | Damljanović et al., *FME Transactions* 48(4), 2020, 761–769，原表 2–11；开放获取；doi:10.5937/fme2004761D |
| `agardb_supersonic_tn3300_1954.csv` | AGARD-B 60° 三角翼-体标模超声速参考（3 行，M 1.62/1.94/2.41：`CL_alpha_per_rad`、`CL_alpha_per_deg`、`CD0_forebody`、`K_lift_drag`=ΔCD/CL²、`LD_max`、`xcp_over_D`） | NACA TN 3300（Bromm 1954）Fig. 4/5/7/8/9，UNT Digital Library 数字化 PDF/NTRS 19930084038；公有领域；图版读数容差见文件头 |
| `sphere_drag_reference.csv` | 球体 Cd：NOLTR 72-34 表 I（M 0.1–4.0，Re 200–10000，142 行）与 TN D-5600 图 6 高 Re 近似点（4 行） | NTRS 19720017345 / 19700007440（NASA/NACA 公开资料） |
| `sphere_tn_d8120_continuum.csv` | 球体高 Re 连续流 `CD,C`(M)（M 0.1–2.0，29 行） | NASA TN D-8120（Walsh 1976）表 III；NTRS 19760010241 |
| `cube_supersonic_iop_2020.csv` | 方块碎片 M 0.8–3.8 阻力（9 行，图 5 读图近似；等体积球截面口径 + ×1.209 面面积换算） | Gerasimov et al., IOP Conf. Ser. MSE 896 (2020) 012127；CC BY 3.0 |
| `hb2_mach_effects_aedc_tdr64_137.csv` | HB-2 M 1.5–10.1 马赫效应（CNα、xcp/l、CAf、CAb，Fig. 15 读图近似）与 M 16.5/18.1–19.8 前体轴力（Fig. 12b） | Gray 1964, AEDC-TDR-64-137（DTIC AD0602769）；archive.org/details/DTIC_AD0602769 |
| `apollo_cm_aedc_tr67_238_tableIII.csv` | Apollo CM 表 III OCR 清洗 141 行（M 2.08–20.42，α 150°–180.6°，-CA/CN/Cm/L/D，VKF-A/B/C/F/L） | Griffith & Boylan 1968, AEDC-TR-67-238 Table III（DTIC AD0666927）；archive.org/details/DTIC_AD0666927 |
| `sphere_highre_0.3_6.csv` | 球体高 Re/连续流 Cd M 0.3–6+（TN D-8120 表 III 精确值 + TN D-5600 图 6 读图 + Hodges 1957 M 4–10 均值 0.914）；**驱动模型 `SphereCdTable`**（M>2 接 TN D-5600） | NTRS 19760010241 / 19700007440；Hodges 1957 |
| `cube_m5_rees_2021.csv` | M=5、5° 入射立方体 CFD CD≈1.62、CL≈0.062（面面积口径，Re_L 79.5k–148k）；与 IOP 2020 一起**驱动模型 `CubeCdTable`** M5 端点 1.62 | Rees & Bruce 2021, Acta Astronautica 183:75–88, Table 5 |
| `cone_foredrag_tn_d3088_fig13.csv` | 尖锥（d/D=0）前体阻力 `CDf = CDt - CDb`（含波阻+摩阻，基于底径面积 πD²/4）：ε=10/13.3/15/20/25/30/40/50°，M 0–5 共 22×8 点（图 13 数字化，读数容差 ±0.02；M<0.5 与 M>4.75–5 沿曲线平滑外推） | NASA TN D-3088（Owens 1965）Fig. 13；NTRS 19660002849，公有领域 |
| `apollo_cm_cd_shield_forward_tn_d3890.csv` | Apollo CM 干净构型防热盾迎风（α≈170°–185°）CD 12 点，M 0.2–3.4（M0.2/0.4 取 Fig. 6(f) NAA-TWT，M0.7–3.4 取 Fig. 5(k)/(l) Ames UPWT；图版数字化，读数容差 ±0.03）；**驱动模型 `ShieldCdTable` M<4 节点**，M≥4 由 `apollo_cm_aedc_tr67_238_tableIII.csv` 续接 | NASA TN D-3890（Hillje 1967）Fig. 5(k)/(l)、Fig. 6(f)；NTRS 19670010564，公有领域 |

2026-12-31 追加 `agardb_supersonic_tn3300_1954.csv`（NACA TN 3300 的 M 1.62/1.94/2.41 图版读数）：跨声速 AGARD-B 表提供 M 0.70–1.20 的升力/阻力/力矩，超声速表补充同一标模的 `CL_alpha(M)`、零升阻力、升致阻力 `K=ΔCD/CL²`、`(L/D)max` 与压心，用于离线校准和 `CosmFoundry.AeroValidation.AgardBSupersonic` 逐点核对。HB-2、AGARD-B、球/方块/锥/防热盾与 Apollo 表保持不变。

注意：`sphere_drag_reference.csv` 中 NOLTR 表由 OCR 转录，Re=600 M=1.4 与 Re=1000 M=3.2 两处 OCR 异常按趋势恢复为 1.122 / 1.140；TN D-5600 点、`cube_supersonic_iop_2020.csv`、`hb2_mach_effects_aedc_tdr64_137.csv`、`apollo_cm_aedc_tr67_238_tableIII.csv` 与 `cone_foredrag_tn_d3088_fig13.csv` 为读图近似或 OCR 清洗结果（容差/缺口见各文件头注与 `Docs/Design/AERO_REFERENCE_DATA.md` §9）；AGARD-B 数值为 PDF 文本抽取并已核对行数（每表 15 行，表 11 为 11 行；2026-12-28 修正表 11 的 `mach`/`alpha_deg` 列错位，数值未改）。使用前请对照原报告。`CosmVesselAero.cpp` 内嵌的 `ConeForedragTable`、`BaseCpbTable`、`SphereCdTable`、`CubeCdTable`、`ShieldCdTable` 与本目录 CSV 同步，由 `CosmFoundry.AeroValidation.ConeForedrag` / `ShapeDragTables` / `ApolloShield` 逐点核对；模型缺口与数据冲突见 `Docs/Design/AERO_VALIDATION.md` §4.4.1b–d。

## `generated/`（2026-12-29，离线管线产出）

`Tools/AeroCfd/aero_cfd_pipeline.py generate` 生成的确定性降阶表（来源/方法/容差见 `generated/provenance.json` 与 [AeroCfd README](../../Tools/AeroCfd/README.md)），**不是风洞实验或 RANS/LES CFD 输出**：

| 文件 | 内容 | 用途 |
|---|---|---|
| `generated/cylinder_crossflow_modnewtonian.csv` | 修正牛顿圆柱横流 `Cp_max(M)` 与 `Cd_cross=(2/3)Cp_max`（M 1.0–20.0，20 节点，NACA 1135 正激波总压公式） | Phase 1 运行时 `SideCdAt` 高 Mach 横流混合的逐点核对（`LocalPressureModel`） |
| `generated/flat_plate_normal_modnewtonian.csv` | 法向平板 Newtonian `Cd=Cp_max(M)`（M 1.0–20.0） | Phase 3/4 钝面/平板对照与未来查表候选 |
| `generated/wing_vlm_cl_alpha_incompressible.csv` | 矩形翼马蹄 VLM `CLα`（AR 1–6，24 条带）与 Helmbold/Prandtl 近似对比 | 离线 VLM 校核，Phase 3 翼面标定输入 |
