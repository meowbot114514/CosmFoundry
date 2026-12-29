# 离线 SU2 CFD 可视化数据集与 Aero Lab / Aero Monitor 接入（2026-12-29）

本轮目标：把真实 SU2 RANS 输出落成可供两个查看器共用的紧凑数据（`cosmfoundry.cfd.view.v1`），并在 **Aero Lab（游戏内风洞 `CFD VIEW`）** 与 **Aero Monitor（外部监测程序 `CFD / SU2 离线参考`）** 中显示 Mach 场热图/等值线、表面 Cp 环与 Cp–θ / Mach 切线与 CD 收敛曲线。

**边界**：数据来自 16384 四边形 O 网格的 2D 圆柱横流算例，是粗网格、有限迭代的**离线参考可视化数据**，不是当前飞船的实时 CFD，也不是网格收敛/风洞验证结果；不修改飞行求解器、存档、记录 CSV 或气动模型。

## 1. SU2 原始算例（真实运行，非估算/编造）

两个算例都用 `Tools/AeroCfd/smoke_cylinder2d.py` 生成网格/配置并由本机 `D:\SU2_v8.6.0_win64-omp\bin\SU2_CFD.exe`（SU2 v8.6.0 Harrier，win64 OpenMP，`-t 8`）实际求解：

- 网格：128×128 结构化四边形 O 网格（16,384 cells、16,512 points），圆柱半径 0.5 m、远场 15 m（7.5D）、首层 2e-5 m、径向拉伸 11.09；2D 平面，海平面 p/T，Sutherland 粘性。
- 求解：`SOLVER= RANS`、`KIND_TURB_MODEL= SST`、`MUSCL_FLOW= YES`、Venkatakrishnan 限制器、Euler implicit、FGMRES+ILU(0)。
- 输出：`RESTART`、`SURFACE_CSV`、`PARAVIEW_ASCII`（`VOLUME_OUTPUT= (COORDINATES, SOLUTION, PRIMITIVE)`），后处理读取 `surface.csv`/`vol_solution.vtk`（含 `Mach`、`Pressure_Coefficient` 原始场）与 `history.csv`。

| 算例 | 来流 | 数值格式 | 迭代 | 最终状态（最后一步） | 用途与限制 |
| --- | --- | --- | ---: | --- | --- |
| `cylinder_m03` | M0.30，α=0，Re_D≈6.99e6 | ROE MUSCL，CFL 5.0 | 3000（exit 0） | CD=0.3654，CL≈0，Cp=−2.223…+0.999，场 Mach 0.003…0.544 | 亚声速圆柱尾流非定常（CD 在 0.15–1.26 摆动），仅一帧涡脱落快照，未时间平均 |
| `cylinder_m2` | M2.00，α=0，Re_D≈4.659e7 | AUSM MUSCL，CFL 2.0 | 8000（exit 0） | CD=1.4719，CL=−0.0058，Cp=−0.345…+1.742，场 Mach 0.110…3.740 | 8000 步稳定跑完；CD 从 500 步 1.93 / 1000 步 1.59 / 2000 步 1.45 逐步过渡，末 2000 步在 1.47±0.03 间波动；非网格收敛 |

- `cylinder_m2` 之前的试探：ROE CFL5/CFL1、M5 CFL0.5 等设置在高拉伸网格上会较早出现 `NaN detected`（已在 16k 网格约 115–2470 步观测到），因此可视化算例使用更稳健的 **AUSM + CFL 2.0**；更细网格/全 Mach 扫描的稳定性调参仍属后续工作。
- 原始运行目录在 `%TEMP%\opencode\su2_exp\vis_c16k_m03` 与 `vis_c16k_m2`（未入库）；入库的是 `export_cfd_view.py` 后处理生成的紧凑 JSON（各约 110 KB）。

## 2. 紧凑数据格式与导出管线

