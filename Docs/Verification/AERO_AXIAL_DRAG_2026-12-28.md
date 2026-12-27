# 轴向阻力 / 底阻 / Cone 查表修订与验证（2026-12-28）

在 `main`（Aero Monitor 三项扩展提交 `c9f23b3` 之后）完成 [AERO_VALIDATION.md](../Design/AERO_VALIDATION.md) §4.3 第 2 项的主要部分：尖锥 `Cone` 前体查表、底压阻力拆分、`MachDragMultiplier` 峰位后移与机翼边阻校准。目标是把 [§4.4.5](../Design/AERO_VALIDATION.md) 中“轴向阻力/底阻缺口”从主缺口降为可控残差，同时更新 `ReferenceBaseline` 和 HB-2 / AGARD-B 校核断言的基线。

## 1. 参考数据与数字化

- 新增 `Tools/AeroReferenceData/cone_foredrag_tn_d3088_fig13.csv`：NASA TN D-3088（Owens 1965，NTRS 19660002849，公有领域）**Fig. 13，d/D=0 尖锥**，`CDf = CDt − CDb`（基于底径面积 A=πD²/4，含波阻+蒙皮摩阻），半角 ε=10°/13.3°/15°/20°/25°/30°/40°/50°，Mach 节点 0.0/0.4/0.5/0.6/0.7/0.8/0.9/1.0/1.1/1.2/1.3/1.4/1.5/1.6/1.8/2.0/2.5/3.0/3.5/4.0/4.5/5.0（22×8）。
- 数字化方法：300 dpi 扫描（3288×2542）按局部网格线（CDf 每 0.1、Mach 每 0.2 线，扫描存在约 −0.0076 px/px 倾斜）标定；实心曲线在 M≈0.5–4.75 逐列读数并按 8 条曲线相对次序/符号核对，M<0.5 虚线外推段与 M4.75–5 沿原曲线平滑延伸；**读数容差 ±0.02**（原文整流数据估计精度 ±0.01；跨声速细角密集处 ±0.02–0.03），M>5 查表钳制到 M=5，半角 <10°/>50° 分别钳制到 10°/50°。数字化过程中自动扫描受网格、空心符号（D/方块/三角/圆）与虚线包络干扰（±0.03–0.05），最终以“局部网格标定 + 逐曲线人工核对 + 单调性/峰值自检”落表。
- 底压系数 `-Cpb(M)`（写入 `CosmVesselAero.cpp`，未单列 CSV）：
  - M 0.69–1.39：HB-2 2025 表 4–5 共 32 行 `Cpb0` 按 Mach 分组均值（约 0.22 @M0.7–0.8 → 0.293 @M1.0 → 0.332 @M1.1 → 0.284 @M1.39）。
  - M 1.5–10.1：AEDC-TDR-64-137 Fig. 15c `CAb / 2.56`（0.135 @M1.5 → 0.122 @M2 → 0.086 @M3 → 0.062 @M4 → 0.041 @M5 → 0.027 @M6 → 0.010 @M8 → 0.0023 @M10.1）。
  - **已知数据冲突**：M1.39 的 −Cpb≈0.284 与 M1.5 的 0.135 相差约 2×（跨声速 `Cpb0` 与 AEDC `CAb` 口径/底区差异），代码在 1.39–1.5 线性过渡；逐行 HB-2 `Cpb0` 亦随 75/100 mm 与天平散开，模型均值表对单行底阻为 0.826–1.243×。这些在 `AERO_REFERENCE_DATA.md` §9.5 与 `AERO_VALIDATION.md` §4.4.1b 均已注明。
- 明确未做：TN D-3088 Fig. 14（d/D=0.4）/Fig. 15（d/D=0.8）钝头表未数字化；M 5–8 锥表仍缺；`Sphere`/`Cube` 单独 Cd(M) 表留待后续。

## 2. 模型改动（`Plugins/CosmVessel/Source/CosmVessel/Private/CosmVesselAero.cpp`、`Public/CosmVesselAero.h`）

