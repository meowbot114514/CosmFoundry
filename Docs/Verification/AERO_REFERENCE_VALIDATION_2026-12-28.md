# 参考模型校核记录：HB-2 / AGARD-B（2026-12-28）

环境 Win64、UE 5.8、CosmFoundryEditor Development；基线 `main` `68c08f6`。方案与完整数值见[大气与气动拟真校核方案](../Design/AERO_VALIDATION.md) §4.4，参考数据口径见[气动参考数据补充清单](../Design/AERO_REFERENCE_DATA.md) §3。

> 历史记录：本文件记录首轮校核（只建断言与基线，提交 `5aae870`）的修订前数值。同日随后的模型修订（法向力 / 机翼升力曲线 / Preview 斜率）见 [AERO_MODEL_REVISION_2026-12-28.md](AERO_MODEL_REVISION_2026-12-28.md)；当前测试断言以修订后结果为准。

本轮只新增校核断言与文档，**未改动任何运行时模型代码/常量**（`CosmVesselAero.cpp/.h`、`CosmVesselPartCatalog.cpp`、`Config/CosmSystem.json`、存档格式均未动）。

## 变更

- 新增 `Source/CosmFoundry/Private/Tests/CosmAeroReferenceModelTests.cpp`：
  - `CosmFoundry.AeroValidation.HB2Transonic`：解析 `hb2_transonic_2025.csv`（32 行）与 `hb2_mach_effects_aedc_tdr64_137.csv`（M 1.5–10.1 共 9 行）；校验表自检（`CA0 = CAf0 − 2.56·Cpb0` 闭合误差 ≤0.0144）；用生产部件装配 HB-2 试验件（25° 锥头 + 圆柱 + 10° 扩张 `Frustum`）并断言 `BuildParts` 遮挡；对 32 行逐行调用 `SolveParts` 记录/断言 `CNα`、`CA0`、纯法向力 `xcp/l` 与当前基线；对 9 个高 Mach 行断言 `CNα` 不随 Mach 下降、压心靠前 0.12–0.22L、`CA0` 高 Mach 偏高；断言 `Preview` 裕度/COM/CP 基线。
  - `CosmFoundry.AeroValidation.AgardBTransonic`：解析 `agardb_transonic_2020.csv`（146 行）；校验表 2–10 每系数 45 行、表 11 共 11 行且 Mach 在 `mach` 列；由 α=−2°…12° 最小二乘拟合参考 `CLα`/`Cmα`、压心与 50% MAC 静稳定裕度（M0.77/1.00/1.17）；装配理论几何 AGARD-B（3D 锥替身尖拱 + 5.5D 圆柱 + 两片等效 AR 半翼，`LiftCoefficient=0.40`），对表 2–10 的 45 个 Mach×攻角点探针整机；断言阻力（对 `CDf` = 总阻力减底阻口径）、表 11 零升阻力随 Mach、升力 CL(2°)/CL(12°)/线性度/初始斜率、隔离机翼升力斜率与解析式、俯仰力矩/CP/50% MAC 静稳定裕度。
  - `CosmFoundry.AeroValidation.StaticMarginPreview`：用 `PreviewAxisOffsetM` 独立复算 `Preview` 的 M0.30 ±2° 两轴探针，校验 `Preview` 的 COM/CP/Margin 内部关系；HB-2 俯仰=偏航轴；AGARD-B 分别得到俯仰轴与偏航轴并确认 `Preview` 取较小值返回。
- `Tools/AeroReferenceData/agardb_transonic_2020.csv`：表 11 的 11 行原先误把 Mach 数值放在 `alpha_deg` 列（`mach` 为空），已移到 `mach` 列（`alpha_deg` 留空），数值未改；与文件头注释一致。
- 文档：`Docs/Design/AERO_VALIDATION.md` 新增 §4.4（表自检、试验件构造、HB-2/AGARD-B 结果表、发现与后续模型修改建议）并更新 §4.3/§5 测试表；`Docs/Design/AERO_REFERENCE_DATA.md` §3 与 `Tools/AeroReferenceData/README.md` 补充 AGARD-B `forebody drag` 口径（总阻力减底阻，含机翼）与表 11 列位修正；`Docs/Verification/AERO_VALIDATION_2026-12-27.md` 末尾加本记录链接。