- 工具：`Tools/AeroCfd/export_cfd_view.py`（纯 Python 标准库）。从 SU2 运行目录的 `.cfg`、`surface.csv`/`surface.vtk`、`vol_solution.vtk`、`history.csv` 生成 `<case>.cfd.json`，格式 `cosmfoundry.cfd.view.v1`。
- 坐标归一化：长度以直径 D=1 m 归一（`x/D`、`y/D`）；场网格为 73×65 规则直角网格（x/D ∈ [−2.0, 2.5]，y/D ∈ [−2.0, 2.0]），由结构化 O 网格双线性插值，机身内部（r≤R）写 `null` 作为掩码（197 个网格点）。
- 字段：
  - 元数据：`case, title, shape=cylinder2d, solver, scheme, provenance, notes, mach, alpha_deg, reynolds, mesh_cells, iterations, final_cd, final_cl, cp_min, cp_max, mach_min, mach_max, ref_diameter_m, radius_m`；
  - `surface`：128 个壁面采样（`theta_deg, x_over_d, y_over_d, cp, mach`，按 0–360° 排序）；
  - `field`：`nx=73, ny=65, x_min/x_max/y_min/y_max, mach[], cp[]`（`null` = 机身内部）；
  - `contours`：Mach 等值线（M2: 0.6/1.0/1.5/2.0/3.0 共 5 条；M0.3: 0.084/0.165/0.246/0.327/0.408/0.490 共 6 条），每条含若干 polyline（已按端点 1e-5 精度拼接，M2 最大相邻点间距 0.082）；
  - `cutline`：y/D=0.75 水平切线上的 Mach(x/D)（标题/绘图用）；
  - `convergence`：最多约 80 个 `[iteration, CD]` 采样点。
- 入库位置：`Tools/AeroReferenceData/cfd/cylinder_m03.cfd.json`、`cylinder_m2.cfd.json`。Aero Lab 与 Aero Monitor 都先读 `Saved/AeroLab/Cfd/*.cfd.json`，为空再回退到 `Tools/AeroReferenceData/cfd/`，方便用 `--out` 直接替换/追加新算例而无需改代码。
- 复现命令（M2 为例）：
  ```powershell
  python -X utf8 Tools\AeroCfd\smoke_cylinder2d.py --out "$env:TEMP\su2_vis_m2" `
    --mach 2.0 --iter 8000 --threads 8 --cfl 2.0 --scheme AUSM --write-paraview --ncirc 128 --nrad 128
  python -X utf8 Tools\AeroCfd\export_cfd_view.py --run-dir "$env:TEMP\su2_vis_m2" `
    --out Tools\AeroReferenceData\cfd --case cylinder_m2 --title "Cylinder M2.0" --notes "..."
  ```
- `Tools/AeroCfd/aero_cfd_pipeline.py validate` 新增两项数据检查（现共 18 项 PASS，`VALIDATION PASSED`）：`CFD view datasets >= 2 (2)` 与 `CFD view datasets schema/surface/field (cylinder_m03 M0.3 128pts; cylinder_m2 M2.0 128pts)`。

## 3. Aero Lab `CFD VIEW`

- 入口：`Source/CosmFoundry/Private/SCosmAeroLab.cpp` 顶栏新增 `CFD VIEW` 按钮（`LabCfd`，激活时显示 `EXIT CFD`）；数据解析在 `Source/CosmFoundry/Private/CosmAeroCfd.h/.cpp`（`LoadCfdDatasets` / `LoadCfdDatasetFile` / `SelectCfdNearestMach`）。
- 视图内容：
  - 左栏仍为风洞工况（Altitude/Mach/AoA/Slip/Roll/Fuel/Stage/限幅）；CFD 模式不改这些风洞载荷逻辑，仅按 `Input.Mach` 自动匹配最近 Mach 数据集（M0.8 → M0.3；改到 2.0 → M2.0），点击右侧数据集行可固定（`PINNED`），`RESET`/重新进入取消固定。
  - 中间面板：`CFD REFERENCE / SU2 RANS SST` 标题与元数据；270×240 像素 Mach 热图（36 级色阶、逐行同色合并绘制）+ 5/6 条等值线 + 按表面 Cp 着色的圆柱环 + `MACH FIELD`/`SURFACE Cp` 双色标；底部显示 case/scheme、备注、`OFFLINE SU2 REFERENCE / PINNED|NEAREST MACH / NOT CURRENT VESSEL`。
  - 右面板 `03 CFD DATASETS`：case / Mach / cells / iterations / CD 表格，当前行高亮，行点击固定；页脚显示 Cp/场 Mach 范围、来源文件名、最近 Mach/固定提示。
  - 底部三张曲线：`SURFACE Cp / THETA deg`、`MACH / X/D CUT Y/D 0.75`、`CD / ITERATION`（使用 CFD 数据而非当前试件扫描曲线）。
