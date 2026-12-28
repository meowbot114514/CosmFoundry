# 部件刚体/建模/气动一致性审计与外形阻力表（2026-12-28）

在 `main`（第三轮轴向阻力提交 `0fc76ae` 之后）先逐件审计目录全部 **94** 个部件的刚体、视觉建模与气动分派，再做几何/分派一致性修订，并按已入库的公开实验数据完成 `Sphere`/`Cube` 的 `Cd(M)` 表。本轮不引入新的拟合常数，HB-2 与 AGARD-B 参考模型结果保持不变；详细数据来源与容差见 [AERO_VALIDATION.md](../Design/AERO_VALIDATION.md) §4.4.1c 与 [AERO_REFERENCE_DATA.md](../Design/AERO_REFERENCE_DATA.md) §9.8。

## 1. 审计方法与范围

- 新增自动化审计 `CosmFoundry.Part.CatalogConsistency`（`Plugins/CosmVessel/.../Tests/CosmPartCatalogConsistencyTest.cpp`）：遍历 `CosmPartCatalog::GetPartIds()` → `CreatePart` → 临时 `UVesselDefinition` → `BuildParts` → `SolveParts`，逐件检查元数据、刚体约定、轮廓面积、气动分派并在 M1.0/M2.0 等节点探测实际前体 Cd（圆台另加等效上端直径贮箱以检验暴露环面与扩张半角）。
- 新增参考表测试 `CosmFoundry.AeroValidation.ShapeDragTables`（`Source/CosmFoundry/Private/Tests/CosmAeroReferenceModelTests.cpp`）：逐行对照 `sphere_highre_0.3_6.csv`（31 个有效行）、`sphere_tn_d8120_continuum.csv` 低 Mach 4 行、`cube_supersonic_iop_2020.csv`（9 行）与 `cube_m5_rees_2021.csv`（M5），并检查端点钳制、插值与球体各向同性。
- 视觉模型：94 件全部 `Visual.MeshScaleM == Physics.SizeM` 且 `Visual.Shape == Physics.AeroShape`；抽查 `Art/CF25R/*/mechanisms.json` 实际尺寸（如 adapter z ±0.6/max_r 1.25、engine_reliant z ±1.15/max_r 0.64155、nose_cone z ±1.5/max_r 0.625、pod_mk1 z ±0.85/max_r 0.85）与目录 `Physics.SizeM` 一致。视觉与物理解耦约定不变（`CosmFoundry.Vessel.PartModelDecoupling`）。

### 1.1 目录构成（94 件）

| 维度 | 计数 |
|---|---|
| `AeroShape` / 视觉图元 | Cylinder 44、Cone 26、Cube 15、Wing 5、Sphere 4 |
| 刚体代理 | Box 91（COM=0，实心盒惯量，Chaos 焊接盒同分布）；Frustum 3（`adapter`/`adapter_s`/`adapter_l`，精确实心圆台 COM 偏向 −Z 大端、惯量轴称、Chaos 32 边凸包） |
| 本轮气动分派 | `SharpCone` 9、`Frustum` 3、`Engine` 13、`Parachute` 6、`SphereTable` 4、`CubeTable` 15、`CylinderBody` 36、`Wing` 5、`HeatShield` 3 |

分派明细：

- `SharpCone`（TN D-3088 Fig. 13 查表）：`nose_cone`、`nose_cone_l`、`nose_cone_s`、`nose_cone_xl`、`cfp-000045`、`cfp-000046`、`cfp-000047`、`pod_mk3`、`antenna`。
- `Frustum`（扩张半角×暴露环面，同一张 Fig. 13 表）：`adapter`、`adapter_s`、`adapter_l`（视觉/枚举标签仍为 Cone）。
- `Engine`（0.84×MachCd）：11 件 `Cone` 发动机 + `srb_hammer`/`srb_kickback` 2 件 `Cylinder`。
- `Parachute`（收拢包 0.72×MachCd、侧向 0.68）：3 件 `Cone` 伞包（`parachute`/`parachute_drogue`/`parachute_mk25`）+ 3 件 `Cylinder` 伞包（`parachute_s`/`parachute_l`/`parachute_xl`）。
- `SphereTable`：`pod_mk1`、`antenna_dish`、`antenna_optical`、`goo`。
- `CubeTable`：`probe_octo`、`probe_mini`、`battery_s`、`battery_l`、`battery_xl`、`solar_s`、`solar_l`、`solar_xl`、`rcs_thruster`、`rcs_thruster_l`、`ladder`、`antenna_omni`、`thermo`、`materials`、`cfp-000049`。
- `Wing`：`fin_basic`、`fin_avionics`、`winglet`、`fin_large`、`cfp-000006`（栅格翼按固定翼近似）。
- `HeatShield`：`heat_shield_s`、`heat_shield_m`、`heat_shield_xl`（热面迎风 `ShieldForce`，反向 1.28×MachCd）。
- `CylinderBody`：其余 36 件圆柱（贮箱、乘员舱、结构环/筒段、分离器、对接环、RCS 贮箱、隔热罩以外的通用圆柱等），0.72/0.68×MachCd。

