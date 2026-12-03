# Changelog

所有重要变更记录在此。格式参考 Keep a Changelog，版本遵循 `Docs/VERSIONING.md`。

## [Unreleased]

### Added

- 游戏从本地 `Mods` 目录加载数据包，支持在 VAB 使用新增零件和飞船配方，也支持注册星系与建筑定义。参见 [Mod 接口清单](Docs/MOD_INTERFACES.md)。
- 世界存档升级到 schema 3，记录飞船和建筑的持久标识，以及实际使用的 Mod 版本。继续支持读取 schema 1 和 2 的世界存档及 schema 1 的 VAB 配方。参见 [存档与配方格式](Docs/SAVE_AND_CRAFT_FORMATS.md)。

### Changed

- 每艘飞船保留自己的机动节点与转移计划。打开地图或切换受控飞船后，计划仍归原飞船。
- 飞船在太空与独立地表场景之间交接时，保留身份、位置、速度、姿态、分级和燃料。建筑随所在天体更新位置。

### Fixed

- 修复飞船跨越天体引力范围（SOI）时的位置和速度跳变，以及浮动原点连续重定位后的坐标偏差。
- 修复前往 Dustmoon 的自动转移在捕获阶段中断的问题。成品包中已验证有限点火、捕获和圆化。
- 读档时若缺少所需 Mod，或存档引用了无效定义，游戏会报告缺失内容并保留当前世界与原存档。

### Known issues

- Steam 创意工坊的订阅与下载仍待接入。现有内容包通过本地目录加载。

### Verification