## 关键实测（测试日志 `AddInfo` 汇总）

### 参考表自检

- HB-2 跨声速表 32 行，M 0.69–1.39：`CNα` 4.55–5.53/rad（均值 4.833）、`CA0` 0.705–1.841（均值 1.289）、`CAf0` 0.099–0.870、`Cpb0` −0.402…−0.194；`CA0` 闭合最大误差 0.0144。
- AGARD-B 表 146 行；拟合参考值：

| M | CLα (1/rad) | Cmα (1/rad) | xcp (% MAC) | 50% MAC 处静稳定裕度 |
|---:|---:|---:|---:|---:|
| 0.77 | 3.024 | +0.520 | 32.8 | −17.2% MAC（−0.397 D） |
| 1.00 | 3.316 | +0.296 | 41.1 | −8.9% MAC（−0.206 D） |
| 1.17 | 3.030 | +0.271 | 41.0 | −9.0% MAC（−0.207 D） |

### HB-2（`BodyForce` / `SolveParts` / `Preview`）

| 量 | 参考（32 行） | 模型当前 | 差距 |
|---|---:|---:|---|
| CNα (1/rad) | 4.55–5.53（均值 4.833） | 1.359–1.450（均值 1.409） | 模型/参考 0.258–0.311（均值 0.292）；M=1.00：1.450 vs 4.78（30%） |
| CA0 | 0.705–1.841（均值 1.289） | 1.813–2.632（均值 2.264） | M=1.00：2.632 vs 1.541（1.71×） |
| CA0 跨声速峰（75 mm Able） | 0.759→1.833（2.415×，峰 M=1.10） | 1.840→2.632（1.431×，峰 M=1.00/1.10） | 跨声速放大不足 |
| 纯法向力 xcp/l（M 1.0） | —（见 AEDC 行） | 0.359（跨声速范围 0.345–0.359） | — |
| M 1.5–10.1 CNα (1/rad) | 4.555→2.693 | 1.310–1.362（变化 <5%） | 模型/参考 0.274–0.506；不随 Mach 下降 |
| M 1.5–10.1 xcp/l | 0.469–0.560 | 0.336–0.345 | 模型靠前 0.128–0.215L |
| M 1.5–10.1 总 CA0 | 1.155→0.564 | 1.611→1.840 | 1.39×（M1.5）→ 3.26×（M10.1） |
| Preview（M0.30，D=1.6D） | — | Margin +0.4154 D，COM z=2.9764D，CP z=2.3118D（xcp/l 0.5282） | 混合 CP 落在 AEDC 区间 0.469–0.560 内；纯法向力 CP 0.359 不在区间内，差 +0.169L |

要点：`BodyForce` 法向力只有 `Section`（锥 0.85 / 其它 0.20）与侧面积二次横流项，HB-2 CNα 仅实测 ~30%，压心偏前；扩张段前飞按底面积×0.609×圆柱 Cd 0.72 计阻导致低 Mach `CA0` 偏高，模型无底阻项；`Preview` 的 2° 探针把阻力矢量转动混入横向斜率，CP 是混合值。

### AGARD-B（`BodyForce` + `WingForce` / `SolveParts` / `Preview`）

阻力（整机模型 CD 对参考 `CDf`）：

| M | 参考 CDf(0°) | 模型 CD(0°) | 比值 | 参考 CDf(12°) | 模型 CD(12°) | 比值 | 0→12° 增幅（模型 / 参考） |
|---:|---:|---:|---:|---:|---:|---:|---|
| 0.77 | 0.0127 | 0.0580 | 4.57× | 0.1386 | 0.1673 | 1.21× | 2.88× / 10.9× |
| 1.00 | 0.0205 | 0.0746 | 3.64× | 0.1595 | 0.2056 | 1.29× | 2.76× / 7.8× |
| 1.17 | 0.0297 | 0.0713 | 2.40× | 0.1564 | 0.1964 | 1.26× | 2.76× / 5.3× |