1. **Cone 前体查表**：`ConeForedragCd(半角, Mach)` 内嵌与 CSV 相同的 22×8 表（双线性插值/边界钳制）；`P.bCone` 前飞轴向阻改用 `CDf·AxialArea·D.Z²·DragScale`，不再乘 `MachCd`；`DragScale = DragCoefficient/0.30` 保留部件授权缩放。
2. **扩张肩部**：`TopDiameterM>0 && Dims.X>TopDiameter` 的 Frustum 前飞肩部改用同一张锥表，按扩张半角 `atan((D_b−D_t)/(2L))` 查值并乘暴露环形投影面积（原为 `0.72×MachCd` 钝面 Cd）；HB-2 10° 扩张不再把 CA0 放大到 2.6。
3. **底阻拆分**：`FCosmAeroPart` 新增 `BaseDragScale`（Sphere/Cube/Wing=0，其余飞行部件=1）与 `DragScale`；前飞 `D.Z>0` 且 `Exposure(−AxisZ)>0` 时按 `Q·A_base·D.Z²·(-Cpb(M))·BaseDragScale·DragScale` 加入阻力方向，并随 12 g 限幅缩放；`FCosmAeroResult::BaseDragN` 公开供记录/测试/后续遥测使用；倒飞不叠加尾流底阻（反向锥只用迎风底面 `ReverseCd`）。
4. **`MachDragMultiplier`**：峰位 1.05→**1.15**（宽 0.35、幅 0.95），M≥2 高 Mach 平台 0.35 保持；因此 M2/M5 的 Sphere/Cube/Shield 快照基本不变，跨声速峰位与 AGARD-B 零升阻力峰对齐。
5. **机翼边阻**：`Wing` 的 `AxialCd/ReverseCd` 0.28→**0.12**（`SideCd` 0.12 不变），与 Cone 查表/底阻拆分共同拟合 AGARD-B 零升前体阻力；`CosmPartAeroTest` 等手工原始部件（未走 `BuildParts`）默认 `BaseDragScale=0`，不改变其公式测试。

## 3. 结果对比（第三轮修订前 → 后）

### HB-2（32 行跨声速 + AEDC M1.5–10.1）

| 量 | 参考 | 修订前 | 修订后 |
|---|---:|---:|---:|
| 跨声速 CA0 均值（32 行） | 1.289 | 2.264 | **1.313（1.02×）** |
| M1.00 CA0（75 mm Able） | 1.541 | 2.632（1.71×） | **1.325（0.86×）**；CAf 0.575 / CAb 0.750（参考 0.647 / 0.893） |
| M1.10 CA0（75 mm Able） | 1.833 | 2.632 | **1.572（0.86×）** |
| 跨声速峰（75 mm Able） | 1.833 @ M1.10 | 2.632 @ M1.00/1.10 | **1.639 @ M1.19（1.92× 升幅）** |
| M1.5 CA0（AEDC） | 1.155（CAf 0.810 / CAb 0.345） | 1.611 | **1.155（CAf 0.809 / CAb 0.346）** |
| M10.1 CA0（AEDC） | 0.564（CAf 0.558 / CAb 0.006） | 1.840（3.26×） | **0.575（CAf 0.569 / CAb 0.006）** |
| M1.5–10.1 每行 CA0 模型/参考 | — | 1.39–3.26× | **0.925–1.019×** |
| CNα 均值 / 比例 | 4.833 | 4.856 / 0.933–1.041 | **4.852 / 0.927–1.048**（M1.0 4.827 vs 4.78） |
| M1.5–10.1 CNα | 4.555→2.693 | 4.671→2.674 | **4.696→2.674（0.956–1.074×）** |
| 纯法向力 xcp/l（跨声速） | — | 0.4781–0.4799 | **0.478–0.480** |
| M1.5–10.1 xcp/l | 0.469–0.560 | 0.477–0.481（差 ≤0.081L） | **0.477–0.481（差 ≤0.081L，不变）** |
| Preview 裕度 / CP xcp/l | — | +0.548D / 0.5715（超 AEDC 上限 .012L） | **+0.419D / 0.5295（纯法向力 CP +0.050L，均在 [0.469,0.560] 内）** |

