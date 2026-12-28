# 飞船气动与装配参考

目标是让装配朝向、尾翼位置和来流真实改变合力与力矩。飞行、近地 Chaos、落点预报和 VAB 共用一套求解。测绘飞机的独立巡航控制保持原状。

## 单位与边界

位置取相对飞船参考原点的局部米，速度为相对共转大气的 m/s，角速度为机体系 rad/s。力和力矩使用 N 和 N·m。真空不产生载荷。气动几何由部件物理尺寸生成，渲染比例不影响物理。+Z 为箭头方向，目录翼面的厚度轴为 X。近地施力将 N 转成 kg·cm/s²。

## 数据流与近似

1. `BuildParts` 过滤已分离部件，保留原始索引、装配旋转和各面面积。圆截面轴向面积取 π/4·X·Y；侧向投影按实际轮廓取（圆柱 Y·Z/X·Z、尖锥 ½·Y·Z、球/椭球 π/4·Y·Z、圆台梯形 ½·(D下+D上)·Z、盒体 Y·Z）。包围盒树在装配时搜索六个轴向上投影重合最多的单个遮挡件。圆截面采用椭圆投影宽度，翼片与方形部件使用旋转盒。查询时按单位来流分量平方混合六个可见比例。近似会低估多块遮挡件拼成的覆盖，也不计算尾流距离衰减。旧 `BuildDragCube` 和聚合 `Solve` 仅用于旧接口对照，不包含查表、底阻或外形阻力表。
2. `EvaluateAero` 从当前天体读取大气。普通路径将参考原点速度换到质心，Chaos 直接给出质心速度。两条路径均扣除质心位置的共转速度。每个部件速度再叠加相对于空气的角速度叉乘质心到部件的力臂。升阻力和轨迹预测共用 `SolveParts`。
3. 箭体轴向阻力随轴向分量平方调整，法向力合并截面变化的小角度响应与侧向速度平方项。外形分派按几何而非视觉标签：
   - **尖锥前体**（`AeroShape=Cone` 且不是发动机、降落伞或圆台）：前向按 TN D-3088 Fig. 13 查表 `CDf(半角, Mach)`（10°–50°、M0–5，边界钳制；`Tools/AeroReferenceData/cone_foredrag_tn_d3088_fig13.csv`），乘暴露面积与 `DragScale`；反向 0.92；侧向 0.80（按真实三角形轮廓面积）。
   - **圆台/扩张肩部**（`CollisionProxy=Frustum`）：前向按扩张半角 `atan((D下−D上)/(2L))` 查同一张表并乘暴露环形投影面积，反向 0.92、侧向 0.68，与 `AeroShape` 标签无关；圆柱侧投影为梯形。`adapter`/`adapter_s`/`adapter_l` 属于此类。
   - **前飞底阻**：`D.Z>0` 且底面暴露的箭体（Cone/Cylinder/Frustum/发动机/防热盾，不含 Sphere/Cube/Wing）按 `-Cpb(M)` 加底压阻力，`FCosmAeroResult::BaseDragN` 单独导出并随 12 g 限幅缩放；`BasePressureCdAbs` 表 M≤1.39 用 HB-2 2025 的 32 行 `Cpb0` 均值、M≥1.5 用 AEDC-TDR-64-137 Fig. 15c 的 `CAb/2.56`，1.39–1.5 线性过渡。
   - **球体/椭球**：`Sphere` 使用 TN D-8120 表 III 高 Re 连续流 `CD,C`（M 0.1–2.0）接 TN D-5600 Fig. 6（M 2.3–10.49）的 `Cd(M)` 表（0.38–0.97，端点钳制），阻力始终沿来流方向、无升力，投影面积取对应方向椭圆面积；不再乘跨声速系数，也不叠底阻。
   - **方块/盒体**：`Cube` 使用 Holmes 2004 亚声速翻滚均值 1.16、IOP 2020 面面积 M0.8–3.8 与 Rees 2021 M5 CFD 1.62 的 `Cd(M)` 表（端点钳制），各方向均按对应投影面面积计，不叠底阻；薄盒体（太阳板、电池等）按同一张方块表近似。
   - **发动机/降落伞包**：`HasEngine` 的部件（无论 `AeroShape` 是 Cone 还是 Cylinder）前后向用 0.84；收纳伞包用 0.72、侧向 0.68，不进入尖锥查表。
   - **防热盾**：`bHeatShield` 部件的热面（局部 −Z）迎风时（`D.Z<0`）走 `ShieldForce` 浅球冠模型（曲率半径 2.5r、压心偏移与角阻尼见下节），迎风轴向阻力用 Apollo CM 防热盾迎风表 `ShieldCd(M)`（M0.2 0.84 / M0.7 1.01 / M1.1–1.2 1.30 / M1.35 1.39 / M1.55 1.23 / M2.0 1.47 / M2.6 1.48 / M3.0 1.47 / M3.4 1.44 / M4.0 1.47 / M6.0 1.45 / M8.0 1.46 / M12–15 1.45 / M20 1.47；TN D-3890 Fig. 5/6 数字化 + AEDC-TR-67-238 表 III，端点夹 0.84/1.47），不再乘 `MachDragMultiplier`；防热盾前飞仍按 Cylinder 机体 0.72×MachCd 并计暴露底面底阻。
   - **其余**：圆柱与其他默认外形前/后向 0.72、侧向 0.68；以上均乘跨声速因子 `MachDragMultiplier(M) = 1 + 0.95·exp(−((M−1.15)/0.35)²) + 0.35·clamp((M−2)/3,0,1)`（峰位 M1.15、高 Mach 平台 0.35）。部件 `Physics.DragCoefficient` 相对默认 0.30 的比值作为 `DragScale` 作用到形状阻力（查表外形乘在表值上）。
   - 目录全部 94 件的分派与刚体/建模约定由 `CosmFoundry.Part.CatalogConsistency` 逐件审计；详见[部件一致性审计与外形阻力表验证](../Verification/PART_MODEL_CONSISTENCY_2026-12-28.md)。
