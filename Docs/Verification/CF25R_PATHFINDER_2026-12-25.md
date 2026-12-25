# CF25R 建模资产合并与 CF25R Pathfinder 整机验证（2026-12-25）

> 范围：把建模/身份分支的 CF25R 真实化硬件接入当前 `s0/vector-wheel-20261225` 谱系，并用这些模型内容构建一架可直接在 VAB 取用、可自主上升入轨、带 4 个 ATL-1 着陆腿与 4 组可用四向 RCS 喷口的完整两级飞行器。  
> 关联：[部件身份规范](../Modules/03_PartSystem/PART_IDENTITY_AND_NAMING.md)、[CF25 真实硬件规格](../Design/CF25_REALISTIC_HARDWARE_SPEC.md)、[零件测试](../Modules/03_PartSystem/TESTS.md)、[物理测试](../Modules/05_PhysicsSimulation/TESTS.md)

## 1. 合并来源与资产

| 来源 | 内容 | 处理 |
|---|---|---|
| `art/cf25-real-1224` (`3adefe4`) | `Art/CF25R/` 11 件模型的 FBX/GLB/blend/PNG、`mechanisms.json`、`materials.json`、`Tools/PartStudio/build_*` 与校验脚本、`Docs/Design/CF25_*` | `merge --no-ff` 并入，提交 `0da3b1b` |
| `design/part-identity-1224` (`adcabb1`) | `Data/PartSystem/part_identity_registry.json`、`ENGINE_ARCHETYPES`、校验脚本与身份规范文档 | `merge --no-ff` 并入，提交 `7710b8c` |
| `test/art-preview-1225` 工作树未提交预览成果（只读复制，不改动该工作树） | `/Game/CF25` 已导入的 11 个 `SM_*` + 20 个 `M_MB_*` 资产、`Tools/PartStudio/import_cf25r.py`、批次 2 目录种子、VAB 预览材质覆盖、`DefaultEngine.ini` 的 `cosm.Parts.CF25=1` | 复制到本分支后提交 |

- `Content/CF25/` 现有 31 个 `.uasset`（`SM_pod_mk2`、`SM_tank_m`、`SM_decoupler_m`、`SM_engine_forge`、`SM_nose_cone_l`、`SM_cfp-000002/000004/000005/000006/000048/000049` 以及 20 个 `M_MB_*` PBR 材质）。`Config/DefaultGame.ini` 增加 `+DirectoriesToAlwaysCook=(Path="/Game/CF25")` 与 `+DirectoriesToAlwaysStageAsUFS=(Path="StockCrafts")`。
- 未合并 `feat/fairing-kit-1225`（`fa7f6dd` 的整流罩套件功能）；它不属于本次“用已有模型构建完整飞行器”的最小范围。`Art/CF25R` 中的 `fairing_m` 源模型随 `art/cf25-real-1224` 一并入库，但未接入目录。
- 身份注册表：`cfp-000002`、`cfp-000004`、`cfp-000005`、`cfp-000006`、`cfp-000048`、`cfp-000049` 由 `reserved` 转 `active`；其余 37 个 opaque 预留 ID 保持 `reserved`。`Tools/PartSystem/validate_part_identity_registry.py` 支持“active opaque 目录件”，当前输出 `125 identities = 82 active legacy + 6 active opaque catalog parts + 37 reserved opaque parts`。

## 2. 目录与模型绑定

- `Plugins/CosmVessel/.../CosmVesselPartCatalog.cpp`：`cosm.Parts.CF25` 默认 `1`（`Config/DefaultEngine.ini` 亦设 `1`）。`BindCF25Visual` 只对 `/Game/CF25/SM_<id>` 存在的新建零件绑定 `Visual.Mesh`，槽 0 材质按 `M_MB_*` 映射；其余材质槽保留导入网格自身材质。
- 新增/修改的目录零件：

| part_id | 名称 | 类别 | 尺寸 (m) | 干质量 (kg) | 关键配置 |
|---|---|---|---|---:|---|
| `decoupler_m` | TD-25 Decoupler | Structure | 2.5 × 2.5 × 0.45 | 200 | 高度由 0.80 m 收矮为 0.45 m，对齐 CF25R 模型 |
| `cfp-000002` | 2.5 m Payload Attach Fitting | Structure | 2.5 × 2.5 × 0.45 | 180 | 模型 `SM_cfp-000002` |
| `cfp-000004` | 2.5 m Interstage Adapter | Structure | 2.5 × 2.5 × 1.2 | 420 | 模型 `SM_cfp-000004` |
| `cfp-000005` | 2.5 m Boattail | Structure | 2.5 × 2.5 × 0.9 | 260 | 模型 `SM_cfp-000005` |
| `cfp-000006` | 2.5 m Class Grid Fin | Wing | 0.318 × 1.5775 × 1.115 | 95 | 模型 `SM_cfp-000006`，翼面积 0.5 m² |
| `cfp-000048` | ATL-1 Telescopic Landing Leg | Utility | 1.5982 × 0.5 × 2.8656 | 420 | `bLandingLeg`，撞击容限 22 m/s；`Visual.PivotOffsetM.Z=-0.6` 对齐 0.6 m 腿行程 |
| `cfp-000049` | Quad RCS Nozzle Block | Utility | 0.3125 × 0.5017 × 0.5017 | 38 | `RcsThrustN=220`（每喷口），`RcsJetDirections` 四向外倾 35° |

