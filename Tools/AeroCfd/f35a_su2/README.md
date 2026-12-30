# F-35A 部件盒 SU2 CFD 验证流水线

对应报告：[Docs/Verification/F35A_SU2_AERO_VALIDATION_2026-12-30.md](../../../Docs/Verification/F35A_SU2_AERO_VALIDATION_2026-12-30.md)。

本目录保存 2026-12-30 SU2 验证用的脚本与汇总结果。原始网格、SU2 输出与日志体积大，留在临时工作区（`%TMP%\opencode\su2_f35`，可用环境变量重定向），可按下面步骤完整复现。

## 依赖

- SU2 8.6.0 win64-omp（`SU2_CFD.exe`；来自 `SU2_v8.6.0_win64-omp.zip`）
- Python 3.12：`numpy`、`matplotlib`、`gmsh==5.0.0`（PyPI wheel，内置 OpenCASCADE + HXT）
- 可选环境变量：
  - `SU2_CFD`：`SU2_CFD.exe` 路径
  - `SU2_F35_WORK`：工作区根（默认 `C:\Users\meowb\AppData\Local\Temp\opencode\su2_f35`）
  - `SU2_F35_CASES`：算例目录（默认 `%SU2_F35_WORK%\cases`）
  - `SU2_F35_ASSETS`：图表/CSV 输出目录（默认 `../assets`）

## 脚本

| 文件 | 作用 |
|---|---|
| `model_ref.py` | `AircraftComponentForce` / F-35A 17 部件表 / 大气参考的 Python 精确镜像（已用游戏内 `aircraft_components` 遥测列逐部件校验，误差 ≤ CSV 舍入） |
| `atmo_ref.py` | `CosmAtmosphere::Sample`（Foundry-1）镜像 |
| `geom.py` | 游戏部件系（+X 上/+Y 右/+Z 机头，CG=(0,0,-0.735)）→ SU2 系（x=-z, y=y, z=x，原点在 CG）变换 |
| `build_mesh.py` | gmsh 生成部件盒融合体 + 远场球，按到壁面距离加密，HXT 四面体，按三角形质心解析判定部件 marker，写 `.su2` + `.meta.txt`；`--half` 生成右半模（`symmetry` marker，用于整机/机身组 β=0） |
| `run_su2_case.py` | 写 `case.cfg`（Euler/Roe/MUSCL+Venkat/隐式，自适应 CFL≤15，`WRT_FORCES_BREAKDOWN=YES`），调用 SU2，解析 `history.csv` 与 `forces_breakdown.dat` 写 `result.json` |
| `run_batch.py` | 批量运行孤立机翼/平尾/垂尾/机身组工况 |
| `analyze.py` | 生成 `results/analysis_report.txt` 的全部对比表（整机网格收敛、AoA 扫描、侧滑、部件载荷逐项、孤立组） |
| `margins.py` / `su2_margins.py` | 复刻 `CosmVesselAero::StaticMargin` ±2° 探针（模型 / SU2） |
| `beta_compare.py` | 侧滑 ±5° 中心差分与航向裕度 |
| `make_assets.py` | 生成 `results/su2_f35a_cases.csv` 及 `F35A_SU2_*.png` 图 |

## 复现命令（在 `scripts/` 下）

```powershell
# 1) 网格（整机半模细网格；其余见报告 §2.1 的尺寸参数）
python -u build_mesh.py --components all --half --out "$env:SU2_F35_WORK\cases\full\half_fine.su2" `
  --hwall 0.14 --hfar 10 --R 60 --dmin 0.28 --dmax 7 --nthreads 16
python -u build_mesh.py --components all            --out "$env:SU2_F35_WORK\cases\full\mesh_fine.su2" `
  --hwall 0.15 --hfar 9 --R 60 --dmin 0.22 --dmax 5.5 --nthreads 16
foreach ($g in "wing","stab","vtail","fuselage") { python -u build_mesh.py --components $g --out "$env:SU2_F35_WORK\cases\$g\mesh.su2" ... }

# 2) 单算例：整机 11 km M0.8 AoA 5.39°
python -u run_su2_case.py --mesh "$env:SU2_F35_WORK\cases\full\half_fine.su2" `
  --outdir "$env:SU2_F35_WORK\cases\full\hfine_m08_a5.39" `
  --mach 0.8 --aoa 5.39 --p 22638.9 --T 219.62 --iters 600 --cfl 6 --cfl_max 15 --threads 16

# 3) 批量孤立组；4) 汇总与图
python -u run_batch.py stab vtail fuselage
python -X utf8 analyze.py > ..\results\analysis_report.txt
python -X utf8 make_assets.py
```

`results/su2_f35a_cases.csv` 汇总 60 个算例（`half=1` 时 CL/CD/CMy 为 SU2 半边输出，对比表中已乘 2）。
