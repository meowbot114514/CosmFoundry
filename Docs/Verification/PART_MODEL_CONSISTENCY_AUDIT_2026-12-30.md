# 全目录部件：建模 ↔ 气动 ↔ 刚体模型一致性审计（2026-12-30）

> 问题：除 F-35A 外，其余所有火箭/航天部件是否都做到“视觉建模 = 气动模型 = 刚体物理模型”统一？
>
> **状态（2026-12-31 更新）**：本文 §1–§6 是修复前基线审计；第一轮修复改动与验证见 **§7.1–§7.3**（圆截面刚体凸包/COM/惯性、51 个部件模型实测气动面积、3 个标签修正、F-35A 对称凸包）。第二轮（2026-12-31）完成：2 个 Sphere 椭球刚体、5 个 Wing 的 GLB 凸包刚体（含凸包 COM/惯性）、`f35a` 15 个对称凸包运行时接入（Chaos 多凸包+质量份额、接触角点/支撑）、`validate_fleet.py` 覆盖 ORIGINAL 18 件，以及 VAB 所有数值编辑项的滑块；见 **§7.4**、§8 与 [VAB 部件可编辑功能验证](VAB_PART_EDITOR_2026-12-30.md)。
>
> **结论：只在“包络/尺寸/轴向”层面统一；在“形状/碰撞代理/质心惯性/气动参考面积与阻力类别”层面并未全部统一。**
> 95 个目录部件中，86 个有已导入的 CF25R 模型/`SM_<id>`（GLB 包络为 `SizeM` 的 98.6%–100% 且居中），1 个 `fairing_m` 有 Art 旧模型（3.4 m 罩，未导入 SM、实际走程序化环），8 个整流罩组件由程序化网格渲染；但刚体碰撞 **92/95 为外接 Box**（仅 3 个 adapter 为 Frustum），气动按 6 种 `AeroShape` 标签套用解析面积/阻力表，存在发动机/降落伞/锥体侧面积系统性偏差、若干标签与视觉外形不符、COM/惯性按方盒近似等问题。F-35A 则是单独一套 17 盒（上一轮已用 SU2 验证与真实网格偏离较大，并已做凸包细化原型）。

- 日期：2026-12-30
- 范围：`CosmVesselPartCatalog.cpp` 的 95 个目录部件（`Seeds()`）及其 `Art/CF25R/<id>/<id>.glb` / `mechanisms.json`、`FCosmPartPhysicsSpec`、`CosmVesselAero::BuildParts`、`ACosmChaosVesselBody`/`BuildHullContactCache`。不在范围内的：37 个 reserved（未入目录、无 `/Game/CF25/SM_*`）、9 个辅助 CF25R 模型（`fuselage/cockpit/wing_left/wing_right/tail_fin/stabilizer/jet_left/jet_right/payload`）。
- 工具/复现：`python Tools/PartStudio/audit_model_consistency.py`（读取 GLB 顶点 → 凸包体积/质心/投影轮廓面积，对照 `SizeM` 与 `BuildParts` 公式）；明细：`Art/CF25R/part_consistency_audit.json`、`part_consistency_audit.csv`。既有 `Tools/PartStudio/validate_fleet.py` 仍 **PASS（105 models, 1,710,700 triangles）**，但它只校验模型包络/FBX/材质槽与 UE 绑定，不校验物理/气动一致性。
- 相关：[F-35A SU2 气动验证](F35A_SU2_AERO_VALIDATION_2026-12-30.md)、[F-35A 刚体物理几何细化方案](../Design/F35A_PHYSICS_GEOMETRY.md)。

## 1. 总览

| 维度 | 现状 | 是否统一 |
|---|---|---|
| 目录模型资源 | 95 部件：86 个有 `<id>.glb` 且导入 `SM_<id>`（另 9 个 `SM_*` 是辅助模型）；8 个整流罩组件（`fairing_s`、`fairing_xl`、`cfp-000042..47`）无模型，由 `CosmVesselFairingMesh` 程序化网格按 `SizeM` 生成；`fairing_m` 有 Art GLB（3.4 m 旧罩）但无 `SM_fairing_m`、不绑定，实际也走程序化环 | 基本统一（`fairing_m` 例外，见 §4） |
| 包络 / 比例 / 轴向 | 86 个非 legacy GLB 的三轴包络 / `SizeM` 全部在 **0.986–1.000**、包围盒居中；`Visual.MeshScaleM = SizeM`、FBX 为单位立方映射；轴向统一 +Z 为高度/对接轴 | **是**（96–100% 填充包络的约定） |
| `Visual.Shape` ↔ `AeroShape` | 均来自 seed 的同一 `ECosmPartShape`（6 类：Cylinder 44、Cone 26、Cube 15、Wing 5、Sphere 4、Aircraft 1） | 是（同一来源），但该标签不总等于真实模型外形（§3） |
| 刚体碰撞代理 | **92 Box / 3 Frustum**（`adapter`、`adapter_s`、`adapter_l`）；`CollisionProxy` 枚举中的 `Sphere/Capsule/None` 在代码中从未使用；`CollisionProxyExtentM` 从未赋值 | **否**：圆/锥/球/盘/薄翼全部用外接方盒 |
| 质量特性（COM/惯性） | 除 `f35a` 与 3 个 Frustum adapter 外：COM = 部件原点；惯性 = `SizeM` 实心方盒公式（`GetInertiaPerKgM2`），无按形状分配 | **否**：变截面部件质心偏移、方盒惯性偏差 1.3–1.7× |
| 气动类别与参考面积 | 由 `AeroShape` + 业务标志（engine/parachute/heatshield/frustum/wing）在 `BuildParts` 中推导：body-round 36、cube 15、engine-blunt 13、sharp-cone 9、parachute-blunt 6、wing 5、sphere 4、heatshield 3、frustum 3、aircraft 1 | **部分**：圆柱/方盒/球/3 个 frustum 较准；发动机、降落伞、锥体、部分球/立方标签偏差大（§3） |

