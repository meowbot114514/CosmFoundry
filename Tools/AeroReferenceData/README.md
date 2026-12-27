# AeroReferenceData

气动校核用参考数据（机器可读 CSV）。来源、许可与使用说明见 [气动参考数据补充清单](../../Docs/Design/AERO_REFERENCE_DATA.md)。

| 文件 | 内容 | 来源 |
|---|---|---|
| `hb2_transonic_2025.csv` | HB-2 标准模型跨声速零攻角数据（32 行）：`model_diameter_mm, balance, mach, CA0, CAf0, Cpb0, CNalpha`（`CNalpha` 单位 1/rad） | Damljanović et al., *Aerospace* 2025, 12(2), 131，原表 4–5；CC BY 4.0；doi:10.3390/aerospace12020131 |
| `agardb_transonic_2020.csv` | AGARD-B 标模跨声速平均系数（146 行）：`table, coefficient, mach, alpha_deg, average, std_dev, overall_std_dev`（表 2–10：M 0.77/1.0/1.17，α −2°…12°；表 11：零升前体阻力 vs M 0.70–1.20） | Damljanović et al., *FME Transactions* 48(4), 2020, 761–769，原表 2–11；开放获取；doi:10.5937/fme2004761D |
| `sphere_drag_reference.csv` | 球体 Cd：NOLTR 72-34 表 I（M 0.1–4.0，Re 200–10000，142 行）与 TN D-5600 图 6 高 Re 近似点（4 行） | NTRS 19720017345 / 19700007440（NASA/NACA 公开资料） |
| `sphere_tn_d8120_continuum.csv` | 球体高 Re 连续流 `CD,C`(M)（M 0.1–2.0，29 行） | NASA TN D-8120（Walsh 1976）表 III；NTRS 19760010241 |
| `cube_supersonic_iop_2020.csv` | 方块碎片 M 0.8–3.8 阻力（9 行，图 5 读图近似；等体积球截面口径 + ×1.209 面面积换算） | Gerasimov et al., IOP Conf. Ser. MSE 896 (2020) 012127；CC BY 3.0 |

注意：`sphere_drag_reference.csv` 中 NOLTR 表由 OCR 转录，Re=600 M=1.4 与 Re=1000 M=3.2 两处 OCR 异常按趋势恢复为 1.122 / 1.140；TN D-5600 点、`cube_supersonic_iop_2020.csv` 为读图近似值；AGARD-B 数值为 PDF 文本抽取并已核对行数（每表 15 行，表 11 为 11 行）。使用前请对照原报告。第三轮追加的 Apollo CM 数值表（AEDC-TR-67-238 表 III）与锥体资料见 `Docs/Design/AERO_REFERENCE_DATA.md` §8。
