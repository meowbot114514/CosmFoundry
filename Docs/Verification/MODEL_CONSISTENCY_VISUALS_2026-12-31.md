# 实际建模 ↔ 气动参考面积 ↔ 刚体凸包：可视化与拟真跑测（2026-12-31）

> 数据来源：`Art/CF25R/<id>/<id>.glb` 真实三角面（`Tools/PartStudio/model_consistency.py` 生成 `Art/CF25R/model_consistency_evidence.json`、`Plugins/CosmVessel/Source/CosmVessel/Private/CosmModelAeroAreas.inl`、`CosmPartMultiHulls.inl`、`CosmWingCollisionHulls.inl`、`CosmF35ACollisionHulls.inl`）。绘图脚本：`Tools/PartStudio/visualize_model_consistency.py`。
>
> 自动门禁：`CosmFoundry.Part.ModelConsistency` — `checked 85 GLB parts, 24 multi/convex-hull parts, 0 failures`（`Tests-20261231-025407.log` 中 50/50 PASS 的一部分）。

## 1. 仪表盘：三者的整体一致性

![Dashboard](MODEL_CONSISTENCY_DASHBOARD_2026-12-31.png)

- **左上**：82 个有 GLB 的目录部件（3 个 adapter 按设计保留解析圆台肩部公式）的轴向/侧向参考面积相对实际三角面投影轮廓面积的误差；全部由生成的 `CosmModelAeroAreas.inl` 直接给出，最大误差 0.0000%（仅 5 位小数取整误差）。
- **右上**：85 个 GLB 部件的刚体代理体积 / GLB 凸包体积。蓝=两带分体凸包（19 个部件，0.62–1.00）、浅蓝=单解析凸包/机翼凸包（≤1.25）、橙=保留特殊腿代理的 4 个着陆腿（1.48–1.86，测试白名单）。其余全部落在 0.35–1.25 容差内。
- **左下**：19 个“单代理过包 >25%”部件改用两带凸包前的体积比（橙）与改后的体积比（蓝）对比；例如 `pod_mk2` 1.73→0.93、`pod_mk3` 1.89→0.98、`pod_mk1` 1.75→0.97、`engine_forge` 1.33→0.62、`cfp-000049` 1.98→1.00。
- **右下**：数据/实现摘要（85 GLB、82 气动面积覆盖、19 分体凸包、5 机翼凸包 523 顶点、F-35A 15 包 772 顶点 89.93 m³；`HullShapes`/`HullSupportM`/Chaos `MassShare`/接触角点缓存）。

## 2. 气动参考面积 vs 实际三角面投影

![Silhouettes](MODEL_CONSISTENCY_AERO_SILHOUETTES_2026-12-31.png)

每个部件三列分别为实际三角面投影并集（填充轮廓）：轴向 XY、侧向 X 的 YZ、侧向 Y 的 XZ；标题下方给出实际三角面投影面积、运行时 `BuildParts` 气动参考面积及比值。

- `engine_forge` 轴向投影呈环形（中空喷口）真实面积 4.434 m²，运行时轴向/侧向参考面积与之 1:1 匹配；此前按顶点凸包得到的 6.85 m² 侧面积偏大已修正。
- `cfp-000048` 侧向 Y 实际三角面投影是细长斜腿轮廓（0.784 m²），不再用包围盒/顶点凸包的 2.7995 m²。
- `fin_basic` 侧向实际为薄楔形 2.701 m²（原公式 5.72 m²）。

## 3. 刚体凸包 / 解析代理 vs 实际模型

![Rigid hulls](MODEL_CONSISTENCY_RIGID_HULLS_2026-12-31.png)

灰色为实际 GLB 三角面采样；橙色为单凸包/解析代理（frustum/ellipsoid/box/机翼凸包）；蓝色为单部件两带分体凸包（每色两块分别对应下半/上半 Z 带）。