4. 翼面先将速度投影到弦向与法向平面，以投影速度求动压。以 `u = sin(α) / 0.285` 调制升力系数，`2u cos(α) / (1 + u¹²)`（12° 内近似线性，峰值约 13.5° 后快速下降；旧 `1 + u²` 形式失速过早）。展弦比近似为展长平方除面积，限制在 0.5 至 12 之间；升力斜率乘 `1 + 0.15·exp(−((M−1.02)/0.16)²)` 的跨声速上凸。诱导阻力系数用 `CL² / (π AR × 0.82)`。翼边条阻力用 `AxialCd/ReverseCd/SideCd = 0.12`（按 AGARD-B 零升前体标定），跨声速压心后移 `0.10·Dims.Z·exp(−((M−1.08)/0.22)²)`（M 0.55–1.60 平滑窗内）。栅格翼同样按固定翼估计，没有可动舵面。
5. 降落伞总阻力按各伞面积分配到安装点。所有载荷以统一比例受既有 12 g 安全上限约束，手动与 Chaos 路径使用同一组部件力。飞行 CP 显示按载荷大小加权的位置，力矩始终逐件求和。输入 `cosm.Vessel.DrawAero 1` 可查看青色阻力方向与黄色升力方向，输入 0 关闭。

### 防热盾钝头稳定性

仅在部件的热面（局部 −Z）迎风时，按半径为 r、曲率半径 R 为 2.5r 的浅球冠近似。正对来流时迎风阻力用 Apollo CM 防热盾迎风表 `ShieldCd(M)`（见上节，不再用 1.28×MachCd）。若在盾面极点处的切向速度为 u、入射法向速度为 w，压力随局部入射速度平方变化。沿局部 X 的一阶压力梯度对应压心偏移 `r² (u / R + ωy) / (2w)`，Y 方向改用相应切向速度和 `−ωx`。偏移限制为盾半径的 75%，避免掠入时小角度近似发散。热面合力近似通过曲率中心，边缘另外承担横向阻力。

这种几何让紧凑返回舱在小角度偏航时产生恢复力矩。若长构型把质心推到曲率中心之后，力矩仍能反向。盾面旋转也会造成压力差和角阻尼。逐件受力账本与 Chaos 同时使用偏移后的作用点。防护和烧蚀由[热力模型](VESSEL_HEAT.md)处理。

## VAB

满油、仅连接部件，参考 Mach 0.30、密度 1 kg/m³。沿两个横轴各施加 ±2° 速度扰动，以力矩差与横力差的比值推算相对质心的有效压心位置。取两个轴较低的稳定裕度，以最大非翼部件直径 D 归一。只有细长、横向质心接近几何中心且两轴都有可用响应的构型才给出评级。裕度低于 0、0 至 0.5、0.5 至 2、超过 2 D 依次提示不稳定、偏低、稳定和偏高。勾选 CM / CP 可查看黄色质心圆与青色压心菱形。分级、剩余燃料及高速飞行均可能改变结果。

## 验收与兼容

`CosmFoundry.Part.Aero.Loads` 和 `CosmFoundry.Part.Aero.Geometry` 验证移翼、旋转安装、侧飞、反向来流、阻尼、失速、遮挡、开伞与盾面压心；`CosmFoundry.Part.CatalogConsistency` 逐件审计全部目录部件的刚体/视觉/气动分派与查表/底阻/外形阻力表一致性。`CosmFoundry.AeroValidation.AcrossAtmospheres` 验证真实大气数值下固定 Mach/动压的无量纲一致性、密度线性、声速耦合、真空/零速与 12 g 限幅；`CosmFoundry.AeroValidation.ReferenceBaseline`、`ShapeDragTables`、`ConeForedrag`、`ApolloShield`、`HB2Transonic`、`AgardBTransonic`、`StaticMarginPreview` 记录并验证当前外形系数与 HB-2/AGARD-B 参考模型，方案、数据来源与下一轮修改顺序见[大气与气动拟真校核方案](AERO_VALIDATION.md)。`CosmFoundry.Vab.TransformPanel`、`CosmFoundry.Vab.LargeCraftPreview` 和 `CosmFoundry.Rendered.VabEditor` 验证机库模型。结合 `CosmFoundry.Flight.AscentPlanner`、`CosmFoundry.Flight.CF25RAscentToOrbit` 和 `CosmFoundry.Flight.ThermalEntry` 复查飞行。

缓存不进存档。回滚时按模块一起恢复求解、飞船接入、VAB 和相关测试。大气采样和热防护还分别依赖环境接口与遮挡数据。
