# 飞船气动与装配参考

目标是让装配朝向、尾翼位置和来流真实改变合力与力矩。飞行、近地 Chaos、落点预报和 VAB 共用一套求解。测绘飞机的独立巡航控制保持原状。

## 单位与边界

位置取相对飞船参考原点的局部米，速度为相对共转大气的 m/s，角速度为机体系 rad/s。力和力矩使用 N 和 N·m。真空不产生载荷。气动几何由部件物理尺寸生成，渲染比例不影响物理。+Z 为箭头方向，目录翼面的厚度轴为 X。近地施力将 N 转成 kg·cm/s²。

## 数据流与近似

1. `BuildParts` 过滤已分离部件，保留原始索引、装配旋转和各面面积。圆截面轴向面积取 π/4·X·Y；侧向投影按实际轮廓取（圆柱 Y·Z/X·Z、尖锥 ½·Y·Z、球/椭球 π/4·Y·Z、圆台梯形 ½·(D下+D上)·Z、盒体 Y·Z）。包围盒树在装配时搜索六个轴向上投影重合最多的单个遮挡件。圆截面采用椭圆投影宽度，翼片与方形部件使用旋转盒。查询时按单位来流分量平方混合六个可见比例。近似会低估多块遮挡件拼成的覆盖，也不计算尾流距离衰减。旧 `BuildDragCube` 和聚合 `Solve` 仅用于旧接口对照，不包含查表、底阻或外形阻力表。
2. `SyncManualStateFromChaos` 将刚体质心速度转换到飞行参考原点。手动和 Chaos 路径从参考原点出发，用 `MakeAeroFlow` 统一换算到质心。每个部件按相对空气的角速度叉乘力臂计算局部速度，再求局部 Mach 和动压。升阻力和轨迹预测共用 `SolveParts`。限幅、结构恢复及逆行控制见[气动一致性方案](AERO_CONSISTENCY_PLAN.md)。
3. 箭体轴向阻力随轴向分量平方调整，法向力合并截面变化的小角度响应与侧向速度平方项。外形分派按几何而非视觉标签：
   - **尖锥前体**（`AeroShape=Cone` 且不是发动机、降落伞或圆台）：前向按 TN D-3088 Fig. 13 查表 `CDf(半角, Mach)`（10°–50°、M0–5，边界钳制；`Tools/AeroReferenceData/cone_foredrag_tn_d3088_fig13.csv`），乘暴露面积与 `DragScale`；反向 0.92；侧向 0.80（按真实三角形轮廓面积）。
   - **圆台/扩张肩部**（`CollisionProxy=Frustum`）：前向按扩张半角 `atan((D下−D上)/(2L))` 查同一张表并乘暴露环形投影面积，反向 0.92、侧向 0.68，与 `AeroShape` 标签无关；圆柱侧投影为梯形。`adapter`/`adapter_s`/`adapter_l` 属于此类。
   - **前飞底阻**：`D.Z>0` 且底面暴露的箭体（Cone/Cylinder/Frustum/发动机/防热盾，不含 Sphere/Cube/Wing）按 `-Cpb(M)` 加底压阻力，`FCosmAeroResult::BaseDragN` 单独导出并随 12 g 限幅缩放；`BasePressureCdAbs` 表 M≤1.39 用 HB-2 2025 的 32 行 `Cpb0` 均值、M≥1.5 用 AEDC-TDR-64-137 Fig. 15c 的 `CAb/2.56`，1.39–1.5 线性过渡。
   - **球体/椭球**：`Sphere` 使用 TN D-8120 表 III 高 Re 连续流 `CD,C`（M 0.1–2.0）接 TN D-5600 Fig. 6（M 2.3–10.49）的 `Cd(M)` 表（0.38–0.97，端点钳制），阻力始终沿来流方向、无升力，投影面积取对应方向椭圆面积；不再乘跨声速系数，也不叠底阻。
   - **方块/盒体**：`Cube` 使用 Holmes 2004 亚声速翻滚均值 1.16、IOP 2020 面面积 M0.8–3.8 与 Rees 2021 M5 CFD 1.62 的 `Cd(M)` 表（端点钳制），各方向均按对应投影面面积计，不叠底阻；薄盒体（太阳板、电池等）按同一张方块表近似。
   - **单件整体机**：`Aircraft` 不走上述外形分派，由 `Physics.Aircraft` 参数直接给出 `AircraftForce` 全机载荷（见上条第 5 项）。
   - **发动机/降落伞包**：`HasEngine` 的部件（无论 `AeroShape` 是 Cone 还是 Cylinder）前后向用 0.84；收纳伞包用 0.72、侧向 0.68，不进入尖锥查表。
   - **其余**：圆柱与其他默认外形前/后向 0.72、侧向 0.68；防热盾热面迎风时 `ShieldForce` 用 1.28；以上均乘跨声速因子 `MachDragMultiplier(M) = 1 + 0.95·exp(−((M−1.15)/0.35)²) + 0.35·clamp((M−2)/3,0,1)`（峰位 M1.15、高 Mach 平台 0.35）。部件 `Physics.DragCoefficient` 相对默认 0.30 的比值作为 `DragScale` 作用到形状阻力（查表外形乘在表值上）。
   - 目录全部 95 件的分派与刚体/建模约定由 `CosmFoundry.Part.CatalogConsistency` 逐件审计（含 `f35a` 的 Aircraft 分支）；详见[部件一致性审计与外形阻力表验证](../Verification/PART_MODEL_CONSISTENCY_2026-12-28.md)。
