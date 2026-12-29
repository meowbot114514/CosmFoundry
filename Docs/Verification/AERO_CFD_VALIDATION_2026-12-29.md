# 气动 CFD 拟真第一/二阶段与兼容层——实现与验证（2026-12-29）

基线：`main` `4d4b3f2`。范围：`Plugins/CosmVessel/Source/CosmVessel/Private/CosmVesselAero.cpp`、`Public/CosmVesselAero.h`、新增/更新自动化测试、`Tools/AeroCfd` 管线与设计/参考文档。按 [AERO_CFD_ROADMAP.md](../Design/AERO_CFD_ROADMAP.md) 完成 **Phase 0、1、2（以及 Phase 4 可执行离线层）**；Phase 3（多方向波瓣/面积律、VLM/控制面、稀薄流、真实 SU2 运行）留待后续。

## 1. 实现内容

### Phase 0：兼容层与基线
- 新增 `cosm.Aero.Model` CVar（默认 `1`；`0` 回到 Phase 1/2 之前的旧路径），在 `SolveParts`/`WingForce`/`BodyForce`/`ShieldForce` 中分支：旧模型保留原 1.14 横流项、旧单点翼面、无尾流衰减与无底压闭合。
- `FCosmAeroPart` 新增只读缓存字段 `WakeForward/WakeBackward/BaseClosure`（不写入存档）；`BuildParts` 仍输出原有遮挡/投影数据，旧接口与 CSV/存档格式不变。
- `SolveParts` 签名、逐件 `OutForcesN/OutPointsM` 账本与 `FCosmAeroResult` 字段保持兼容。

### Phase 1：局部倾角压力 + 翼面条带 + 中高攻角阻力分解
- `ModifiedNewtonianCpMax(M)`：NACA 1135（γ=1.4）正激波总压 `Cp_max`；`NewtonianCylinderCrossflowCd(M)=(2/3)Cp_max`；`SideCdAt` 在 `M=1.0→1.8` smoothstep 将圆截面/防热盾边缘的二次横流从经验 `SideCd×MachDragMultiplier` 混入牛顿项（含 `DragScale`）。高 Mach 法向力线性衰减 `BodyNormalMachFactor` 由 0.45 调至 0.465 以补偿 HB-2 超/高超声速 CNα 增量。
- 翼面 4 展向 × 2 弦向 = 8 条带：每带用 `Flow.VelocityAtMps(panelPoint)` 局部速度、局部 Mach 与 `WingForce(..., AreaFrac=1/8)`；纯平移与旧单点结果等价；角速度产生沿展/弦的分布载荷；等效作用点取力加权压心，并在 `|ΣF| > 0.25 Σ|Fi|` 时叠加可由点力表示的力偶偏移，避免净力接近零时的除零放大。
- `WingForce` 附着流横流系数 1.14→0.74，`sinα` 在 sin14°→sin34° smoothstep 恢复 1.14 作为失速后分离阻力。AGARD-B 12° 前体阻力比由 1.22–1.25× 降到 0.89/1.02/1.03×（M0.77/1.00/1.17）；6° 为 1.03/1.11/1.00×；升力/CP/Cm/静稳定裕度不变。
- 新测试 `CosmFoundry.AeroValidation.LocalPressureModel`：读取离线生成的 `cylinder_crossflow_modnewtonian.csv`，对 M≥1.8 的每个节点以生产 Cylinder 纯横流探测，Cd 与离线表误差 <0.001、升力 <1e-6·阻力、前飞底阻保留。
- 新测试 `CosmFoundry.AeroValidation.WingStrips`：纯平移升力/诱导阻力与 legacy 一致（<1e-6）；附着流阻力低于旧模型；基础升力+滚转角速度下新模型滚转阻尼力矩 `<-1 N·m` 而 legacy 为 0；失速后阻力显著增加；CVar 恢复。

### Phase 2：并集遮挡、尾流阴影、底压闭合
- `FPartRegions::CollectFaceBlockers` + `FaceOcclusion`：六轴每方向用所有上游遮挡件投影矩形的精确并集（扫描线区间合并）替代最强单件；单遮挡件结果与旧重叠公式一致，两半遮挡件并集为 0 暴露（旧 0.5）。
- `AnalyzeWakeAndBase`：顺/逆流两方向用 BVH 剪枝查询上游开放底面部件（`Negative.Z>0.05` / `Positive.Z>0.05`），按投影重叠率、间隙与等效底径 `Db` 计算尾流亏损 `0.65·overlap·exp(-gap/(3.5Db))`（因子下限 0.25）和底压闭合系数（`gap<2Db` 时 `1-0.85·overlap·(1-gap/2Db)`，下限 0.15）；连续贴合堆叠底面被覆盖，因子为 1，既有 HB-2/AGARD-B 标定不变。
- `SolveParts`：局部动压按 `1-(1-WakeAxial)·Uz²` 乘尾流因子（只影响轴向流分量）；`BodyForce` 前飞底阻乘 `BaseClosure`；旧模型分支跳过两者。
- 新增测试 `CosmFoundry.AeroValidation.AssemblyInterference`：半遮挡单件=0.5、双半遮挡并集=0；串联上/下游部件字段 `Negative.Z≈0.64`、`WakeForward≈0.50`、`BaseClosure≈0.53`；下游部件新/旧模型力比值与解析 `1-(1-WakeForward)·Uz²` 误差 <1e-6；孤立圆柱 vs 下游球闭合时总底阻降至 <45%。
- 性能（`CosmFoundry.Part.AeroThermalScale`，本机）：20/100/500/10000 件 setup `0.056/0.169/2.55/194.8 ms`（10k 旧 ~22 ms；一次性阶段构建，含并集遮挡与尾流树）；求解+热 P99 `0.0028/0.050/0.171/3.38 ms`（10k 预算 16.67 ms）。
- 翼面单点账本限制：`SolveParts` 仍每件输出一个力+作用点；条带分布产生的力偶在净力接近抵消时按 `|ΣF| > 0.25Σ|Fi|` 跳过偏移，避免除零放大（纯力偶/铰链力矩的完整逐件力矩输出列入 Phase 3）。