- `cfp-000049` 的四个喷口方向按局部 +X 朝外（安装面 −X）配置为 `(sin35°,0,±cos35°)` 与 `(sin35°,±cos35°,0)`：即 `+Z/-Z/+Y/-Y` 各一个、各向箭体外侧偏转 35°。`CosmRcs::BuildJets` 原先把 `RcsJetDirections` 为空视为六向；本件必须显式四向，不能留空。
- `cfp-000048` 模型是展开 24° 姿态；未制作折叠动画，`Visual.PivotOffsetM.Z` 仅抵消游戏着陆腿碰撞代理在模型下方额外延伸的 `CosmRecovery::LegStrokeM`，使足垫网格与 Chaos/解析腿尖接触面相合。
- VAB 预览（`CosmVabSubsystem::RebuildPreview`）新增 `FCosmVabPreviewBatch::MaterialOverride`：对已连接的 CF25R 多材质网格保留导入材质的槽 0 覆盖，未连接件仍走红色样式材质；这修复了旧预览路径把所有槽 0 替换成样式材质导致 CF25R 多材质外观丢失的问题。

## 3. CF25R Pathfinder 整机

- 内容文件：`Content/StockCrafts/cf25_pathfinder.json`；在 `UCosmContentCatalog::RegisterStock` 注册为 `cosmfoundry.base:cf25_pathfinder`。VAB 顶栏新增 `CF25R` 按钮直接载入；控制台也可 `CosmLoadModCraft cosmfoundry.base:cf25_pathfinder`；QA 启动参数新增 `-CosmStockCraft=cosmfoundry.base:cf25_pathfinder`（自由飞行启动约 8 s 后进入 VAB 并载入）。
- 构型：两级、24 件；**23 件使用 CF25R 模型**（唯一非模型件是起飞级 `engine_mainsail`，用于满足既有自动上升制导的起飞 TWR/推力剖面；上面级使用 CF25R `engine_forge` 模型）。

| 级 | 部件 | 数量 | 说明 |
|---|---|---:|---|
| Stage 0（助推/起飞级，11 件） | `engine_mainsail` ×1、`tank_m` ×3、`cfp-000005` ×1、`cfp-000004` ×1、`cfp-000006` ×4、`decoupler_m` ×1 | 11 | 3 个 M-6 贮箱串列（82,170 kg 燃料）；4 片栅格舵按 45° 对角布置，避开 4 条着陆腿；分离器归 Stage 0 |
| Stage 1（上面级/着陆器，13 件） | `pod_mk2` ×1、`cfp-000002` ×1、`tank_m` ×1、`engine_forge` ×1、`cfp-000005` ×1、`cfp-000048` ×4、`cfp-000049` ×4 | 13 | Mk2 载人舱 + PAF + M-6 贮箱 + Forge 发动机 + 尾段罩；4 条 ATL-1 腿按 +X/-X/+Y/-Y 均布；4 组四向 RCS 块置于贮箱上部四周 |

- 配平数据：湿质量 134,292 kg，干质量 24,732 kg；起飞推力 2,400 kN，起飞 TWR **1.82**；总 Δv **6,993 m/s**（Stage 0 2,989 m/s，Stage 1 4,004 m/s）。
- 几何：上面级 Forge 喷口底面 z=19.65 m；ATL-1 腿尖接触面（`腿中心 Z − (代理半高 + 0.6 m)`）z=19.53 m，足垫比喷口低 0.12 m；四腿径向原点 2.0491 m（内侧面贴 M-6 贮箱 r=1.25 m）。
- 着陆腿可展开/收拢动画未制作；整机使用模型内容的展开姿态。四向 RCS 消耗现有分级液体推进剂（与全游戏 RCS 共用 `StageFuelKg` 模型，无独立单组元资源）。

## 4. 自动化与实机验证

最终代码构建：`Build-CosmFoundryEditor-Development-20261225-195655.log` 通过。