HB-2 残余：低 Mach 薄前体 `CAf` 偏高（0.867–2.88×，M0.69 VTI 参考 CAf 仅 0.099），靠平均底压表部分抵消后总 CA0 0.854–1.258×；模型跨声速峰位 M1.19 较参考 M1.10 晚 0.09；M1.0/1.10 高阻力行仍低约 14%；底压两源冲突/行间散差见上。

### AGARD-B（表 2–11，前体 CDf = 总阻力 − 底阻）

| M | 参考 CDf(0°) | 修订前总 CD(0°) | 修订后前体 CD(0°)（比值） | 底阻 CD | 参考 CDf(12°) | 修订后前体 CD(12°)（比值） | 0→12° 增幅（模型/参考） |
|---:|---:|---:|---:|---:|---:|---:|---:|
| 0.77 | 0.0127 | 0.0580（4.57×） | **0.0132（1.04×）** | 0.0249 | 0.1386 | **0.1457（1.05×）** | 11.05× / 10.9× |
| 1.00 | 0.0205 | 0.0746（3.64×） | **0.0229（1.12×）** | 0.0332 | 0.1595 | **0.1942（1.22×）** | 8.46× / 7.8× |
| 1.17 | 0.0297 | 0.0713（2.40×） | **0.0279（0.94×）** | 0.0372 | 0.1564 | **0.1948（1.25×）** | 6.98× / 5.3× |

- 表 11 零升前体阻力：模型/参考 **0.90–1.46×**（旧 2.32–5.58×）；M0.70 0.0115/0.0127、M1.00 0.0229/0.0204、M1.20 0.0282/0.0298；模型峰值 **0.0282 @ M1.20** vs 参考 0.0302 @ M1.15（旧峰 M1.05）；M1.05→1.20 上升 12.4% vs 参考 10.8%（旧为下降 8.1%）。
- α=0 构成：隔离锥+柱前体 0.0069/0.0142/0.0184（占整机前体 52%/62%/66%），其余为两片三角翼边阻（`Wing` Cd 0.12）；旧版锥体固定 `0.24×MachCd` 贡献约 70%。
- 俯仰力矩（绕 50% MAC）：模型 CP **34.7 / 42.0 / 40.1% MAC** 对参考 32.8 / 41.1 / 41.0（+1.9 / +0.9 / −0.9% MAC；旧 32.4/39.8/38.5%）；Cmα **+0.473 / +0.274 / +0.309** 对 +0.520/+0.296/+0.271（0.91/0.93/1.14×；旧 1.06/1.19/1.32×）；50% MAC 裕度 **−0.354 / −0.184 / −0.228 D** 对 −0.397/−0.206/−0.207（差 ≤0.043D）；Cm(12°) 0.1010/0.0611/0.0689 对 0.1133/0.0667/0.0584（差 ≤0.0123）。
- 升力不变：整机初始 CLα 3.033/3.319/3.002 vs 参考拟合 3.024/3.316/3.030（≤1%）；CL(12°) 0.640/0.711/0.653 vs 0.641/0.698/0.632（0.998/1.019/1.033×）。
- Preview（M0.30，D=1.0D，COM 33.27% MAC）：俯仰轴 CP **35.79% MAC**（x=5.6152D），相对 COM 偏置 −0.0581D、裕度 **+0.0581D**（旧 34.34%/+0.0246D）；偏航轴偏置 +3.5650D、裕度 **−3.5650D**（旧 −4.2523D）；`Preview.Margin = −3.5650D`、`PressureM.z = 6.5079D`（旧 7.1951D），单标量仍由偏航轴主导。
- 残余：M0.85–0.95 零升前体阻力 1.29–1.46×；12° 前体阻力高 5–25%；9.46° 尖拱头用 10° 尖锥查表代替。

