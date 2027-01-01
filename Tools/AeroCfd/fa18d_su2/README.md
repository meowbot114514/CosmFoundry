# F/A-18D 几何一致性绘图与分块体 SU2 CFD 校核

对照文档：
- 优化前基线（轴对齐代理盒）：[Docs/Verification/FA18D_GEOMETRY_AND_SU2_2026-12-31.md](../../../Docs/Verification/FA18D_GEOMETRY_AND_SU2_2026-12-31.md)
- 真实几何优化与可动部件联动（当前）：[Docs/Verification/FA18D_REAL_AERO_OPTIMIZATION_2026-12-31.md](../../../Docs/Verification/FA18D_REAL_AERO_OPTIMIZATION_2026-12-31.md)

本目录保存 F/A-18D 单件飞行器的离线检查脚本与两轮汇总结果（不修改游戏 C++）：

1. **几何/建模一致性绘图**：把 197 万三角面源模型、21 个镜像对称碰撞凸包、38 个气动分区（旧：轴对齐 AABB；新：真实源网格/凸包导出的 OBB + 后掠/20° 外倾局部系）、物理刚体参数叠在同一坐标系中比较。
2. **SU2 分块体校核**：`results/` 为旧 AABB 代理盒基线（31 例）；`results_real/` 为读取真实几何 `CosmFA18DAirframe.inl` 重跑的新结果（31 例，M0.8 巡航静稳定裕度 −0.299 → −0.022 MAC）。SU2 壁面当前仍是带真实朝向的 OBB，不是翼型/表面网格，Euler 阻力仍远高于标定 Cd0。

## 依赖

- SU2 8.6.0 win64-omp（默认 `D:\SU2_v8.6.0_win64-omp\bin\SU2_CFD.exe`，`--su2-exe` 或 `SU2_CFD` 环境变量可覆盖）
- Python 3.12：`numpy`、`scipy`、`matplotlib`、`gmsh==5.0.0`
- 环境变量：
  - `SU2_FA18_WORK`：工作区根（旧基线默认 `C:\Users\meowb\AppData\Local\Temp\opencode\su2_fa18d`；真实几何复跑用 `...\su2_fa18d_real`）
  - `SU2_FA18_CASES`：`analyze.py` 读取的 `cases` 目录
  - `FA18D_SU2_RESULTS`：`analyze.py`/`make_assets.py` 输出目录（默认 `results/`；真实几何用 `results_real/`）
  - `FA18D_GEOM_DIR` / `FA18D_SU2_ASSETS`：图输出目录（真实几何用 `Docs/Verification/real_aero`）

## 脚本

| 文件 | 作用 |
|---|---|
| `scripts/model_ref.py` | 解析真实几何版 `CosmFA18DAirframe.inl`（38 项：`CenterM/AeroCenterM/SizeM/Orientation` + 面积/阻力系数 + `bOrientedAero`），镜像 C++ `AircraftComponentForce()`：14 个升力面在局部后掠/外倾系求局部迎角并旋回升力方向，`AeroCenterM` 取矩；`LIFT_SLOPE=3.38`。 |
| `scripts/atmo_ref.py` | Foundry-1 大气镜像（11 km / 海平面条件）。 |
| `scripts/geom.py` | 部件真实 OBB（局部法向/展向/弦向尺寸 + 四元数）→ SU2 坐标系（x=-z、y=y、z=x，原点在 CG）。 |
| `scripts/build_mesh.py` | gmsh OCC：每个部件按真实 OBB 建旋转方块，远场球逐块布尔减（默认 `airframe` 28 个外部盒；不含 7 挂架、SpeedBrake、LandingGear、ArrestingHook），HXT 四面体，按局部 OBB 面解析判定 `MARKER_TAG`。 |
| `scripts/run_su2_case.py` | 写 `case.cfg`（EULER、Roe MUSCL+Venkat、CFL 6→15、`REF_AREA=37.16`、`REF_LENGTH=3.512`、`WRT_FORCES_BREAKDOWN=YES`），调用 SU2 并解析 `history.csv` / `forces_breakdown.dat` → `result.json`。 |
| `scripts/run_batch.py` | 构建 6 套网格并运行 31 个算例（整机半模粗/细攻角扫描、机翼/平尾/垂尾/机身组）。 |
| `scripts/analyze.py` | 生成 `analysis_report.txt` 与 `su2_model_comparison.json`。 |
| `scripts/make_assets.py` | 生成 `su2_fa18d_cases.csv` 与 `FA18D_SU2_full_sweeps.png`、`FA18D_SU2_components.png`、`FA18D_SU2_isolated_groups.png`。 |
| `scripts/plot_mesh.py` | 生成 `FA18D_SU2_mesh.png`。 |
| `scripts/plot_geometry.py` | 生成 `FA18D_GEOMETRY_STACK.png`、`FA18D_GEOMETRY_3D.png`、`FA18D_MODEL_CONSISTENCY.png` 与 `geometry_consistency.json`（写入 `FA18D_GEOM_DIR`）。 |

## 数据索引

| 内容 | 优化前基线 | 真实几何优化后 |
|---|---|---|
| 汇总结果 | `results/` | `results_real/` |
| 几何图/JSON | `Docs/Verification/FA18D_GEOMETRY_*.png`、`results/geometry_consistency.json` | `Docs/Verification/real_aero/` |
| SU2 图 | `Docs/Verification/FA18D_SU2_*.png` | `Docs/Verification/real_aero/FA18D_SU2_*.png` |
| 气动表 | 旧 8 字段 AABB 种子 | 新 16 字段 `CosmFA18DAirframe.inl` + `Art/CF25R/fa18d/fa18d_aero_components.json` |

## 复现命令（真实几何）

```powershell
python -X utf8 Tools\PartStudio\extract_fa18d_aero_geometry.py
python -X utf8 Tools\PartStudio\generate_fa18d_airframe_table.py

cd Tools\AeroCfd\fa18d_su2
$env:FA18D_GEOM_DIR = "..\..\Docs\Verification\real_aero"
python -X utf8 scripts\plot_geometry.py

$env:SU2_FA18_WORK = "$env:TEMP\opencode\su2_fa18d_real"
python -X utf8 scripts\run_batch.py --threads 14
$env:SU2_FA18_CASES = "$env:SU2_FA18_WORK\cases"
$env:FA18D_SU2_RESULTS = (Join-Path (Get-Location) "results_real")
$env:FA18D_SU2_ASSETS = "..\..\Docs\Verification\real_aero"
python -X utf8 scripts\analyze.py
python -X utf8 scripts\make_assets.py
$env:FA18D_GEOM_DIR = "..\..\Docs\Verification\real_aero"
python -X utf8 scripts\plot_mesh.py
```

原始算例目录（网 `.su2`、`case.cfg`、`run.log`、`history.csv`、`forces_breakdown.dat`、`result.json`）体积较大，留在临时工作区，不纳入仓库；仓库保留脚本、汇总 CSV、JSON、报告与图。`plot_mesh.py` 兼容 `cases/full/half_fine/mesh.surface.npz`（`run_batch.py` 产物）和旧的 `cases/full/half_fine.surface.npz`。