## 2. 自动化与回归验证

| 项目 | 结果 | 证据 |
| --- | --- | --- |
| 编辑器构建 `Build.bat CosmFoundryEditor Win64 Development` | **成功** | `Saved/Logs/Build-CosmFoundryEditor-Development-20261229-050700.log`（up-to-date 验证；代码编译见同日 043257/043407 等增量日志） |
| 气动/部件/AeroLab 专项 20 项 | **20/20 通过** | `Saved/Logs/Tests-20261229-045536.log` |
| 编辑器全量自动化 | **292/292 通过** | `Saved/Logs/Tests-20261229-045605.log` |
| 玩法基线 9 项（AscentPlanner/CF25RAscentToOrbit/CF25RPathfinder/ThermalEntry/ReentryProbe/Vab/LegacyCraft/AdapterCompound/AeroIntegration） | **9/9 通过** | `Saved/Logs/GameplayTests-20261229-045707.log` |
| 热控玩法 5 项（Thermal/CommandOverheat/LocalFracture/BraceRetainsBranch） | **5/5 通过** | `Saved/Logs/GameplayTests-20261229-050248.log` |
| 离线管线 `generate` / `validate` | **通过** | 见 [AERO_CFD_PIPELINE_2026-12-29.md](AERO_CFD_PIPELINE_2026-12-29.md) |

### 关键数值变化（预期修订）
- **AGARD-B 12° 前体阻力**：M0.77 0.1457→0.1233（ref 0.1386，0.89×）；M1.00 0.1942→0.1632（ref 0.1595，1.02×）；M1.17 0.1948→0.1607（ref 0.1564，1.03×）。6°：0.0412/0.0584/0.0611 vs ref 0.0401/0.0524/0.0609（1.03/1.11/1.00×）。0→12° 增幅 9.34/7.13/5.76× vs ref 10.9/7.8/5.3×。AGARD-B 测试阈值同步更新为 0.85–1.10× 与对应数值范围。
- **HB-2**：跨声速 32 行基线不变（模型均值 CNα 4.846/rad、CA0 1.313；参考 4.833/1.289；逐行 CNα 比 0.927–1.044）；AEDC 超/高超声速 CNα 2.668–4.733/rad vs 参考 2.693–4.555（0.973–1.079，<1.10 阈值），xcp/l 0.479–0.485；CA0 1.155→0.575 vs 1.155→0.564；`HB2Transonic` 全通过。
- **AeroLab.Loads 侧滑阈值**：新翼面条带改变单尾翼试件俯仰动力学，单尾翼前有油箱（偏航中性不稳定）时四元数舍入种子 5 s 增大到 0.0036°；阈值由 0.001° 调至 0.01° 并加注释，其余升力/力矩/积分断言不变。
- **性能**：见上；`CosmFoundry.Part.AeroThermalScale` 通过。

## 3. 限制与未做（Phase 3）
- 六轴并集遮挡保留轴间混合，不含斜向 26/50 方向波瓣或体素/切片网格、面积律波阻、并联助推器强干扰与喷管引射。
- 翼面仍使用有效展弦比截面律与参数化分离/跨声速因子，不含完整 VLM/源汇下洗、后掠/翼型/超声速前缘判别与可动舵面/铰链力矩；Apollo 背壳/配平 L/D、Re/Kn 稀薄流未建模。
- 新增缓存字段与求和行为仅运行期有效；`cosm.Aero.Model=0` 为回退路径，需在后续默认切换前继续用 AeroLab/风洞基线对比。
- 生产 SU2 网格与收敛 RANS 运行尚未执行（仅完成自网格化 2D 圆柱/3D 球体最小烟测与性能基准，见 `Docs/Verification/AERO_CFD_SU2_SMOKE_2026-12-29.md`）；`su2 --run` 缺网格返回 4，不将解析/VLM/短迭代烟测结果称作 CFD 验证或风洞实验数据。