- `pod_mk2 / pod_mk1 / pod_mk3`：单圆柱代理 1.7–1.9 倍过包，改为上下两带凸包后贴合锥台外形（0.93–0.98）。
- `engine_forge`：单锥台 1.33 倍过包；两带凸包保留喷口上方细颈与下方钟形外扩的凹腰（代理 7.263 m³ vs GLB 凸包 11.634 m³，反映钟形内凹）。
- `heat_shield_m`：扁平圆盘两带凸包 1.00 匹配。
- `tank_m / nose_cone_l / engine_mainsail`：单 32 边圆台凸包 0.91–1.00 匹配。
- `fin_basic`：90 顶点 GLB 薄楔形凸包 1.00。
- `antenna_dish`：椭球解析代理 1.17（包围盒椭球体积比，COM=0，椭球惯性解析）。
- `cfp-000048`：保留 Box 特殊腿代理（1.86，带展开角/足端接触专用逻辑）；`antenna_optical`、`engine_spark` 等分体凸包同样展示。

## 4. F-35A：实际模型 + 15 个严格对称凸包

![F35A hulls](MODEL_CONSISTENCY_F35A_HULLS_2026-12-31.png)

- 灰色：`Art/CF25R/f35a/f35a.glb`（实际游戏网格）；彩色线框：`CosmF35ACollisionHulls.inl` 的 15 个凸包（机身 4 段、喷口、进气道 L/R、翼内/外 L/R、平尾 L/R、垂尾 L/R）。
- 15 包 / 772 顶点 / 89.93 m³（原单包围盒 558.31 m³），左右镜像误差 0；质心/惯性/三点起落架/气动标定仍为原 F-35A 标定值。
- 运行时 `FCosmPartPhysicsSpec::HullShapes` 驱动 Chaos 的 15 个凸形状（质量按包体积 `MassShare` 分配）与解析接触角点/`HullSupportM`。

## 5. 实际拟真运行结果

### 5.1 CF25R Pathfinder 完整入轨（游戏 `-game` 真实物理/飞行控制模拟）

命令：`RunTests.cmd -Game -TestFilter "CosmFoundry.Flight.CF25RAscentToOrbit"`（日志 `Saved/Logs/GameplayTests-20261231-030135.log`，**PASS 1/1**）。

CF25R Pathfinder 使用本次修正过的 `pod_mk2`、`engine_forge`、`cfp-000002/5/6/49`、`cfp-000048`、`heat_shield` 相关部件；内置上升制导从发射台点火、分级、重力转向、关机、滑行、圆化点火：

- 点火/关机：t=136.8 s，alt=78.1 km，vr=867 m/s，vt=2789 m/s，apo=150.0 km，pitch=86.1°，q=0.1 kPa，stage=1，mass=27,311 kg
- 圆化开始：t=283.9 s，alt=149.0 km，vr=103 m/s，vt=2697 m/s，apo=150.0 km，tApo=20 s，burn=40 s
- 入轨结果：**`CF25R Pathfinder orbit: Pe=145.6 km e=0.0038 stage=1 fuel=5389 kg maxQ=39.4 kPa`**（`CosmAscent: Vessel_1 Parking orbit achieved`）

### 5.2 F-35A 跑道起飞 + 默认火箭装配/分级（游戏 `-game`）

命令：`RunTests.cmd -Game -TestFilter "CosmFoundry.Flight.F35ALaunch+CosmFoundry.Baseline.AssemblyLaunch"`（日志 `Saved/Logs/GameplayTests-20261231-025439.log`，**PASS 2/2**）：

- F-35A：`rotate 68.1 m/s at 236 m, liftoff 104.2 m/s at 588 m, lateral -0.4 m, max pitch 12.6 deg, climb 5.1 m, fuel 8215 kg`
- 默认 21 件火箭湿质心基准：整箭 `10.805793 m`，分级后 `19.702561 m`（多凸包/两带凸包积分 COM 更新，总质量不变）。

### 5.3 复现方式

```powershell
python Tools\PartStudio\model_consistency.py
python Tools\PartStudio\visualize_model_consistency.py
RunTests.cmd -TestFilter "CosmFoundry.Part+CosmFoundry.Vab+CosmFoundry.AeroLab"
RunTests.cmd -Game -TestFilter "CosmFoundry.Flight.CF25RAscentToOrbit"
```
