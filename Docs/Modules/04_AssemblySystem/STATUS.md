# 04 · Assembly System — 当前进度

非工业发射时的物资扣料已对齐机库预检地块。 [接管回归](../../Verification/INTEGRATION_HANDOFF_2027-01-01.md)

> [阶段核对 · 2027-01-01](../../PROGRESS.md)　三列模型预览、节点吸附、自由拖移、整流罩绘制和相机操作已有实现。 [详细依据](../../Verification/VAB_EDITOR_REFINEMENT_2026-12-31.md)
>
> **下一步**　复查分级后重建、发动机显示和首次打开机库的停顿。

下方保留各轮开发记录，日期和估算仅适用于对应阶段。

> 更新：2026-12-29
> 成熟度：Beta  
> 完成度：82%

## 机库目录与拖放

部件目录以三列展示实际模型和名称，悬停可旋转查看。已放置部件支持拖动整条分支、联动对称件、沿轴移动，取消拖动恢复位置和连接。见[机库操作说明](../../Design/VAB_CATALOG_AND_MOVEMENT.md)。

## 重点装配与工业发射

新生涯完成本地供货起飞后，B 将连接部件的需求拆成工业部件、精密部件和推进剂。在预览定义变化时刷新清单和设计键，Slate 只读缓存。单件普通成本为向上取整的 2 加两倍干质量（吨），发动机另加 5。发动机按质量消耗 2 或 3 个精密部件，指令舱 2、科学仪器 3、带天线的通用设备 1。推进剂按油箱额定容量折算为吨。实飞货物、航程补给和发运电力在出发时另核对。

SET / UPDATE 使用同一项目身份，按新清单归还多余量。RESTORE 从世界档内嵌的 schema 1 配方还原装配，保留机库撤销路径。装配本身仍走原连接、分级和发射校验。归集库存与普通库存分账，发射准备复用既有预留，生成失败可重试。沙盒和旧生涯不启用新清单。见[游戏基线](../../../Tests/Stage0Baseline.md)的 `ColonyManagementFlow` 和 `IndustrialRollout`。

## 发射场地形检查

VAB 和 Planet Lab 共用 `CosmLaunchFootprint`，使用星球本地单位方向核对中心、环带海拔及高差，正式开局另按真实太阳和生涯区块状态选址。

## 1. 已完成