数量汇总（审计脚本输出）：
- `round_visual_parts = 62`（视觉为圆柱/锥/球/盘/钟形等圆截面，`roundness < 0.88`），其中 **59 个仍是 Box 碰撞**，仅 3 个 Frustum；`com_z_gt_4pct = 39`，`com_z_gt_10pct = 14`。
- Box 代理体积 / 视觉凸包体积：中位 **1.55×**，P90 **2.44×**，最大 **3.86×**；**44 个 ≥1.5×、17 个 ≥2×**（3 个 Frustum 为 0.985–0.997×，与模型吻合）。

## 2. 刚体物理几何：哪些不统一

### 2.1 碰撞代理

- 目录代码里只有 `adapter_s/adapter/adapter_l` 调用了 `ConfigureFrustum(...)`（`CosmVesselPartCatalog.cpp:697-699`）；其余全部落到默认 `ECosmCollisionProxy::Box`。`ECosmCollisionProxy::Sphere/Capsule/None` 在仓库中没有被任何代码引用，`CollisionProxyExtentM` 也从未被赋值。
- 后果：
  - 26 个视觉圆柱（燃料箱、服务舱、SRB、对接环等）：Box 体积/凸包 ≈ **1.27–1.30×**，方盒角点比圆柱面外凸 41% 半径；地面支撑/碰撞/装配间隙按方盒角点算。
  - 圆锥/锥台/指令舱（`pod_mk1/mk3`、`nose_cone*`、`pod_mk2`、`lander_can`、`antenna_dish` 等）：Box/凸包 **1.9–2.9×**（`nose_cone_s` 2.68、`nose_cone` 2.58、`nose_cone_l` 2.53、`pod_mk3` 2.41、`pod_mk1` 2.23、`pod_mk2` 2.20）。
  - 薄翼/鳍（`fin_basic` 2.98、`fin_avionics` 3.86、`winglet` 2.67、`fin_large` 2.22）与 `f35a` 单盒（2.92）：方盒包住整个后掠矩形，实际是薄楔形。
  - 薄圆盘（`decoupler_*`、`docking_*`、`heat_shield_*`、`cfp-000002` 等 8 个）：Box/凸包 1.2–1.95×。
  - 小型异形（`antenna` 2.88、`goo` 1.97、`landing_leg*` 1.9–2.16、`cfp-000048` 1.86、`cfp-000049` 1.98）。
- 效果：刚体撞地/撞船/装配时的接触范围、滚动/卡滞行为与视觉轮廓不一致；薄翼/细长天线/引擎边缘尤其明显。解析接触（`BuildHullContactCache` + `SelectHullSupportPoints`）与 Chaos 形状（`ACosmChaosVesselBody::BuildCompound`）都只认 Box/Frustum。

### 2.2 质量特性

- `CenterOfMassM`：除 `f35a (0,0,-0.735)` 和 3 个 Frustum adapter 由 `ConfigureFrustum` 解析计算外，其余 91 个目录部件均为 `(0,0,0)`。
- 视觉凸包质心偏移 `|z|/H > 4%` 的有 **39/87** 个（>10% 有 14 个）：`antenna` 21.7%、`nose_cone_s/l/cone/xl` 18–19%、`parachute_drogue` 13.7%、`pod_mk3` 12.9%、`cfp-000048` 12.6%、`cfp-000002` 11.1%、`pod_mk1` 10.5%、`heat_shield_*` 8.8%、`solar_*` 9–10% 等。即重的一端（底/座）在物理上仍被当成几何中心。
- 惯性：`GetInertiaPerKgM2` 无 `InertiaDiagKgM2` 时用 `SizeM` 方盒公式。对标准形状的偏差：圆柱绕轴 `Izz` 方盒 D²/6 vs 圆柱 D²/8（**+33%**）；球 方盒 D²/6 vs 球 D²/10（**+67%**）；锥体更大。只有 3 个 Frustum 用了圆台积分公式（`ConfigureFrustum`）。

## 3. 气动模型：与视觉建模的偏差

`BuildParts` 的参考几何完全由 `SizeM + AeroShape + 标志` 解析给出；把每个 GLB 的凸包投影（轴向 XY、侧向 YZ/XZ）当作“视觉真实轮廓”，比值 = 模型参考面积 / 实际轮廓面积（1.0 为一致）。主要偏差（全部 87 个 GLB，>15% 才列出）：

