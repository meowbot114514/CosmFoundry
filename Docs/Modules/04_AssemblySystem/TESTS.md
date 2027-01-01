# 04 · Assembly System — 测试用例

ASM-STOCK-01 · `CosmFoundry.Baseline.VabLaunchPartsReservation` 检查库存为空、占用库存、成功预留和扣料一次。 [接管回归](../../Verification/INTEGRATION_HANDOFF_2027-01-01.md)

> 编辑器测试覆盖装配图、实例拾取与分级。完整鼠标拖放流程见手工用例 ASM-M09 至 ASM-M11。

## 模型目录与拖动

- `CosmFoundry.Vab.TransformPanel` 检查沿 X 移动不改变 Y、Z，临时自由移动不取整，取消保留历史和原连接，提交后一次撤销恢复。
- `CosmFoundry.Vab.LargeCraftPreview` 检查万件构型下的子树排除、原挂点回接、跨格吸附和实例拾取。
- `CosmFoundry.Rendered.VabEditor` 检查目录模型覆盖、悬停切换、关闭吸附、挂点世界坐标和径向占用，在 UI 可见时保存截图。操作与命令见[机库操作说明](../../Design/VAB_CATALOG_AND_MOVEMENT.md)。

## 静稳定估计

`CosmFoundry.Vab.TransformPanel` 通过修改根件坐标和撤销操作验证 CM、CP 随构型更新。`CosmFoundry.Vab.LargeCraftPreview` 检查万件估计和悬空部件排除。`CosmFoundry.Rendered.VabEditor` 验证从机库入口到视口投影的标记。人工核对可装四片对称尾翼，勾选 CM / CP，移动到箭头并观察裕度变化。

## 地形和选址回归

用 `./Scripts/Test/RunTests.cmd -Game -TestFilter CosmFoundry.Baseline` 检查发射与殖民建站。选址样本须同时满足地块可建面积与落点坡度约束，世界空间命中点须随天体旋转。另用 `CosmFoundry.Flight.Landing.PadStability` 核对旋转平台。

## 1. 自动化