## 2. 审计发现与修订

| # | 发现 | 影响 | 修订 |
|---:|---|---|---|
| 1 | 圆台同时满足 `AeroShape=Cone` 与 `IsFrustum()`；`BodyForce` 先判锥分支，圆台按**底径半角**（adapter 46.2°、adapter_s 24.1°、adapter_l 49.5°）查尖锥表，忽略 `TopDiameterM` 与扩张半角 | 3 个变径连接器前体阻力高估（adapter 在 M1.0 查表值 0.716 vs 扩张半角 0.453，且未乘环面暴露 0.75） | `BodyForce` 圆台分支优先，改用扩张半角 `atan((D下−D上)/(2L))`（27.5°/12.6°/21.3°）× `1−(D上/D下)²`（0.75/0.75/0.556）；圆台默认 `ReverseCd=0.92/SideCd=0.68` 与 `AeroShape` 标签无关 |
| 2 | `HasEngine` 的 `AxialCd=0.84` 对 `Cone` 发动机前向无效（被 `bCone` 尖锥查表截走），而 2 件 SRB（Cylinder）走 0.84；同是发动机两种口径 | 外露发动机前体 Cd 从 0.84×MachCd 变为 0.2–0.6（查表），与 SRB 不一致 | 新增 `bSharpCone` 仅对真尖锥启用；13 件发动机统一 0.84×MachCd（前/后向），`BaseDragScale` 与底阻不变 |
| 3 | 3 件 Cone 伞包进入尖锥查表（如 `parachute` 1.25×1.0 半角 32° 在 M0.3 前体 Cd≈0.135），3 件 Cylinder 伞包为 0.72×MachCd | 同类降落伞包阻力差约 5×（低 Mach） | Cone/Cylinder 伞包统一钝体 0.72×MachCd、侧向 0.68 |
| 4 | 尖锥侧投影面积用外接矩形 D·L（真实三角 0.5·D·L 的 2×）；球体侧投影用 D²（真实 π/4·D² 的 1.27×） | 横向阻力几何口径不统一：HB-2/AGARD-B 的二次横流项靠错误面积+小 SideCd 抵消 | 尖锥侧面积 0.5·D·L、球/椭球 π/4·D·L；尖锥 `SideCd` 0.40→0.80 使按真实三角形面积的横向系数等效（0.5·0.80=0.40·1.0），故 HB-2/AGARD-B 校准数值**完全不变** |
| 5 | 球体走通用箭体路径：线性 `Section` 法向力 + 轴/侧二次阻力组合，在 α 下产生虚假升力 | 球形舱/天线/科学件斜流时出现非物理侧力 | `BodyForce` 对 `bSphereDrag` 提前返回：沿 −D 施加 `Q·SphereCd(M)·DragScale·投影椭圆面积·Exposure`，无升力；非球形“Sphere”（天线碟 1.2×1.2×0.5）用三轴投影椭圆面积混合 |
| 6 | `Sphere`（0.45×MachCd）与 `Cube`（0.85×MachCd）没有按 Mach 的外形表：Sphere M2 0.451 vs 参考 0.94、M5 0.608 vs 0.87–0.90；Cube M2 0.852 vs 2.24、M5 1.148 vs 1.62 | 高 Re 球体与方块碎片阻力低估 1.0–2.6× | 内嵌 `SphereCdTable`（TN D-8120 表 III 29 精确点 + TN D-5600 Fig. 6 5 读图点，M0.10–10.49）与 `CubeCdTable`（Holmes 1.16 + IOP 2020 9 点 + Rees 2021 M5 1.62，M0.30–5.00），线性插值、端点钳制、不叠底阻、不乘 `MachCd` |
| 7 | `cfp-000048`（ATL-1 着陆腿）是唯一 X≠Y 的“圆形”部件（1.5982×0.5×2.8656） | 按椭圆截面柱计算面积，与真实盒状桁架/足垫外形有差异 | 保留 `AeroShape=Cylinder`（保守近似，不改成高阻方块表），审计日志显式列出该件 |
| 8 | 旧聚合接口 `BuildDragCube`/`Solve(FCosmDragCube)` 与 `Solve(Parts,…)` 不含查表/底阻/外形表 | 仅旧接口对照与 `Solve` 聚合测试使用，飞行/VAB/AeroLab 走 `SolveParts` | 保持不变并在 `VESSEL_AERO.md` 标明；本次不改存档结构、不给 `FCosmPartPhysicsSpec` 增加序列化字段（新标记都在缓存 `FCosmAeroPart` 中） |

