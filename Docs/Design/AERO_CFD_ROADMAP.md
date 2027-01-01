# 气动 CFD 拟真路线图（Phase 0–4）

基线：`main` `4d4b3f2`（2026-12-29）。本文件把“CFD 拟真”落成可验证的工程层次：**运行时降阶模型（ROM） + 离线数据/CFD 管线**，而不是在游戏里逐帧求解三维 Navier–Stokes。

> 状态：**Phase 0、1、2、4 已落地**；**Phase 3 部分落地（2026-12-31）**：通用 `WingForce` 与 F-35A 分布模型已接入超声速升力斜率衰减、Ackeret 升致阻力下限及安定面/垂尾 Ma 修正，并用 NACA TN 3300 AGARD-B 超声速标模数据校核（见 `AERO_VALIDATION.md` §4.6 与 `AERO_REFERENCE_DATA.md` §10）。Phase 3 其余项（高阶翼面/控制面、稀薄气体、完整离线 CFD 运行、真实 F-35A 超声速风洞数据）留给下一阶段。具体数值与验证记录见 [AERO_CFD_VALIDATION_2026-12-29.md](../Verification/AERO_CFD_VALIDATION_2026-12-29.md)、[AERO_CFD_PIPELINE_2026-12-29.md](../Verification/AERO_CFD_PIPELINE_2026-12-29.md) 与 [SUPERSONIC_AERO_REFERENCE_AND_VALIDATION_2026-12-31.md](../Verification/SUPERSONIC_AERO_REFERENCE_AND_VALIDATION_2026-12-31.md)。

## 1. 目标与边界

- **运行时不做真实时 CFD**：10,000 件气动+热 P99 预算 16.67 ms（见 `CosmAeroThermalScale`），且要求确定、无逐帧网格/大矩阵求解、不改变存档格式。
- **保留逐件力/作用点账本**：结构、热、AeroLab、Aero Monitor 依赖 `SolveParts(..., OutForcesN, OutPointsM)` 逐件输出，不能用整体系数替代。
- **“CFD 拟真”= 局部流动/表面物理驱动的降阶模型 + 装配干扰/尾流 + 离线 CFD/风洞校准**：
  - 亚/跨/超声速按局部倾角与马赫给出压力/摩阻/升力；
  - 翼面分布载荷与角速度阻尼；
  - 多部件投影并集遮挡、尾流阴影、底压闭合；
  - 离线用解析/面板/CFD 和公开风洞数据生成紧凑响应表并交叉校核，不编造数据、不针对单点过拟合。
- **兼容层**：新增 `cosm.Aero.Model` CVar（`1` 新模型默认，`0` 回到 Phase 1/2 之前的旧求解路径），便于 A/B、风洞对比与回退；`FCosmAeroPart` 新增缓存字段不进入存档。

## 2. Phase 0：方案、基线与兼容层（已完成）

- 本文件冻结分层架构、数据职责与阶段边界。
- `CosmVesselAero.h/.cpp` 新增 `cosm.Aero.Model`（默认 1）与 `FCosmAeroPart` 几何/干扰缓存（`WakeForward/WakeBackward/BaseClosure`），旧 CSV/存档/接口签名保持兼容；新增/更新测试与 AeroLab、Aero Monitor 共用同一求解。
- 既有 HB-2 / AGARD-B / Apollo CM / Cone / Sphere / Cube / CatalogConsistency 基线全部保留并更新记录（见 §5）。

## 3. Phase 1：局部压力/横流与翼面条带（已完成）

### 3.1 局部倾角压力：修正牛顿横流

- `ModifiedNewtonianCpMax(M)`：NACA Report 1135 正激波后总压公式（γ=1.4）：M≤1 取 1.2756，M=5 为 1.8088，M→∞ 为 1.8393。
- 圆柱横流：迎风半圆积分得 `Cd_cross = (2/3)·Cp_max(M)`（参考面积 D·L）。`SideCdAt` 在 `M=1.0→1.8` 用 smoothstep 从经验跨声速项 `SideCd·MachDragMultiplier` 平滑过渡到牛顿项（`DragScale` 仍生效）；`ShieldForce` 边缘横流同步使用同一混合系数。
- 高 Mach 法向力线性衰减系数由 `-0.45` 调整为 `-0.465`，补偿牛顿横流增量，保持 HB-2 AEDC `CNα` 4.56→2.69/rad 与 0.92–1.10 比值范围；跨声速 HB-2 基线不变。
- 离线同源表：`Tools/AeroReferenceData/generated/cylinder_crossflow_modnewtonian.csv`（M 1.0–20.0，20 节点），由 `Tools/AeroCfd/aero_cfd_pipeline.py` 生成，`CosmFoundry.AeroValidation.LocalPressureModel` 逐点核对。