- 机库顶部显示满油、Mach 0.30、±2° 扰动下的 CM、CP 和火箭静稳定参考。勾选 CM / CP 可在视口定位两个中心。水平方向不对称或较短的构型只显示参考位置。见[气动设计](../../Design/VESSEL_AERO.md)。
- 运行时 VAB 编辑图：父子/挂点/变换/stage/对称组。
- 操作：放置、删除、复制、旋转、对称 1–8、自动分级、手动调级、撤销/重做。
- 径向放置将方向归一化后再生成各副本，支持三个部件相隔 120°。镜像放置在父件具有非均匀缩放时也会保留子件的原始尺寸。
- 机库按网格和颜色合并预览，每件保留可拾取的实例。增删和撤销会复用已有组件并同步实例索引，脱离件使用独立的红色批次。
- 机库查询相邻空间格中的接触件，把同一份连接结果交给预览、统计与发射定义。子树移动和删除迭代遍历父链，旧配方的父链校验也支持深层装配。
- 发射使用通过校验的装配快照。重复的原版部件共享该快照中的定义，每件保留各自的位置、级别与飞行模块。
- **目录拖放**：`CatalogPress → CatalogDrag` 状态由子系统 tick 驱动；ghost 跟随鼠标，射线命中点作为接触点选择最近空闲挂点；越界/取消不产生部件。**直接拖动已放置部件**：`PartPress → PartDrag`，未点中 gizmo 轴时部件及子树在相机平面内跟随鼠标，靠近节点吸附，松开连接或变成未连接件。
- **连接图**：`CosmVabGraph` 用挂点几何 + 显式 parent 链构建接触图，只把主组件（含指令舱或最大组件）计入统计/发射；未连接件红色显示并在摘要/检查器中标记 `DETACHED`。`FIT` 吸附回最近节点。
- **释放顺序**：`RELEASE ORDER` 芯片可拖拽重排分离器/整流罩/降落伞；分离器按顺序重分配下方整组 stage，整流罩/降落伞使用独立 `ActionStage`，不破坏上面级推进级。
- **对称放置**：Radial 1/2/3/4/6/8 绕轴均布；Mirror X/Y 用于侧挂件；对称组字段保存/加载。
- **UI 架构**：左目录（源） / 中央状态 HUD / 右侧属性+放置+对称 / 底部分级+释放顺序；交互状态机 `Idle/CatalogPress/CatalogDrag/PartPress/PartDrag/GizmoDrag` 统一在子系统，不再依赖全屏 Slate drop zone。
- **机库接地与灯光**：台阶式基座、接地混凝土 apron、四角扶壁、发射台焰槽/夹持器/进近标线；升降平台与 `CraftRoot` 联动；分层顶灯、天花板灯具、侧墙灯带和暖/冷补光；滑门面板与开门动画。
- 结构化配方 `FCosmVabConfig`（stage/booster/tank/engine/payload/strut）。
- craft JSON 使用 `format = cosmfoundry.vab.craft`、`schema = 1`，加载时校验父链并拒绝未知 PartId。
- 发射到地面/轨道，继承定义/stage/燃料。
- 3D 变换 gizmo：X/Y/Z 平移轴 + 偏航环，拖动选中部件及子树；`SNAP` 节点/中心线/10 cm 网格吸附。
- `LAUNCH` 改为在选定发射场**新建** `AVessel`（满燃料、stage 0）；原飞船保留原轨道/位置。
- 256 件及以上的飞船按级别、网格和颜色创建飞行可视批次，每批最多 128 件。带分离器的一级生成一艘子船，无分离器的一级按可视批次生成残骸。
- `FCosmDecouplerLink`：分离器 stage/父 stage/子零件索引/局部冲量；按 stage 排序。
- `AVessel::GetDecouplerLinks` 提供各级链接。`InputStage` 用当前级的局部冲量初始化子船速度，成功生成后推进母船级别。
- 分离时从 `ChildPartIndices` 克隆子 `UVesselDefinition`（stage 重基到 0），生成独立 `AVessel`，继承母船宇宙位置/速度 + 冲量、姿态和分级燃料。
- 多级分离只克隆**当前 decoupler stage** 的硬件；已抛掉的下级不会在下一级子船中重复出现。
- 子船继承母船状态 universe time；rails 根数按状态时间打 epoch，分离/切手动不再产生一帧相对跳变。
- 4 项 `CosmFoundry.Part.*` 测试覆盖 DecouplerAttach / DecouplerSymmetry / DecouplerAutoStage / SaveRoundTrip schema；新增 `CosmFoundry.Vab.GraphConnectivity` / `CosmFoundry.Vab.ReleaseOrder`。
- **初始 demo**：`-CosmDemoBase` 放主基地；`SetupDemoBase` 把源船停在发射台旁 300 m 并朝向机库中心；按 B 进 VAB，LAUNCH 新船，Y 切回基地视角。
- **动态赤道日面基地**：`PlaceSunlitEquatorBase()` 把恒星方向投影到赤道面得到 subsolar 经度，再向两侧搜索最近陆地；排除海洋、高峰和陡坡。选中的 custom lat/lon 在 VAB 进入/退出后复用，不会退回 0,0 海面。实测 `lat=-2.000 lon=178.023 height=1340 m sun zenith=2.8°`（低地优先）。
- **基地 body-relative 锚定**：`ACosmVabHangar::SetBodyAnchor()` 每 tick 用 SOI 位置重算 world 变换；行星 rails 运动时基地不会被留在宇宙空间；LAUNCH 后保留的机库在 `ExitVab()` 重新锚定。
- **基地夜间灯光**：4 根 26 m 泛光灯杆、发射台高位补光、机库正面/apron 洗墙灯、左右停机坪灯、屋顶红色信标；非 VAB 状态且玩家在基地 20 km 内时继续更新 star lighting / auto exposure。新增台阶基座/接地 apron/滑门/平台联动。
- **Y 语义**：只切换视角；发射船若在飞行则 `ForceRailsState()` 后继续 rails，若仍停在地面则保持 landed；不传送、不再入、不删除飞行器。
- `CosmDemoOverview` QA 镜头：从 aprons 看机库正面，验证夜间灯光。
- **VAB 建造与部件显示 P0（2026-12-24）**：新增 `CosmVesselVisuals` 视觉组合层（基础层+程序化细节：贮箱箍、发动机喷管/安装环、指令舱窗/舱门、分离器识别环、整流罩接缝环、伞包带、太阳翼板、电池发光条、机翼条带等；默认角色色板与 `Visual.Tint` 覆盖、pivot 基础变换）；`CosmVesselAssembler::BuildPartVisuals` 对中小型飞行器挂接细节子组件（批量大型保留基础 ISM），`DestroyPartVisualTree` 随分级/重建清理；VAB 预览拆为基础批（旧 10k 单批复用不变）+细节批，新增选中/悬停/对称组高亮与 3D 空闲节点标记，Ghost 改为发光材质并区分 attach/free/invalid 三态；修正屋顶红色障碍灯误放在机库室内上方导致停放飞船被染红的问题（移到屋顶上方）并增加建造台中性主/补光。新增 `CosmFoundry.Part.VisualComposer`，扩展 `CosmFoundry.Vab.LargeCraftPreview` 与 `CosmFoundry.Rendered.VabEditor`（含 Ghost 三态、选中高亮、截图）。设计见 [VAB 建造与部件显示升级](../../Refactor/VAB_BUILD_AND_VISUAL_UPGRADE.md)，验证见 [P0 验证](../../Verification/VAB_P0_VISUAL_FEEDBACK_2026-12-24.md)。

