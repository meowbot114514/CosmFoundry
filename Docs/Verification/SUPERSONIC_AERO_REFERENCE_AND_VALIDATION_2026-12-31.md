# 超声速气动修订、参考资料与多轮验证（2026-12-31）

> 目标：推进气动系统在超声速的表现，补充可追溯的公开参考资料，并用多轮自动化与游戏内验证确认既有的亚/跨声速标定、F-35A 起飞与 CF25R 入轨不被破坏。本轮未提交、未推送；未改动存档格式。

## 1. 结果摘要

| 项目 | 结果 |
|---|---|
| 通用升力面超声速升力斜率 | 新增 `SupersonicWingLiftSlopeDecay(M)`（`1−0.088(M−1.2)²`，M≤1.2 为 1）；NACA TN 3300 AGARD-B M1.62/1.94/2.41 的 CLα 预测 **2.598/2.371/1.991 /rad**（参考 2.64/2.35/1.95，偏差 −1.6%/+0.9%/+2.1%） |
| 通用升力面升致阻力 | `K_sup=0.20√(M²−1)` 作为诱导因子下限（0.8×Ackeret，余下由既有横流项承担）；AGARD-B 总极曲线 `K=ΔCD/CL²` 预测 **0.363/0.433/0.577**（参考 0.35/0.46/0.62，偏差 +3.8%/−5.9%/−6.9%） |
| F-35A 尾翼超声速衰减 | 平尾/垂尾与机翼同乘 `AircraftLiftMachFactor(M)`；M1.6/2.0/2.4 静稳定裕度 **0.0925/0.0927/0.0932 MAC**（旧模型冻结尾翼斜率，离线复算为 0.1507/0.2234/0.2754 MAC，虚假增大） |
| F-35A 超声速升致阻力 | 机翼/平尾用全 Ackeret 下限 `K_A=0.25√(M²−1)`；有效极曲线斜率 `K_eff` = **0.1096/0.2549/0.4450**（M0.8/1.6/2.4，旧复算 0.1105/0.1045/0.1007）；最佳 L/D M1.6 **5.09**、M2.4 **4.23**（旧复算 7.93/8.44） |
| F-35A 尾翼波阻/配平阻力 | 波阻面积 1.281 m² 总量不变，重新分摊为机身/喷口 0.441、机翼 0.560、平尾 0.160、垂尾 0.120；零升总阻力与 M1.05 峰值不变，分量载荷与 AeroMonitor COMP LOADS 显式含尾翼波阻 |
| 公开资料 | 新增 NACA TN 3300 AGARD-B 超声速 CSV（3 Mach 行、图版读数带容差）；整理 Lockheed Martin F-35A 规格页、DOT&E FY2012、AIAA 2018-3679（JSF18-500 公开版）与 Virginia Tech 公开讲义；明确公开渠道无 F-35A 超声速逐点部件系数，不用估算冒充实验数据 |
| 验证 | 编辑器定向 29/29、全量编辑器 315/315、Part+Vab+AeroLab 52/52、游戏内 4/4（含新 F-35A 实时 Mach pass）、关键复跑 19/19 与 4/4、AeroMonitor 回归 PASS；日志见 §5 |

## 2. 参考资料（本轮新增/整理）

### 2.1 NACA TN 3300 AGARD-B 超声速标模（直接用于模型校准）

- 文献：A. F. Bromm, Jr., *Investigation of Lift, Drag, and Pitching Moment of a 60° Delta-Wing-Body Combination (AGARD Calibration Model B) in the Langley 9-Inch Supersonic Tunnel*, NACA TN 3300, Sept. 1954（公有领域；NTRS 19930084038）。
- 获取路径：NTRS 直接下载在本机返回 403，使用 UNT Digital Library 同扫描件（19 页）：`https://digital.library.unt.edu/ark:/67531/metadc57292/m2/1/high_res_d/19930084038.pdf`。
- 新表：`Tools/AeroReferenceData/agardb_supersonic_tn3300_1954.csv`（3 行，M1.62/1.94/2.41，空气，Re_L≈3.0×10⁶，干净模型，零底阻 `CDb=0`）：

| M | CLα (1/rad) | CLα (1/deg) | CD0（前体，零底阻） | K = ΔCD/CL² | (L/D)max | xcp/D |
|---:|---:|---:|---:|---:|---:|---:|
| 1.62 | 2.64 | 0.0460 | 0.0255 | 0.35 | 4.85 | 5.70 |
| 1.94 | 2.35 | 0.0410 | 0.0238 | 0.46 | 4.75 | 5.65 |
| 2.41 | 1.95 | 0.0340 | 0.0235 | 0.62 | 4.20 | 5.45 |