4. 翼面先将速度投影到弦向与法向平面，以投影速度求动压。以 `u = sin(α) / 0.285` 调制升力系数，`2u cos(α) / (1 + u¹²)`（12° 内近似线性，峰值约 13.5° 后快速下降；旧 `1 + u²` 形式失速过早）。展弦比近似为展长平方除面积，限制在 0.5 至 12 之间；升力斜率乘 `1 + 0.15·exp(−((M−1.02)/0.16)²)` 的跨声速上凸。诱导阻力系数用 `CL² / (π AR × 0.82)`。翼边条阻力用 `AxialCd/ReverseCd/SideCd = 0.12`（按 AGARD-B 零升前体标定），跨声速压心后移 `0.10·Dims.Z·exp(−((M−1.08)/0.22)²)`（M 0.55–1.60 平滑窗内）。栅格翼同样按固定翼估计，没有可动舵面。
5. **单件整体机**（`AeroShape=Aircraft`，`Physics.Aircraft`）：翼身按 `CLa(M)·α` 产生升力，失速 20°、CLmax 1.25、失速后过渡到平板涡升/阻力；阻力为 `Cd0(M)+CL²/(πAR·0.85)+失速分离+侧滑项+平尾型阻`，零升总阻力 `Cd0`（含平尾型阻）跨声速峰值约 0.0545@M1.05；平尾用局部速度 `D·V+Ω×r_t`、下洗梯度与 5.0 m 尾臂给出静稳定与俯仰阻尼；机身侧面积与垂尾给出侧滑力/偏航稳定性；滚转阻尼按 `qSb²/(2V)·Clp`。力矩绕 `CenterOfMassM` 直接计入（`FCosmAeroPart::CenterOfMassM`），12 g 限幅同比缩放合力与力矩。当前唯一部件为目录 `f35a`（F-35A），详见[F-35A 接入与标定](../Verification/F35A_AIRCRAFT_2026-12-29.md)。
6. 降落伞总阻力按各伞面积分配到安装点。所有载荷以统一比例受既有 12 g 安全上限约束，手动与 Chaos 路径使用同一组部件力。飞行 CP 显示按载荷大小加权的位置，力矩始终逐件求和。输入 `cosm.Vessel.DrawAero 1` 可查看青色阻力方向与黄色升力方向，输入 0 关闭。

### 防热盾钝头稳定性

仅在部件的热面（局部 −Z）迎风时，按半径为 r、曲率半径 R 为 2.5r 的浅球冠近似。正对来流时仍使用原有轴向阻力系数。若在盾面极点处的切向速度为 u、入射法向速度为 w，压力随局部入射速度平方变化。沿局部 X 的一阶压力梯度对应压心偏移 `r² (u / R + ωy) / (2w)`，Y 方向改用相应切向速度和 `−ωx`。偏移限制为盾半径的 75%，避免掠入时小角度近似发散。热面合力近似通过曲率中心，边缘另外承担横向阻力。