刚体与建模统一结论：91 件盒代理部件在解析路径（`FCosmPartPhysicsSpec::GetInertiaDiagKgM2` 实心盒、COM 在原点）与 Chaos 路径（各部件焊接盒按 `质量/盒体积` 密度，`RaiseMassToPower=1`）使用同一质量分布；3 件圆台在解析路径（`ConfigureFrustum` 积分圆台 COM/惯量）与 Chaos 路径（32 边凸包 + 多边形圆台体积密度）一致。圆截面非圆台部件不使用非盒碰撞体是既有设计约定（[S28_TERRAIN_CONTACT_MATERIALS.md](../Design/S28_TERRAIN_CONTACT_MATERIALS.md)、`FAIRING_KIT.md`），本轮未改以免牵动地面接触/落地测试；如需精确圆柱/圆锥/球碰撞体与同口径惯量，应作为单独的刚体代理升级评估。

## 3. 外形阻力表与参考数据

- **Sphere**（`Tools/AeroReferenceData/sphere_highre_0.3_6.csv`、`sphere_tn_d8120_continuum.csv`）：M 0.10–2.00 用 TN D-8120 表 III `CD,C`（Bailey & Hiatt 高 Re 连续流，29 个精确表值，0.380→0.940）；M 2.30–10.49 用 TN D-5600 图 6 读图（0.97/0.94/0.91/0.895/0.87，±0.015）。已知散差：TN D-5600 M1.9 为 1.02、TN D-8120 M1.9 为 0.94（差 0.08），表在 M≤2.0 取 TN D-8120；Hodges 1957 M4.0 比较点 0.914 与 3.96–4.63 线性插值 0.909 相差 0.005。端点 M<0.10 夹 0.380、M>10.49 夹 0.870。
- **Cube**（`cube_supersonic_iop_2020.csv`、`cube_m5_rees_2021.csv` + Holmes 2004）：M≤0.5 取 Holmes 亚声速随机平均 1.16（光滑流 1.00–1.27）；M 0.8–3.8 取 IOP 2020 图 5 翻滚无关平均换算到面面积（±0.05）：1.77/2.18/2.26/2.30/2.24/2.06/1.95/1.89/1.90；M5 取 Rees 2021 Table 5 CFD 1.620（原值 1.620–1.623）。端点 M<0.30 夹 1.16、M>5 夹 1.62。
- 测试核对：`ShapeDragTables` 球体 31 个高 Re 行 + 4 个低 Mach 行最大偏差 0.0049（Hodges 比较点），TN D-5600 M1.9 散差行单列（≤0.09 带）；Cube IOP 9 行逐点一致（最大偏差 0.00000），M5 与 Rees 差 0.003；M1.05 插值 Sphere 0.745、Cube 2.0629；球体 20° 攻角 + 15° 侧滑下 Cd 仍 0.94、升力 <1e-6×阻力；方块横向/反向/前向在 M2 均为 2.24。

### 3.1 `ReferenceBaseline` 前后对比（单件）

| 外形 | 量 | 修订前（第三轮） | 修订后（第四轮） | 参考/备注 |
|---|---|---:|---:|---|
| Sphere | M0.3 / 0.8 / 1.05 / 2 / 3 / 5 | 0.451 / 0.607 / 0.844 / 0.451 / 0.503 / 0.608 | **0.398 / 0.500 / 0.745 / 0.940 / 0.939 / 0.893** | TN D-8120 + TN D-5600 |
| Cube | M0.3 / 0.8 / 1.05 / 2 / 3 / 5 | 0.852 / 1.147 / 1.594 / 0.852 / 0.949 / 1.148 | **1.160 / 1.770 / 2.063 / 2.240 / 1.950 / 1.620** | Holmes + IOP 2020 + Rees 2021 |
| Cone 14.04° 前体+底阻 | M2 / M5 | 0.3156 / 0.2092 | 0.3156 / 0.2092（不变） | 0.1936+0.1220 / 0.1682+0.0410 |
| Cone 反向 | M2 / M5 | 0.9224 / 1.2420 | 不变 | — |
| Shield 反向 | M2 / M5 | 1.2833 / 1.7280 | 不变（仍 1.28×MachCd，列缺口） | — |

### 3.2 HB-2 / AGARD-B 回归（第四轮前后逐项一致）