- 编辑器自动化 28 项通过。Win64 Development 成品包 19 项自动化及启动 smoke 通过，覆盖完整 Dustmoon 转移、旧档恢复和 Mod 重启读档。参见 [游戏行为基线](Tests/Stage0Baseline.md) 和 [重构 PR #2](https://github.com/mizukidesuwa/CosmFoundry/pull/2)。

## [0.2.0] - 2026-12-02

**首个可运行 Windows Release。**

### Added
- 首个可运行 Windows Release：`CosmFoundry.exe` Shipping 包，包含 **初始 Demo**（日面赤道基地 → VAB → LAUNCH → Y 基地视角）。
- Initial demo base is now resolved dynamically: the star direction is projected to the planet equator, then the nearest land longitude is chosen (no ocean, no high peak, gentle 500 m footprint). The custom site is cached and reused when entering/leaving the VAB.
- Orbital map lines now clip against solid body spheres in both the 3D debug pass and the 2D HUD fallback; orbit segments behind a planet are hidden while in-front segments stay visible.
- 4 map occlusion tests (Behind/Front/Miss/SegmentMidpoint); test total 28.
- Per-planet warp bands: ground/atmosphere/space caps + safe altitude in UPlanetDefinition/FCosmBodyInfo; settled ground or above the safe altitude can reach 1000x, star-SOI deep space keeps 100000x.
- High warp auto-rails above the safe altitude and returns to manual at <=4x; conic-periapsis reentry guard and cross-body safe-zone caps prevent one-frame atmosphere/SOI skips.
- 4 warp policy automation tests: GroundSettled / AtmosphereBand / SpaceBandPerBody / ReentryGuard; test total 24.
- Equator Base hangar is body-relative anchored; persistent base lights and star/exposure updates stay active within 20 km of the base after launch.
- Initial demo Y now returns the view only; the launched craft keeps flying. Added CosmDemoOverview and CosmWarpInfo QA hooks.

- 运行时架构调试器：`F10` / `CosmArch*`，操作调用树、调用图、反射结构页。
- `CosmArchTrace` 轻量 span 追踪与 `CosmArchDump` 输出。
- Git 仓库基础设施：`.gitignore`、`.gitattributes`、`.editorconfig`、目录规范。
- 自动化构建/测试脚本：`Scripts/Build`、`Scripts/Test`、`Scripts/CI`。
- `BuildCookRun` 打包脚本：`Scripts/Build/Package.ps1`。
- Unreal Automation 测试：Kepler 椭圆/双曲往返、Lambert 转移、SOI 重根数学、架构追踪捕获。
- 无渲染自动转移启动 smoke：`Scripts/Test/RunAutoTransferSmoke.ps1`。
- 技术文档体系：架构总览、目录规范、构建测试、版本管理、存档/飞船格式、ADR。
- VAB craft JSON `format` / `schema` 校验与 `Docs/SAVE_AND_CRAFT_FORMATS.md`。
- CI 构建前后 `git status --porcelain` 脏工作区检查，以及生成星球缓存跟踪检查。
- 项目模块树 `Docs/Modules/`：8 个一级模块，每个含需求、技术设计、开发任务、测试用例、当前进度五份文档。
- PQS 接缝/精度测试：同 LOD 接缝、粗/细 LOD fanning、跨立方体面粗/细接缝、立方体面高度连续、LOD 滞回、视觉/碰撞一致，共 6 项。
- 全局存档 M1：`UCosmSaveGame` / `UCosmSaveSubsystem`，保存宇宙时间、天体根数、玩家飞船绝对状态/级数/燃料、VAB、landing/handoff；临时 slot + replace，未知 schema 拒绝。
- 存档入口：`CosmQuickSave` / `CosmQuickLoad` / `CosmSaveSlot` / `CosmLoadSlot` / `CosmSaveList`，启动 `-CosmLoadSlot=`，QA `-CosmSaveAfter=`。
- PartModule M3 骨架：`UCosmPartModule` / `FCosmPartState` / engine/tank 子类，AVessel 聚合 `PartModules`；`BuildStates` 统一目录/统计；状态进入 schema 1 存档。
- 3 项 Part 自动化 + SaveRoundTrip 扩展。
- M4 分离拓扑：`FCosmDecouplerLink`（stage/子零件索引/冲量），`BuildDecouplerLinks`、`GetDecouplerLinks`，分级 debris 应用分离冲量。
- 3 项 Decoupler 自动化 + SaveRoundTrip schema。
- 分离子图克隆为独立 `AVessel`，stage 重基到 0，继承位置/速度 + 冲量/姿态/分级燃料；测试总数 20。
- 演示入口：`-CosmCatalogCraft`（应用目录火箭）+ `-CosmStageAfter=<sec>`（自动分级分离）。
- 修复分离后操作即抖动：飞船状态带 universe time 戳，rails 根数按状态时间打 epoch，离开 rails 前先推进到当前时刻，manual 积分与 rails 共用 universe time delta；子船继承母船状态时间。
- 存档 schema 2：保存/恢复所有独立 `AVessel`（含零件表、级数、燃料、rails/manual），重启读档后分离子船仍存在；读档删除存档外的多余船。
- 系统地图绘制所有飞行器：不同颜色轨道/标记/名称，信息面板列出 `VESSELS n`；同一轨道上标签按序号错开。
- 多船 QA：`CosmNextVessel` 按名称顺序切换受控船；地图 `*` 标记当前受控船。
- 系统地图点击飞行器标记弹出上下文菜单：`SWITCH CONTROL` / `SET AS TARGET` / `CANCEL`；目标船有红色目标框/`[TARGET]` 并可用于 SAS Target；切换控制才退出地图。菜单为后续自动对接留扩展位。
- VAB 建模操作：选中部件显示三轴平移 gizmo + 偏航环，拖动同步移动/旋转子树；SNAP 支持 Top/Bottom/Radial 节点吸附与中心线/10 cm 网格；新增 `SNAP` 开关。
- VAB `LAUNCH` 语义改为“在选定发射场新建 `AVessel`”：满燃料、stage 0，新船受控；原飞船保留原轨道/位置，不再被设计覆盖。
- `CosmBuildChunkCollisionMesh`：与视觉同 `GridRes`、同邻居 fanning 的精确碰撞孪生。
- 跨立方体面 coarse/fine fanning：构建查询允许跨面邻居层级；偶数 `GridRes` 下细块 even 顶点与粗块顶点对齐。
- 多星球视觉 QA 入口：`-CosmPlanetTour`、`-CosmStartBody=<Name> -CosmStartAlt=<Km>`、`CosmOrbitBody <Name> <Km>`。
- 固定 LOD QA 模式：`-CosmFixedLOD=<Level>` / `CosmFixedLOD <Level>`；六个面强制同一细分等级。
- 快速启动：根目录 `LaunchGame.cmd` / 桌面快捷方式；内置普通、PQS、固定 LOD、多星球巡测、单体、再入、smoke 场景菜单，并自动选择较新的构建。
- 新增同 LOD 跨面接缝与 2×2 网格自动化测试，总测试数 13。
- PQS 网格完整性校验：拒绝空顶点/索引越界/属性数量不一致的 chunk，不再用坏网格替换旧网格。
- `CosmTerrainStats` + HUD `TERRAIN`：chunks/vis/failed/verts/tris/updates/frame/minL/maxL/levels。
- 孤立排查开关：`-CosmFlatTerrain`、`-CosmUnlitTerrain`、`-CosmFlatColor`、`-CosmNoOcean`、`-CosmNoShell`、`-CosmWireframe`。
- 逐 Chunk 统计：`noSection`、`boundsBad`、`bHasSection`、`bBoundsMismatch`。
- 近地性能优化：GridRes=32 / MaxLODLevel=15 / SplitDistanceFactor=2.25，LOD 高度缓存，shell 阈值按半径和 GridRes 缩放；Foundry-1 地面从约 2001 chunks / 35 FPS 降到约 540 chunks / 187–205 FPS（1600×900）。
- 落地/原点诊断：`-CosmLandingLog`、`-CosmOriginLog`；快速启动新增 `drop` 场景。
- 低空 `-CosmStartAlt` 现在按地形高度放置；低于大气顶时以零速度投放，不再从地下以轨道速度弹飞。

### Changed

- 近地飞行默认改为 PQS-only：`shell + PQS`，local tile 暂时退出飞行/着陆主路径；`-CosmTileSurface` 仅作回滚，EVA 仍使用 local tile 临时桥。
- PQS 默认 `CollisionGridRes = 0`：物理碰撞与视觉共享同一几何，不再默认使用 6×6 低分辨率碰撞体。
- 邻居查询改用“实际显示叶集合”`DisplayLeaves`，并在邻居拓扑变化时按预算异步重建块边。
- PQS 构建邻居查询启用跨面层级；`GridRes` 在 `InitPlanet` 向下取偶，保证粗边中点是真实顶点。
- PQS fallback 祖先碰撞：焦点 50 km 内显示的块不再受 `CollisionLODLevel` 限制，流式前沿也有物理孪生。
- PQS 详细星球仲裁改为优先使用飞船 `GetOrbitElements` 的父体/当前 SOI；修复 Vesper 80 km 仍保持 Ceria 详细、Vesper 只剩 hex shell 的问题。
- shell 覆盖阈值按星球半径平方缩放（128–2000 块），小卫星不会永远停留在低分辨率 hex shell。
- 浮动原点 frame drag 改由 Orbit 在 `PushToActors`/`FeedFrameAnchor` 之后驱动；近地 10 km 内禁止 rebase，阈值提高到 50 km。
- PQS 四叉树移到 `TG_PostUpdateWork`，焦点位置改用 planet-relative 世界差，避免把单帧轨道位移叠加到 LOD 距离。
- 默认控制面板移除旧 `WINDOW` / `EXEC` 传送按钮。
- 技术文档入口迁移到 `Docs/README.md`；旧 README 归档到 `Docs/Archive/`。

### Fixed

- PQS LOD 滞回不可达：`SplitNodes` 每帧重置导致 `SplitHysteresis` 从未生效；改用 `PrevSplitNodes`。
- PQS 缓存块邻居 fanning 过期/流式前沿裂缝：`DisplayLeaves` + `MaybeRebuildNeighborEdges`。
- 跨立方体面/同 LOD 共享边的高度与方向连续性回归测试。
- EVA 退出后遗留 local tile 继续压制 PQS：PQS-only 路径现在会销毁 tile 并恢复 PQS/球壳。
- 多星球实测发现 Dustmoon 近地矩形网格、Foundry-1 低空偏暗；已记录为 PLAN-T28，待专项排查。
- 落地抖动：近地 rebase 与 PQS 焦点单帧轨道位移会造成相机/地形相对跳变；已加 clearance 门限、Orbit 驱动 origin、PQS post-update。30 FPS 落地后 vessel step=0、相机 <0.05 cm。
- 流式 chunk 在 frame drag 之后用新 origin 定位，导致新块相对已有地形偏移一帧行星位移；视觉/碰撞上传改为相对 planet actor 定位。
- 22 km 以下 shell/PQS 接缝：30 km 以下 PQS 达到 64 块即隐藏 shell，不再等到 ~8 km/500 块。
- 竖直 skirt 在近地形成亮色斜墙：未知边改为 0.75 m 水平 flange（抬高 2 cm），不再生成竖直墙；`-CosmNoSkirts` 可关闭。
- PQS 跨面邻居查询使用精确 face UV 并 clamp 到 [0,1]；`SplitHysteresis` 1.35 → 1.8，减少贴地 LOD 翻动。
- `CosmTerrainStats`/HUD 新增 `holes`（无自身网格且无可用祖先的叶数量），用于区分裂缝与真正缺块。
- 落地悬浮：root clearance 改为模型最低点计算；Foundry-1 root agl 从 39.8 m 降到 13.5 m。碰撞 trace 仅作诊断，驱动接触会弹飞，已回退。
- `-CosmStartAlt=2` 在 Foundry-1 高地会从地下以 4.4 km/s 轨道速度触地；现在按地形高度放置，低空为垂直投放。
- 架构窗口打开时左键点击与飞行 look 冲突；光标在面板上时抑制 look/放置/地图滚轮。
- 普通 `7` 同时绑定自动转移和旧 `WarpTransfer` 时间跳转；旧入口改为 `Shift+7`，普通 `7` 只执行节点自动转移。
- 架构窗口的 Solid Slate 背景与自适应布局。

### Known issues

- 自动转移端到端有限点火仍需在干净飞船会话中复测。
- `ACosmPlayerController` 仍偏大，待按 Input/Map/Transfer/NodeBurn/Surface/VAB 拆分。
- 端到端飞行、4K 性能和完整大气再入仍需手工验收。
- 低空 horizon culling 仍受 focus→universe 坐标一致性限制。
- PQS 跨面 fanning 已覆盖 2:1 且 `GridRes` 偶数的常见情况；未对齐的 fallback 层级仍回退 skirt。
- EVA 仍通过 local tile 临时桥，尚未迁移到 PQS。
- PQS 默认精确碰撞的 cook 成本尚未做高 LOD 性能测量。

## [0.1.0] - 2026-12-01

首个纳入版本管理的基线：

- UE 5.8 KSP 式轨道/时间/行星/飞船/殖民地框架。
- 自动转移、节点链、VAB、地图、地表/EVA、运行时架构调试器。
- C481 构建基线。
