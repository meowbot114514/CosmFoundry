# AeroCfd — 离线气动数据管线（Phase 4）

本目录属于 [Aero CFD 路线图](../../Docs/Design/AERO_CFD_ROADMAP.md) 的第 4 阶段：把“资料/CFD → 响应表 → 运行时模型 → 校核”做成可重复执行的离线管线。**这里的脚本不进入游戏进程，也不会在游戏里运行 CFD。**

## 目录内容

| 文件 | 用途 |
| --- | --- |
| `aero_cfd_pipeline.py` | 离线生成、校验、SU2 配置/运行入口（纯标准库，无需额外 Python 包） |
| `su2_common.py` | 烟测脚本共用：SU2 可执行文件发现、线程/内存轮询、`history.csv` 解析 |
| `smoke_cylinder2d.py` | 2D 圆柱 O 型网格烟测/基准（自动生成网格+配置并调用 SU2_CFD；`--scheme`、`--write-paraview` 可产出后处理所需 VTK） |
| `smoke_sphere3d.py` | 3D 球体立方球全六面体网格烟测/基准 |
| `export_cfd_view.py` | 把 SU2 圆柱算例后处理为紧凑 `*.cfd.json`（`cosmfoundry.cfd.view.v1`），供 Aero Lab / Aero Monitor 可视化 |
| `su2/cases.json` | 12 类规范原形/代表装配的 SU2 RANS 算例矩阵（Mach、攻角、参考量、网格拓扑、边界 marker 名） |
| `benchmarks/su2_v8.6.0_smoke_2026-12-29.json` | 本机 SU2 v8.6.0 烟测/性能基准原始汇总（2D 4k–262k cells、3D 20k–138k hex、线程 1/2/4/8/12） |
| `su2/generated/` | `su2 --generate-configs` 按需生成的 SU2 `.cfg` 模板（不提交网格，不伪造结果） |
| `../../Tools/AeroReferenceData/generated/` | `generate` 产出的紧凑 CSV 与 `provenance.json`（降阶解析表） |
| `../../Tools/AeroReferenceData/cfd/` | Aero Lab / Aero Monitor 消费的离线 CFD 可视化数据集（`cylinder_m03.cfd.json`、`cylinder_m2.cfd.json`） |

## 两条数据层

1. **降阶离线层（`generate` / `validate`，当前环境可执行）**
   - 修正牛顿流局部压力 `Cp_max(M, γ=1.4)`（NACA Report 1135 正激波后总压公式，M→1 为 1.2756，M→∞ 1.8393）。
   - 圆柱横流 `Cd_cross(M) = (2/3) Cp_max(M)`（压力在迎风半圆积分，参考面积 D·L），供运行时在 `M≥1.0` 从经验跨声速横流向牛顿流平滑混合；`Tools/AeroReferenceData/generated/cylinder_crossflow_modnewtonian.csv` 是运行时 `CrossflowCd` 的离线对照表，C++ 测试 `CosmFoundry.AeroValidation.LocalPressureModel` 逐点核对。
   - 法向平板 `Cd_normal = Cp_max(M)` 表。
   - 矩形翼马蹄涡格法（VLM，24 展向条带、1/4 弦束缚涡 + 3/4 弦配置点 + 远尾涡）计算不可压有限翼升力线斜率；与 Helmbold 近似偏差 ≤5.4%，与 Prandtl `2πAR/(AR+2)` 的差异作为低展弦比参考一并列出。VLM 用于后续机翼标定，**不是实验数据**。
   - 这些表是确定性的“工程降阶/解析”结果，文件头和 `provenance.json` 明确标注方法、公式与容差，不冒充 RANS/LES 或风洞实验。
2. **SU2 CFD 层（`su2 --generate-configs` / `--run`）**
   - 按 `su2/cases.json` 批量生成 `.cfg`（RANS SST、Roe+MUSCL、3000 迭代），覆盖：圆柱横流、法向平板、TN D-3088 钝头锥 d/D=0.4/0.8、球、立方体、Apollo 浅球冠/完整返回舱、AGARD-B 三角翼、串联圆柱、并联助推器、翼身干扰；模板含 Reynolds/Sutherland、数值格式、输出、边界 marker 名（来自 `cases.json` 的 `wall_markers`/`far_markers`）。
   - 网格需按 `mesh` 字段用 gmsh/Pointwise 等生成同名的 `mesh_<case>.su2`（本仓库不携带大网格）。`--run` 会先检查 `.cfg` 引用的网格是否存在：缺失时列出所有缺失网格并返回退出码 4，不会逐个启动空跑、也不会伪造结果。
   - 本机已找到并验证 `D:\SU2_v8.6.0_win64-omp\bin\SU2_CFD.exe`（SU2 v8.6.0 Harrier，win64 OpenMP；无 MPI）。可执行文件发现顺序：`--su2-exe` → `SU2_CFD_EXE`/`SU2_CFD` → `SU2_HOME\bin\SU2_CFD(.exe)` → `PATH` → 本机 `C:/SU2*`/`D:/SU2*`/`E:/SU2*` 解压目录；`--threads N` 同时设置 `-t N` 与 `OMP_NUM_THREADS`。
   - 在 12 类生产网格生成前，可用 `smoke_cylinder2d.py` / `smoke_sphere3d.py` 做最小烟测与性能基准（只验证可运行性与资源开销，短迭代 CD/CL 不作为验证数据）。实测结果与 3D 网格预算见 [AERO_CFD_SU2_SMOKE_2026-12-29.md](../../Docs/Verification/AERO_CFD_SU2_SMOKE_2026-12-29.md)。
   - **CFD 可视化数据层（2026-12-29 新增）**：`smoke_cylinder2d.py --write-paraview` 产出 `surface.vtk`/`vol_solution.vtk`（含 `Pressure_Coefficient`、`Mach` 等原始变量），`export_cfd_view.py --run-dir <dir> --out Tools\AeroReferenceData\cfd` 生成 `*.cfd.json`；Aero Lab 的 `CFD VIEW` 与 Aero Monitor 的 `CFD / SU2 离线参考` 视图读取这些文件（详见 [AERO_CFD_VIEW_2026-12-29.md](../../Docs/Verification/AERO_CFD_VIEW_2026-12-29.md)）。当前仅有 `cylinder_m03`（M0.3 快照）与 `cylinder_m2`（M2.0，8000 步）两个粗网格可视化参考算例，不是生产验证数据。