这种几何让紧凑返回舱在小角度偏航时产生恢复力矩。若长构型把质心推到曲率中心之后，力矩仍能反向。盾面旋转也会造成压力差和角阻尼。逐件受力账本与 Chaos 同时使用偏移后的作用点。防护和烧蚀由[热力模型](VESSEL_HEAT.md)处理。

## VAB

满油、仅连接部件，参考 Mach 0.30、密度 1 kg/m³。沿两个横轴各施加 ±2° 速度扰动，以力矩差与横力差的比值推算相对质心的有效压心位置。取两个轴较低的稳定裕度，以最大非翼部件直径 D 归一。只有细长、横向质心接近几何中心且两轴都有可用响应的构型才给出评级。裕度低于 0、0 至 0.5、0.5 至 2、超过 2 D 依次提示不稳定、偏低、稳定和偏高。勾选 CM / CP 可查看黄色质心圆与青色压心菱形。分级、剩余燃料及高速飞行均可能改变结果。

## 验收与兼容

`CosmFoundry.Part.Aero.Loads` 和 `CosmFoundry.Part.Aero.Geometry` 验证移翼、旋转安装、侧飞、反向来流、阻尼、失速、遮挡、开伞与盾面压心；`CosmFoundry.Part.CatalogConsistency` 逐件审计全部目录部件的刚体/视觉/气动分派与查表/底阻/外形阻力表一致性。`CosmFoundry.AeroValidation.AcrossAtmospheres` 验证真实大气数值下固定 Mach/动压的无量纲一致性、密度线性、声速耦合、真空/零速与 12 g 限幅；`CosmFoundry.AeroValidation.ReferenceBaseline`、`ShapeDragTables`、`ConeForedrag`、`HB2Transonic`、`AgardBTransonic`、`StaticMarginPreview` 记录并验证当前外形系数与 HB-2/AGARD-B 参考模型，方案、数据来源与下一轮修改顺序见[大气与气动拟真校核方案](AERO_VALIDATION.md)。`CosmFoundry.Vab.TransformPanel`、`CosmFoundry.Vab.LargeCraftPreview` 和 `CosmFoundry.Rendered.VabEditor` 验证机库模型。结合 `CosmFoundry.Flight.AscentPlanner`、`CosmFoundry.Flight.CF25RAscentToOrbit` 和 `CosmFoundry.Flight.ThermalEntry` 复查飞行。

缓存不进存档。回滚时按模块一起恢复求解、飞船接入、VAB 和相关测试。大气采样和热防护还分别依赖环境接口与遮挡数据。

## F-35A 组件化机体气动（2026-12-30）

- FCosmPartAircraftSpec::Components 为单件飞机提供建模部件列表（机头/座舱/中段/后段/喷口、进气道、LERX、内/外机翼、平尾、外倾垂尾）；每项含部件坐标系几何盒（中心/尺寸/朝向）与面积（升力面积、侧面积、零升阻力面积、波阻面积）。
- AircraftComponentForce 在部件位置取局部来流（含角速度叉乘），机翼按局部迎角做失速/诱导阻力/零升俯仰力矩与阻尼分摊，平尾含下洗和俯仰阻尼，垂尾按局部侧滑产生侧力与偏航/滚转力矩，机身各段做非线性侧向力与侧阻。Components 为空时保持旧集中系数模型。
- F-35A 共 17 个部件，面积/力臂/阻力总量与标定参数一致：机翼 42.7 m²（气动中心 CG 前 0.417 m）、平尾 10.5 m²（力臂 5.0 m）、垂尾 6.0 m²、侧面积 23.0 m²、Cd0·S 0.9394 m²、波阻面积 1.281 m²。
- FCosmAeroResult::AircraftLoads 发布各部件原始载荷（部件名、类型、力、作用点、局部迎角/Cl），供遥测与 AeroMonitor 使用。
- SU2 部件盒 CFD 验证（2026-12-30）：对 17 个部件盒组成的整机与孤立机翼/平尾/垂尾/机身组做 Euler 扫描，对比升力线斜率、静稳定度与逐部件载荷，并记录“盒体钝头压差阻力/机身抬升与模型标定不一致、航向裕度远低于模型”等已知边界，见 [F-35A SU2 部件化气动验证](../Verification/F35A_SU2_AERO_VALIDATION_2026-12-30.md)；脚本与汇总在 `Tools/AeroCfd/f35a_su2/`。