### `ReferenceBaseline` 快照（单件，第三轮后）

- Sphere M2 0.4512、M5 0.6075；Cone 14.04° 前体 0.1936 @M2、0.1682 @M5，底阻 0.122 @M2、0.041 @M5，总阻力 0.3156 @M2、0.2092 @M5；Cone 反向 0.9224 @M2、1.2420 @M5；Cube 0.8522 @M2、1.1475 @M5；Shield 反向 1.2833 @M2、1.7280 @M5。断言与 `AERO_VALIDATION.md` §4.2 表同步。

## 4. 自动化验证

| 项目 | 结果 | 证据 |
| --- | --- | --- |
| 编辑器构建 | **成功** | `Saved/Logs/Build-CosmFoundryEditor-Development-20261228-053401.log`（及后续 RunTests 前增量构建） |
| `CosmFoundry.AeroValidation`（7 项：AcrossAtmospheres、ReferenceBaseline、ConeForedrag、HB2Transonic、AgardBTransonic、FoundryAtmosphereConfig、StaticMarginPreview） | **7/7 通过** | `Saved/Logs/Tests-20261228-055032.log` |
| `CosmFoundry.Part`（含 DragCubeOcclusion 的 1.15 MachFactor 更新） | **30/30 通过** | `Saved/Logs/Tests-20261228-055102.log` |
| `CosmFoundry.AeroLab`（风洞/释放/记录器/窗口） | **4/4 通过** | `Saved/Logs/Tests-20261228-055123.log` |
| 编辑器全量自动化（含新增 ConeForedrag；285→286） | **286/286 通过** | `Saved/Logs/Tests-20261228-055732.log` |
| 玩法基线（AscentPlanner/CF25RAscentToOrbit/CF25RPathfinder/ThermalEntry/ReentryProbe/Vab/LegacyCraft/AdapterCompound） | **9/9 通过** | `Saved/Logs/GameplayTests-20261228-055849.log` |
| 热控玩法（Thermal/CommandOverheat/LocalFracture/BraceRetainsBranch） | **5/5 通过** | `Saved/Logs/GameplayTests-20261228-060131.log` |

`ConeForedrag` 日志摘要：`Cone foredrag lookup: 8 angles x 22 Mach nodes probed, max |model-table| = 0.00000`；10°/25°/50° 峰值分别约 0.165@M1.2、0.587@M1.3、1.262@M3.0；球体 `BaseDragScale=0` 且 `BaseDragN=0`；7°/55° 半角分别钳制到 10°/50° 曲线。

## 5. 改动文件与后续

- 代码：`Plugins/CosmVessel/Source/CosmVessel/Private/CosmVesselAero.cpp`、`Public/CosmVesselAero.h`；测试：`Source/CosmFoundry/Private/Tests/CosmAeroReferenceModelTests.cpp`、`CosmAeroValidationTests.cpp`、`Plugins/CosmVessel/Source/CosmVessel/Private/Tests/CosmPartPhysicsScaleTest.cpp`。
- 数据/文档：`Tools/AeroReferenceData/cone_foredrag_tn_d3088_fig13.csv`、`Tools/AeroReferenceData/README.md`、`Docs/Design/AERO_REFERENCE_DATA.md`、`Docs/Design/AERO_VALIDATION.md` §4.2–§4.4/§5、本文件。
- 后续建议：① 数字化 TN D-3088 Fig. 14/15 的钝头 d/D=0.4/0.8 表并增加 `Cone` 钝头字段；② 为 `Sphere`/`Cube`/`Shield` 建单独 Cd(M) 表；③ 加入薄体蒙皮摩擦项以压低低 Mach HB-2 CAf；④ 复核 HB-2 底压两源冲突（2025 `Cpb0` vs AEDC `CAb`）并评估分直径/平衡修正；⑤ 评估 `Preview` 分轴输出（UI/AeroLab/Aero Monitor 联动）。