| 部件组（数量） | 模型做法 | 模型/实际轮廓比 | 说明 |
|---|---|---:|---|
| **发动机 13 个**（`engine_*`、`srb_*`） | 标签 `Cone` → 引擎标志 `AxialCd=ReverseCd=0.84`；侧面积仍按**三角形** `0.5·D·H` | 侧面积 **0.52–0.64×**（少算 36–48%） | 实际钟形/圆柱机身轮廓是三角形 1.6–1.9 倍；没有用尾喷口直径的 Frustum/钟形截面 |
| **降落伞 6 个** | `parachute`/`_drogue`/`_mk25` 标签 `Cone` → 钝体 Cd 但侧面积三角形；`parachute_s/l/xl` 标签 `Cylinder` → 矩形侧面积 | Cone 组 **0.58–0.65×**；Cylinder 组接近 1.0 | 同类伞包因标签不同用了两种侧面积公式 |
| **锐锥 9 个**（4 个 `nose_cone*`、`antenna`、`pod_mk3` 共 6 个有 GLB，另 3 个 `cfp-000045..47` 为程序化整流罩鼻锥） | `bSharpCone` → TN D-3088 锐锥表 + 三角侧面积 `0.5·D·H` | 实测 6 个侧面积 **0.70–0.84×**（少算 16–30%） | 实际锥体多为曲线母线（ogive/抛物线），且 `pod_mk3` 是钝头指令舱却走锐锥表 |
| **`pod_mk2`（Mk2 Lander Can）** | `Cylinder` → 侧面积 `D·H` 矩形 | 侧面积 **1.35×**（多算 35%） | 视觉是收顶的锥台/胶囊舱 |
| **热盾 3 个**（`heat_shield_s/m/xl`） | `Cylinder` + `bHeatShield`（ReverseCd 1.28）；侧面积矩形 `D·H` | 侧面积 **1.21×**；轴向 1.01 | 实际为薄碟形，侧投影远小于矩形 |
| **`pod_mk1`** | `Sphere` → 球阻力表（各向同性、无升力），轴向/侧向圆盘面积 | 面积比 1.00–1.07 | 视觉为锥台形指令舱（底 r 0.85→顶 r 0.40，`frustum/tapered`），并非球体 |
| **`antenna_optical`** | `Sphere`（2.0×2.0×0.8 扁球） | 侧面积 0.83–0.89× | 视觉是矮圆柱（r 1.0→0.99→0.80） |
| **`probe_octo`** | `Cube`（0.7×0.7×0.35） | 轴向面积 **1.21×** | 视觉是八棱柱（roundness 0.77），方盒面积多算 21% |
| **`cfp-000006`（2.5 m 格栅翼）** | `Wing`，`WingAreaM2=0.5`、`LiftCoeff=0.15` | 包围平面面积（YZ）**1.65 m² → 0.30×** | 格栅多孔可解释一部分，但 0.5 m² 相对 1.5775×1.115 m 边框偏小，建议记录有效孔隙率 |
| **`fairing_m`（遗留模型）** | `Cylinder` 环 2.5×2.5×0.2；但 CF25R `mechanisms/envelope` 与 GLB 是 **3.4 m** 高的旧整流罩（`17×` Z） | 侧面积比 0.067 | 目录 `SizeM.Z=0.2` 是接口环，实际渲染走 `CosmVesselFairingMesh` 程序化环；`SM_fairing_m` 疑似遗留未清 |
| `cfp-000048`（ATL-1 着陆腿）、`landing_leg*` | `Cylinder` 圆体（侧面积矩形/轴向圆） | `cfp-000048` 轴向 0.83×、侧 1.64×；腿侧 1.78–1.84× | 视觉为方盒+脚垫的支腿机构；方盒/圆柱都不贴合 |
| 小型倒角件（`rcs_thruster*`、`antenna_omni`、`solar_*`、`cfp-000049`） | `Cube` | 1.18–1.24×（`cfp-000049` 侧 X 1.63×） | 视觉带倒角/楔形，偏差较小 |
| 圆柱/方盒主体（燃料箱 10、服务舱、电池、科学箱等） | `Cylinder`/`Cube` | 轴向 1.00–1.01×，侧 1.00–1.01×；Cube 1.00–1.24× | **统一良好** |
| 尾翼/翼面 5 个（`fin_basic`、`fin_avionics`、`winglet`、`fin_large`、`cfp-000006`） | `Wing`：`WingAreaM2`、`LiftCoeff`、AR=span²/area；升力系数 = `LiftCoeff`（sin 2α 形式，峰值系数） | `fin_*`/`winglet` 的 `WingAreaM2` 为实际平面面积的 **0.90–0.93×**（差 7–10%）；`cfp-000006` 0.30× | 前 4 个翼面积基本一致；`LiftCoeff` 为 0.2/0.4/0.6/0.25（各部件峰值不同，属于标定值） |
| 3 个 Frustum adapter（`adapter*`） | `ConfigureFrustum` 圆台：侧面积梯形、COM/惯性圆台积分、碰撞 Frustum 凸包 | 侧/轴 0.99–1.00×；体积/凸包 0.985–0.997× | **唯一做到建模/气动/刚体三者统一的 3 个部件** |
| `f35a` | 17 个手工气动盒 + 单盒碰撞 + 3.323×10.722×15.670 m 包络；真实网格 GLB 凸包体积 191 m³ vs 单盒 558 m³ | 单盒/凸包 2.92×；气动 17 盒与真实网格偏差详见 SU2 报告 | 已另立 [F-35A 凸包细化方案](../Design/F35A_PHYSICS_GEOMETRY.md) |