- 验收与截图：
  - `CosmFoundry.AeroLab.CfdReference`（`Source/CosmFoundry/Private/Tests/CosmAeroCfdTests.cpp`）：检查 2 个数据集加载、`cylinder2d`/字段合法性/128 表面点/≥3 等值线/NaN 机身掩码/切线/收敛样本、M2/M0.3 数值范围、最近 Mach 选择、缺失目录/文件处理和回退目录；通过（见 §5 日志）。
  - `CosmFoundry.Rendered.AeroLab` 在原有风洞/3D/Release 流程后点击 `LabCfd`，等待 6 帧保存 `Saved/Screenshots/AeroLabCfd.png`（155 KB PNG，已复制到 `Docs/Verification/AeroLabCfd.png`），并断言文件非空；通过。

## 4. Aero Monitor `CFD / SU2 离线参考` 视图

- 实现：`Tools/AeroMonitor/AeroMonitor.cs`（`CfdDataset`/`CfdContour`/`CfdSurfacePoint`、`System.Web.Extensions` 的 `JavaScriptSerializer` 读取 `*.cfd.json`、`--cfd-dir`/`--cfd-case`、`viewMode=3`、点击/键盘、快照 `cfd` 对象）、`Tools/AeroMonitor/AeroDashboard.cs`（第四个页签、场热图/等值线/表面 Cp 环/双色标、三张曲线与 `DrawCfdLineChart`）、`Tools/AeroMonitor/Start.cmd`（增加 `/r:System.Web.Extensions.dll`）。
- 视图：
  - 页签 `CFD / SU2 离线参考`（`--view cfd`、`4` 键、`Tab` 第四视图），页签右侧 `◀ CASE` / `CASE ▶` 及当前 case；右栏保持实时飞行器/气动力/会话信息与底部时间轴（仍为遥测回放/实时上下文）。
  - 左侧 `CFD REFERENCE / MACH FIELD`：平滑双线性 Mach 热图（缓存 Bitmap，220 px 源上采样）、等值线、深色机身 + Cp 着色环、Mach 与表面 Cp 水平色标、`CASE / M / AoA / Re / cells / iter` 元数据、备注与 `OFFLINE SU2 REFERENCE / PINNED|NEAREST MACH / NOT CURRENT VESSEL`。
  - 右侧 `SURFACE Cp / CASE DATA`：算例卡片（点击 `cfdcaseN` 固定）、`SURFACE Cp / THETA deg`、`MACH / X/D (CUT Y/D 0.75)`、`CD / ITERATION` 三张折线图；无数据时显示 `NO CFD DATASETS`/空状态。
  - 自动选择：未固定时按当前游标样本 Mach 取最近数据集（测试 fixture：M0.5 → `cylinder_m03`，M2.1 → `cylinder_m2`）；点击算例卡片、`C`、`--cfd-case` 或 `◀/▶` 固定；固定状态写入快照 `cfd.pinned`。
  - 快照 JSON 顶层新增 `cfd`（或 `null`）：`dir, loaded, case, title, solver, scheme, mach, alpha_deg, cd, cl, cp_min, cp_max, field_mach_min, field_mach_max, mesh_cells, iterations, surface_points, field_nx, field_ny, contours, selected_index, pinned, source_file`。