表 11 零升阻力（11 点）：模型/参考比值 4.11（M0.70）→ 5.58（M0.90）→ 3.66（M1.00）→ 2.32（M1.20）；模型峰 0.0753 @ M1.05，参考峰 0.0302 @ M1.15；模型 M1.05→1.20 下降 8.1%，参考仍上升 10.8%。α=0 模型阻力 70% 来自 `Cone`（隔离锥+柱 CD 0.0408/0.0525/0.0502），30% 来自机翼边阻（翼厚被 `BuildParts` 钳到 0.05D）。

升力：

| M | 参考 CLα 拟合 | 模型 CLα 拟合（比） | 模型整机初始 CLα（相对参考拟合） | CL(2°) 模型/参考（比） | CL(12°) 模型/参考（比） | CL(12°)/(6·CL(2°)) 模型 / 参考 |
|---:|---:|---:|---:|---:|---:|---:|
| 0.77 | 3.024 | 2.290（0.757） | 2.963（0.980） | 0.103 / 0.097（1.061） | 0.444 / 0.641（0.692） | 0.718 / 1.101 |
| 1.00 | 3.316 | 2.279（0.687） | 2.875（0.867） | 0.100 / 0.108（0.928） | 0.445 / 0.698（0.637） | 0.742 / 1.077 |
| 1.17 | 3.030 | 2.216（0.731） | 2.800（0.924） | 0.098 / 0.106（0.920） | 0.432 / 0.632（0.684） | 0.735 / 0.994 |

隔离机翼（仅两半翼）小攻角斜率 2.857 / 2.767 / 2.692 /rad，解析式 `LiftCoeff·LiftScale·(2/0.285)` 为 2.860 / 2.770 / 2.695（−0.1%，有限差分）。整机初始斜率 M0.77 为参考 98.0%，M1.00 只有 86.7%（`LiftScale` 随 Mach 单调下降，缺跨声速上凸）；`2U/(1+U²)`（`U=sinα/0.285`）使 12° 升力仅测试线性值的约 0.72（实测 0.99–1.10），只有参考 0.637–0.692。

俯仰力矩 / 压心 / 静稳定裕度（绕 50% MAC）：

| M | 参考 Cmα | 模型 Cmα（比） | 参考 xcp | 模型 xcp | 参考裕度 | 模型裕度 | Cm(12°) 模型 / 参考 |
|---:|---:|---:|---:|---:|---:|---:|---:|
| 0.77 | +0.520 | +0.873（1.68×） | 32.8% MAC | 11.9% MAC | −17.2% MAC（−0.397D） | −38.1% MAC（−0.880D） | +0.1758 / +0.1133 |
| 1.00 | +0.296 | +0.912（3.08×） | 41.1% MAC | 10.0% MAC | −8.9% MAC（−0.206D） | −40.0% MAC（−0.924D） | +0.1857 / +0.0667 |
| 1.17 | +0.271 | +0.888（3.28×） | 41.0% MAC | 9.9% MAC | −9.0% MAC（−0.207D） | −40.1% MAC（−0.925D） | +0.1806 / +0.0584 |

Preview（M0.30，D=1.0D，COM 25.77% MAC）：

- 俯仰轴 CP 18.09% MAC（x=5.2065D，z=3.2935D），偏置 +0.1774D，裕度 −0.1774D；比跨声速实测 CP 靠前 14.7/23.0/22.9% MAC；对 25.77% MAC 的 COM，实测隐含裕度 +0.162/+0.354/+0.352D（模型俯仰轴符号相反）。
- 偏航轴（沿翼展流动）：模型 `WingForce` 几乎不产生侧向力，裕度 −3.1123D；`Preview` 取两轴较小值，返回 `Margin=−3.1123D`、`PressureM` z=6.2284D（x=2.2716D，−108.99% MAC）。`StaticMarginPreview` 用 `PreviewAxisOffsetM` 复算验证了 `Preview` 的取小与内部关系。