补充：
- **统一良好的部分**：所有 86 个非 legacy GLB 的 `SizeM` 与实际包络误差 <1.4% 且居中；燃料箱/圆柱舱段的轴向/侧向面积误差 ≤1%；3 个 Frustum adapter 三类模型完全一致；程序化整流罩组件（8 个）的网格尺寸直接取 `SizeM`（直径/高度），与碰撞/气动同一包络。
- **气动标签与视觉不一致但代码已显式处理的**：`Sphere` 类别在 `BodyForce` 中按投影椭圆面积计算（注释说明用于非球形 “Sphere” 部件保持轮廓且不产生升力）——`pod_mk1`、`antenna_dish`、`antenna_optical`、`goo` 属于这一类；`heat_shield`/`parachute`/`engine` 也由 `BuildParts` 的专用标志改写系数，但参考面积仍按标签几何公式。

## 4. 资产/目录层面的单点不一致

- **`fairing_m`**：`Art/CF25R/fairing_m/mechanisms.json` 的 `envelope = {diameter: 2.5, height: 3.4}` 且 GLB/FBX 是 3.4 m 高的旧整流罩（含 barrel+nose 约束外形）；目录 `fairing_m` 是 “2.5 m Fairing Interface Ring”，`SizeM = (2.5, 2.5, 0.2)`，`FairingRole=InterfaceRing`、`FairingLegacyHeightM=3.4`（`ConfigureFairingPart`）。`Content/CF25` 中没有 `SM_fairing_m.uasset`，`BindCF25Visual` 不会绑定它；实际渲染走 `CosmVesselFairingMesh` 的 `GetFairingRingMesh()` / legacy 程序化段。建议：清理 `Art/CF25R/fairing_m` 的旧 GLB/mechanisms（或更新为环模型）；`validate_fleet.py` 因跳过 `ORIGINAL` 集合（含 `fairing_m` 等 18 个原始 ID）而未捕获该 17× Z 偏差。
- **8 个无 CF25R 模型的目录部件**：`fairing_s`、`fairing_xl`（接口环）与 `cfp-000042..47`（barrel/nose 段）——这是设计如此（程序化整流罩网格，按 `SizeM` 与花瓣数生成），不是缺失；`fairing_m` 也属于同类但多了一个遗留 CF25R 模型。
- **37 个 reserved ID**：仅有 `Art/CF25R` 模型和 `RESERVED_SIZE`，不在目录、无 UE 资产，本次不评估其物理；9 个 auxiliary 模型（`fuselage` 等）用于飞机构建，非目录部件。

## 5. 建议（按优先级）

1. **把一致性审计变成常规门禁**：将 `Tools/PartStudio/audit_model_consistency.py` 的阈值检查（包络比 0.96–1.0、圆体不得用 Box、参考面积/轮廓比 0.85–1.15、COM 偏移等）接入 `validate_fleet.py` 或 CI；保留 `part_consistency_audit.json/csv` 作为基线。先把 `ORIGINAL` 18 个部件也纳入包络校验（至少能抓出 `fairing_m`）。
2. **刚体几何路线（与 F-35A 方案一致）**：
   - 轻量路线（改动小）：按 `AeroShape` 给 `ECosmCollisionProxy` 接线——`Sphere`→球（半径由 `SizeM.X/2`）、`Cone`→Frustum/锥（底径 `SizeM.X`、顶径/锐度按模型）、`Cylinder`→圆柱或 16 边棱柱凸包、`Wing`→薄凸包；`Sphere/Capsule/Frustum` 枚举与 `BuildHullContactCache`/`ACosmChaosVesselBody` 已经具备凸包/角点通道，只差按形状生成点集与解析支撑。仅把 3 个 Frustum 扩展为 62 个圆/锥体即可消除 59 个 Box 过包。
   - 完整路线：对 87 个 CF25R 模型复用上一轮 `build_f35a_hulls.py` 的凸包提取（每个部件 1 个或少量凸包，如 `fin_*` 用薄凸包、发动机用 2 段钟形凸包），写入 `FCosmPartPhysicsSpec.HullShapes`；`SizeM` 保留为包络与兼容回退。
3. **质量特性**：为圆/锥/球形部件增加解析 COM/惯性（如 `ConfigureFrustum` 的模式扩展 `ConfigureCylinder/ConfigureSphere/ConfigureCone`），锥/舱段 COM 沿 Z 偏移（`nose_cone*` ~18–19% H、`pod_mk3` 12.9%、`pod_mk1` 10.5%），惯性由方盒改为圆柱/球/锥解析值；总质量不变。
4. **气动参考面积与标签**：
   - 发动机 13 个：改用模型实际轮廓（或尾喷口直径的 Frustum）侧面积，现模型只给 0.52–0.64×；
   - 降落伞（Cone 三个 0.58–0.65×）与 `nose_cone*`/`pod_mk3`（0.70–0.84×）侧面积按曲线母线/实际投影修正；`pod_mk2`（1.35×）、`heat_shield_*`（1.21×）收窄；
   - 标签修正候选：`pod_mk1`（Sphere→锥台/指令舱）、`pod_mk3`（Cone→钝体）、`antenna_optical`（Sphere→圆柱/扁盘）、`probe_octo`（Cube→八棱柱/圆柱近似）、`cfp-000048`/`landing_leg*`（圆体→方盒/凸包）；
   - `cfp-000006` 格栅翼：补充孔隙率/有效面积说明或按实际投影面积 1.65 m² 重新标定；
   - `f35a`：按 `Docs/Design/F35A_PHYSICS_GEOMETRY.md` 接入 15 个凸包并替换 17 个手工气动盒后复跑 SU2 对比。
5. **数据清理**：处理 `fairing_m` 遗留 3.4 m 模型（更新或不再绑定 `Visual.Mesh`）；把 `validate_fleet.py` 对 `ORIGINAL` 的尺寸校验补上。

