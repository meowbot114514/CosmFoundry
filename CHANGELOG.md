# Changelog

所有重要变更记录在此。格式参考 Keep a Changelog，版本遵循 `Docs/VERSIONING.md`。

## [Unreleased]

本轮从 `v0.2.0` 重构世界模拟、飞控、地表交接、内容加载和存档，并把关键玩法纳入 CI 与 Win64 成品包验收。模块职责、依赖和运行路径见 [重构前后架构](Docs/TARGET_ARCHITECTURE.md) 与 [重构 PR #2](https://github.com/mizukidesuwa/CosmFoundry/pull/2)。

### Added

#### 单机测试版

- 新增主菜单、快速存取、轮换自动存档、发射重试、指南和声音与画面设置。保留开发场景直启。
- 新增可选的 Foundry-1 任务。大气与轨道观测回传后推动研究解锁，船员前往勘测区建站，运回金属制造下一次发射的零件。
- 新增上升制导、卫星返航、离轨和安全回收。手动和辅助着陆按首次接地速度判定。新增轨道出舱、舱门登船、地表障碍碰撞和飞行音效。
- 新增太阳能供电、受损和局部断裂、多端口对接与资源调拨。无人船按电力与链路接收指令，已上传任务可独立执行。
- 世界存档升级至格式 6，兼容读取格式 1–5。成品包验收逐项核对源码注册名与执行结果。

#### 飞行助手

- 按 `0` 打开飞行面板，可将圆化、调整远近点和倾角排成机动节点队列。行星际转移会根据当前停泊轨道搜索出发窗口，估算逃逸和捕获所需的速度增量。按 `6` 预览，按 `7` 执行。
- 着陆面板可预测当前姿态下无动力滑行的落点、时间和接地速度，也可输入经纬度执行定点软着陆。飞控按船体首次接触地形时的实际速度判定着陆结果。
- 在地图上将另一艘船设为目标后，可从不同轨道自动交会。进入 2 km 范围后，装有 RCS 的主动船可对准兼容端口并自动对接。两船保留各自的部件和燃料，可再次分离。
- RCS 平移按实际喷口方向、当前湿质心和可用推进剂分配推力。自定义部件可定义喷口、对接口尺寸和安装方向。
- 独立地表测绘飞机可保持航向、离地高度和地速，也可在巡航中切回手动驾驶。
- 任务脚本可串联等待、分级、机动、天体转移和录制。仪表支持八组可选读数，飞行记录可按船回看并导出 CSV。[飞行助手操作与设计](Docs/Modules/07_FlightControl/DESIGN.md)

#### 内容目录与 Mod

- `UCosmContentCatalog` 在会话启动时统一注册内置内容与本地数据包。世界初始化、VAB、建筑放置和读档共用同一套定义查询。
- 本地包可注册零件、飞船配方、星系和建筑。零件可基于现有定义调整推力、质量、比冲和燃料容量。仓库提供可在 VAB 装配并实际发射的发动机样包。[本地样包](Tests/Fixtures/Mods/example.flightpack)
- 包清单记录包 ID、版本、依赖及定义文件。引用使用带包命名空间的稳定定义 ID，依赖按照声明的准确版本解析。Steam 创意工坊未来提供的安装目录可沿用同一注册入口。[Mod 接口清单](Docs/MOD_INTERFACES.md)
- 提供 `-CosmModsDir`、`-CosmSystemId`、`CosmLoadModCraft` 和 `CosmPlaceBuilding`，用于指定包目录、选择星系、加载配方和放置建筑。

#### 开发约定与回归工具

- 新增 `AGENTS.md`，记录各模块的职责、跨模块接口约定、改动范围和验收要求。位置、速度与时间接口须说明单位和参考系。[开发约定](AGENTS.md)
- 新增可复用的游戏行为基线、原版 schema 1/2 存档样本和两级 VAB 配方样本。UE 构建工作流加入无渲染玩法回归，随构建保留玩法日志和自动化报告。[回归场景](Tests/Stage0Baseline.md) · [CI 工作流](.github/workflows/ue-build.yml)
- 新增 Win64 成品包验收脚本。脚本从独立用户目录运行游戏，覆盖渲染地图、连续飞行、后台转移、独立地表续飞和 Mod 跨进程读档，并可对照两个成品包采集帧时间与地形缓存加载数据。[成品包验收脚本](Scripts/Test/RunPackagedChecks.ps1)

#### 姿态控制

- SAS 改为力矩管线：目标姿态 → 误差四元数 → 速率指令 → 力矩 → 角速度 → 姿态。新增 `CosmAttitude` 纯函数模块与 5 项测试；P1 暂用合成权限（100 rad/s²）保持原有 35°/s 手感，`bTorqueAttitude` 可回退运动学路径。关掉 SAS 后不再残留角速度。[整箭力矩操控](Docs/Modules/05_PhysicsSimulation/ATTITUDE_CONTROL.md)

### Changed

#### 模块依赖与模拟更新

- `CosmOrbital` 与 `CosmColony` 的项目内编译依赖均收敛到 `CosmCore`。`CosmVessel` 使用 Core 与 Orbital，游戏模块负责将星历、地形、飞船和殖民状态接到场景及玩法入口。
- `CosmCore` 每次推进发布带起止宇宙时刻和有效倍率的 `FCosmSimulationStep`。轨道子系统按指定时刻求天体位置、速度及引力范围（SOI），飞控使用同一个模拟时钟推进各船的任务。
- 轨道模块从动力学参数注册天体。浮动原点根据星历更新映射，游戏层的 `UCosmPlanetSceneSubsystem` 随后同步行星 Actor 和地表建筑。轨道求解和场景同步各有独立接口，可分别验证。

#### PlayerController、飞控与飞船

- `UCosmFlightControlSubsystem` 按飞船保存机动节点、转移路线与点火进度，`CosmTransferPlanner` 负责根据天体层级和轨道状态规划转移。`ACosmPlayerController` 保留输入、Pawn 占有、界面和任务入口，并通过飞控发出执行请求。
- 飞船在各自的模拟更新中应用飞控提交的姿态引导和油门指令。手动点火等待玩家给油，取消点火会切断油门。世界飞控继续推进换船后的原船，覆盖离轨点火、巡航修正、目标 SOI 交接、捕获与圆化。共享时钟同时遵守当前船的环境倍率上限和后台任务的点火、SOI 接近上限。

#### 地表、殖民与世界交接

- `CosmPlanetary` 提供 `FCosmSurfaceSample` 所需的地形高度。游戏层将带参考天体和历元的采样用于飞船接触和建筑放置。建筑的坡度、间距、施工与资源产耗规则由 `CosmColony` 执行，施工按实时时间推进。
- 太空与独立地表场景通过 `UCosmSessionSubsystem` 交接飞行快照。再入和升空时保留飞船 GUID、参考天体、历元、位置、速度、姿态、分级与燃料，并携带重建飞船所需的装配定义。局部地表通过同一切平面变换进出天体参考系。
- 共享世界的地表 EVA 在出舱时生成独立角色，步行和跳跃使用行星 PQS，玩家接管原船后回收舱外角色。控制交接可用于后续的太空 EVA 与舱内移动。[EVA 设计与验证](Docs/EVA_Design.md)

#### 存档格式与迁移

- 新世界存档写入 schema 5。独立地表火箭可在飞行中保存，并从新进程恢复同一艘火箭的切平面位姿和速度、油门、姿态、分级、燃料、装配及控制权。太空存档仍记录飞船、建筑、活动星系与内容包。
- 飞控任务按飞船保存，可从点火、着陆或对接途中续飞。读档也会恢复已连接的船体、脚本进度与飞行记录。[飞控任务的状态归属](Docs/adr/0005-flight-assistant.md)
- 兼容 schema 1 至 4 的世界存档和 schema 1 的 VAB 配方。读档先解析星系、包依赖和实体引用，再进入关联场景或恢复其中的实例。存档先写同目录临时文件，序列化成功后替换目标槽。[存档与配方格式](Docs/SAVE_AND_CRAFT_FORMATS.md)

### Fixed

- 地表 EVA 的键盘移动和跳跃由控制器统一分发。出舱时恢复第一人称隐藏的船体网格，并将初始视角朝向原船。旧的局部地块步行入口已移除。
- 地表读档会在切换场景前拒绝引用缺失或不匹配天体的存档，并保留当前飞行状态。
- 月球任务和转移窗口按正常模拟步进加速，保留后台飞船的点火过程与倍率限制。

- 修复飞船跨越 SOI 时的位置和速度跳变。交接以同一历元采样两个天体，保留惯性系下的绝对速度，并换算到新的天体参考系。
- 修复连续重定位后的坐标偏差。行星 Actor 在本帧浮动原点更新后定位，原点映射按每次实际应用的偏移更新，近地视觉地形和碰撞继承同一个变换。
- PQS 流式加载和边重建使用体相对块中心。行星在异步构建期间移动时，新显示的地形块仍与邻块及碰撞层对齐。
- PQS 与远景球壳按高度窗口和可见覆盖交接，减少流式缺口造成的跳变。嵌套兜底只绘制并启用最外层祖先的碰撞。
- 修复自动转移在 Dustmoon 的 SOI 边界误判、正在进行的修正点火被重复规划抢占的问题。成品中从 Foundry-1 原版停泊轨道完成有限点火、捕获和圆化，最终轨道的近月点在表面上方、远月点在 SOI 内。
- 读档遇到缺失或版本不符的 Mod、无效的内容引用时会报告失败原因，并保留当前世界与原存档。

### Known issues

- 新增上升制导剖面待气动模型完善后实施。本轮已复验从 VAB 发射台起飞、入轨并转移至 Dustmoon 的既有流程。
- 太空 EVA、舱内移动及角色与船体或基地障碍物的碰撞待实现。
- Steam 创意工坊的发布、订阅和下载仍待接入。当前 Mod 从本地目录加载，样包复用游戏内已有资源。

### Verification

| 验收项 | 已验证的结果 |
| --- | --- |
| `CosmFoundryEditor` Win64 Development（2026-12-10） | 构建通过。编辑器 81/81、玩法与飞行 40/40、离屏渲染 5/5、自定义部件 2/2。独立进程保存与重启续飞各 1/1，Dustmoon 转移冒烟测试通过。 |
| 飞行助手实飞 | 从 Dustmoon 的 14 km 圆轨道降至指定坐标，首次接地垂直速率为 0.41 m/s，落点误差小于 0.01 m。双引擎探测器从 Foundry-1 转移至 Ceria，完成捕获与圆化后仍有余油。[飞控验收记录](Docs/Modules/07_FlightControl/TESTS.md) |
| Win64 Development 成品包 | 23 项自动化通过，包括 14 项玩法基线、3 项飞行回归、渲染地图换船、3 项 Mod 检查和 2 项独立地表存档检查。自动转移启动冒烟检查通过。 |
| 原版玩法 | 从 VAB 发射默认装配并分级，验证自动与手动点火、取消点火、双船计划隔离及地图换船。独立地表与太空实际往返，并验证落地、EVA 出舱与登船、建筑放置和施工。 |
| 兼容与 Mod | 已验证 schema 1 配方、schema 1 与 2 的固定存档样本，以及 schema 3 太空存档恢复。Mod 零件发射并保存后，新进程读回同一艘船、装配、分级与剩余燃料。另测缺包和引用无效的恢复失败场景。 |
| 坐标连续性 | 连续两次重定位的位置和基准高度误差各在 0.02 m 内。Dustmoon SOI 交接测试每步位置外推误差低于 0.6 m，绝对速度变化低于 0.15 m/s。 |

连续飞行用例从 VAB 发射台起飞，两次分级后进入实际飞出的停泊轨道，再由世界飞控完成 Dustmoon 转移与捕获。用例逐步检查上升位置和速度，并跟踪同一艘船的 GUID 和剩余燃料。成品包的捕获近月点为 71.7 km，远月点为 78.5 km。换船回归在离轨点火中接管第二艘船，确认原船自行完成捕获。独立地表续飞从另一进程启动，恢复保存的姿态、油门和燃料后继续爬升。[完整验收口径](Tests/Stage0Baseline.md)

飞行回归和地表跨进程续飞已加入面向 `main` 的 UE 构建工作流。Win64 成品包脚本将每组执行结果保存在 `Saved/TestReports/Packaged-*/`。

#### Win64 性能对照

两版成品包在同一台机器、相同启动场景和视角下离屏渲染 1280×720。使用相同地形缓存，每版采集 600 帧，统计预热后的 480 帧。

| 指标 | `v0.2.0` | 重构版 |
| --- | ---: | ---: |
| 帧时间中位数 | 2.56 ms | 2.48 ms |
| P95 帧时间 | 4.02 ms | 3.50 ms |
| `Entry` 地图加载 | 1.58 s | 1.57 s |
| 星球缓存读入总时长 | 195 ms | 198 ms |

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
