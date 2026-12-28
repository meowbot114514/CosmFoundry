# AeroCfd 离线管线验证（2026-12-29）

工具：`Tools/AeroCfd/aero_cfd_pipeline.py`（Python 3.12.10，纯标准库）。本记录对应 Phase 4 的离线降阶层与 SU2 配置矩阵；当前机器未安装 `SU2_CFD`/`gmsh`，因此没有真实 RANS 输出，也没有伪造的 CFD 结果。

## 1. 执行命令

```powershell
python -X utf8 Tools\AeroCfd\aero_cfd_pipeline.py generate
python -X utf8 Tools\AeroCfd\aero_cfd_pipeline.py validate
python -X utf8 Tools\AeroCfd\aero_cfd_pipeline.py su2 --generate-configs --out "$env:TEMP\opencode\su2cfg"
python -X utf8 Tools\AeroCfd\aero_cfd_pipeline.py su2 --run --out "$env:TEMP\opencode\su2cfg"   # 预期无求解器退出码 3
```

## 2. 生成产物（`Tools/AeroReferenceData/generated/`）

- `cylinder_crossflow_modnewtonian.csv`：20 行（M 1.0–20.0：1.0/1.1/1.17/1.2/1.3/1.4/1.5/1.6/1.8/2.0/2.5/3.0/4.0/5.0/6.0/8.0/10.0/12.0/15.0/20.0），列 `mach,cp_max,cd_cross_newtonian`。M1 `Cp_max=1.275613`、`Cd_cross=0.850409`；M5 `1.808799/1.205866`；M20 `1.837367/1.224911`。
- `flat_plate_normal_modnewtonian.csv`：同 20 Mach 节点，`cd_normal_plate = Cp_max(M)`。
- `wing_vlm_cl_alpha_incompressible.csv`：7 个展弦比，24 条带马蹄 VLM：AR1 `1.48383`（Helmbold 1.48326，+0.04%）、AR2 `2.50913`（2.60258，−3.59%）、AR2.3094 `2.75014`（2.87047，−4.19%）、AR4 `3.67490`（3.88322，−5.36%）、AR6 `4.29456`（4.52866，−5.17%）；同时记录 Prandtl `2πAR/(AR+2)` 对比。最大对 Helmbold 偏差 5.36%。
- `provenance.json`：生成器、方法 `modified Newtonian local-inclination pressure (gamma=1.4) + horseshoe VLM`、`kind=reduced-order offline engineering data, NOT full RANS/LES CFD`、γ=1.4、容差说明。

## 3. `validate` 结果（全部 PASS）

```text
[PASS] Cp_max M5 ~ 1.8088 (NACA 1135 gamma=1.4)  (1.8088)
[PASS] Cp_max M100 -> 1.8393  (1.8393)
[PASS] Cp_max M1 ~ 1.2756  (1.2756)
[PASS] cylinder crossflow limit 2/3*1.8393 = 1.2262
[PASS] cylinder CSV has 20 Mach rows  (20)
[PASS] crossflow Cd increases with Mach (M1..M20)
[PASS] cylinder CSV matches formula (<1e-6)  (max err 4.79e-07)
[PASS] VLM CSV has 7 aspect ratios  (7)
[PASS] VLM CL_alpha close to Helmbold finite-wing estimate (<8%)  (max dev 5.36%)
[PASS] VLM CL_alpha increases with AR
[PASS] reference hb2_transonic_2025.csv: 32 rows, column CA0  (rows=32 col=True)
[PASS] reference agardb_transonic_2020.csv: 146 rows, column coefficient  (rows=146 col=True)
[PASS] reference apollo_cm_cd_shield_forward_tn_d3890.csv: 12 rows, column cd  (rows=12 col=True)
[PASS] reference cone_foredrag_tn_d3088_fig13.csv: 22 rows, column cd_10  (rows=22 col=True)
[PASS] reference sphere_highre_0.3_6.csv: 32 rows, column mach  (rows=32 col=True)
[PASS] SU2 case matrix has >= 8 canonical cases  (12)
VALIDATION PASSED
```

## 4. SU2 配置矩阵

- `Tools/AeroCfd/su2/cases.json` 定义 12 个规范原形/代表装配（含 Mach 列表、攻角、参考面积/长度与网格拓扑说明）：`cylinder_crossflow, flat_plate_normal, blunt_cone_d04, blunt_cone_d08, sphere, box, apollo_shield_only, apollo_cm_full, wing_agardb, tandem_cylinders, parallel_boosters, wing_body_interference`。
- `su2 --generate-configs` 实际写出 **165** 个 `.cfg` 模板（RANS SST、Roe+MUSCL、3000 迭代，引用 `mesh_<case>.su2`）；这些模板仅作外部网格/Fluent/SU2 准备的起点，未生成网格、未运行。
- 当前环境无 `SU2_CFD`：`--run` 按设计输出安装提示并返回退出码 3；未来接入 SU2 后可直接按 `cases.json` 生成网格并做网格收敛/风洞对照，再用 `validate` 扩展检查。

## 5. 运行时联动

- C++ `CosmVesselAero.cpp` 的 `ModifiedNewtonianCpMax`/`SideCdAt` 与 `generated/cylinder_crossflow_modnewtonian.csv` 同源；`CosmFoundry.AeroValidation.LocalPressureModel`（`Saved/Logs/Tests-20261229-045536.log` 中通过）读取 CSV，对 M≥1.8 的每个节点探测生产 Cylinder 纯横流 Cd，误差 <0.001。
- 风洞参考数据只读核对行数/表头，来源与许可见 [AERO_REFERENCE_DATA.md](../Design/AERO_REFERENCE_DATA.md) §9.10 与 `Tools/AeroReferenceData/README.md`。