| ID | 测试 | 覆盖 | 状态 |
|---|---|---|---|
| ASM-A01 | `CosmFoundry.Part.DecouplerAttach` | 父子/挂点/重复占用/非法父节点 | PASS |
| ASM-A02 | `CosmFoundry.Part.DecouplerSymmetry` | 对称副本/组关系 | PASS |
| ASM-A03 | `CosmFoundry.Part.DecouplerAutoStage` | 分离器/引擎/油箱 → stage | PASS |
| ASM-A04 | `CosmFoundry.Part.Decoupler*` / SaveRoundTrip | 保存/加载/版本拒绝/未知 PartId | PASS |
| ASM-A05 | `CosmFoundry.Vab.GraphConnectivity` | 挂点接触、主组件选择、未连接件排除、parent 推断 | PASS |
| ASM-A06 | `CosmFoundry.Vab.ReleaseOrder` | 释放序列、分离器重排、整组换级、整流罩/伞 ActionStage | PASS |
| ASM-A07 | `CosmFoundry.Assembly.StatsMatchFlight` | VAB 统计 vs 飞行器初始化 | TODO |
| ASM-A08 | `CosmFoundry.Part.LargeVesselRelease` | 万件船分离三次，验证子船、燃料、相对冲量、保留的模块与残骸变换 | PASS（2026-12-10，Win64 Editor） |
| ASM-A09 | `CosmFoundry.Vab.LargeCraftPreview` | 万件旧配方推断、深链校验、真实机库射线拾取、删除/撤销、脱离件排除；P0 增加细节批（10k × 2 带）与选中高亮/节点标记断言 | PASS（2026-12-24，Win64 Editor，10k 构建/统计约 47.5 ms） |
| ASM-A10 | `CosmFoundry.Rendered.VabEditor` | 真实游戏机库中通过屏幕落件、对称放置、释放序列重排，验证增件和相机变化后的挂点投影；P0 增加 Ghost attach/free/invalid 三态、选中高亮与截图 | PASS（2026-12-24，Win64 1280×720 离屏渲染；截图 `Saved/Screenshots/VabEditor_P0_20261224.png`） |
| ASM-A11 | `CosmFoundry.Part.VisualComposer` | `CosmVesselVisuals`：全目录部件基础/细节层非空、有限尺度、角色色板与 `Visual.Tint` 优先级、pivot 基础变换、自定义 Mesh 仅基础层、重点部件细节层数、材质风格与 ISM 回退 | PASS（2026-12-24，Win64 Editor） |
| ASM-A12 | `CosmFoundry.Vab.TransformPanel` | VAB 数值 Transform：craft-local X/Y/Z cm 与 Pitch/Yaw/Roll 显示/提交、根件子树移动、Undo、MirrorX 平移/旋转镜像映射、Radial 四向平移映射、对称组 Linked Stage/Delete、LINK 关闭单件编辑、NaN/越界拒绝；`ART_DIRECTION` EStyle Token/MaterialId/色板查询 | PASS（2026-12-24，Win64 Editor） |
| ASM-A13 | `CosmFoundry.Vessel.DebrisCollisionCapsule` | 双精度胶囊–胶囊窄相：同轴重叠、平行分离、垂直交叉、退化点胶囊的命中/穿透/法线/分离距离 | PASS（2026-12-24，Win64 Editor） |
| ASM-A14 | `CosmFoundry.Flight.DetachedPartRigidBody` | `ACosmDebris` 刚体化 + `UCosmRigidBodyCollisionSubsystem`：残骸以 6 m/s 撞向船体，冲量/摩擦/位置分离施加，残骸 `CollisionCount>0`，法向速度反号（`alongApproach=88.239 m/s`） | PASS（2026-12-24，Win64 `-Game`） |
| ASM-A15 | `CosmFoundry.Flight.VabSitePinAndLaunch` / `CosmFoundry.Flight.VabFarEntryAndLaunch` | VAB 站点 body-fixed 锚定与视觉自转冻结：30 分钟停留后星球/机库位移 0；1000 km 远侧轨道进机库后机库直立对齐站点、840 秒后站点高度/位置不变、LAUNCH 落点在真实当前 epoch 的 body-fixed 发射台（`padErrorM=0.00`、`gap=0.00 m`、`ground=1375 m`） | PASS（2026-12-24，Win64 `-Game`） |
| ASM-A16 | `CosmFoundry.Flight.Landing.TouchdownTakeoff` / `CosmFoundry.Flight.Landing.GuidedTouchdownTakeoff` / `CosmFoundry.Flight.LightingNoPeriodicReset` / `CosmFoundry.Flight.VisualizationWindows` | 非发射台地形软触地→静止可回收→W 起飞（25.71 m/1.77 s）；L 动力下降→Landed→W 起飞（20.23 m/1.48 s）；300 km 轨道 3 s 内无 SkyLight 写入/大气哨兵不变/曝光稳定；F2 仅开可视化 Hub、`ViewModeIndex` 不变且无 F2 调试绑定 | PASS（2026-12-24，Win64 `-Game` / `-RenderedGame`） |

| ASM-A17 | `CosmFoundry.Flight.ScreenPriority` | B 机库 / Q 殖民地 / M 地图互斥优先级：飞行 B 进 VAB、VAB Q 切殖民地、殖民地 B 切回机库且不进入建筑放置、机库 M 切地图、地图 B 切机库、机库 M 切地图 | PASS（2026-12-26，`-Game`） |

### ASM-A04 细节