## 6. 附：逐部件数据

- 全部 95 行（含 `dims / glb_ext / ext_ratio / shape / aero_class / proxy / proxy_vs_hull / roundness / visual_class / ax_ratio / sideX_ratio / sideY_ratio / hull_centroid / com_z_frac / wing_area / lift_coeff / r_profile`）：`Art/CF25R/part_consistency_audit.csv` 与 `part_consistency_audit.json`。
- 关键样例（明细 CSV 可查）：

| id | shape | 视觉类（roundness） | proxy | proxy/凸包 | 面积比 ax / side | COM z/H |
|---|---|---|---|---:|---|---:|
| tank_m | Cylinder | cylinder (0.71) | Box | 1.29 | 1.01 / 1.01 | ~0 |
| engine_forge | Cone | inverted bell (0.71) | Box | 1.72 | 1.01 / 0.58 | ~0 |
| nose_cone_l | Cone | cone/tapered (0.71) | Box | 2.53 | 1.00 / 0.76 | 0.187 |
| parachute | Cone | cone/tapered (0.71) | Box | 1.75 | 1.01 / 0.60 | 0.094 |
| heat_shield_m | Cylinder | flat round disk (0.71) | Box | 1.74 | 1.01 / 1.21 | 0.088 |
| pod_mk2 | Cylinder | cone/tapered (0.71) | Box | 2.20 | 1.00 / 1.35 | 0.081 |
| pod_mk1 | Sphere | cone/tapered (0.71) | Box | 2.23 | 1.00 / 1.06–1.07 | 0.105 |
| antenna_optical | Sphere | other round (0.71) | Box | 1.62 | 1.00 / 0.83–0.89 | 0.057 |
| probe_octo | Cube | cylinder (0.77) | Box | 1.25 | 1.21 / 1.02 | 0 |
| fin_basic | Wing | box/cube (1.00) | Box | 2.98 | — / WingArea 0.916× | 0.016 |
| adapter | Cone | cone/tapered (0.71) | Frustum | 0.99 | 1.00 / 1.00 | 0.107（已解析） |
| fairing_m | Cylinder | cone/tapered (0.71, legacy 3.4 m) | Box | 0.09 | 1.01 / 0.07 | 1.42（模型 3.4 m） |

（面积比为“模型参考面积 / 实际轮廓凸包面积”：1.0 最佳；>1 模型偏大，<1 模型偏小。）

## 7. 第一轮修复记录（2026-12-30）

### 7.1 改动

- **数据字段**（`CosmVesselTypes.h`）：`FCosmPartPhysicsSpec` 新增 `AeroAxialAreaM2 / AeroSideAreaXM2 / AeroSideAreaYM2`（0 = 沿用 AeroShape 公式，非 0 时由 `CosmVesselAero::BuildParts` 直接采用模型实测投影面积）与 `bRigidBodyRoundHull` + `ConfigureRoundHull(TopDiameterM)`（复用 Frustum 32 边凸包与圆台 COM/惯性解析公式，但 `AeroUsesFrustum()` 为 false，气动仍走 `AeroShape` 分支）。
- **刚体圆截面凸包**（`CosmVesselPartCatalog.cpp`，`ConfigureModelGeometry`）：46 个圆截面 `Cylinder`（顶径 = `SizeM.X`，含台阶/圆盘/舱段）+ 22 个 `Cone`（顶径取自 CF25R GLB 径向轮廓 85–98% 高度带；3 个 `cfp-000045..47` 程序化整流罩鼻锥取 4% 直径；3 个 adapter 保持原 `ConfigureFrustum`）共 **71/95** 部件改为 32 边圆截面刚体凸包（原来只有 3 个），COM/惯性按圆台/圆柱/锥体积分（圆柱 `Izz` 修正 −25%，COM 按锥度向宽端偏移）。Box 仍用于：2 个 Sphere（`antenna_dish`、`goo`）、15 个 Cube、5 个 Wing、`cfp-000048`（非圆截面）、`f35a`。
- **气动参考面积**：51 个部件的轴向/侧向参考面积改为 GLB 轮廓凸包投影实测值（发动机 13 个侧面积 0.5→0.55–0.64× 修正到位、降落伞、锥体、热盾、`pod_mk2`、`pod_mk1`、`pod_mk3`、`antenna_optical`、`probe_octo`、着陆腿等）；其余部件继续用 AeroShape 公式。
- **标签修正**：`pod_mk1`、`pod_mk3`、`antenna_optical` 由 Sphere/Cone 改为 `Cylinder`（`CatalogConsistency` 新分派：CylinderBody=39 CubeTable=15 Engine=13 SharpCone=8 Frustum=3 Wing=5 Parachute=6 SphereTable=2 HeatShield=3 Aircraft=1）。
- **F-35A 对称凸包**：`Tools/PartStudio/build_f35a_hulls.py` 输出严格镜像的 15 个凸包（772 顶点、89.9 m³、`symmetry_max_error_m = 0.0`），数据与三视图已重新生成（见 `Docs/Design/F35A_PHYSICS_GEOMETRY.md` §3）。
- **测试适配**：`CosmPartCatalogConsistencyTest` 改校验新约定（圆截面 hull 的 COM/惯性、模型面积覆盖、`AeroUsesFrustum()` 分派）；`CosmAeroLab.cpp` 的 reducer fixture 改用 `AeroUsesFrustum()` 计级；`CosmGameplayBaselineTests.cpp` 两处湿质心基准随 COM 修正更新：`10.819617 → 10.807046`、`19.714022 → 19.707168`（总质量/推力/燃料不变）。