- 验收：`powershell -File Tools\AeroMonitor\Test.ps1` 全通过（输出目录 `Saved/Tools/TestAero-925590090ec943788e2fe85bee6e254b`）；新增第 8 节检查：
  - `--view cfd --cfd-case cylinder_m2`：`view=cfd`、`cfd.case=cylinder_m2`、`mach=2.0`、`cd≈1.471882`、128 表面点、73×65 场、5 条等值线、`field_mach_max≥2`、`mesh_cells=16384`、`iterations=8000`、`pinned=true`、PNG >20 KB；
  - 未固定自动最近 Mach：cursor 0（M0.5）→ `cylinder_m03`，cursor 80（M2.1）→ `cylinder_m2`；
  - 点击坐标 `(566,211)` 算例卡片 → 固定 `cylinder_m03`、`pinned=true`。
  - 文档图使用 `Test.ps1` 生成的 `cfd_m2.png`（已复制到 `Docs/Verification/AeroMonitorCfd.png`，253 KB）。

## 5. 自动化与构建验证（本轮最终）

| 项目 | 结果 | 证据 |
| --- | --- | --- |
| UE 编辑器构建 `Build.bat CosmFoundryEditor Win64 Development` | **成功** | `C:\Users\meowb\AppData\Local\Temp\opencode\ubt_cfdview.log`（`Result: Succeeded`） |
| 编辑器全量自动化 | **293/293 通过**（原 292 + `CosmFoundry.AeroLab.CfdReference`） | `Saved/Logs/Tests-20261229-162712.log` |
| 气动/部件/AeroLab 专项（含新 CfdReference） | **21/21 通过** | `Saved/Logs/Tests-20261229-162349.log` |
| 离屏渲染 `CosmFoundry.Rendered.AeroLab`（含 `LabCfd` 与 `AeroLabCfd.png`） | **1/1 通过** | `Saved/Logs/RenderedGameplayTests-20261229-162419.log`；`Saved/Screenshots/AeroLabCfd.png` |
| Aero Monitor 构建 + `Test.ps1`（含新 CFD 视图 4 项快照/选择/点击） | **通过** | `Saved/Tools/TestAero-925590090ec943788e2fe85bee6e254b` |
| `aero_cfd_pipeline.py validate`（含 2 项 CFD 视图数据检查） | **18 项 PASS** | 终端输出（`VALIDATION PASSED`） |

## 6. 限制与后续

- 仅 2 个 2D 圆柱横流粗网格算例（16384 cells）；**未做网格收敛、未与风洞数据逐点对照、未做时间平均**，不能作为真实飞行器载荷依据，也不代表玩家当前试件。
- M0.3 的 CD/Cp 是涡脱落周期中的一帧；M2 的 CD 在最后 2000 步有 ±0.03 波动；两者均使用固定远场 7.5D、首层 2e-5 m（未必满足 y+<1 严格壁面解析）。
- 可视化目前只展示表面 Cp 与标量 Mach 场；未显示速度矢量、涡量、Q 准则、表面摩擦/热流，也未支持真实网格切片或 3D 球/钝锥/Apollo 等更多规范原形。
- 对齐路线图：后续把 `cases.json` 中的 2D/轴对称规范原形（球、钝锥、Apollo 防热盾）和代表性 3D 翼身/装配体生成加密网格并收敛，再按同样格式产出更多 `*.cfd.json`；查看器无需改代码即可读取（当前场视图假定 `shape=cylinder2d`，扩展 3D/轴对称形状需增加相应绘制分支）。
- Aero Lab CFD 视图为静态参考面板，不支持鼠标悬停读 Cp 或旋转三维体；Aero Monitor CFD 视图在 `1360×900` 与最小窗口下均可绘制，但布局针对 `1360×900` 优化。