- 生成一个含根件/油箱/引擎/分离器的 craft。
- `SaveCraft` → 修改内存 → `LoadCraft`。
- 断言零件数、PartId、transform、stage、parent、symmetry 一致。
- 把 `schema` 改为 2，断言加载被拒绝。
- 把 `format` 改为未知值，断言拒绝。
- 删除一个 `part_id`，或使用当前目录无法解析的 ID，断言加载被拒绝且原装配保留。

### ASM-A05 细节

- 油箱 + 倒置引擎（180°）在节点处接触，第三个部件放在 20 m 外。
- `PartsTouch` 对前两者为真、对远处部件为假。
- `ComputeConnectedParts` 返回 2 个连接件 + 1 个未连接件，并选出主组件根。
- `InferParentLinks` 把引擎挂到油箱，未连接件保持 `parent = -1`。

### ASM-A06 细节

- 两级油箱 + 两个分离器 + 顶部降落伞。
- 默认释放序列：下分离器 stage 0、上分离器 stage 1、伞 stage 2 / action 2。
- 把上分离器拖到第一位后：上分离器 stage 0、下分离器 stage 1；上方油箱组 stage 0、下方油箱组 stage 1；伞仍在最终级。
- `BuildReleaseEvents` 顺序与 UI 行一致。

### 万件级场景

- ASM-A09 用 10,000 个油箱构成轴向装配，验证旧配方的每个推断父节点，检查深链与环。随后在真实机库 Actor 中生成预览，通过可见性射线拾取一件油箱，删除 100 件的子树并撤销。用例检查实例索引、组件复用、脱离件颜色分组和待发射定义，并记录旧配方推断与初次预览耗时。P0 还检查 10,000 件油箱的两个细节带批（20,000 实例）、脱离件不绘制细节、选中高亮与空闲节点标记，以及选择不重建细节批。
- ASM-A08 把 10,000 个部件交错分配到四级，每级 2,500 件。第一级有多个同级分离器，第二级生成批次残骸，第三级生成另一艘子船。逐次核对母船部件数、燃料归属、子级硬件及速度，并逐件核对残骸位姿。每次分离单独记录耗时。
- `CosmFoundry.Baseline.AssemblyLaunch` 通过实际 VAB 发射、点火、分级与入轨入口检查默认船。万件用例在无渲染测试世界中测量装配和分离耗时，画面帧率需在渲染运行中测量。
- `Scripts/Test/RunTests.cmd -RenderedGame -TestFilter CosmFoundry.Rendered.VabEditor` 从游戏视口把油箱落在船体上方的空闲挂点，验证占用更新，检查一对镜像翼和三个相隔 120° 的径向部件，再旋转、拉近视角并检查挂点的新屏幕坐标。测试经由机库公共操作驱动编辑，Slate 鼠标按住、拖动与松手见手工用例。P0 在目录拖拽中额外核对 Ghost 三态颜色/可见性与节点标记，并在退出前把固定相机截图写到 `Saved/Screenshots/VabEditor_P0_20261224.png`。
- `CosmFoundry.Part.VisualComposer` 遍历目录全部部件验证 `CosmVesselVisuals::ComposePartLayers`：每件至少基础层、所有网格/变换/尺度有限、重点部件细节层数（贮箱 3/发动机 3/指令舱 4/分离器 3/整流罩 2/伞 2/太阳翼 3/电池 2/机翼 2），`Visual.Tint` 覆盖角色色板、pivot 修正、自定义 Mesh 不叠加细节，以及 emissive 单组件模板与 ISM lit 回退；同时验证全部 9 个 `EStyle` 的 `Cosm.Surface.*`/`Cosm.Signal.Emissive` Token、`M_Cosm_*` MaterialId 与 `GetArtColorToken` 的 sRGB 线性值和未知回退。
- `CosmFoundry.Vab.TransformPanel` 用手动构建的 9 件样本（根贮箱、MirrorX 对称翼及其子树、四向 Radial 组）验证：`GetTransformFieldText`/`SetSelectedTransformField` 精确更新根子树与 Undo；MirrorX 成员 X 增量镜像到 peer（`FinB`/子件反向移动），Yaw +30° 镜像为 peer -30° 且中心不动；Radial 成员 +X 20 cm 映射为四向 +X/+Y/-X/-Y 20 cm；`MoveSelectedStage` 与 `DeleteSelected` 跟随 LINK 开关；LINK 关闭时仅移动选中子树；NaN 与 >±500 m 输入被拒绝且不改变 transform。