### 3.2 翼面条带积分

- 每片翼沿展向 4 条带 × 弦向 2 条带（8 个面板）积分：每个面板用 `Flow.VelocityAtMps(panelPoint)` 求局部速度（含 `ω×r`）、局部攻角/侧滑、局部动压与局部 Mach；调用同一 `WingForce` 截面律。
- 纯平移时 8 个面板速度相同、面积分数为 1/8，总升力/诱导阻力/压心与旧单点 `WingForce` 等价；俯仰/滚转/偏航角速度使局部速度沿弦/展变化，产生真实分布载荷与附加阻尼；作用点取力加权压心，并在净力不接近抵消时用 `F×T/|F|²` 叠加可由点力表示的力偶偏移。单点力/作用点账本无法在净力为 0 时表示纯力偶，该情形在 Phase 3 引入逐件附加力矩输出前保持旧行为。
- 结果测试：带基础升力的滚转角速度下产生反向滚转力矩（旧模型对中心单翼为 0）；纯平移升力/诱导阻力与旧模型误差 <1e-6；`Part.Aero.Loads/Geometry`、HB-2/AGARD-B 升力/力矩/CP 保持通过。

### 3.3 中高攻角阻力分解（AGARD-B 修正）

- 旧 `WingForce` 把 `1.14·MachCd·sin²α` 横流阻力在附着流也全额叠加，导致 AGARD-B 6°/12° 前体阻力偏高（1.22–1.25×）。
- 新模型：附着流横流系数标定为 `0.74`（约为旧值的 65%），在 `sin α = sin14°→sin34°` 用 smoothstep 过渡回分离流系数 `1.14`（失速后阻力增长保持）；旧模型通过 CVar 可复现原值。
- 效果（`CosmFoundry.AeroValidation.AgardBTransonic`）：前体阻力 12° 与参考比从 1.22–1.25× 降至 **0.89/1.02/1.03×**（M0.77/1.00/1.17）；6° 为 1.03/1.11/1.00×；升力、CP、Cm、静稳定裕度测试继续通过。HB-2 0–12° 主基线不变。

## 4. Phase 2：装配可见性、尾流与底压闭合（已完成）

### 4.1 六轴投影并集遮挡

- `BuildParts` 的轴暴露从“每个方向只保留最强单个遮挡件”改为 **所有遮挡件投影矩形的精确并集**（`FPartRegions::CollectFaceBlockers` + 扫描线面积并集 `FaceOcclusion`）。
- 单遮挡件结果与旧解析重叠率逐位一致（现有 `Part.Aero.Geometry` 的 0.75/0/1 断言保持）；两块并排半遮挡件现在得到 exposure 0（旧为 0.5）。树剪枝用中心 AABB + 最大部件尺寸，保持 O(n log n + k)。
- 说明：本轮完成六个飞船轴的并集；任意斜向多方向波瓣/体素切片与完整面积律波阻尚未实施（列入 Phase 3）。

### 4.2 尾流阴影

- `AnalyzeWakeAndBase` 在 BuildParts 末尾按顺流（+Z）/逆流（-Z）两个方向扫描：只有**下游底面暴露**（`Negative.Z>0.05` 顺流、`Positive.Z>0.05` 逆流，即不是被后接部件盖住的连续叠放体）的部件才向下游抛尾流；
- 对每个下游部件按投影重叠率、间隙 `gap` 与等效底径 `Db`（`sqrt(4·A_base/π)`）计算尾流亏损 `0.65·overlap·exp(-gap/(3.5Db))`，缓存为 `WakeForward/WakeBackward`（下限 0.25）。
- `SolveParts` 用 `1-(1-WakeAxial)·Uz²` 只让轴向流分量吃到尾流衰减（纯横流不受影响），缩放该部件局部动压；连续贴合的箭体堆叠（HB-2/AGARD-B 等）底面被覆盖、因子保持 1，既有标定不变。
- 效果：串联/分离级/带间隙助推器下游部件受力按尾流因子下降；`cosm.Aero.Model=0` 可复现未衰减值（测试 `AssemblyInterference` 验证比值与解析因子一致）。