- 读数来源：Fig. 4（CLα、Cmα）、Fig. 5（xcp）、Fig. 7（L/Dmax）、Fig. 8（ΔCD/CL²）、Fig. 9（零升阻力）；Fig. 3(a)/(b)/(c) 的 CL/CD/Cm–α 曲线作交叉核对。300 dpi 图版读数不确定度：CLα ±0.03/rad、CD0 ±0.002、K ±0.02、L/Dmax ±0.10、xcp ±0.10D。原报告精度声明 CL ±0.0004、CD ±0.001、CDb ±0.002、Cm ±0.0005。
- 用途与边界：与已有 `agardb_transonic_2020.csv`（M0.70–1.20 六风洞平均）互补，覆盖同一标模的亚/跨/超声速；该标模为 60° 三角翼 + 8.5D 旋成体，不是 F-35A，只用于校准通用超声速升力面/体模型规律与验证其衰减趋势。完整来源与口径说明见 `Docs/Design/AERO_REFERENCE_DATA.md` §10.1。

### 2.2 公开 F-35A 包线与性能资料（背景/边界，不作逐点拟合）

| 资料 | 关键公开信息 | 本轮用途 |
|---|---|---|
| Lockheed Martin F-35A 规格页（官方 PDF，2019-09）：`https://www.lockheedmartin.com/content/dam/lockheed-martin/aero/documents/F-35/f35A.pdf` | 长度 15.7 m、翼展 10.7 m、机翼面积 42.7 m²、最大速度 Mach 1.6 | 与目录 `f35a` 几何/面积/包线边界核对 |
| DOT&E FY2012 F-35 JSF 年度报告：`https://www.dote.osd.mil/Portals/97/pub/reports/FY2012/dod/2012f35jsf.pdf` | 2012-03 达到 700 KCAS/Mach 1.6、2012-11 达到 50,000 ft 设计升限；0.8→1.2 Mach 加速指标由 55 s 放宽到 63 s（+8 s） | 包线边界与后续发动机/加速标定背景；本轮未据此改发动机 |
| AIAA 2018-3679《F-35 Aerodynamic Performance Verification》（公开批准发布号 JSF18-500，公开托管副本 `https://www.aibslong.com/uploads/files/F-35%E8%B5%84%E6%96%99.pdf`，DOI 10.2514/6.2018-3679） | ≈50,000 小时风洞试验（15 个模型、23 座风洞）；36,089 ft、M0.85 的干净构型飞行试验升力曲线/阻力极曲线（Fig. 11–12）；250→450 microinch 粗糙度修正；0.0005 CD（1 drag count）量级评估 | 证明 F-35A 性能数据库由风洞+试飞联合验证；但报告未公开可直接录入的超声速逐点系数 |
| Virginia Tech / W. H. Mason 公开 F-35 设计分析讲义：`https://archive.aoe.vt.edu/mason/Mason_f/F35ASpr11.pdf`、`F35EvanS03.pdf`、`F35unknownS03.pdf` | AR≈2.68–2.70、最大速度 M1.6、非超巡；概念设计 CD0/L/Dmax 估算 | 仅作量级旁证，不作为标定来源（非官方试验数据） |

- **缺口说明**：公开渠道没有 F-35A 的超声速风洞/CFD 逐点六分力或部件载荷表；本轮没有把 AGARD-B 拟合值改写成“F-35A 实测”，也没有用概念设计估算值标定整机。F-35A 超声速仍沿用其标定参数与包线，只修正了明确的物理结构缺口（尾翼 Ma 衰减、Ackeret 升致阻力下限、尾翼波阻分配）。

## 3. 模型修订（公式与文件）

修改文件：`Plugins/CosmVessel/Source/CosmVessel/Private/CosmVesselAero.cpp`、`Plugins/CosmVessel/Source/CosmVessel/Private/CosmVesselPartCatalog.cpp`。

### 3.1 通用 `WingForce`（非 legacy 路径）

- 升力斜率：
  `LiftScale = (2AR/(AR+2)) / √(1+0.18M²) · WingLiftMachFactor(M) · SupersonicWingLiftSlopeDecay(M)`；
  `SupersonicWingLiftSlopeDecay(M) = clamp(1 − 0.088(M−1.2)², 0.55, 1)`（M≤1.2 恒为 1，保持 M0.70–1.20 跨声速标定）。