- **VAB P1 第一批（2026-12-24）**：落地 [ART_DIRECTION](../../Design/ART_DIRECTION.md)：`CosmVesselVisuals::GetStyleSpec` 将 9 个 `EStyle` 映射到 `Cosm.Surface.*`/`Cosm.Signal.Emissive` 与 `M_Cosm_*` MaterialId，`GetArtColorToken` 注册制造/信号/自然色板，部件角色色与 VAB 高亮/Ghost 改读 Token；Inspector 新增数值 Transform 面板（craft-local X/Y/Z cm、Pitch/Yaw/Roll deg、精确输入/范围/NaN 校验、单事务 Undo、LINK 开关）；新增 `ECosmVabTransformField` 与 `Set/GetSelectedTransformField`、`ApplySelectedTransformDelta`；`FCosmVabPart` 新增可选 `SymmetryMode` 存档（`sym_mode`，旧档 Radial）并实现 MirrorX/MirrorY/Radial 对称组联动变换（数值 Transform、Gizmo 平移/Yaw、`RotateSelected`、分级、删除）；新增 `CosmFoundry.Vab.TransformPanel` 测试。设计见 [VAB 升级 P1 节](../../Refactor/VAB_BUILD_AND_VISUAL_UPGRADE.md)，验证见 [P1 验证](../../Verification/VAB_P1_TRANSFORM_ART_2026-12-24.md)。

- **稳定性修复与远端进机库锚定（2026-12-24）**：修复 5 个运行问题——① `UpdateAtmosphereForAltitude` 仅在星球/大气/混合高度档位变化（`|ΔH|≥0.02`）时重写 `SkyAtmosphere/SkyLight`，PostProcess 目标相同则跳过，`ACosmosLightingRig` 强度去重并导出 `GetSkyIntensitySetCount()`；② `ACosmDebris` 刚体化（姿态四元数、惯量、冲量/位移）并新增 `UCosmRigidBodyCollisionSubsystem`（post-actor tick 双精度胶囊–胶囊冲量/摩擦/位置分离，船–船/船–残骸/残骸–残骸，0.25 s 出生宽限，唤醒 landed-sleep）；③⑤ VAB 远端进入改用 `VabPinBody/VabSiteBodyFixedM/Rot` body-fixed 锚定、`ACosmPlanetActor::SetVisualRotationFrozen` 冻结视觉自转、`UCosmOriginSubsystem::RebaseWorldToUniverseOrigin` 经引擎 `SetNewWorldOrigin` 整体平移并刷新 SkyLight/SkyAtmosphere 代理；`FinishLaunch` 按当前真实 epoch 的 `BodyNow` 用 `ResolveVabPadAtEpoch` 落台，`ExitVab` 恢复真实姿态并重新锚定保留机库、`SyncNow(false)` 保持发射同帧基线零体相对速度；④ `ACosmPlayerController::InitInputSystem` 移除与玩法键冲突的引擎调试绑定（F2 `viewmode unlit`、F3 lit、F4 lit_detaillighting、F9 `shot showui`），F2 只开可视化 Hub 不再切 unlit 渲染。新增测试：`CosmFoundry.Vessel.DebrisCollisionCapsule`、`CosmFoundry.Flight.DetachedPartRigidBody`、`CosmFoundry.Flight.VabSitePinAndLaunch`、`CosmFoundry.Flight.VabFarEntryAndLaunch`、`CosmFoundry.Flight.Landing.TouchdownTakeoff`、`CosmFoundry.Flight.Landing.GuidedTouchdownTakeoff`、`CosmFoundry.Flight.LightingNoPeriodicReset` 与 `VisualizationWindows` F2 回归；验证见 [稳定性修复验证](../../Verification/STABILITY_VAB_RIGID_DEBRIS_2026-12-24.md)。

## 2. 进行中