- HB-2 32 行：CNα 均值 4.852/rad（参考 4.833，比值 0.927–1.048），CA0 均值 1.313（参考 1.289），M1.00 CA0 1.325（前体 0.575+底阻 0.750），M1.5–10.1 CNα 4.696→2.674、CA0 1.155→0.575；Preview 裕度 +0.419D、CP xcp/l 0.5295。
- AGARD-B：整机初始 CLα 3.089/3.425/3.136 /rad，CP 34.7/42.0/40.1% MAC（参考 32.8/41.1/41.0），裕度 −0.354/−0.184/−0.228D，12° 前体阻力 1.05–1.22×；Preview 俯仰 CP 35.79% MAC、裕度 +0.0581D、单标量 −3.565D。
- 原因：圆台默认 `SideCd` 统一为 0.68（与 HB-2 试验件原 Cylinder 默认相同），尖锥 `SideCd` 0.80×真实三角形面积与旧 0.40×外接矩形严格等效（0.5·0.80=1.0·0.40），其余项未动。

## 4. 自动化验证

| 项目 | 结果 | 证据 |
|---|---|---|
| 编辑器构建 | **成功** | `Saved/Logs/Build-CosmFoundryEditor-Development-20261228-141833.log` |
| 编辑器全量自动化 | **288/288 通过**（第三轮 286 + `ShapeDragTables` + `CatalogConsistency`；含 `AeroValidation` 8、`Part` 31、`AeroLab` 4） | `Saved/Logs/Tests-20261228-141847.log` |
| 玩法基线（AscentPlanner/CF25RAscentToOrbit/CF25RPathfinder/ThermalEntry/ReentryProbe/Vab/LegacyCraft/AdapterCompound） | **9/9 通过** | `Saved/Logs/GameplayTests-20261228-141926.log` |
| 热控玩法（Thermal/CommandOverheat/LocalFracture/BraceRetainsBranch） | **5/5 通过** | `Saved/Logs/GameplayTests-20261228-142226.log` |

审计日志摘要（`Tests-20261228-141847.log`）：

- `Catalog audit: 94 parts -> SphereTable=4 CylinderBody=36 CubeTable=15 Engine=13 SharpCone=9 Frustum=3 Wing=5 Parachute=6 HeatShield=3`
- `Catalog audit: non-axisymmetric round-flagged parts: cfp-000048`
- `Sphere table probe: 31 high-Re CSV rows + 4 low-M rows (M 0.1-10.49), max |model-table| = 0.00490`
- `Cube table probe: M0.8-3.8 IOP rows + M5 Rees CFD, max |model-table| = 0.00000`

> 过程记录：14:17 一次 `Build.cmd` 因共享 UBT 日志被并行 `ThermalQA-0fc76ae-1419` 构建占用（`Log.txt` 文件锁）失败，14:18:33 重跑成功；`Tests-20261228-141726.log`（288 通过）为旧二进制，正式结果为 14:18:33 构建后的 `Tests-20261228-141847.log`。

## 5. 刻意未做与后续（避免过拟合）

- 没有为 Sphere/Cube 新增拟合系数：表值直接来自公开数据，节点间线性插值、区间外夹端点；参考自身的散差/冲突（TN D-5600 M1.9 1.02 vs TN D-8120 0.94）保留并写明。
- 没有借第四轮重新调 HB-2/AGARD-B 的法向力/升力/压心参数；等价横向系数设计使两套参考数值逐项不变，避免用新参数掩盖残差。
- 没有把防热盾反向 `Cd(M)` 拼成混合表：Apollo CM 表 III 仅 M≥2.08（170°–172° `-CA` 约 1.44–1.51）且是带背壳的完整返回舱，浅球冠本体与 M<2 数据缺失；当前仍 1.28×MachCd 并列为缺口。
- 没有把 `Cylinder` 横向 Cd 或钝头锥 d/D=0.4/0.8 编成表：TN 2941/RM L54A14 与 TN D-3088 Fig. 14/15 目前只有图版/文字趋势，尚无可核对 CSV；`Cylinder` 继续 0.68×MachCd、钝头未表。
- 没有为了 `Cube` 表外推 M6–10（Rees 2021 之后无数据，M>5 夹 1.62）；没有把薄盒体（太阳板 1.2×1.2×0.1 等）拆成独立平板表——它们按 `Cube` 翻滚平均表面面积近似，边向阻力偏保守，待法向平板超声速表补齐后再细分。
- 没有改动盒代理圆截面部件的碰撞体/惯量：解析与 Chaos 当前一致；改成精确圆柱/圆锥/球凸包会改变地面接触、离地间隙与落地测试，应作为独立任务评估。
- 后续建议：① 数字化 TN D-3088 Fig. 14/15 钝头表；② 从 TN D-3890/D-4688 图版补 Apollo CM M0.5–2.0 与浅球冠本体数据后再定防热盾反向表；③ 补充 TN 2941/RM L54A14 横向圆柱表格；④ 评估精确刚体代理（圆柱/圆锥/球凸包）与 Chaos/解析惯量同步；⑤ 将 `Cone` 标签的薄杆天线/`pod_mk3` 是否单列气动外形类别纳入目录命名规范评审。