## 用法

```powershell
# 生成降阶响应表（写入 Tools/AeroReferenceData/generated/）
python -X utf8 Tools\AeroCfd\aero_cfd_pipeline.py generate

# 校验公式极限、生成表、已有风洞参考资料与 SU2 算例矩阵
python -X utf8 Tools\AeroCfd\aero_cfd_pipeline.py validate

# 生成 SU2 配置模板；--run 先检查网格，缺失则返回 4 并列出缺失文件
python -X utf8 Tools\AeroCfd\aero_cfd_pipeline.py su2 --generate-configs --out "$env:TEMP\su2cfg"
python -X utf8 Tools\AeroCfd\aero_cfd_pipeline.py su2 --run --out "$env:TEMP\su2cfg" --threads 8 `
  --su2-exe "D:\SU2_v8.6.0_win64-omp\bin\SU2_CFD.exe"

# 最小烟测/性能基准（自动生成网格+配置；--su2-exe 可省略以使用自动发现）
python -X utf8 Tools\AeroCfd\smoke_cylinder2d.py --out "$env:TEMP\su2_cyl" --iter 100 --threads 8 --su2-exe "D:\SU2_v8.6.0_win64-omp\bin\SU2_CFD.exe"
python -X utf8 Tools\AeroCfd\smoke_sphere3d.py --out "$env:TEMP\su2_sph" --iter 20 --threads 8 --n 24 --nrad 40 --su2-exe "D:\SU2_v8.6.0_win64-omp\bin\SU2_CFD.exe"

# 生成可视化用 CFD 参考数据集（示例：M2 圆柱；产出后 Aero Lab / Aero Monitor 自动读取）
python -X utf8 Tools\AeroCfd\smoke_cylinder2d.py --out "$env:TEMP\su2_vis_m2" `
  --mach 2.0 --iter 8000 --threads 8 --cfl 2.0 --scheme AUSM --write-paraview --ncirc 128 --nrad 128
python -X utf8 Tools\AeroCfd\export_cfd_view.py --run-dir "$env:TEMP\su2_vis_m2" `
  --out Tools\AeroReferenceData\cfd --case cylinder_m2 --title "Cylinder M2.0" --notes "..."
```

当前 `validate` 全部通过（20 行圆柱横流节点、7 个展弦比 VLM、5 份风洞参考文件行数/表头、12 个 SU2 算例、2 个 CFD 可视化数据集 schema/表面/场检查）。降阶管线详细结果见 [AERO_CFD_PIPELINE_2026-12-29.md](../../Docs/Verification/AERO_CFD_PIPELINE_2026-12-29.md)；SU2 可运行性与性能实测见 [AERO_CFD_SU2_SMOKE_2026-12-29.md](../../Docs/Verification/AERO_CFD_SU2_SMOKE_2026-12-29.md)；CFD 可视化数据与两个查看器见 [AERO_CFD_VIEW_2026-12-29.md](../../Docs/Verification/AERO_CFD_VIEW_2026-12-29.md)。

单件飞机的部件盒 Euler 校核流水线另见 `f35a_su2/`（F-35A 17 部件，60 例）与 `fa18d_su2/`（F/A-18D 38 分区表镜像、28 个外部盒、31 例 + 几何一致性绘图，并在真实几何 OBB/后掠局部流升级后重跑 31 例）；F/A-18D 结果与图见 [FA18D_GEOMETRY_AND_SU2_2026-12-31.md](../../Docs/Verification/FA18D_GEOMETRY_AND_SU2_2026-12-31.md)（优化前基线）与 [FA18D_REAL_AERO_OPTIMIZATION_2026-12-31.md](../../Docs/Verification/FA18D_REAL_AERO_OPTIMIZATION_2026-12-31.md)（真实几何优化）。

## 参考数据与许可

- 公式来源：NACA Report 1135（1953，公有领域 NASA/NACA 报告）；Helmbold/Prandtl 有限翼近似为教科书公式（仅作对比）。
- 已入库风洞参考（由本管线只读核对行数/表头，来源与容差见 [AERO_REFERENCE_DATA.md](../../Docs/Design/AERO_REFERENCE_DATA.md) 与 `Tools/AeroReferenceData/README.md`）：HB-2（Damljanović 2025，CC BY 4.0）、AGARD-B（Damljanović 2020，开放获取）、Apollo CM（NASA TN D-3890 / AEDC-TR-67-238，公有领域）、锥体（NASA TN D-3088，公有领域）、球体（TN D-8120 / TN D-5600，公有领域）。
- 新增离线表只写入派生数值和生成脚本/元数据；修改模型前必须先用现有风洞表校验，不针对单一工况拟合。