### 7.2 验证（实际执行）

| 检查 | 结果 | 日志 |
|---|---|---|
| UBT `CosmFoundryEditor`（头文件改动，全量重编，`-MaxParallelActions=2`） | **Succeeded** | `f35\ubt_consistency3.log`（前两次 8/4 并行触发 cl C1076 编译器堆限制后降并行成功）；后续 `ubt_consistency4..7.log` 增量 |
| `CosmFoundry.Part.CatalogConsistency` | **PASS**；`Catalog audit: 95 parts -> CylinderBody=39 CubeTable=15 Engine=13 SharpCone=8 Frustum=3 Wing=5 Parachute=6 SphereTable=2 HeatShield=3 Aircraft=1` | `Saved/Logs/Tests-20261230-210305.log` |
| `CosmFoundry.Part`（全部 36 个部件测试，含 `F35A`/`CF25R`/`AeroLab` 契约） | **PASS 36/36** | `Tests-20261230-210350.log` |
| `CosmFoundry.AeroLab`（含 `ReducerPhysics` frustum 积分与 `adsorber` 校准） | **PASS 5/5** | `Tests-20261230-210645.log` |
| `CosmFoundry.Vab` | **PASS 7/7** | `Tests-20261230-211051.log` |
| `CosmFoundry.AeroValidation` | **PASS 8/8** | `Tests-20261230-211123.log` |
| 游戏 `CosmFoundry.Flight.F35ALaunch + CosmFoundry.Baseline.AssemblyLaunch` | **PASS 2/2**；F-35A `rotate 68.1 m/s at 236 m, liftoff 97.6 m/s at 509 m, lateral -0.3 m, max pitch 12.5 deg, climb 5.0 m, fuel 8227 kg` 保持不变 | `Saved/Logs/GameplayTests-20261230-211017.log` |
| 游戏 `CosmFoundry.Flight.RigidBody.AdapterCompound` | **PASS**（Frustum 凸包 Chaos 质量一致） | `GameplayTests-20261230-211208.log` |

### 7.3 第一轮后剩余项（已在 §7.4 大部分完成）

- ~~2 个 Sphere、5 个 Wing、`f35a` 多凸包~~：已于 §7.4 完成。
- 仍保留 Box：15 个 Cube（立方体/方盒部件 Box 为精确凸包；`probe_octo` 八棱柱/`rcs_thruster` 等仅圆角差异）与 `cfp-000048`（非轴对称着陆腿，保留 Box 以保持腿伸展/摆动特殊接触逻辑）。`fairing_m` 遗留 3.4 m Art 资产仍未删除/重建（目录不绑定 `SM_fairing_m`，渲染走程序化环）。
- 气动系数/标签进一步核对（如 `cfp-000006` 格栅翼孔隙率、`probe_octo` 八棱柱等）；`cfp-000006` 刚体已改为 GLB 凸包（体积 0.355 m³）。

### 7.4 第二轮修复记录（2026-12-31）

- **2 个 Sphere → 椭球刚体**：`FCosmPartPhysicsSpec` 新增 `IsEllipsoid()` / `ConfigureEllipsoid()`（`CollisionProxy=Sphere`，COM=原点，`I = m/5·(Rj²+Rk²)`），`antenna_dish`（1.2×1.2×0.5）与 `goo`（0.6 球）启用；`EllipsoidPoints`（24×12 采样）供 Chaos 凸包与接触角点，`EllipsoidSupportM` 提供解析支撑；气动仍走 `Sphere` 分支。
- **5 个 Wing/鳍 → GLB 凸包刚体**：`CosmWingCollisionHulls.inl` 由 GLB 顶点 `ConvexHull` 生成（`fin_basic` 90 点/0.3073 m³、`fin_avionics` 94/0.4181、`fin_large` 92/1.4404、`winglet` 86/0.1294、`cfp-000006` 161/0.3553）；`FCosmCollisionHull` 存 `VerticesM/VolumeM3`，同时用凸包四面体积分写入各部件的凸包 COM 与单位质量惯性（`CenterOfMassM`/`InertiaDiagKgM2`）。
- **`f35a` 15 对称凸包运行时**：`CosmF35ACollisionHulls.inl`（15 包、772 点、89.93 m³）写入 `HullShapes`；`FCosmPartPhysicsSpec` 通用 `HullShapes/HasHullShapes()/HullPointsLocalM()/HullSupportM()/VolumeM3()`；`IsHullShaped()` 统一 Frustum/椭球/凸包。`CosmChaosVesselBody::BuildCompound` 对多凸包部件逐包建 `UProceduralMeshComponent::AddCollisionConvexMesh` 并用 `FCosmChaosShapeInfo::MassShare` 分配质量，`UpdateMassProperties` 同步；`BuildHullContactCache` 展开全部凸包顶点，`BottomM/Belly/EnterChaosSurface/Mount 支撑/ComputeLowestPartBottomM` 全部改用 `HullSupportM()`。F-35A 的 `SizeM/CG/惯性/三点起落架/气动标定` 不变。
- **基线影响**：四片径向机翼的凸包 COM 使默认火箭湿质心 `10.807046 → 10.806976 m`（`CosmGameplayBaselineTests` 已更新；分级后 19.707168 不变）；F-35A 真实凸包支撑使跑道起飞观测变为 `rotate 68.1 m/s at 236 m, liftoff 104.2 m/s at 588 m (lateral -0.4 m), max pitch 12.6 deg, climb 5.1 m, fuel 8215 kg`（`F35ALaunch` 仍 PASS，原 `97.6 m/s at 509 m / 8227 kg`）。
- **`validate_fleet.py` 覆盖 ORIGINAL**：默认校验集合加入 `ORIGINAL` 18 件并兼容旧 `mechanisms.json`（无 `size_m` 时取目录尺寸、允许旧 4 mm 偏心/旧槽位统计），结果 **PASS 123 models, 2,353,032 triangles**（原 105 models 只覆盖新机群）。
- **VAB 数值滑块**：着陆腿角度、引擎闭合罩长度、整流罩所选圈高度/半径、检查器 X/Y/Z/P/Y/R 全部带滑块；`BeginFineEdit/EndFineEdit + PushUndoForEdit` 保证拖动只入一次撤销栈；检查器可滚动。
- **验证日志**：构建 `f35\ubt_vab7/vab9/vab10.log`；`CosmFoundry.Vab` **PASS 8/8**（`Tests-20261231-010943.log`）；`CosmFoundry.Part` **PASS 36/36**（`Tests-20261231-011904.log`，含 `F35A.Catalog` 15 包/772 点/体积/支撑/镜像断言）；`CosmFoundry.AeroLab` **PASS 5/5**（`Tests-20261231-013722.log`）；`F35ALaunch+AssemblyLaunch` **PASS 2/2**（`GameplayTests-20261231-013401.log`）；游戏内滑块复验截图 `VAB_*_SLIDER*_2026-12-31.png` 与 `VAB_SLIDERS_PART_OPTIONS_2026-12-31.png`。`CosmFoundry.Vab` 通过全部断言的测试含 `PartEditing` 新断言（节点切换/高度半径回显/一次撤销恢复）。