- 诱导阻力：
  `CDi = CL² · max(1/(πAR·0.82), SupersonicWingLiftDragK(M))`，`SupersonicWingLiftDragK(M)=0.20√(M²−1)`（M>1）。0.8×Ackeret 系数是因为 `WingForce` 在附着流已有 `0.74·MachCd·sin²α` 横流阻力，二者合计匹配 TN 3300 的 `ΔCD/CL²`；M≤1.17 时该下限低于原诱导因子，跨声速结果不变。
- `cosm.Aero.Model 0`（`bLegacy=true`）不应用上述两项，保留旧路径。

### 3.2 单件 F-35A（`AircraftComponentForce` 与 `AircraftLumpedForce`）

- `Stabilator` 的 `CLt` 与 `VerticalTail` 的 `CLv` 均乘 `AircraftLiftMachFactor(M)`（原先机翼乘、尾翼不乘）；集中模型同步。
- 机翼/平尾升致阻力下限：`SupersonicFlatPlateLiftDragK(M)=0.25√(M²−1)`（全 Ackeret 平板；F-35A 机翼附着流在失速前没有显式横流阻力项）。平尾 `CDt = 0.010 + CLt²·max(0.9/(π·4·0.8), K_A(M)) + WaveDragArea·WaveShape`。垂尾分量加入 `WaveDragArea·WaveShape` 阻力。
- 波阻面积分摊（总量 1.281 m² 不变）：

| 部件组 | 旧波阻面积 m² | 新波阻面积 m² | 说明 |
|---|---:|---:|---|
| 机身 4 段 + 喷口 | 0.561 | 0.441 | 机头/座舱/中段/后段/喷口 = 0.08/0.08/0.12/0.10/0.061 |
| 内机翼 ×2 | 0.360 | 0.300 | 0.15/片 |
| 外机翼 ×2 | 0.360 | 0.260 | 0.13/片 |
| 平尾 ×2 | 0 | 0.160 | 0.08/片，新增波阻与配平阻力项 |
| 垂尾 ×2 | 0 | 0.120 | 0.06/片，新增波阻项 |
| 合计 | 1.281 | 1.281 | 零升总阻力与 M1.05 峰值严格不变 |

- 其他阻力面积（`DragArea` 总和 0.9394 m²）、升力面积、力臂、质量/惯量、起落架均未改。
- 断言更新：`CosmF35AAeroTest` 中 M1.6 升力斜率比由旧 0.76±0.05 改为 0.72±0.03（平尾不再冻结后总斜率比等于 `AircraftLiftMachFactor(1.6)=0.72`）。其余 F-35A 标定断言保持通过。

## 4. 验证结果

### 4.1 AGARD-B 超声速验证（`CosmFoundry.AeroValidation.AgardBSupersonic`）

日志：`Saved/Logs/Tests-20261231-065727.log`（及全量日志 `Tests-20261231-070202.log`）。生产 `BodyForce`+`WingForce` 重建 AGARD-B 模型（Cone 头 + Cylinder + 两半翼），11 km 无关的无量纲探针（ρ=1.225，a=340）：

| M | CLα 模型 / 参考 | 比值 | K 模型 / 参考 | 比值 | CD0 模型 / 参考 | L/Dmax 模型 / 参考 |
|---:|---:|---:|---:|---:|---:|---:|
| 1.62 | 2.598 / 2.640 | 0.984 | 0.363 / 0.350 | 1.038 | 0.0217 / 0.0255 | 5.63 / 4.85 |
| 1.94 | 2.371 / 2.350 | 1.009 | 0.433 / 0.460 | 0.941 | 0.0193 / 0.0238 | 5.47 / 4.75 |
| 2.41 | 1.991 / 1.950 | 1.021 | 0.577 / 0.620 | 0.930 | 0.0183 / 0.0235 | 4.85 / 4.20 |

- CLα 衰减（M1.62→2.41）：模型 0.766 vs 参考 0.739；K 增长：模型 1.59× vs 参考 1.77×。
- CD0 偏低 15–22%，故 L/Dmax 偏高 13–16%（测试容差 CD0 0.65–1.35×、L/Dmax 0.70–1.30×），这是 AGARD-B 锥头几何差异与零升阻力已知缺口，已在 `AERO_VALIDATION.md` §4.6 记录；关键升力斜率与升致阻力均在 ±7% 内。
- 跨声速回归：`AgardBTransonic` 的 CL(2°/12°)、CLα、CDf、CP、Cmα、静稳定裕度全部原断言通过（M≤1.2 修正关闭 + 诱导下限不触发）。