### 4.3 底压闭合

- 顺流方向底压阻力乘 `BaseClosure`：当上游开放底面附近（`gap < 2·Db`）有下游部件投影重叠时，按 `1 - 0.85·overlap·(1-gap/2Db)` 降至最低 0.15；无下游部件保持 1。
- 直接减少“空底”高底阻：分离尾段、级间开放底、发动机/整流罩后体。测试中上游圆柱+下游球（球无底阻）的总底阻降至孤立圆柱的 45% 以下。
- 逆流底压项仍沿用旧模型（仅前飞底阻有 `-Cpb` 项）；尾流缓存为后续逆流底压/喷管引射预留。

### 4.4 缓存与性能

- 新增缓存字段 `WakeForward/WakeBackward/BaseClosure` 只在 BuildParts 时计算，Not saved；`SolveParts` 每件多 1 次轴向混合与 `SideCdAt` 混合，无额外分配/配对循环。
- 实测 `CosmFoundry.Part.AeroThermalScale`（见 §5）：10,000 件 setup 约 195 ms（原 22 ms，含并集遮挡/尾流树遍历，一次性装阶段）；每步 P99 约 3.4 ms（预算 16.67 ms）。

## 5. Phase 4：离线数据/CFD 管线（已完成可执行层）

- 代码：`Tools/AeroCfd/aero_cfd_pipeline.py`（纯 Python 标准库）、`Tools/AeroCfd/su2_common.py`、`Tools/AeroCfd/smoke_cylinder2d.py`、`Tools/AeroCfd/smoke_sphere3d.py`、`Tools/AeroCfd/su2/cases.json`、`Tools/AeroCfd/benchmarks/su2_v8.6.0_smoke_2026-12-29.json`、`Tools/AeroCfd/README.md`。
- 已运行并可复现的降阶离线层：
  1. `cylinder_crossflow_modnewtonian.csv`（20 个 Mach 节点）与运行时 `ModifiedNewtonianCpMax/SideCdAt` 对照（C++ `LocalPressureModel`）。
  2. `flat_plate_normal_modnewtonian.csv`（法向平板 Newtonian `Cp_max`）。
  3. `wing_vlm_cl_alpha_incompressible.csv`：自写矩形翼马蹄涡 VLM（24 条带、远尾涡）对 AR 1–6 计算升力线斜率，与 Helmbold 近似最大偏差 5.36%，并同时给出 Prandtl 近似值。
  4. `provenance.json` 记录生成器、方法/公式与容差（明确标注 reduced-order，不是 RANS/LES）。