### 7.5 第三轮：实际三角面投影 — 气动参考面积 — 刚体凸包自动一致性（2026-12-31）

- **自动证据工具**：新增 `Tools/PartStudio/model_consistency.py`，直接从 `Art/CF25R/<id>/<id>.glb` 读取真实三角面：
  - 用 1024 px 栅格化“投影三角形并集”计算轴向（XY）、侧向 X（YZ）、侧向 Y（XZ）轮廓面积；
  - 用 `scipy.spatial.ConvexHull` 计算实际模型凸包体积/质心/惯性；
  - 输出 `Art/CF25R/model_consistency_evidence.json`（85 个 GLB 部件）、`Private/CosmModelAeroAreas.inl`、`Private/CosmPartMultiHulls.inl`。
- **气动参考面积**：`GCosmModelAeroAreas` 改为引用生成的 `CosmModelAeroAreas.inl`，85 个部件中 82 个（排除 3 个有意保留解析圆台肩部公式的 adapter：`AeroUsesFrustum()`）的轴向/侧向参考面积改为真实三角面投影并集面积；原先基于“顶点凸包”的面积（对中空发动机、着陆腿、太阳翼等明显偏大）全部消失。
- **单部件分体凸包**：对单代理体积超过 GLB 凸包 25% 的 19 个部件（`pod_mk1/2/3`、`engine_spark/forge/mite`、`heat_shield_s/m/xl`、`cfp-000002/000005/000049`、`probe_octo`、`rcs_thruster/rcs_thruster_l`、`antenna_omni/antenna_optical`、`solar_s/solar_xl`）按 Z 向两带切分生成 2 个凸包（`CosmPartMultiHulls.inl`）并写入 `HullShapes`；每部件总凸包体积降到单全凸包的 0.62–1.00（不再是 1.26–1.98 倍的过包），同时用两带凸包体积分积分写入 `CenterOfMassM`/`InertiaDiagKgM2`。`HullSupportM/HullPointsLocalM/VolumeM3` 与 Chaos 多凸包共享同一数据；`pod_mk2` 从 12.76 m³ 降到 6.84 m³（GLB 凸包 7.37），`pod_mk3` 16.57→8.62（8.77），`pod_mk1` 3.86→2.13（2.20），`engine_forge` 15.51→7.26（11.63，保留钟形内凹）。
- **自动化测试**：新增 `CosmFoundry.Part.ModelConsistency`（`CosmPartCatalogConsistencyTest.cpp`）：读取证据 JSON，对 85 个 GLB 部件逐项断言 `BuildParts` 的轴向/侧向参考面积与真实三角面投影面积（8% 或 0.01 m² 容差）、`Physics.VolumeM3()` 不超过 GLB 凸包的 1.25 倍（着陆腿保留解析代理允许 2.0 倍；下界 0.35）、`HullShapes` 每包顶点/体积有效且总和等于 `VolumeM3()`；本次结果 **checked 85 GLB parts, 24 multi/convex-hull parts, 0 failures**。
- **验证与基线**：`CosmFoundry.Part(37)+Vab(8)+AeroLab(5)` 合计 **PASS 50/50**（`Tests-20261231-025407.log`）；`F35ALaunch+AssemblyLaunch` **PASS 2/2**（`GameplayTests-20261231-025439.log`）。多凸包/多带 COM 使默认火箭湿质心基准 `10.805793`（原 10.806976）、分级后 `19.702561`（原 19.707168），总质量不变；F-35A 逃逸/起飞指标不变（`rotate 68.1 m/s at 236 m, liftoff 104.2 m/s at 588 m, fuel 8215 kg`）。
- **仍保留**：`landing_leg`/`landing_leg_m`/`landing_leg_xl`/`cfp-000048` 保留解析腿代理（腿伸展/摆动/足端接触特殊逻辑，模型体积比 1.49–1.86 在测试白名单中）；其余 8 个 Cube/薄盒部件仍为 Box（其代理体积与 GLB 凸包比 ≤1.25，未触发多凸包阈值）；`fairing_m` 旧 3.4 m Art 资产仍未清理（运行时不绑定）。
- **可视化与拟真跑测**：`Tools/PartStudio/visualize_model_consistency.py` 生成三视图/凸包叠加图与仪表盘；`CosmFoundry.Flight.CF25RAscentToOrbit` 实跑入轨 **Pe=145.6 km, e=0.0038, fuel=5389 kg, maxQ=39.4 kPa**（`GameplayTests-20261231-030135.log`）。详图与数据见 [模型一致性可视化与拟真](MODEL_CONSISTENCY_VISUALS_2026-12-31.md)。