## 2. 手工验收

| ID | 场景 | 步骤 | 期望 |
|---|---|---|---|
| ASM-M01 | 基础搭建 | 指令舱 + 油箱 + 引擎 + 分离器 | 统计合理；可发射 |
| ASM-M02 | 对称放置 | `MODE=RADIAL`，1/2/4 份；`MIRROR X/Y` | 副本位置正确；同组同 stage |
| ASM-M03 | 撤销/重做 | 连续放置/删除后撤销 | 图/预览/统计一致 |
| ASM-M04 | 验证阻止发射 | 删除指令舱 | 发射被拒绝并提示 |
| ASM-M05 | 保存/加载 | 保存 craft，退出 VAB，再加载 | 零件/级数/统计一致 |
| ASM-M06 | 发射 | 从站点发射 | 起点在地面；stage/燃料正确 |
| ASM-M07 | 分级 | 依次分离 | 分离器生效；debris 生成；母船质量下降 |
| ASM-M08 | 过载 | 大气内高动压急转 | 接头警告/失效可观测 |
| ASM-M09 | 目录拖放 | 按住目录部件拖到船体节点；再拖到空处 | ghost 跟随鼠标；命中部件时按接触点吸附到最近空闲节点；空处为未连接件；越界取消 |
| ASM-M10 | 直接拖动部件 | 选中已放置部件，按住拖动（不点 gizmo 轴）；靠近节点松开 | 部件及子树跟随鼠标；靠近节点实时吸附；松开后连接或变 red DETACHED |
| ASM-M11 | 释放顺序拖拽 | 把上分离器芯片拖到下分离器前 | 阶段卡/统计级分配随之改变 |
| ASM-M12 | 接地与灯光 | 进入机库、LAUNCH | 基座/apron 与地表贴合；平台下降时火箭随平台下降；顶灯和灯带可见 |
| ASM-M13 | 视觉反馈 P0 | 放置贮箱/发动机/指令舱等；选中、悬停、对称组；拖拽目录部件到节点/空处/越界 | 部件可见程序化细节与角色色板；选中高亮+空闲节点标记；Ghost 绿(attach)/黄(free)/红(invalid 且隐藏)，亮灭符合状态 |
| ASM-M14 | 数值 Transform P1 | 选中部件，在 Inspector 输入 X/Y/Z (cm) 或 P/Y/R (°) 后回车；切换 LINK；对对称成员修改/删除/分级；尝试非法/NaN/超范围值 | 位置/角度精确更新；选中子树跟随；镜像/径向对称成员按组映射；LINK OFF 只改单件；一次提交一次 Undo；非法值提示且不变更 |
| ASM-M15 | 远端进机库与稳定性 | 轨道飞至远处（或 1000 km 高度）按 B 进 VAB，停留数分钟再 LAUNCH，按住 W；非发射台地形轻着陆后按 W；轨道/地面按 F2 | 机库立在站点地表、PQS 不浮动；LAUNCH 落在当前真实发射台地表（不埋入地下）且 W 正常离地；触地后可再起飞；F2 只开关可视化 Hub，场景光照/材质不变（不切 unlit） |

## 3. 缺口

1. VAB UI 拖放（Slate 命中、drop zone）没有自动化；需要编辑器截图或输入回放。
2. 没有 craft 版本迁移测试。
3. 径向独立分离和对接仍待实现及验收。
4. 没有统计与飞行一致性回归。
5. 整流罩/降落伞的飞行释放还未接入 `ActionStage`。