### 4.2 F-35A 超声速验证（`CosmFoundry.Part.F35A.Supersonic` 与既有 `Aero`/`Performance`）

日志：`Saved/Logs/Tests-20261231-065727.log`。

| 指标（11 km 湿重 18,370 kg） | 修订前（旧公式离线复算） | 修订后（测试实测） |
|---|---|---|
| 静稳定裕度 M1.6 / 2.0 / 2.4 (MAC) | 0.1507 / 0.2234 / 0.2754 | **0.0925 / 0.0927 / 0.0932** |
| CLα M0.8 / 1.6 / 2.4 (/rad) | 4.44 / 3.21 / 2.15（复算） | **4.47 / 3.04 / 1.79** |
| 有效升致阻力 K_eff（α 0→6°）M0.8/1.6/2.4 | 0.1105 / 0.1045 / 0.1007 | **0.1096 / 0.2549 / 0.4450** |
| 最佳 L/D M1.6 / M2.4 | 7.93 / 8.44（复算） | **5.09 / 4.23** |
| 平尾局部 CL M1.6/M0.3 比值 | ≈1（冻结） | **0.72**（断言通过） |
| 11 km M1.6 配平：AoA / CL / CD / L/D / 阻力 | 1.86° / 0.104 / 0.0389 / 2.67 / 67.4 kN | **1.96° / 0.104 / 0.0406 / 2.56 / 70.3 kN** |
| 11 km M1.6 推力（不变） | 79.6 kN | **79.6 kN**（T−D = 9.3 kN，仍能加速到 M1.6 以上） |
| 11 km M2.0 推力 / 阻力 | 50.5 / 84.0 kN | **50.5 / 87.0 kN**（仍无法维持，顶级速度约束保持） |
| 15 km / 17 km M0.8（升限约束） | T 28.0 / D 22.0；T 20.5 / D 27.0 kN | **T 28.0 / D 21.9；T 20.5 / D 26.8 kN**（实用升限 15–17 km 保持） |
| M0.8 11 km 配平 | AoA 5.39° / CL 0.416 / CD 0.0470 / L/D 8.85 / D 20.4 kN | **AoA 5.35° / CL 0.416 / CD 0.0469 / L/D 8.88 / D 20.3 kN** |
| `F35A.Aero` 静稳定裕度 / yaw | pitch 0.0879 MAC / yaw 1.1650 | **pitch 0.0911 MAC / yaw 1.1656** |
| `AeroLab.F35A`（5 km M0.8 6°） | Cd 0.0516, Cl 0.4629, Cm −0.0227, margin 0.0817 | **Cd 0.0517, Cl 0.4665, Cm −0.0271, margin 0.0912** |

- 结论：旧模型在 M0.6→2.4 静稳定裕度从 0.088 膨胀到 0.275 MAC、最佳 L/D 在 M2.4 仍为 8.44，明显不符合超声速配平与阻力增长规律；修订后静稳定裕度保持 ≈0.093 MAC，K_eff 从 0.11 升到 0.25/0.45，最佳 L/D 降到 5.1/4.2，同时亚/跨声速 F-35A 标定（M0.8 配平、M1.05 阻力峰、M1.6 Cd0、15–17 km 升限）全部保持。
- 包线旁注：按当前发动机递减表，11 km 湿重全加力平飞 T=D 交点约在 M1.74（修订前约 M1.73），比 Lockheed Martin 公开最大速度 M1.6 高约 8–9%；这属于发动机推力/安装阻力/进气损失标定范围，本轮按“不改发动机、不改既有 CF25R 入轨标定”的边界保留并记录，后续可与自动油门/超声速推力曲线一起处理。

### 4.3 游戏内实时验证（`CosmFoundry.Flight.F35ASupersonicPass`）

日志：`Saved/Logs/GameplayTests-20261231-065948.log` 与复跑 `GameplayTests-20261231-070520.log`（两次数值一致）。流程：VAB 创建单件 F-35A → `StartLaunch` 停机 → `CosmMachPass(Mach, 2.0 km)` 置空速/高度 → 14 帧后读真实 `AVessel::LastAero`：