| 检查 | 结果 | 日志 |
|---|---|---|
| 编辑器全量 `RunTests.cmd` | **231/231 通过** | `Saved/Logs/Tests-20261225-201632.log` |
| 玩法基线 `-Game -TestFilter CosmFoundry.Baseline` | **29/29 通过**（含 `AssemblyLaunch` 新分离器高度湿质心 10.067472 m / 分离后 16.838802 m） | `Saved/Logs/GameplayTests-20261225-201810.log` |
| 飞行全量 `-Game -TestFilter CosmFoundry.Flight` | **56/56 通过**（含既有 Landing 12/12、`AscentPlanner`、`InterplanetaryWindow`、`VectorEngineWheel` 与新增 2 项） | `Saved/Logs/GameplayTests-20261225-200024.log` |
| 渲染 `-RenderedGame -TestFilter CosmFoundry.Rendered` | **8/8 通过**（含 `VabEditor`） | `Saved/Logs/RenderedGameplayTests-20261225-201130.log` |
| Landing 解析回退 `-Cvar cosm.Chaos.SurfacePhysics=0` | **12/12 通过** | `Saved/Logs/GameplayTests-20261225-201941.log` |
| Mod 飞行硬件/本地包发射 `-ModsDir Tests/Fixtures/Mods` | `FlightHardware`、`LocalPartLaunch` 通过；两个状态恢复用例需要 `-RoundTripSlot` 前缀流程，本次未重跑 | `Saved/Logs/GameplayTests-20261225-201400.log` |
| AutoTransfer smoke | **PASS** | `Saved/Logs/AutoTransferSmoke-20261225-201443.log` |
| 注册表/身份校验 | `PASS: 125 identities = 82 active legacy + 6 active opaque catalog parts + 37 reserved opaque parts`；`validate_engine_archetypes.py` PASS；`TestPackagedTestInventory.ps1` PASS | — |
| 实机 VAB 入口 `-CosmStockCraft=cosmfoundry.base:cf25_pathfinder` | 进入 VAB 并载入 `CF25R Pathfinder`：24 件/2 级、湿 134,292 kg、干 24,732 kg、推力 2,400 kN、TWR 1.82、Δv 6,993 m/s、READY TO LAUNCH；截图 `Saved/Preview/cf25r_vab_final.png` | `Saved/Logs/Launch-normal-20261225-202337.log` |

新增/调整的自动化测试细节：

- `CosmFoundry.Part.CF25`（更新网格容差与 `decoupler_m=0.45` 高度期望 12.25 m）：通过。
- 新增 `CosmFoundry.Part.CF25R`：11 个 CF25R 网格绑定/物理尺寸不变、单网格、PBR 槽 0、ATL-1 碰撞/枢轴/22 m/s 容限、四向 RCS；通过。
- 新增 `CosmFoundry.Vessel.CF25RQuadRcs`：4×220 N、35° 外倾、四喷口方向；四块布局 16 喷口对 ±X/±Y/±Z 平移均 >200 N，三轴力矩矩阵满秩；通过。
- 新增 `CosmFoundry.Flight.CF25RPathfinder`：VAB 载入 24 件、校验通过、发射后在台静止、4 条着陆腿与 16 个 RCS 喷口存在、阶段分离生成 1 艘完整子船、分离后 13 件着陆级仍带 4 腿/Forge/四向 RCS，±X/±Y/±Z 六向平衡 RCS 权限均 >0，+Z 脉冲产生纵向力 >200 N 且偏轴分量更小；通过。
- 新增 `CosmFoundry.Flight.CF25RAscentToOrbit`：从 VAB 发射 CF25R Pathfinder，由既有 `UCosmFlightControlSubsystem::StartAscent` 自动走完上升，结果 `Pe=145.1 km, e=0.0115, stage=1, fuel=5085 kg, maxQ=18.9 kPa`；通过。

说明：全量 Flight 首轮在高负载下曾出现一次 `LaunchPadCoRotation` 接触计数=2 的偶发失败，单独复跑与最终全量复跑均为 contacts=1 通过；该用例针对默认 `Vessel_0`（`CreateDemoRocket`），不使用本次新增的目录件或 CF25R 网格。

## 5. 已知限制

- `Art/CF25R` 的 `fairing_m` 源模型与 `fairing` 相关绑定未接入本次目录；`fa7f6dd` 整流罩套件功能不在本次合并范围内。
- 身份字段（`Manufacturer/Series/PartType/PartName/Variant/Revision/Status`）尚未进入 `UPartDefinition`，注册表仍是数据/校验基线；显示名使用目录中的英文字符串。
- `cfp-000049` 四向 RCS 沿用游戏现有的分级推进剂消耗模型，不区分单组元推进剂；`cfp-000048` 折叠动画和 9°–44° 可调姿态尚未接入飞行。
- 自动上升对级间推重比/载荷剖面敏感：本机采用 3 个 M-6 起飞贮箱 + 可行 TWR 的 Mainsail，上面级使用 CF25R Forge；更改贮箱数量或发动机需重新跑 `CF25RAscentToOrbit`。
- 现有 legacy ID 的 VAB 英文显示名保持目录原值（例如 `pod_mk2` 仍显示 `Mk2 Lander Can`，`tank_m` 仍为 `M-6 Tank`）；身份规范中的 `Mk2 Crew Capsule` 等本地化显示名尚未接入 `UPartDefinition::DisplayName`。
- 四向 RCS 与 ATL-1 的数值为可玩首版接入值；`cfp-000048` 足垫对齐采用 `PivotOffsetM.Z=-0.6` 与具体构型中的站位配合，其他构型应按腿尖公式重新校核。