- SU2 层：`cases.json` 定义 12 类规范原形/代表装配（圆柱横流、法向平板、钝头锥 d/D=0.4/0.8、球、方块、Apollo 浅球冠/完整返回舱、AGARD-B 三角翼、串联圆柱、并联助推器、翼身干扰）及 Mach/攻角/参考面积/网格拓扑/边界 marker；`su2 --generate-configs` 可批量产出 `.cfg` 模板（已验证生成 165 个配置，含 Reynolds/Sutherland/数值格式/marker）。
- 本机 SU2 实测（2026-12-29）：`D:\SU2_v8.6.0_win64-omp\bin\SU2_CFD.exe` 为 SU2 v8.6.0 Harrier win64 OpenMP（无 MPI），可正常读自生成网格并求解；`aero_cfd_pipeline.py su2` 支持 `--su2-exe`/自动发现、`--threads`、网格缺失预检查（缺网格返回 4 并列出，不伪造结果）。2D 圆柱 O 网格（4k–262k quad）与 3D 球体立方球六面体网格（20k–138k hex）烟测/基准全部 `exit=0`：3D 138k hex 8 线程边际约 138 ms/iter（≈1.0 µs/cell·iter）、峰值 919 MiB（≈7 KB/cell）；2D 65k quad 8 线程 100 步 4.76 s、峰值 292 MiB（≈4.4 KB/cell）。12 类生产网格（对称半模/远场 30D/尾流加密）与收敛的 RANS 结果尚未生成；当前 8 GB 空闲内存下建议 3D 网格先控制在 ≤0.5M cells，优先跑 2D/轴对称原形。详见 `Docs/Verification/AERO_CFD_SU2_SMOKE_2026-12-29.md`。
- 校验 `validate` 全部通过：公式极限（NACA 1135 M1/M5/M100）、20 行圆柱表、7 个 AR 的 VLM、既有 5 份风洞参考文件行数/表头（HB-2 32、AGARD-B 146、Apollo 12、Cone 22、Sphere 32）、12 个 SU2 算例、2 个 CFD 可视化数据集（schema/表面/场网格）。
- CFD 可视化数据与查看器（2026-12-29 追加）：`Tools/AeroCfd/export_cfd_view.py` 将真实 SU2 圆柱算例后处理为紧凑 `cosmfoundry.cfd.view.v1` 数据集（`Tools/AeroReferenceData/cfd/cylinder_m03.cfd.json`、`cylinder_m2.cfd.json`，各 128 表面点、73×65 场网格、5–6 条等值线）；Aero Lab 新增 `CFD VIEW`（`SCosmAeroLab.cpp` + `CosmAeroCfd.h/.cpp`，`CosmFoundry.AeroLab.CfdReference` / `CosmFoundry.Rendered.AeroLab` 验证），Aero Monitor 新增 `CFD / SU2 离线参考` 视图（`--view cfd`、`--cfd-dir`、`--cfd-case`，`Test.ps1` 第 8 节验证）。数据来自 16384 四边形粗网格与有限迭代（M0.3 为非定常尾流快照，M2 为 8000 步 CD≈1.47±0.03），仅作离线参考可视化，不是网格收敛/风洞验证结果；见 `Docs/Verification/AERO_CFD_VIEW_2026-12-29.md`。

## 6. 下一阶段（Phase 3，部分实施：2026-12-31 超声速升力/阻力修订）

- **已实施（2026-12-31）**：`WingForce` 增加 `(M-1.2)²` 超声速升力斜率衰减与 `K_sup=0.20√(M²-1)` 升致阻力下限（以 NACA TN 3300 AGARD-B M1.62/1.94/2.41 标定）；F-35A `AircraftComponentForce`/`AircraftLumpedForce` 对平尾/垂尾施加同一 `AircraftLiftMachFactor(M)`，并以全 Ackeret 平板 `K=0.25√(M²-1)` 作为升致阻力下限，F-35A 波阻面积 1.281 m² 总量不变、其中 0.28 m² 分摊给平尾（0.08×2）和垂尾（0.06×2）以显式计入尾翼波阻/配平阻力。验证：`CosmFoundry.AeroValidation.AgardBSupersonic`、`CosmFoundry.Part.F35A.Supersonic`、`CosmFoundry.Flight.F35ASupersonicPass`。
- **未实施**：翼面/尾翼小面板 VLM 或源汇机身耦合、翼身/多翼下洗上洗、后掠/翼型/超声速前缘判别，以及逐件附加力矩输出（支持净力抵消时的纯力偶/铰链力矩）。
- 控制面偏转、铰链力矩、滚转/俯仰操纵效能与气动弹性限制。
- Re/Kn 相关摩阻与稀薄流修正（补公开自由分子流/低 Re 数据）；Apollo 背壳/配平 L/D。
- 26/50 方向波瓣或体素/切片网格 + 面积律波阻、并联助推器强干扰；按 `cases.json` 生成 12 类生产体拟合网格并做网格收敛/风洞对照、超声速高 Mach 数值稳定性调参，以及真实 RANS 结果入库；补 F-35A 公开超声速风洞/CFD 逐点数据（目前只有 AGARD-B 通用标模公开实验数据）。
- AeroLab/Aero Monitor 显示局部条带、尾流阴影、局部 Cp 与 `cosm.Aero.Model` 对比曲线。

## 7. 原则与风险

- 不在运行时跑三维 RANS/LES；不引入 O(n²) 遮挡；所有缓存构建保持一次性，逐步测 20/100/500/10000 件耗时。
- 数据先行、来源/容差/缺口可查；CFD 与风洞不一致时保留两者，不能把拟合值冒充实验数据。
- 新模型默认开启但保留 CVar 回退；既有基线测试显式记录每一次模型修订导致的预期变化（本轮：AGARD-B 12° 阻力、牛顿横流下的 HB-2 高 Mach CNα 补偿）。