| 目标 Mach | 实读 Mach | q (Pa) | 阻力 (kN) | 升力 (kN) | CD | 部件载荷行 |
|---:|---:|---:|---:|---:|---:|---:|
| 0.80 | 0.80 | 35,485 | 42.7 | 87.5 | 0.0282 | 17 |
| 1.01 | 1.01 | 56,273 | 128.4 | 223.1 | 0.0534 | 17 |
| 1.60 | 1.59 | 141,029 | 243.0 | 572.6 | 0.0404 | 17 |
| 2.00 | 1.99 | 220,286 | 324.5 | 988.3 | 0.0345 | 17 |

- 覆盖跨声速阻力峰（M1.01 CD≈0.053）与超声速衰减（M1.59 CD≈0.040、M1.99 CD≈0.035）；17 个 F-35A 分量（含平尾/垂尾新波阻）全部返回有限值，M2.0 阻力 >2.5×M0.8 阻力，无 NaN/崩溃。
- 同批游戏内回归：`F35ALaunch` 起飞 `rotate 68.1 m/s at 236 m, liftoff 104.2 m/s at 588 m, max pitch 12.6°, climb 5.1 m, fuel 8215 kg, vectoring 11.8°`；`Baseline.AssemblyLaunch` PASS；`CF25RAscentToOrbit` `Pe=145.8 km, e=0.0020, stage=1, fuel=5416 kg, maxQ=39.4 kPa` PASS。

### 4.4 回归与多轮日志

| 轮次/入口 | 结果 | 日志 |
|---|---|---|
| 构建（第一次失败：新游戏测试 lambda 未捕获 `Pass`，已修） | FAIL → 修复后 **Succeeded** | 失败 `Build-CosmFoundryEditor-Development-20261231-064419.log`；最终成功 `Saved/Logs/Build-CosmFoundryEditor-Development-20261231-065704.log` |
| 编辑器定向（F35A + AeroValidation + AeroCfd + AeroLab + Part.Aero + CatalogConsistency） | **29/29 PASS** | `Saved/Logs/Tests-20261231-065727.log` |
| 编辑器全量 `RunTests.cmd` | **315/315 PASS** | `Saved/Logs/Tests-20261231-070202.log` |
| Part + Vab + AeroLab | **52/52 PASS** | `Saved/Logs/Tests-20261231-070102.log` |
| 游戏内 `F35ALaunch + F35ASupersonicPass + AssemblyLaunch + CF25RAscentToOrbit` | **4/4 PASS**（复跑 **4/4 PASS**） | `Saved/Logs/GameplayTests-20261231-065948.log`、`Saved/Logs/GameplayTests-20261231-070520.log` |
| 关键复跑 `AeroValidation + Part.F35A + AeroLab.F35A` | **19/19 PASS** | `Saved/Logs/Tests-20261231-070343.log` |
| `Tools/AeroMonitor/Test.ps1`（x64 新 exe） | **PASS**；大回放 `rows=8181`，WS 61.0 MB，managed 20.8 MB | `Saved/Tools/TestAero-b83ff901900c420b883fc14006e040b4`；实时监控 PID 38944（AeroMonitor）/24096（FlightMonitor） |
| 实时监控 | 测试全程双窗口在线；AeroMonitor WS≈53–63 MB，FlightMonitor WS≈66 MB | `Get-Process` 于测试期间核对 |

> 说明：第二轮 2 项快速游戏过滤（`F35ASupersonicPass+F35ALaunch`，`GameplayTests-20261231-070426.log`）日志中两项均 `Result={Success}`，但 `RunTests` 进程提前退出未打印 `TESTS PASSED`（退出码 1，属于测试会话收尾竞争）；随后用原 4 项过滤复跑得到干净 `4/4 PASS`（`...070520.log`）。不把该 2 项日志当作通过证据。

**集成复验（12:54–13:00，合并并行会话的 Mach 试飞/凝结云/逐件受力构建后）**：并行会话在 `D:\uep\AeroQA-08162de-1601` 副本于 12:48 构建成功并跑过 `Rendered.MachPass`、`F35ALaunch+AssemblyLaunch`；随后把该副本的 `UnrealEditor-CosmFoundry.dll/.pdb`、`Plugins/CosmVessel/Binaries` 同步回主仓库（12:48 时间戳，源码哈希逐文件一致），并在主仓库复跑：全量编辑器 **315/315 PASS**（`Saved/Logs/Tests-20261231-125421.log`，12:54）、游戏内 4 项 **4/4 PASS**（`Saved/Logs/GameplayTests-20261231-125806.log`，12:58，F-35A 实时 pass 数值与之前一致）、渲染测试 `CosmFoundry.Rendered.MachPass` **1/1 PASS**（`Saved/Logs/RenderedGameplayTests-20261231-125917.log`，12:59；`Pass 0..4` 马赫 1.007/1.685/1.193/0.562/0.697，5 张截图 `Saved/Screenshots/WindowsEditor/MachPass0..4.png`）。