## 验证命令与结果

```powershell
$env:UE_5_8_ROOT='D:\CosmFoundry-RunnerTransfer'
./Scripts/Build/Build.cmd
./Scripts/Test/RunTests.cmd -TestFilter "CosmFoundry.AeroValidation"
./Scripts/Test/RunTests.cmd
./Scripts/Test/RunTests.cmd -Game -TestFilter "CosmFoundry.Flight.AscentPlanner+CosmFoundry.Flight.CF25RAscentToOrbit+CosmFoundry.Flight.CF25RPathfinder+CosmFoundry.Flight.ThermalEntry+CosmFoundry.Flight.ReentryProbe+CosmFoundry.Baseline.Vab+CosmFoundry.Baseline.LegacyCraft+CosmFoundry.Flight.RigidBody.AdapterCompound"
```

| 检查 | 结果 | 日志（`Saved/Logs/`） |
|---|---|---|
| 编辑器构建（含新增测试文件） | 成功 | `Build-CosmFoundryEditor-Development-20261228-014748.log` |
| 气动校核过滤（6 项：3 项既有 + 3 项新增） | **6/6 通过** | `Tests-20261228-014757.log` |
| 编辑器全量（273 项既有 + 3 项新增） | **276/276 通过** | `Tests-20261228-014841.log` |
| 玩法基线（Flight/Baseline 9 项） | **9/9 通过** | `GameplayTests-20261228-015055.log` |

过滤日志中 6 项：`AcrossAtmospheres`、`AgardBTransonic`、`FoundryAtmosphereConfig`、`HB2Transonic`、`ReferenceBaseline`、`StaticMarginPreview`。

## 结论

1. HB-2 与 AGARD-B 两张参考表已接入自动化断言（含表自检与参考斜率/压心/静稳定裕度推导）；试验件全部由生产部件经 `BuildParts` 构造，隔离机翼斜率与 `WingForce` 解析式相差 −0.1%，`Preview` 的取小与 `Margin=(COM−CP)/D` 内部关系通过独立复算。
2. 当前生产模型与参考数据的主要差距已被断言固定并记录（未改运行时模型）：
   - HB-2：`CNα` 仅实测 26–31%（均值 29%，M=1.00 为 1.45 vs 4.78/rad），纯法向力压心靠前 0.13–0.22L，跨声速 `CA0` 放大不足且高 Mach 偏高（M10.1：1.84 vs 0.564）；`Preview` 的 CP 0.528 是阻力混合值（纯法向力 CP 0.359），落在 AEDC 区间属巧合。
   - AGARD-B：零升阻力高估 2.4–4.6×（70% 来自 `Cone` 固定 Cd，30% 来自机翼边阻），随攻角增幅偏弱（2.8× vs 5–11×）；`MachDragMultiplier` 峰位 M1.05 早于实测 1.15；初始升力线斜率 M0.77 匹配 98% 但 M1.00 缺跨声速上凸（0.867×）；`2U/(1+U²)` 失速曲线使 12° 升力仅实测 0.64–0.69；压心靠前 21–31% MAC（模型 CP 9.9–11.9% MAC vs 实测 32.8–41.1% MAC），绕 50% MAC 静稳定裕度 −0.88/−0.92/−0.93D vs 实测 −0.40/−0.21/−0.21D。
   - `Preview` 单标量 `Margin` 取 pitch/yaw 较小值：AGARD-B 俯仰轴 CP 18.09% MAC（−0.177D），但偏航轴因 `WingForce` 无展向侧向投影阻力且无垂尾，裕度 −3.112D 并主导返回值；2° 差分把阻力矢量转动混入斜率是 HB-2 混合 CP 偏移 +0.169L 的原因。
3. 下一轮模型修改（`BodyForce` 法向力/底阻、`WingForce` 失速曲线与 Mach 缩放/压心、`Preview` 差分口径）待用户确认后实施，建议见 `Docs/Design/AERO_VALIDATION.md` §4.4.5。
