# CosmFoundry

基于 Unreal Engine 5.8 和 C++20 的单机航天模拟与星球殖民框架。

核心模拟（轨道、时间、行星地形、飞船）全部在 C++；内容、星系与星球参数尽量数据驱动。

![Unreal](https://img.shields.io/badge/Unreal-5.8-313131?logo=unrealengine&logoColor=white)
![C++](https://img.shields.io/badge/C%2B%2B-20-00599C?logo=cplusplus&logoColor=white)
[![UE Build and Test](https://github.com/meowbot114514/CosmFoundry/actions/workflows/ue-build.yml/badge.svg?branch=main)](https://github.com/meowbot114514/CosmFoundry/actions/workflows/ue-build.yml)
[![Release](https://img.shields.io/badge/release-v0.2.0-blue)](https://github.com/meowbot114514/CosmFoundry/releases/tag/v0.2.0)
![Demo](https://img.shields.io/badge/initial%20demo-ready-brightgreen)

## 当前状态

`main` 是源码开发基线。当前分支包含共享世界地表 EVA，以及 manual 飞行的湿质心和偏置推力。Windows v0.2.0 发布包对应更早的源码版本。

| 项目 | 状态 |
|---|---|
| 引擎 | Unreal Engine 5.8 / MSVC 14.44 / Windows 10–11 |
| 世界 | `/Engine/Maps/Entry` 共用入口，运行时进入太空或独立地表场景。模拟使用双精度宇宙坐标。 |
| 飞行 | rails 解析推进轨道。manual 使用双精度积分，按在船部件和剩余燃料计算湿质心，支持偏置推力引起的船体转动。 |
| EVA | 共享世界地表出舱、步行、跳跃和登船已实现。太空自由飞行和舱内移动处于设计阶段。 |
| 存档 | 世界存档写入 schema 4，兼容读取 schema 1–3。独立地表火箭支持飞行中保存与重启续飞。 |
| 自动化 | 2026-12-05 构建 `CosmFoundryEditor` 通过。本轮通过三部件质量与推力、默认火箭发射分级、旧存档恢复三项游戏回归。地表 EVA 已通过无渲染与离屏渲染回归，见[飞行测试](Docs/Modules/07_FlightControl/TESTS.md)。 |
| 初始 Demo | `BASE → VAB → LAUNCH → Y 基地视角` 可运行 |
| Release | **v0.2.0**：首个 Windows 可运行包（Development 配置，保留开发版 HUD） |
| 模块文档 | 8 个一级模块 × 5 份文档，CI 校验通过 |

### 近期完成

- 共享世界 EVA 的移动和跳跃由控制器分发。第一人称出舱会显示原船，初始视角朝向原船。
- 太空与独立地表之间交接同一飞船，保留参考天体、历元、位姿、速度、分级和燃料。
- 世界飞控按船推进有限点火和自动转移。回归覆盖从 VAB 发射台起飞、进入 Foundry-1 停泊轨道，再到 Dustmoon 捕获，也验证了换船后原船继续执行转移。
- 本地内容包支持零件、飞船配方、星系和建筑。世界恢复按稳定 ID 和包版本解析引用。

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
CosmFoundry → CosmCore、CosmPlanetary、CosmOrbital、CosmVessel、CosmColony
CosmVessel → CosmCore、CosmOrbital
CosmPlanetary、CosmOrbital、CosmColony → CosmCore
```

| 模块 | 职责 | 关键类型 |
|---|---|---|
| `CosmCore` | 宇宙时间、浮动原点、事件总线、架构追踪 | `UCosmTimeSubsystem`、`UCosmOriginSubsystem` |
| `CosmPlanetary` | 行星定义、地理/气候、地形采样、全球图、球壳、PQS | `UPlanetDefinition`、`UCosmPlanetGeography`、`UCosmTerrainLODComponent` |
| `CosmOrbital` | 天体注册、SOI、Kepler、Lambert、patched conics | `UCosmOrbitSubsystem`、`CosmKepler` |
| `CosmVessel` | 飞船、零件、分级、燃料、气动、SAS、分离、碎片 | `AVessel`、`UVesselDefinition`、`CosmVesselAssembler` |
| `CosmColony` | 建筑定义、放置、施工、殖民地资源骨架 | `UBuildingDefinition`、`UCosmBuildManager` |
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
- 太空场景近地飞行、着陆和地表 EVA 默认共用 PQS。独立地表场景使用局部地形进行兼容飞行与存档恢复。

### 地表 EVA

飞船着陆后，按 `E` 或 `Enter` 在同一个世界生成舱外角色。使用 `WASD` 步行、空格跳跃。按 `F` 或 `V` 登船时，先把控制权和浮动原点焦点交回原船，再回收舱外角色。

出舱和登船的控制交接可复用于未来的太空 EVA 和舱内角色。太空方案包含舱门速度继承，以及按相对距离和速度判定登船。EVA 期间保存时，读档会恢复原船控制。[EVA 设计与验证](Docs/EVA_Design.md)

### 飞船与 VAB

- `AVessel` 支持 rails/manual 双模式、分级、燃料、气动、再入热和 SAS。
- 内置零件目录和 `UCosmPartModule` 提供引擎、油箱等部件参数。manual 按同级油箱容量分配剩余燃料，并用仍连接的部件计算湿质心。飞行 HUD 显示局部 `COM (X, Y, Z)`，单位为米。
- manual 使用当前级的推力和比冲，引擎安装偏移会产生绕湿质心的力矩。[三部件测试样船](Tests/Fixtures/PartPhysics/ThreePartCraft.json)覆盖耗油、质心变化和真空中的实际转动。
- 有匹配分离器时，分级可生成独立子级，继承母船位姿和速度并叠加分离速度。
- VAB 编辑图：放置、删除、复制、旋转、对称、自动分级；
- 3D gizmo：X/Y/Z 平移 + 偏航环；`SNAP` 节点/中心线/10 cm 网格；
- `LAUNCH` 在发射台生成新的满燃料 `AVessel`，原船保留。

### 地图

- `ACosm3DMapPawn`：缩放约 `1e-5` 的 3D 系统地图；
- `ACosmSystemMapHUD`：2D 轨道线、信息面板、时间徽章；
- 所有飞行器轨道/标记，点击弹出：
  - `SWITCH CONTROL`
  - `SET AS TARGET`
  - `CANCEL`
- 轨道线遮挡：
  - 3D 线先对天体球做线段裁剪；
  - 2D HUD fallback 使用同一套 ray-sphere 深度测试；
  - 星球背后的轨道段不会画到圆面上。

### 存档

世界存档写入 schema 4，兼容 schema 1–3。VAB JSON 配方继续使用 schema 1。

- 太空存档记录宇宙时间、星系、内容包版本、天体轨道以及飞船和建筑。飞船状态包含实例 GUID、参考天体、历元、位姿、速度、分级、燃料和装配。
- 独立地表存档可恢复同一枚火箭的切平面位姿、速度、姿态、油门、分级、燃料和控制权。
- 读档先验证内容包与实体引用。地表读档在切换世界前验证着陆天体，发现无效天体引用时保留当前世界。写档经同目录临时文件替换目标槽。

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
```

报告写入 `Saved/TestReports/`。地表跨进程存档、渲染地图和 Win64 成品包有独立验证步骤，见 [玩法基线](Tests/Stage0Baseline.md)。

### 启动

```powershell
.\LaunchGame.cmd
```

场景菜单包括轨道、PQS、固定 LOD、多星球巡测、再入、着陆探针和初始 Demo。

源码更新后用 `LaunchGame.cmd -Scenario normal -BuildFirst` 构建并启动当前代码。

也可以直接指定：

```powershell
.\LaunchGame.cmd -Scenario demo
.\LaunchGame.cmd -Scenario normal
.\LaunchGame.cmd -Scenario pqs
.\LaunchGame.cmd -Scenario tour
.\LaunchGame.cmd -Scenario reentry
```

等价手工启动：

```powershell
& (Join-Path $env:UE_5_8_ROOT 'Engine\Binaries\Win64\UnrealEditor.exe') `
  "$PWD\CosmFoundry.uproject" -game -windowed -ResX=1600 -ResY=900 `
  -nosplash -NoSound -CosmInfiniteFuel -CosmDemoBase
```

---

## 按键速查

| 按键 | 功能 |
|---|---|
| `F10` | 运行时架构调试器 |
| `M` | 3D 系统地图 |
| `B` | 打开/关闭 VAB 机库（需在飞船内） |
| `V` | 接管飞船 / 切换飞船相机或地表载具 / 从 EVA 登船 |
| `L` | 近表面辅助着陆并进入地表 EVA |
| `E` / `Enter` | 着陆后出舱 |
| `F` | 共享世界 EVA 时登回原船 |
| `Y` | Demo：把视角切回赤道基地 |
| `Z` | rails / manual |
| `T` | SAS 开关 / 循环 |
| `Space` | 飞船分级 / EVA 跳跃 |
| `X` | 切断油门 |
| `K` | 创建机动节点 |
| `1` / `7` | 固定月球任务 / 对选定目标自动转移 |
| `U/I`、`O/P` | 节点顺行/法向 ± |
| `[` / `]` | 选择节点阶段 |
| `PgUp/PgDn` | 节点时间前后 |
| `\` | 执行节点有限点火 |
| `.` / `,` | 时间加速 / 减速 |

完整按键与开发命令见 [Docs/Archive/README-2026-11-26-legacy.md](Docs/Archive/README-2026-11-26-legacy.md)。

---

## 常用启动参数

| 参数 | 作用 |
|---|---|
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

---

## VAB 操作

- `B` 进入机库；目录选部件后点击船体节点/`TOP` `BOTTOM` `RADIAL` 吸附放置。
- 选中部件后显示 3D gizmo：
  - 拖动红/绿/蓝轴：沿 X/Y/Z 平移选中部件及其子树；
  - 拖动青色偏航环：绕箭体 Z 轴旋转；
  - `SNAP`：节点吸附 + 中心线/10 cm 网格吸附开关。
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
- [架构总览](Docs/ARCHITECTURE.md)
- [重构前后架构](Docs/TARGET_ARCHITECTURE.md)
- [项目模块树](Docs/Modules/README.md)
- [构建与测试](Docs/BUILD_AND_TEST.md)
- [版本管理](Docs/VERSIONING.md)
- [存档与飞船配方格式](Docs/SAVE_AND_CRAFT_FORMATS.md)
- [共享世界地表 EVA](Docs/EVA_Design.md)
- [本地 Mod 接口](Docs/MOD_INTERFACES.md)
- [游戏行为基线](Tests/Stage0Baseline.md)
- [变更记录](CHANGELOG.md)
- [运行时架构调试器](Docs/RuntimeArchitectureDebugger.md)
- [自动转移与地图修复](Docs/AutoTransferAndMapFixes.md)
- [节点式月球任务](Docs/NodeOnlyLunarMission.md)
- [VAB 设计](Docs/VAB_Design.md)
- [初始 Demo 设计](Docs/INITIAL_DEMO.md)
- [v0.2.0 Release Notes](Docs/RELEASE_NOTES_v0.2.0.md)

---

## 已知限制

1. `ACosmPlayerController` 仍偏大，后续按 Input/Camera、Map、Transfer、NodeBurn、Surface、VAB 拆分。
2. 地表 EVA 使用行星高度采样。船体和基地障碍物碰撞、舱门交互、太空自由飞行和舱内移动待实现。
3. 殖民地、任务和完整资源网络仍是骨架；EC/资源流未入档。
4. 已覆盖发射台至 Dustmoon 捕获。跨行星转移窗口与多级机动节点仍需扩大验证范围。
5. 低空 PQS 抖动、割裂、地平线裁剪及大气显示衔接仍需专项验证。
6. 统一环境光照、机库 gizmo 后续能力、完整 4K 性能及全流程大气再入仍待完善或验证。
7. 轨道采用 patched conics 单 SOI 二体模型。
8. Steam Workshop 的发布、订阅和下载待接入。
9. manual 以整船积分为主体。逐件独立运动、接头约束和局部断裂待接入。

## 版本与分支

- `main`：源码开发基线，合并后的功能见 [Unreleased](CHANGELOG.md#unreleased)。
- `feature/<topic>`：功能开发。
- `fix/<topic>`：缺陷修复。
- 提交信息遵循 Conventional Commits，见 [Docs/VERSIONING.md](Docs/VERSIONING.md)。

## 注意

- `Content/CosmPlanetAssets/*.cosmplanet` 和 `*.cosmhydro` 是可再生成的烘焙缓存，默认不提交；需要时用 `-CosmRebakePlanets` 重新生成。
- 大型二进制资产（uasset/umap/图片/音频/模型）使用 Git LFS，首次克隆后执行 `git lfs install`。