## 5. 限制与下一步

1. **F-35A 公开数据缺口**：只有官方包线/规格与 AIAA 公开性能验证方法，没有公开的 F-35A 超声速风洞/CFD 逐点系数；本轮 F-35A 的升致阻力仍用 Ackeret 平板理论下限 + 既有标定，不能宣称已按 F-35A 实测超声速极曲线校准。后续应优先寻找/数字化公开的 F-35A 或同级别 35–40° 后掠翼战斗机超声速风洞极曲线（带尾翼配平）；若有数据，新增独立 CSV 并逐点校验，而不是改动现有 AGARD-B 表。
2. **AGARD-B 零升阻力偏低**：模型 CD0 0.0217/0.0193/0.0183 vs 参考 0.0255/0.0238/0.0235；原因包括 9.46° 尖锥按 TN D-3088 10° 列、无黏附面层摩擦/激波-边界层干扰、简化翼边阻力。最佳 L/D 因此偏高 13–16%。若要进一步校准通用升力面零升阻力，应补充超声速平板/翼型摩阻数据并限定只在 M>1.2 生效，避免扰动 M0.70–1.20 标定。
3. **发动机/包线**：级别最高 Mach 交点约 M1.74 vs 公开 M1.6；F-35A 全油门 Phugoid 能量注入仍未解决（上轮建议自动油门/速度高度保持或超声速推力表调整）。两者属发动机/控制侧，不应靠削弱本次已校准的升力线/升致阻力来掩盖。
4. **建模边界**：平尾/垂尾仍非完整升力面（无弯度/扭转/翼型厚度、机身 AoA 升力与压心矩未建模；垂尾零升摩阻仍分摊在其他部件），`cosm.Aero.Model 0` 保留通用旧路径但 F-35A 组件模型不随该 CVar 回退。真实超声速 RANS/风洞对照（含 1/15 缩比 F-35 模型的风洞数据）尚未获得。
5. **未做**：本轮未重新运行 F-35A 自由飞 Phugoid 实飞采样（仅游戏内 Mach pass 与自动化）；未改 AeroMonitor/AeroLab 的超声速专用 UI（现有 Mach/阻力读数与 COMP LOADS 已可显示新分量效果）。

## 6. 复现命令

```powershell
# 构建（仓库根目录）
.\Scripts\Build\Build.cmd

# 编辑器定向 + 新超声速参考测试
.\Scripts\Test\RunTests.cmd -TestFilter "CosmFoundry.AeroValidation+CosmFoundry.Part.F35A+CosmFoundry.AeroLab.F35A"

# 全量编辑器
.\Scripts\Test\RunTests.cmd

# 游戏内 F-35A 起飞 + 实时超声速 pass + 基线/CF25R
.\Scripts\Test\RunTests.cmd -Game -TestFilter "CosmFoundry.Flight.F35ALaunch+CosmFoundry.Flight.F35ASupersonicPass+CosmFoundry.Baseline.AssemblyLaunch+CosmFoundry.Flight.CF25RAscentToOrbit"

# AeroMonitor 回归（保持双实时监控窗口打开）
powershell -NoProfile -ExecutionPolicy Bypass -File .\Tools\AeroMonitor\Test.ps1
```

参考数据与实现索引：
- `Tools/AeroReferenceData/agardb_supersonic_tn3300_1954.csv`、`Tools/AeroReferenceData/README.md`
- `Docs/Design/AERO_REFERENCE_DATA.md` §10、`Docs/Design/AERO_VALIDATION.md` §4.6、`Docs/Design/AERO_CFD_ROADMAP.md` §6、`Docs/Design/VESSEL_AERO.md`
- `Plugins/CosmVessel/Source/CosmVessel/Private/CosmVesselAero.cpp`、`CosmVesselPartCatalog.cpp`
- `Plugins/CosmVessel/Source/CosmVessel/Private/Tests/CosmF35AAircraftTest.cpp`、`Source/CosmFoundry/Private/Tests/CosmAeroReferenceModelTests.cpp`、`Source/CosmFoundry/Private/Tests/CosmF35AGameplayTest.cpp`
