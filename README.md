# CosmFoundry

[开发进度与阶段验收](Docs/PROGRESS.md) · [模块索引](Docs/Modules/README.md)

基于 Unreal Engine 5.8 和 C++20 的单机航天模拟与星球殖民框架。

![](https://i.imgs.ovh/2026/12/06/bb8fd93259884bdc56f1db91435b2a40.jpg)

核心模拟（轨道、时间、行星地形、飞船）全部在 C++；内容、星系与星球参数尽量数据驱动。

![Unreal](https://img.shields.io/badge/Unreal-5.8-313131?logo=unrealengine&logoColor=white)
![C++](https://img.shields.io/badge/C%2B%2B-20-00599C?logo=cplusplus&logoColor=white)
[![UE Build and Test](https://github.com/meowbot114514/CosmFoundry/actions/workflows/ue-build.yml/badge.svg?branch=main)](https://github.com/meowbot114514/CosmFoundry/actions/workflows/ue-build.yml)
[![Release](https://img.shields.io/badge/release-v0.2.0-blue)](https://github.com/meowbot114514/CosmFoundry/releases/tag/v0.2.0)
![Demo](https://img.shields.io/badge/initial%20demo-ready-brightgreen)

## 当前状态

当前源码的单机测试版从主菜单进入沙盒、Foundry-1 进度模式或已有存档。首次游玩可在暂停菜单打开飞行指南。下方 Windows v0.2.0 下载对应早期版本。

| 项目 | 状态 |
|---|---|
| 引擎 | Unreal Engine 5.8 / MSVC 14.44 / Windows 10–11 |
| 世界 | `/Engine/Maps/Entry` 生成统一的行星场景。轨道、着陆、测绘与 EVA 共用双精度宇宙坐标和浮动原点。 |
| 飞行 | rails 解析推进轨道。manual 使用双精度积分，按在船部件和剩余燃料计算湿质心，支持偏置推力引起的船体转动。 |
| EVA | 地表步行、跳跃、障碍碰撞，轨道喷气背包飞行和舱门登船。 |
| 殖民地 | 六边区块、勘测、人口岗位、建站、手动发货、自动货运和本地生产。 |
| 深空信号 | FSPL/热噪声/大气/等离子/球体遮挡、Dijkstra 中继、雷达站、地图信号线、卫星网络压力测试。 |
| 存档 | 世界格式 7，兼容读取 1–6。保留进度、船员、通信、基地、能源、损伤、对接和飞控任务。 |
| 自动化 | 编辑器、玩法基线、飞行和成品包分别验收。运行方法见 [构建与测试](Docs/BUILD_AND_TEST.md)。 |
| 性能监测 | `CosmPerf` 三档模式（Off/Counters/Trace）；Time/Origin/Orbital/Vessel/PQS/Colony 埋点；11 个场景、26 个运行点（PERF-002 含 10,000 条记录）；同机基线 + 阈值比较器；CI `Performance Smoke` run `48301322485` 通过。详见 [交接文档](Docs/Performance/HANDOFF.md)。 |
| 新游戏 | 沙盒从赤道基地自由建造。进度模式从大气观测开始，经轨道勘测、载人建站和货运，用本地制造的零件再次发射。 |
| Release | **v0.2.0**：首个 Windows 可运行包（Development 配置，保留开发版 HUD） |
| 模块文档 | 9 个一级模块 × 5 份文档，CI 校验通过 |
## 首次游玩

启动 `LaunchGame.cmd`，选择进度模式。按 `B` 进入机库，检查默认科研火箭并发射。保持供电，飞越 10 km 并回传观测数据。在任务面板使用研究点解锁轨道勘测。失联时可等待链路恢复，或安全着陆后回收资料。按 `Esc` 可重试最近的发射。

- [主菜单、暂停与存档](Docs/PLAY_MENU.md) · [Foundry-1 任务与资源](Docs/Career.md)
- [飞行助手、返航和接地判定](Docs/FlightOperations.md) · [电力、受损和对接调拨](Docs/VESSEL_SYSTEMS.md) · [通信与遥控](Docs/Modules/09_SignalSystem/CAREER.md)

### 近期完成

- 共享世界 EVA 的移动和跳跃由控制器分发。第一人称出舱会显示原船，初始视角朝向原船。
- 火箭从大气层进入地面再起飞时保留同一个飞船实例，沿用部件状态、对接关系和飞行任务。
- 世界飞控按船推进有限点火和自动转移。回归覆盖从 VAB 发射台起飞、进入 Foundry-1 停泊轨道，再到 Dustmoon 捕获，也验证了换船后原船继续执行转移。
- 本地内容包支持零件、飞船配方、星系和建筑。世界恢复按稳定 ID 和包版本解析引用。
- 飞行助手：按 `0` 打开面板，可把圆化、远近点和倾角排成机动节点队列；行星际转移搜索出发窗口，`6` 预览、`7` 执行。着陆面板可预测落点/接地速度并执行定点软着陆。地图选中另一艘船后可自动交会，进入 2 km 后由 RCS 对准兼容端口并自动对接。新增地表测绘巡航、任务脚本、可选仪表和按船飞行记录。
- RCS 操作：飞行 HUD 在 SAS 右侧新增 `RCS` 窗口（`RCS ON/OFF` 启动键、状态行、六向按住平移按钮）；`R` 开关 RCS，按住 `H/N`（前/后）、`K/I`（上/下）、`J/L`（右/左）平移，松开即停，解析与近地 Chaos 路径均施力。辅助着陆键改为 `G`，冲突的节点/调试快捷键移至 `Ctrl` 组合键。
- 殖民地区块 P1/P2/P3：测地六边形网格、只读区块属性、建站与相邻扩张、自由放置校验、路线连通、独立 3D 殖民地视图（`Q`）和区块持久化；地图、着陆点和殖民地共用同一套区块 ID。P2 增加区块库存、建筑生产/消耗/存储、矿床扣减、施工成本、缺料停机、相邻/路线容量与延迟输送；P3 增加 Mod 规则集注册、按星球规则集/跨度、系统地图殖民地标记、宇宙时间驱动的后台勘测和跨场景殖民地快照。
- 深空信号插件 `CosmSignal`：链路预算、遮挡、中继路由、地面站/雷达、地图信号线、S/OPT 天线，以及 `CosmSignalSatelliteStress` 全星系卫星压力测试。
- 性能监测系统：`CosmPerf` 统一采集/导出，覆盖 Time、Origin、Orbital、Vessel、PQS、Colony；11 个场景/26 个运行点通过，含 PERF-002 的 10,000 条轨道记录、100000× warp cap、Dustmoon 自动转移、10/50/200 次 origin rebase；同机基线与阈值比较器已接入。详见 [性能交接文档](Docs/Performance/HANDOFF.md) 和 [性能测试计划](Tests/PerformancePlan.md)。
- `CosmDemoExperience` 自动 Demo：雷达殖民地 → 区块 CMD/Solar 建造 → 地图/SAS → 120 卫星网络 → 清理，连续两次 `failures=0`；完整流程见 [Demo 流程](Docs/DEMO_FLOW.md)。

---

## 下载 / Release v0.2.0

这是重构前的首个 Windows 可运行包，采用 Development 配置并保留开发版 HUD。当前开发功能可从源码构建运行。

- [Windows ZIP](https://github.com/meowbot114514/CosmFoundry/releases/download/v0.2.0/CosmFoundry-v0.2.0-Win64.zip)
- [SHA256 校验文件](https://github.com/meowbot114514/CosmFoundry/releases/download/v0.2.0/CosmFoundry-v0.2.0-Win64.sha256)
- [v0.2.0 发布说明](Docs/RELEASE_NOTES_v0.2.0.md)

```text
CosmFoundry-v0.2.0-Win64.zip
  Windows\CosmFoundry.exe
  LaunchDemo.cmd
```

解压后双击 `LaunchDemo.cmd`，或运行：

```powershell
.\Windows\CosmFoundry.exe -CosmDemoBase -CosmInfiniteFuel `
  -CosmStartBody=Foundry-1 -CosmStartAlt=120
```

> 首次运行可能弹出 Windows 防火墙提示；单机模式选择“允许”或“取消”都可以。未签名 exe 可能触发 SmartScreen，选择“更多信息 → 仍要运行”。

## 核心架构

```text
CosmFoundry → CosmCore、CosmPlanetary、CosmOrbital、CosmVessel、CosmColony、CosmSignal
CosmVessel → CosmCore、CosmOrbital
CosmColony → CosmCore、CosmPlanetary
CosmSignal → CosmCore、CosmOrbital、CosmVessel
CosmPlanetary、CosmOrbital → CosmCore
```

| 模块 | 职责 | 关键类型 |
|---|---|---|
| `CosmCore` | 宇宙时间、浮动原点、事件总线、架构追踪 | `UCosmTimeSubsystem`、`UCosmOriginSubsystem` |
| `CosmPlanetary` | 行星定义、地理/气候、地形采样、全球图、球壳、PQS | `UPlanetDefinition`、`UCosmPlanetGeography`、`UCosmTerrainLODComponent` |
| `CosmOrbital` | 天体注册、SOI、Kepler、Lambert、patched conics | `UCosmOrbitSubsystem`、`CosmKepler` |
| `CosmVessel` | 飞船、零件、分级、燃料、气动、SAS、分离、碎片 | `AVessel`、`UVesselDefinition`、`CosmVesselAssembler` |
| `CosmColony` | 建筑定义、放置、施工、殖民地资源骨架 | `UBuildingDefinition`、`UCosmBuildManager` |
| `CosmSignal` | 深空链路预算、星球遮挡、多频段天线、中继路由 | `FCosmAntennaSpec`、`CosmSignal::EvaluateLink`、`UCosmSignalSubsystem` |
| `CosmFoundry` | 世界编排、行星场景同步、按船飞控、内容目录、会话与存档 | `ACosmFoundryGameMode`、`UCosmPlanetSceneSubsystem`、`UCosmFlightControlSubsystem`、`UCosmContentCatalog`、`UCosmSaveSubsystem` |

跨系统通信优先使用 `UCosmosEventBusSubsystem` 和 `CosmCore` 中的稳定类型。游戏层在浮动原点更新后同步行星及地表建筑。

### 坐标模型

- **宇宙空间**：双精度米，惯性系，原点在恒星系统质心。
- **UE 世界**：厘米，只在焦点附近保持浮点精度。
- `UCosmOriginSubsystem` 负责：
  - **frame drag**：世界跟随当前 SOI 天体；
  - **origin rebasing**：焦点离原点过远时整体重定位；
  - 地图/VAB 可临时关闭 rebase 或 frame drag。
- 飞船、机库和基地都使用 **body-relative 状态**，行星在 rails 上运动时不会被留在宇宙空间。

### 时间与运动

- `UCosmTimeSubsystem` 是唯一时间源，每步发布起止宇宙时刻和有效倍率。星历按模拟时刻求解，飞船跨 SOI 时在同一历元换算到新天体参考系。
- 转移窗口和月球任务推进正常模拟步。共享倍率同时受控于玩家请求、当前飞行环境和后台任务的点火及 SOI 接近限制。
- `AVessel` 两种模式：
  - **rails**：轨道根数解析传播，可高倍速；
  - **manual**：体相对双精度积分，近地/大气/接触使用。
- 每颗星球独立配置变速区间：

```text
MaxSettledGroundWarpRate   地面停稳上限（默认 1000×）
MaxAtmosphereWarpRate      大气/安全缓冲区（默认 4×）
MaxSpaceWarpRate           安全高度以上（默认 1000×）
SafeWarpAltitudeM          安全高度（0 = 大气顶 +10 km / 无大气 50 km）
```

- 地面停稳：飞船固定在 body frame，允许 1000×。
- 安全高度以上请求高 warp：受控 manual 船自动转 rails；降到 ≤4× 自动恢复 manual。
- 轨道近地点低于安全高度：限制 4×，防止一帧跳过再入。
- 其他天体安全区：即使不在当前 SOI，也会降低 cap。
- SOI 为恒星时：最高 100000×。

---

## 主要系统

### 行星与地形

```text
UPlanetDefinition
  → Geography / SurfaceProfile
  → GlobalSurfaceMap（全球高度/颜色/海洋）
  → PlanetShellComponent（远景球壳 / 流式兜底）
  → TerrainLODComponent（PQS 四叉树，从轨道直到地面）
```

- 立方体球 + 四叉树 LOD；
- 同面粗细 LOD 接缝使用 fanning，跨立方体面使用裙边兜底；
- 视觉与碰撞默认共用地形高度函数、`GridRes` 和邻居拼接规则；
- LOD 滞回、显示叶集合、异步邻居边重建；
- 海洋球、海岸颜色、气候/生物群系；
- 近地飞行、着陆、测绘和地表 EVA 共用 PQS。沙盒中 `CosmEntry` 切换到手动近地飞行，`CosmFlyer` 进入测绘，`CosmRocket` 返回原船。

### 地表与轨道 EVA

飞船着陆后，按 `E` 或 `Enter` 在同一个世界生成舱外角色。使用 `WASD` 步行、空格跳跃。按 `F` 或 `V` 登船时，先把控制权和浮动原点焦点交回原船，再回收舱外角色。

轨道出舱继承舱门速度。使用喷气背包靠近原船舱门并降低相对速度后登船。EVA 期间保存时，读档恢复原船控制。详见 [EVA 设计与验证](Docs/EVA_Design.md)。

### 飞船与 VAB

- `AVessel` 支持 rails/manual 双模式、分级、燃料、气动、再入热和 SAS。
- 内置零件目录和 `UCosmPartModule` 提供引擎、油箱等部件参数。manual 按同级油箱容量分配剩余燃料，并用仍连接的部件计算湿质心。飞行 HUD 显示局部 `COM (X, Y, Z)`，单位为米。
- manual 使用当前级的推力和比冲，引擎安装偏移会产生绕湿质心的力矩。[三部件测试样船](Tests/Fixtures/PartPhysics/ThreePartCraft.json)覆盖耗油、质心变化和真空中的实际转动。
- 有匹配分离器时，分级可生成独立子级，继承母船位姿和速度并叠加分离速度。
- VAB 编辑图：放置、删除、复制、旋转、径向/镜像对称、自动分级；
- 目录部件可直接拖入 3D 机库：拖到部件表面/节点自动吸附，拖到空处则成为红色“未连接”件，不计入火箭；`FIT` 可把它吸回最近节点；
- 未连接件不参与统计、发射和分离；检查器与摘要会显示 `DETACHED` 数量和 `CONNECTED` 状态；
- 释放顺序条可横向拖拽分离器、整流罩和降落伞；分离器会带着自己下方的整组部件改级；
- 机库新增台阶式基座、接地 apron、发射台夹持/焰槽、可升降平台联动和分层顶灯/灯带；
- 3D gizmo：X/Y/Z 平移 + 偏航环；`SNAP` 节点/中心线/10 cm 网格吸附；
- `LAUNCH` 在发射台生成新的满燃料 `AVessel`，原船保留。

### 深空信号

- `CosmSignal` 独立插件：自由空间损耗、热噪声、行星大气/星际等离子、球体遮挡和 Dijkstra 中继路由。
- 天线部件：`antenna`/`antenna_omni`（UHF）、`antenna_dish`（X）、`antenna_relay`（S，可中继）、`antenna_optical`（光通信，1 AU 级）。
- 运行时 `UCosmSignalSubsystem` 收集天体、活动 `AVessel` 和 data-only 卫星记录的天线；地面站绑定天体局部锚点，随星球轨道更新；没有手注册站点时为每个有地表天体建立自动 `DSN_<Body>`。
- 10k 压力测试使用 `UCosmVesselSimulationSubsystem` 的 data-only 记录，按需升级：点击任意卫星节点时提升为可操作 AVessel，并可 `SWITCH TO VESSEL`；切换时立即把浮动原点重定到该卫星，避免相机落在空虚空间；其余卫星保持解析轨道。
- demo 默认飞船附带一根可视化、非结构性的 X 波段测试天线，因此启动后即可看到信号路由；它不计入质量/分级/VAB 部件数。
- 控制台 `CosmSignalInfo` 输出每艘船的路径、跳数、最小余量、数据率、时延或遮挡体；10k 压力时先直连地面站，再通过已连通节点做稀疏中继（实测 9,795/10,001 连通），地图信号线只画 96 颗代表节点。
- `CosmSignalRadarDemo` 在母星放置 3 个实体雷达站并注册为地面终端；信号连线只在地图 `M` 中显示，飞行视图不画线。`CosmSignalLines` 开关地图信号线：
  - 亮绿：当前到地面站的路由；
  - 暗青：其他可用链路；
  - 红色虚线：被天体遮挡的可见端；线段被星球裁掉，不会横穿星球。
  - 使用与轨道线相同的 `DrawMapLine` 屏幕空间绘制，线宽随地图缩放调整。
  - 高密度时普通网络边自动变细、变暗；活动路由保持亮绿全宽。
- 10k 压力下所有活动路由合并为一个 GPU route mesh 显示，不再只画 96 个代表节点；地图打开时约 80 FPS。
- `CosmSignalSatelliteStress` 生成全星系卫星网络压力测试：默认无 Actor 的 data-only 记录，使用 `CreateSignalSatellite` 的 probe/太阳能/电池/RCS/S+光通信样式；每个可殖民天体使用随机高度、偏心率、倾角、RAAN、近地点幅角和初始平近点角，另生成 20% 的深空环日卫星。默认 240 颗，上限 50,000；10,000 颗实测生成 17.2 ms，直连 + 稀疏中继 9,795/10,001 连通；稀疏图在后台线程构建，稳定段平均约 230 FPS、1 s 窗口最大帧 7–11 ms。
- `CosmSignalSatelliteClear` 清理压力测试记录和近场代理 AVessel；地图信号线在超过 900 条时只保留路由边和上限内的网络边。
- 纯 `DSN_<Body>` 自动地面站之间的遮挡诊断线已隐藏；手动雷达站、飞船和卫星的遮挡线仍保留。
- 点击卫星轨道会选中对应记录并把镜头移到该记录当前位置；节点用青色放大标记，再次点击节点打开与普通飞行器相同的菜单（`SWITCH TO VESSEL` / `SET AS TARGET`）；点击天体清除选择，不再残留蓝色轨道。10k 地图不绘制 maneuver stage 轨道，避免与卫星轨道混淆。
- 地图质点点击可选中卫星/飞行器记录：选中项显示完整高亮轨道并聚焦其母天体；其余记录默认按母天体分组，构建成少量 GPU 轨道 ribbon mesh，10k 轨道仍可显示；轨道分段按屏幕半径、半长轴/天体半径和偏心率自适应（16–96 段），高轨不再折线；`CosmSwarmOrbits 0/1` 切换全部轨道层。
- 地图信号线在绘制前同步最新天地/飞船端点，避免地图与信号子系统 tick 顺序造成连接错位。

### 地图

- `ACosm3DMapPawn`：缩放约 `1e-5` 的 3D 系统地图；
- `ACosmSystemMapHUD`：2D 轨道线、信息面板、时间徽章；
- 地图显示信号链路：亮绿路由、暗青可用边、红色虚线遮挡；
- 功能建筑按**真实地表方向**投影到地图：图标大小随星球投影像素半径缩放，背面建筑被星球遮挡隐藏；点击图标直接打开该建筑所属殖民地的 3D 视图；
- 所有飞行器轨道/标记，点击弹出：
  - `SWITCH CONTROL`
  - `SET AS TARGET`
  - `CANCEL`
- 轨道线遮挡：
  - 3D 线先对天体球做线段裁剪；
  - 2D HUD fallback 使用同一套 ray-sphere 深度测试；
  - 星球背后的轨道段不会画到圆面上。

### 存档

世界存档写入 schema 7，兼容 schema 1–6。VAB JSON 配方继续使用 schema 1。

- 太空存档记录宇宙时间、星系、内容包版本、天体轨道以及飞船和建筑。飞船状态包含实例 GUID、参考天体、历元、位姿、速度、分级、燃料和装配。
- 旧地表存档在读档时转换为共享舰队记录，测绘飞机另存巡航状态。
- 读档先验证内容包与实体引用。无效的旧着陆天体不会替换当前飞船。写档经同目录临时文件替换目标槽。

### 本地 Mod

在项目或游戏目录的 `Mods/<包目录>/manifest.json` 放置本地内容包，也可用 `-CosmModsDir=<目录>` 指定来源。包可以注册零件、配方、星系和建筑。用 `-CosmSystemId=<星系ID>` 选择星系，在 VAB 用 `CosmLoadModCraft <配方ID>` 加载配方，或用 `CosmPlaceBuilding <建筑ID>` 启动放置流程。 [Mod 格式与样包](Docs/MOD_INTERFACES.md)

---

## 初始 Demo

```text
Equator Base（日面赤道陆地）
  → B 进入 VAB
  → LAUNCH 生成新船
  → 飞行
  → Y 只切回基地视角，飞行器继续飞
  → DEMO COMPLETE
```

- 基地位置动态计算：恒星方向投影到赤道面得到 subsolar 经度，再搜索最近的赤道陆地；
- 排除海洋、高峰和陡坡；
- 机库/发射台按 body-relative 锚定；
- 夜间基地有泛光灯杆、发射台高位补光、机库正面/apron 洗墙灯、停机坪灯和屋顶红色信标。

启动：

```powershell
.\LaunchGame.cmd -Scenario demo
```

`Y` **不会**让飞行器返航或传送：只把相机/控制切回停放的基地飞船；发射船若在飞行会转 rails 继续飞。

---

## 快速开始

### 环境

- Unreal Engine 5.8。可将 `UE_5_8_ROOT` 设为本机引擎安装目录。
- Visual Studio 2022（MSVC 14.44）
- Git 2.56+ / Git LFS 3.8+
- Windows 10/11

### 构建

```powershell
.\Scripts\Build\Build.cmd
```

或指定配置：

```powershell
.\Scripts\Build\Build.ps1 -Configuration Development -Target CosmFoundryEditor
```

构建日志写入 `Saved/Logs/Build-*.log`。首次构建或切换引擎版本后建议 `-Clean`。

### 测试

```powershell
.\Scripts\Test\RunTests.cmd
.\Scripts\Test\RunTests.cmd -Game -TestFilter CosmFoundry.Baseline.LandingAndEva
.\Scripts\Test\RunTests.cmd -Game -TestFilter CosmFoundry.Baseline.PartMassAndThrust
.\Scripts\Test\RunTests.ps1 -Game -TestFilter CosmFoundry.Baseline
.\Scripts\Test\RunTests.ps1 -Game -TestFilter CosmFoundry.Flight
.\Scripts\Test\RunAutoTransferSmoke.ps1

# 性能 API / 场景
.\Scripts\Test\RunTests.ps1 -TestFilter CosmFoundry.Performance
.\Scripts\Test\RunPerformanceTests.ps1 -Scenario PERF-003

# 同机基线 + 回归比较
.\Scripts\Test\NewPerformanceBaseline.ps1 -Scenario all -Runs 3 `
  -Thresholds .\Scripts\Test\Performance\Thresholds.json `
  -Output .\Tests\PerformanceBaselines\local.json
.\Scripts\Test\RunPerformanceTests.ps1 -Scenario PERF-003 `
  -Baseline .\Tests\PerformanceBaselines\local.json `
  -Thresholds .\Scripts\Test\Performance\Thresholds.json
```

报告写入 `Saved/TestReports/`；性能报告在 `Saved/TestReports/Performance/<ScenarioId>/<RunId>/`。地表跨进程存档、渲染地图和 Win64 成品包有独立验证步骤，见 [玩法基线](Tests/Stage0Baseline.md)。性能场景/矩阵说明见 [Runner 说明](Scripts/Test/Performance/README.md) 和 [性能测试计划](Tests/PerformancePlan.md)。

### 启动

```powershell
.\LaunchGame.cmd
```

默认打开游戏主菜单，启用声音和有限燃料。开发场景选择器使用 `-Scenario menu`，包括轨道、PQS、固定 LOD、多星球巡测、再入、着陆探针和初始 Demo。

源码更新后用 `LaunchGame.cmd -Scenario title -BuildFirst` 构建并启动当前代码。

也可以直接指定：

```powershell
.\LaunchGame.cmd -Scenario demo
.\LaunchGame.cmd -Scenario normal
.\LaunchGame.cmd -Scenario career
.\LaunchGame.cmd -Scenario pqs
.\LaunchGame.cmd -Scenario tour
.\LaunchGame.cmd -Scenario reentry
```

直接启动开发演示的等价命令如下。

```powershell
& (Join-Path $env:UE_5_8_ROOT 'Engine\Binaries\Win64\UnrealEditor.exe') `
  "$PWD\CosmFoundry.uproject" -game -windowed -ResX=1600 -ResY=900 `
  -nosplash -NoSound -CosmInfiniteFuel -CosmDemoBase
```

---

## 按键速查

| 按键 | 功能 |
|---|---|
| `Esc` | 暂停、设置、存档、重试最近一次发射、查看飞行指南 |
| `F6` / `Shift+F6` | 快速保存 / 确认读取快速存档 |
| `A` / `D` · `↑` / `↓` · `←` / `→` | 手动飞行滚转、俯仰、偏航。开启 RCS 后可与平移同时使用，蓝白喷流表示实际工作的喷口。 |
| `3` | 从卫星停泊轨道规划并执行有限点火返航 |
| `F10` | 运行时架构调试器 |
| `M` | 3D 系统地图 |
| `B` | 打开/关闭 VAB 机库（需在飞船内） |
| `CONSOLE` 按钮 / `Backspace` | 右下 `CONTROLS` 旁临时按钮或快捷键打开内置命令面板；输入命令回车执行，`CLOSE` 关闭 |
| `Q` | 任何时候打开殖民地 3D 视图（默认主基地近景）；区块近景时按 `Q` 返回整星球 tile 视角，tile 视角再按 `Q` 关闭 |
| `F7` | 沙盒中在当前火箭/发射场/EVA 附近生成 1 个混合功能区块、8 座功能建筑，直接摆在星球地表 |
| `LOOK L / LOOK R` | 切换鼠标观察键；飞行控制面板、机库顶栏、殖民地面板都有该选项。**默认是右键拖动视角**（左键留给菜单/按钮/放置确认），加 `-CosmLmbLook` 或控制台 `CosmLookButton 1` 可切回左键 |
| 点击殖民地区块 | 只选中区块并显示属性，不自动移动相机；点击 `AIM AT COLONY` 后才进入区块近景 |
| `BACK TO TILES` / `R` | 从区块近景回到整星球 tile 视角并恢复六边形网格 |
| `AIM AT COLONY` | 把相机移动到选中区块的建筑中心近景 |
| `V` | 接管飞船 / 切换飞船相机或地表载具 / 从 EVA 登船 |
| `G` | 请求动力着陆，目标为当前星下点（原 `L` 键） |
| `R` | RCS 总开关（普通飞行中；等价于 SAS 右侧 `RCS` 窗口的 `RCS ON/OFF` 按钮。测绘/舱外登船、地图重新取景、殖民地总览仍用 `R`） |
| `H` / `N` | RCS 平移：前 / 后（局部 +X / −X，按住持续） |
| `K` / `I` | RCS 平移：上 / 下（局部 +Z / −Z，按住持续） |
| `L` / `J` | RCS 平移：右 / 左（局部 +Y / −Y，按住持续） |
| `E` / `Enter` | 安全着陆后或符合条件的在轨飞行中出舱 |
| `F` | 共享世界 EVA 时登回原船 |
| `Y` | 切回基地，原船继续飞行 |
| `Z` | rails / manual |
| `T` | SAS 开关 / 循环；系统地图中同样对 `PreMapPawn` 生效 |
| `Space` | 飞船分级 / EVA 跳跃 |
| `X` | 切断油门 |
| `Ctrl+K` | 创建机动节点 |
| `1` / `7` | 固定月球任务 / 对选定目标自动转移 |
| `Ctrl+U` / `Ctrl+I`、`Ctrl+O` / `Ctrl+P` | 节点顺行/法向 ± |
| `[` / `]` | 选择节点阶段 |
| `PgUp/PgDn` | 节点时间前后 |
| `\` | 执行节点有限点火 |
| `.` / `,` | 时间加速 / 减速 |

完整按键与开发命令见 [Docs/Archive/README-2026-11-26-legacy.md](Docs/Archive/README-2026-11-26-legacy.md)。

---

## 常用启动参数

| 参数 | 作用 |
|---|---|
| `-CosmCareer` | 直达 Foundry-1 进度模式 |
| `-CosmDemoBase` | 启动初始 Demo（日面赤道基地） |
| `-CosmInfiniteFuel` | 调试：燃料每 tick 补满 |
| `-CosmStartBody=Vesper -CosmStartAlt=80` | 单天体快速 QA 探针 |
| `-CosmPlanetTour` | 多星球视觉 QA 巡测 |
| `-CosmFixedLOD=5` | 关闭动态 LOD，强制固定细分等级 |
| `-CosmPqsOnly` | 纯 PQS 近地路径（当前默认行为） |
| `-CosmNoShell` | 隐藏远景球壳，只保留 PQS |
| `-CosmWireframe` | WireframeMaterial 检查几何 |
| `-CosmLandingLog` | 记录触地前后 body-relative/相机/origin 状态 |
| `-CosmOriginLog` | 每秒记录 world/universe origin 与 frame drag |
| `-CosmLoadSlot=<name>` | 启动后读取存档槽 |
| `-CosmModsDir=<目录>` | 指定本地内容包目录 |
| `-CosmSystemId=<星系ID>` | 选择已注册的星系 |
| `-CosmSaveAfter=<sec>` | 运行 N 秒后保存 `quick` 槽 |
| `-CosmVesselLog` | 逐帧记录船只宇宙/世界/相对状态、rails 和油门 |

存档控制台命令：

```text
CosmQuickSave
CosmQuickLoad
CosmSaveSlot <name>
CosmLoadSlot <name>
CosmSaveList
CosmNextVessel
CosmWarpInfo
CosmDemoOverview
```

殖民地控制台命令：

```text
CosmColonyInfo           # 查看瞄准地块的属性/归属
CosmColonyClaim          # 把瞄准地块并入相邻殖民地
CosmColonyScreen         # 等同按 Q 打开独立 3D 殖民地视图
CosmColonyDemo <radius>  # 在瞄准地块建站并向邻接扩张（地图/QA 用）
CosmColonyShowcase        # / F7：在火箭/发射场/EVA 附近生成 1 个混合功能区块，含 8 座功能建筑

### 殖民地建筑摆放

- 只在区块近景摆放；整星球 tile 视角只负责选中区块；
- 选中区块 → `AIM AT COLONY` → 右侧 `BUILD · DISTRICT` 选择建筑；
- 固定目录为 11 种 stock building：指挥中心、太阳能、水厂、矿机、混凝土厂、研究站、生产区、运输仓、机库、发射台、雷达站；
- 鼠标在聚焦区块内移动时显示 ghost；不可建时状态栏给出原因；
- 左键确认并扣除库存，`Esc` 取消；可连续点击继续建造；
- 建筑进入 `UCosmBuildManager` / `UCosmColonySubsystem`，地图与信号系统会看到新建筑。
CosmSignalInfo            # 深空信号：地面站、每艘船的中继路径/余量/数据率/遮挡
CosmSignalRadarDemo       # 在母星放置 3 个雷达站（各自建立殖民地区块）并开启信号连线
CosmSignalLines           # 开关地图内的信号连接线（飞行视图不显示）
CosmSignalSatelliteStress <N> # 生成 N 颗 data-only 全星系卫星，默认 240，上限 50,000
CosmSignalSatelliteClear     # 清理压力测试记录/近场 AVessel
CosmSwarmNear                # QA：在玩家当前位置生成 1 条记录并验证 5 km 内 AVessel 升级
CosmSwarmWarpTest            # 10k 记录 + 地图，依次测试 warp 0–8 的轨道/信号显示
CosmPerfStats                # 输出 FPS、帧时间、记录数和近场 AVessel 数
CosmDemoExperience           # 一次跑完雷达殖民地→区块建造→地图/SAS→120 卫星网络→清理
CosmDevConsole               # 打开/关闭右下角临时控制台面板（等价于 CONSOLE 按钮）
CosmColonyBuild <Id>      # 在已聚焦区块内进入指定 stock building 的摆放模式（QA/demo）
CosmPlaceBuilding Habitat|Solar|WaterExtractor|MetalMine|ConcretePlant|CommandCenter|Mine|ResearchLab|ProductionZone|TransportLauncher|LaunchPad|Hangar|RadarStation
```

---

## VAB 操作

- `B` 进入机库；目录部件可**直接拖入 3D 区域**：
  - 按住目录行拖入机库，绿色 ghost 跟随鼠标；
  - 射线命中部件时，以命中点为接触点吸附到该部件最近的空闲节点；
  - 未命中部件时吸附到光标附近节点；再远则作为橙色/红色自由件放到平台；
  - 也可先点目录部件，再点船体节点或 `TOP` `BOTTOM` `RADIAL` 放置。
- 选中已放置部件后**直接按住拖动**：未点击 X/Y/Z 轴向移动器时，部件及子树在相机平面内跟随鼠标；靠近节点自动吸附，松开即连接；拖到空处则变成红色未连接件。
- 右侧 `SYM` 选择 1/2/3/4/6/8 份；`MODE` 选择 `RADIAL` / `MIRROR X` / `MIRROR Y`。径向对称绕父件轴线均布，镜像对称用于助推器、翼和侧挂设备。
- 选中部件后显示 3D gizmo：
  - 拖动红/绿/蓝轴：沿 X/Y/Z 平移选中部件及其子树；
  - 拖动青色偏航环：绕箭体 Z 轴旋转；
  - `SNAP`：节点吸附 + 中心线/10 cm 网格吸附开关；
  - `FIT`：把选中件及子树吸到 6 m 内最近节点，或回正到箭体中心线。
- 底部 `RELEASE ORDER`：横向拖动分离器/整流罩/降落伞改变释放顺序。分离器会带着其下方整组部件换级；整流罩和降落伞在释放序中显示 `S#` 动作级。
- 未连接到主火箭的部件显示为红色，`INSPECTOR` 显示 `DETACHED`，统计与 `LAUNCH` 会忽略它们。
- `LAUNCH`：在当前发射场生成 **新的** `AVessel`（满燃料、stage 0），原飞船保留原轨道/位置。

---

## 目录结构

```text
CosmFoundry/
  Config/                 # 游戏/引擎/输入/星系定义
  Content/                # 手工内容资产；生成的星球缓存不入库
  Docs/                   # 架构、设计、构建、ADR、模块文档、归档
  Plugins/
    CosmCore/             # 单位、时间、浮动原点、事件总线、架构追踪
    CosmPlanetary/        # 行星数据、地理/气候、地形、全球图、球壳
    CosmOrbital/          # SOI、patched conics、Kepler、Lambert
    CosmVessel/           # 飞船、部件、分级、气动、碎片
    CosmColony/           # 建筑、放置、施工、资源流
    CosmSignal/           # 深空链路、遮挡、天线部件、中继路由
  Scripts/
    Build/                # 本地/CI 构建脚本
    Test/                 # Automation 测试 + 快速启动
    CI/                   # 构建 + 测试流水线入口
  LaunchGame.cmd          # 双击快速启动 / 场景菜单
  Source/
    CosmFoundry/          # 世界编排、玩家控制、地图/HUD、VAB、地表
      Private/Tests/      # Unreal Automation 测试
  Tests/                  # 测试策略与手工验收说明
  CosmFoundry.uproject
```

详细规范见 [Docs/CONVENTIONS.md](Docs/CONVENTIONS.md)。

---

## 文档

- [文档索引](Docs/README.md)
- [PlayerController 拆分方案](Docs/Refactor/PLAYER_CONTROLLER_SPLIT_PLAN.md)
- [火箭操控与部件物理方案](Docs/Refactor/ROCKET_PART_PHYSICS_PLAN.md)
- [性能测试交接](Docs/Performance/HANDOFF.md)
- [性能系统设计](Docs/Performance/SYSTEM_DESIGN.md)
- [架构总览](Docs/ARCHITECTURE.md)
- [重构前后架构](Docs/TARGET_ARCHITECTURE.md)
- [项目模块树](Docs/Modules/README.md)
- [构建与测试](Docs/BUILD_AND_TEST.md)
- [版本管理](Docs/VERSIONING.md)
- [存档与飞船配方格式](Docs/SAVE_AND_CRAFT_FORMATS.md)
- [共享世界地表 EVA](Docs/EVA_Design.md)
- [可扩展飞船群架构](Docs/SCALABLE_VESSEL_SWARM.md)
- [10k 星群当前问题交接](Docs/SWARM_OPEN_ISSUES.md)
- [完整体验 Demo 流程](Docs/DEMO_FLOW.md)
- [本地 Mod 接口](Docs/MOD_INTERFACES.md)
- [游戏行为基线](Tests/Stage0Baseline.md)
- [变更记录](CHANGELOG.md)
- [运行时架构调试器](Docs/RuntimeArchitectureDebugger.md)
- [自动转移与地图修复](Docs/AutoTransferAndMapFixes.md)
- [节点式月球任务](Docs/NodeOnlyLunarMission.md)
- [VAB 设计](Docs/VAB_Design.md)
- [深空信号系统](Docs/SIGNAL_ARCHITECTURE.md)
- [初始 Demo 设计](Docs/INITIAL_DEMO.md)
- [v0.2.0 Release Notes](Docs/RELEASE_NOTES_v0.2.0.md)

---

## 已知限制

1. `ACosmPlayerController` 仍偏大，后续按 Input/Camera、Map、Transfer、NodeBurn、Surface、VAB 拆分。
2. EVA 使用保守的障碍包络，舱内移动待实现。
3. 首条进度任务在 Foundry-1 进行。对接组允许一艘主船连接多艘从船，端口独占。
4. 已覆盖发射台至 Dustmoon 捕获。跨行星转移窗口与多级机动节点仍需扩大验证范围。
5. 低空 PQS 抖动、割裂、地平线裁剪及大气显示衔接仍需专项验证。
6. 统一环境光照、机库 gizmo 后续能力、完整 4K 性能及全流程大气再入仍待完善或验证。
7. 轨道采用 patched conics 单 SOI 二体模型。
8. Steam Workshop 的发布、订阅和下载待接入。
9. manual 以整船积分为主体。单船记录一次局部结构失效，对接状态保留端口。
10. 性能 CI 目前只跑 4 个 Perf API 测试 + `PERF-003`；完整 25 个场景点仍需 nightly/手动执行。
11. VBox 内的 `CosmFoundry-UE58` runner 因 VirtualBox hardening 启动失败，当前 CI 使用同机临时 self-hosted runner；VM runner 修复后再恢复。
12. packaged 600 帧 baseline（`PERF-001`）本轮未重跑；`PERF-000` 是 WorldSmoke，不能替代。
13. `game_thread_ms` / `render_thread_ms` / `gpu_frame_ms` 仍 unavailable；PERF-007 固定 LOD 只到 4/6，PERF-010/011 仍是 smoke/60 s soak。详见 [性能交接文档](Docs/Performance/HANDOFF.md)。

## 版本与分支

- `main`：源码开发基线，合并后的功能见 [Unreleased](CHANGELOG.md#unreleased)。
- `feature/shared-world-eva`：共享世界 EVA、殖民地六边区块、深空信号与卫星网络（已合并到 `main`）。
- `feature/performance-observability`：CosmPerf 性能采集、场景 runner、同机基线与回归比较器（已合并到 `main`）。
- `feature/<topic>`：功能开发。
- `fix/<topic>`：缺陷修复。
- 提交信息遵循 Conventional Commits，见 [Docs/VERSIONING.md](Docs/VERSIONING.md)。

## 注意

- `Content/CosmPlanetAssets/*.cosmplanet` 和 `*.cosmhydro` 是可再生成的烘焙缓存，默认不提交；需要时用 `-CosmRebakePlanets` 重新生成。
- 大型二进制资产（uasset/umap/图片/音频/模型）使用 Git LFS，首次克隆后执行 `git lfs install`。