## 8. 机库部件可编辑选项（已实现，2026-12-31）

详细实现、操作说明、数据结构、验证日志与游戏内截图见 [VAB_PART_EDITOR_2026-12-30.md](VAB_PART_EDITOR_2026-12-30.md)。与原设计约定的对应关系：

1. **所有部件点击弹出可拖动浮动窗**（2026-12-31 改版）：`SCosmVabScreen` 新增 `BuildPartOptionsPanel` + `SCosmFloatingDragHandle`（`SConstraintCanvas` 绝对定位，拖标题栏移动），点击任意部件都显示浮动窗：公共部件摘要 + `X/Y/Z/P/Y/R` 滑块；整流罩追加 `PETALS` 滑块（2–6→2/3/4/6）与 3D 绘制控制，着陆腿追加角度输入/滑块/±5 按钮，引擎追加闭合罩开关/长度滑块。
2. **可编辑配置载体**：`FCosmVabPart` / `FCosmVesselPartInstance` 挂 `FCosmPartCustomization { LegDeployAngleDeg, bClosureShroud, ClosureShroudLengthM }`；`FCosmFairingConfig` 扩展 `TArray<FCosmFairingProfileRing> Profile { HeightM, RadiusM } + bProfileClosed + ProfileCursor`；贯通 `BuildDefinition`/`RebuildFromDefinition`、VAB craft JSON、`FCosmVesselPartSave`/`CosmSaveSubsystem` 存档。
3. **整流罩 3D 实时绘制**（2026-12-31 改版，取消窗口内平面绘制）：点击整流罩接口弹出可拖动浮动窗；`START DRAWING FAIRING` 进入 3D 绘制模式（`BeginFairingDrawing`/`UpdateFairingDrawing`/`ConfirmFairingDrawingRing`），相机自动 `FocusOn` 取景并缓慢 `Orbit`；鼠标射线与“过环轴面向相机竖直平面”求交，竖直移动控当前圈高度、横向控半径、移到中轴自动闭合；左键确认当前圈并在上方生成下一活动圈（闭合时左键结束），右键/ESC 结束，`STOP DRAWING`/`CONFIRM RING`/`CLOSE TOP`/`REMOVE LAST`/`CLEAR PROFILE` 按钮同步；`PETALS` 用滑块设置 2/3/4/6；鼠标在浮动窗/侧栏上时绘制忽略；`CosmVesselFairingMesh::GetFairingProfileMesh` 按环列表旋转放样并按花瓣分缝，`ComposeFairingLayers` 实时替换堆叠套件；抛罩按花瓣切成单瓣剖面碎片，环留在飞行器上。旧 `SCosmFairingProfileEditor` 平面控件已不挂载。
4. **引擎闭合罩**：`ComposePartLayers` 对启用引擎追加程序化 boattail 闭合罩（三段半径 0.74R→0.93R→1.07R，默认长度按引擎高度/上限 0.65 m，可自定义长度/自动），VAB 浮动窗可开关与改长度。
5. **着陆腿角度**：`landing_leg*`/`cfp-000048` 展开角 0–75°（0 = 默认直腿，保持原标定 foot/LegStrokeM）；`GetCustomizedBaseTransform` 驱动视觉/细节层/VAB 预览/批处理；`CosmDeployedLegFootLocalM`/`CosmDeployedLegBoxCenterLocalM` 驱动 `LegTipLocalM`、最低点间隙、`EnterChaosSurface` 修正与 Chaos 复合碰撞盒。
6. **验证**：新增 `CosmFoundry.Vab.PartEditing`（`CosmVabPartEditingTest.cpp`）覆盖剖面规则/API/网格/抛罩/存档往返、着陆腿角度与视觉/足端、引擎闭合罩开关/长度/网格层、`BuildDefinition` 传递；`CosmFoundry.Vab` 8/8、`CosmFoundry.Part` 36/36、`CosmFoundry.AeroLab` 5/5、`F35ALaunch+AssemblyLaunch` 2/2 全部 PASS，且 §7 修复保持；游戏内 `-CosmStockCraft=cosmfoundry.base:cf25_pathfinder` + `-Game` 实际点击验证浮动窗、着陆腿 +5°×4→20°、引擎闭合罩 ON、整流罩竖向剖面拖拽建环/拖回中轴闭合，截图为 `Docs/Verification/VAB_*_2026-12-31.png`。