- **系统地图/殖民地/机库操作优先级（2026-12-26）**：`EnterVab` 先关闭转移规划器、地图与殖民地视图并恢复真实飞船后再进 VAB（`B` 最高）；`Q` 殖民地可从机库/地图切换；`M` 地图会清理机库/殖民地后打开；在殖民地视图按 `B` 不再落入建筑放置。见 [地图展示升级](../../Design/MAP_ORBIT_AND_PLANET_PRESENTATION.md)、[验证](../../Verification/MAP_ORBIT_UI_2026-12-26.md)。

- 不完整项（ASM-T10/T11/T12/T13）如下：

- 显式分离拓扑（ASM-T10）：stage 子图、独立子级 AVessel、冲量已完成；径向/挂点图与对接仍待实现。
- 物理接头/结构失效（ASM-T11）：`CosmStructure` 由接触几何推断父子关系，断裂切整条子树，
  负载按轴向/剪切/弯矩拆分并与气动载荷取大值；分离器释放集合按拓扑挑选（参考箭与旧按级分组等价）。
  判据仍是近似，不是约束求解。
- 连接图（新）：单根连通结构已在演示火箭与三台参考箭上验证；支撑杆只做标记，未参与受力路径。
- 子装配/蓝图（ASM-T12）：未实现。
- craft schema 迁移（ASM-T13）：还没有迁移函数。
- 建造交互 P1 后续：多选/框选、子树/整级选择、直接鼠标拖动 `PartDrag` 的对称组联动、分级卡片 3D 聚焦/释放构型预览、目录缩略图与 Δ 统计；机库 PBR 材质与完整三灯/曝光锁定；`ActionStage` 飞行接线。

## 3. 验证基线

| 项 | 结果 |
|---|---|
| 构建 | 通过 |
| 此前记录的本模块自动化 | 8 项 `Part.*` + 2 项 `Vab.*`；全局编辑器 62/62、玩法基线 17/17 |
| 2026-12-24 稳定性回归 | Editor **226/226**、Baseline **29/29**、Flight **51/51**、Rendered **8/8**、VisualizationWindows **1/1**、Monitor **3/3**、ManualScale **1/1**、smoke **PASS**；新增 `Vessel.DebrisCollisionCapsule`、`Flight.DetachedPartRigidBody`、`Flight.VabSitePinAndLaunch`、`Flight.VabFarEntryAndLaunch`、`Flight.Landing.TouchdownTakeoff`、`Flight.Landing.GuidedTouchdownTakeoff`、`Flight.LightingNoPeriodicReset` 全部 PASS |
| 万件级回归 | 新增机库实例拾取与深层装配、四级飞船连续分离用例，见[测试用例](TESTS.md) |
| 手工 | 搭建/对称/分级/保存/发射可用；`BASE → VAB → LAUNCH → Y VIEW` 通过 |
| 夜间基地 | `CosmDemoOverview` 下机库正面、发射台和停机坪灯光可读 |

## 4. 已知风险

1. 径向挂点独立分离与对接仍待实现。目前同一级的多个分离器共同释放一艘子船。
2. **物理接头近似**：过载失效可能与视觉/气动不一致。
3. **VAB 与 World/UI 耦合**：图操作已抽 `CosmVabGraph` 覆盖连接/释放排序，但 Slate 拖放仍靠手工。
4. **craft schema 无迁移**：发布后兼容成本高。
5. **PQS-only 发射回归**：地面起点高度/朝向需要在实际 PQS 上复测。
6. **释放顺序只改变设计级**：整流罩/降落伞的飞行 `ActionStage` 执行尚未接入。

## 5. 下一里程碑

**M4：可分离的飞行器**

1. [x] `FCosmDecouplerLink` + 按 stage 子图索引。
2. [x] 子级克隆为独立 `AVessel`，继承位置/速度 + 冲量；径向挂点图待做。
3. [x] 母船质量/推力/燃料随 stage 更新。
4. [x] 6 项自动化测试（Attach/Symmetry/AutoStage/Schema/Connectivity/ReleaseOrder）。
5. [ ] VAB 统计与飞行一致性回归。
6. [ ] 整流罩/降落伞按 `ActionStage` 在飞行中释放/开伞。

验收：

```text
- 径向/轴向分离都正确
- 分离后两级都能继续飞行/记录轨道
- craft 保存/加载/迁移可复现
```

## 6. 相关文档

- [需求](REQUIREMENTS.md)
- [技术设计](DESIGN.md)
- [开发任务](TASKS.md)
- [测试用例](TESTS.md)
- [模块索引](../README.md)
- [存档与飞船配方格式](../../SAVE_AND_CRAFT_FORMATS.md)
