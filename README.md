# CosmFoundry 临时名字

UE 5.8 C++ 实现的航天模拟 + 星球殖民框架。

核心模拟（轨道、时间、行星地形、飞船）全部在 C++；内容、星系与星球参数尽量数据驱动。

![Unreal](https://img.shields.io/badge/Unreal-5.8-313131?logo=unrealengine&logoColor=white)
![C++](https://img.shields.io/badge/C%2B%2B-20-00599C?logo=cplusplus&logoColor=white)
![Tests](https://img.shields.io/badge/tests-31%20editor%20%2F%2023%20packaged-brightgreen)
![Release](https://img.shields.io/badge/release-v0.2.0-blue)
![Demo](https://img.shields.io/badge/initial%20demo-ready-brightgreen)

## 当前状态

早期基础玩法构建版本；`main` 已完成世界模拟、飞控、内容加载与存档重构，尚未发布新版本。

| 项目 | 状态 |
|---|---|
| 引擎 | Unreal Engine 5.8 / MSVC 14.44 / Windows 10–11 |
| 主世界 | `/Engine/Maps/Entry` 单世界 + 双精度宇宙坐标 |
| 存档 | schema 4（兼容 1/2/3 世界存档与 schema 1 配方）；独立地表火箭飞行中存档、跨进程续飞 |
| 自动化 | 编辑器 31 项 + Win64 成品包 23 项（14 玩法基线 / 3 飞行回归 / 地图换船 / 3 Mod / 2 地表存档） |
| 初始 Demo | `BASE → VAB → LAUNCH → Y 基地视角` 可运行 |
| 当前代码 | `main` @ `17ef895`：已合并 PR #2、PR #1 重构，尚未打新 tag |
| Release | **v0.2.0**（tag @ `9abea45`）：重构前基线，首个 Windows 可运行包（Development 配置，保留开发版 HUD） |
| 模块文档 | 8 个一级模块 × 5 份文档 + `AGENTS.md` + `Tests/Stage0Baseline.md`，CI 校验通过 |

近期完成：

- 按星球配置时间加速区间，地面/太空可到 **1000×**；
- 高 warp 自动 rails、近地点再入保护和跨天体安全区；
- 赤道主基地改为 **日面赤道陆地自动选点**，不再落在海洋；
- 基地机库 body-relative 锚定 + 夜间泛光/洗墙/信标灯；
- 系统地图轨道线与星球球体之间做深度裁剪；
- 多飞行器存档、地图切换控制、VAB 3D gizmo 与节点吸附；
- 世界模拟步进 `FCosmSimulationStep` + 按历元求星历/SOI，换船后原船继续完成转移与捕获；
- 存档 schema 4、本地 Mod/内容目录（`UCosmContentCatalog`）与连续飞行回归（VAB → Foundry-1 停泊轨道 → Dustmoon 捕获）。

目前未解决问题:

- Steam 创意工坊的发布、订阅与下载尚未接入（当前 Mod 从本地目录加载）；
- 30km以下的近地面PQS视觉层已有多项针对性修复，仍需专项复测；
- 统一环境光照系统未完成
- 机库编辑系统gizmo操作未完成
- 多级机动节点未完全验证
- 行星大气环境显示衔接未处理
---

## 下载 / Release v0.2.0

> **注意**：该 zip 对应 tag `v0.2.0`（commit `9abea45`），是重构前基线；当前 `main`（`17ef895`，含 PR #2 + PR #1）的 schema 4、世界飞控和 Mod 等改动尚未打进新的 Release。

首个可运行 Windows 包（Development 配置，保留开发版 HUD）：

```text
Release 资产：CosmFoundry-v0.2.0-Win64.zip（约 714 MB）
SHA256：见 Release 资产 `CosmFoundry-v0.2.0-Win64.sha256`
Release 页面：https://github.com/meowbot114514/CosmFoundry/releases/tag/v0.2.0
```

> GitHub 自动生成的 `Source code (zip)` / `Source code (tar.gz)` 只是仓库源码，不是可运行游戏包。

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

首发 Release 暂时使用 **Development 配置**打包，以保留开发期参数 HUD（`SKY` / `ORBIT` / `VESSEL` / `TERRAIN` / `FPS`）和与编辑器一致的材质/光照行为；后续参数 HUD 改为 Canvas/Slate 自绘后再切回 Shipping。

> 首次运行可能弹出 Windows 防火墙提示；单机模式选择“允许”或“取消”都可以。未签名 exe 可能触发 SmartScreen，选择“更多信息 → 仍要运行”。

发布说明：[Docs/RELEASE_NOTES_v0.2.0.md](Docs/RELEASE_NOTES_v0.2.0.md)

## 核心架构

```text
CosmCore
 ├── CosmPlanetary
 │    └── CosmOrbital
 │         ├── CosmVessel
 │         └── CosmColony
 └── CosmFoundry（Game 层，依赖以上所有插件）
```

| 模块 | 职责 | 关键类型 |
|---|---|---|
| `CosmCore` | 宇宙时间、浮动原点、事件总线、架构追踪 | `UCosmTimeSubsystem`、`UCosmOriginSubsystem` |
| `CosmPlanetary` | 行星定义、地理/气候、地形采样、全球图、球壳、PQS | `UPlanetDefinition`、`UCosmPlanetGeography`、`UCosmTerrainLODComponent` |
| `CosmOrbital` | 天体注册、SOI、Kepler、Lambert、patched conics | `UCosmOrbitSubsystem`、`CosmKepler` |
| `CosmVessel` | 飞船、零件、分级、燃料、气动、SAS、分离、碎片 | `AVessel`、`UVesselDefinition`、`CosmVesselAssembler` |
| `CosmColony` | 建筑定义、放置、施工、殖民地资源骨架 | `UBuildingDefinition`、`UCosmBuildManager` |
| `CosmFoundry` | 世界编排、玩家控制器、地图/HUD、VAB、地表、Demo | `ACosmFoundryGameMode`、`ACosmPlayerController`、`ACosm3DMapPawn` |

插件不得反向依赖 Game 层；跨系统通信优先走 `UCosmosEventBusSubsystem` 和 `CosmCore` 中的稳定类型。

### 坐标模型

- **宇宙空间**：双精度米，惯性系，原点在恒星系统质心。
- **UE 世界**：厘米，只在焦点附近保持浮点精度。
- `UCosmOriginSubsystem` 负责：
  - **frame drag**：世界跟随当前 SOI 天体；
  - **origin rebasing**：焦点离原点过远时整体重定位；
  - 地图/VAB 可临时关闭 rebase 或 frame drag。
- 飞船、机库和基地都使用 **body-relative 状态**，行星在 rails 上运动时不会被留在宇宙空间。

### 时间与运动

- `UCosmTimeSubsystem` 是唯一时间源，`UniverseTime` 驱动所有解析轨道。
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
- 同 LOD / 跨面接缝 fanning；
- 视觉与碰撞共用 `GridRes`、邻居拓扑和 fanning；
- LOD 滞回、显示叶集合、异步邻居边重建；
- 海洋球、海岸颜色、气候/生物群系；
- 低空默认 PQS-only，local tile 仅 EVA/VAB 使用。

### 飞船与 VAB

- `AVessel`：rails/manual 双模式、分级、燃料、气动、再入热、SAS；
- 零件 catalog + `UCosmPartModule` engine/tank 聚合；
- 分离器子图克隆为独立 `AVessel`，继承状态/速度/冲量；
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

存档 schema 4 持久化（兼容 schema 1/2/3 世界存档与 schema 1 VAB 配方）：

- 宇宙时间、活动星系与内容包；
- 所有天体轨道根数；
- 所有独立 `AVessel`：
  - 宇宙位置/速度、参考天体与历元；
  - rails/manual；
  - 级数、每级燃料；
  - 零件表、PartStates、DecouplerLinks、姿态与控制归属；
- 独立地表火箭可在飞行中保存，并从新进程恢复同一枚火箭（切平面位姿/速度、油门、分级、燃料、装配）；
- VAB 配置；
- landing / handoff / session。

读档先解析星系、包依赖与实体引用；缺包或引用无效时报错并保留当前世界。先写同目录临时文件，成功后再替换目标槽。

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

- Unreal Engine 5.8（默认路径 `E:\UE\UE_5.8`，可用 `UE_5_8_ROOT` 覆盖）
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
```

报告写入 `Saved/TestReports/`。

### 启动

```powershell
.\LaunchGame.cmd
```

场景菜单包括轨道、PQS、固定 LOD、多星球巡测、再入、着陆探针和初始 Demo。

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
& "E:\UE\UE_5.8\Engine\Binaries\Win64\UnrealEditor.exe" `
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
| `V` | 登上最近飞船 / 切换地表载具 |
| `L` / `E` | 着陆 / 进入地表 EVA |
| `Y` | Demo：把视角切回赤道基地 |
| `Z` | rails / manual |
| `T` | SAS 开关 / 循环 |
| `Space` | 分级 |
| `X` | 切断油门 |
| `K` | 创建机动节点 |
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
- [项目模块树](Docs/Modules/README.md)
- [构建与测试](Docs/BUILD_AND_TEST.md)
- [版本管理](Docs/VERSIONING.md)
- [存档与飞船配方格式](Docs/SAVE_AND_CRAFT_FORMATS.md)
- [运行时架构调试器](Docs/RuntimeArchitectureDebugger.md)
- [自动转移与地图修复](Docs/AutoTransferAndMapFixes.md)
- [节点式月球任务](Docs/NodeOnlyLunarMission.md)
- [VAB 设计](Docs/VAB_Design.md)
- [初始 Demo 设计](Docs/INITIAL_DEMO.md)
- [v0.2.0 Release Notes](Docs/RELEASE_NOTES_v0.2.0.md)
- [AGENTS.md](AGENTS.md)
- [游戏行为基线（含复现命令）](Tests/Stage0Baseline.md)

---

## 已知限制

1. `ACosmPlayerController` 仍偏大，后续按 Input/Camera、Map、Transfer、NodeBurn、Surface、VAB 拆分。
2. EVA 仍使用 local tile 临时桥，尚未完全迁移到 PQS。
3. 殖民地、任务和完整资源网络仍是骨架；EC/资源流未入档。
4. 自动转移与连续飞行已在成品包回归；跨天体转移规划仍有边界场景待验证。
5. 低空 horizon culling 仍受 focus→universe 坐标一致性限制。
6. 完整 4K 性能和全流程大气再入回归尚未系统验证。
7. 物理仍是 patched conics 单 SOI 二体，没有 n-body/拉格朗日点。

## 版本与分支

- `main`：可构建、可运行基线，当前 @ `17ef895`（PR #2 + PR #1 重构后），尚未打新 tag。
- `v0.2.0`：tag @ `9abea45`，可下载 zip 为重构前基线。
- `feature/<topic>`：功能开发。
- `fix/<topic>`：缺陷修复。
- 提交信息遵循 Conventional Commits，见 [Docs/VERSIONING.md](Docs/VERSIONING.md)。

## 注意

- 行星近地默认使用 PQS；EVA 仍会临时 spawn local tile。
- `Content/CosmPlanetAssets/*.cosmplanet` 和 `*.cosmhydro` 是可再生成的烘焙缓存，默认不提交；需要时用 `-CosmRebakePlanets` 重新生成。
- 大型二进制资产（uasset/umap/图片/音频/模型）使用 Git LFS，首次克隆后执行 `git lfs install`。
- 自动转移主路径已去除 `SetUniverseTime` / 直接状态写入；旧调试命令仍保留，使用前请确认目的。
