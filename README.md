# CosmFoundry

UE 5.8 的 KSP 式航天 + 星球殖民框架。核心模拟（轨道、时间、行星地形、飞船）是 C++，内容与配置尽量数据驱动。

当前基线：**C481**  
运行架构调试器已接入：`F10` 打开，详见 [Docs/RuntimeArchitectureDebugger.md](Docs/RuntimeArchitectureDebugger.md)。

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

### 运行测试

```powershell
.\Scripts\Test\RunTests.cmd
```

测试过滤、无渲染运行和报告输出由脚本处理；报告写入 `Saved/TestReports/`。

### 启动游戏

最方便：双击根目录的 `LaunchGame.cmd`，或桌面快捷方式 `CosmFoundry Test`。会显示场景菜单：

```text
1) Foundry-1 120 km orbit
2) Foundry-1 80 km PQS
3) Fixed LOD 5 (Foundry-1 80 km)
4) Multi-planet tour
5) Vesper 80 km
6) Dustmoon 90 km
7) Ceria 80 km
8) Foundry-1 20 km reentry
9) Auto-transfer smoke (headless)
10) Custom body / altitude
11) Flat sphere (no height)
12) Six faces, one chunk each
13) Unlit vertex color
14) Fixed LOD 5 at 2 km
15) Unlit + flat white color
16) Dynamic PQS at 2 km
17) Unlit + flat white at 2 km
18) Unlit + flat white + no ocean + no shell
19) Wireframe + no ocean + no shell
20) Landing drop + origin/jitter probe
21) Hold 8 km AGL, no shell
22) Hold 22 km AGL, no shell
```

也可以直接指定场景：

```powershell
.\LaunchGame.cmd -Scenario fixed
.\LaunchGame.cmd -Scenario tour
.\LaunchGame.cmd -Scenario vesper
.\LaunchGame.cmd -Scenario reentry
```

脚本会自动选择较新的构建：

```text
E:\uep\CosmFoundry\Binaries\...
C:\uep\CosmFoundry\Binaries\...
```

需要强制使用某个项目时：

```powershell
.\LaunchGame.cmd -Scenario pqs -ProjectFile E:\uep\CosmFoundry\CosmFoundry.uproject
```

等价的手工启动：

```powershell
& "E:\UE\UE_5.8\Engine\Binaries\Win64\UnrealEditor.exe" `
  "$PWD\CosmFoundry.uproject" -game -windowed -ResX=1600 -ResY=900 `
  -nosplash -NoSound -CosmInfiniteFuel
```

## 目录结构

```text
CosmFoundry/
  Config/                 # 游戏/引擎/输入/星系定义
  Content/                # 手工内容资产；生成的星球缓存不入库
  Docs/                   # 架构、设计、构建、ADR、模块文档、归档
  Plugins/
    CosmCore/             # 单位、时间、浮动原点、事件总线、架构追踪
    CosmPlanetary/        # 行星数据、地理/气候、地形、全球图、球壳
    CosmOrbital/          # SOI、patched conics、Kepler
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

## 架构速览

- **双坐标系**：宇宙空间用双精度米；UE 世界用厘米。`UCosmOriginSubsystem` 负责 frame drag 与 origin rebasing。
- **双时间/双运动**：`UCosmTimeSubsystem` 是唯一时间源；天体和 rails 飞船是宇宙时间的解析函数；近地/大气内使用体相对手动积分。
- **行星两层（当前）**：`UPlanetDefinition` → `UCosmPlanetGeography` / `SurfaceProfile` → 全球图/球壳（远景）+ PQS（近景直到地面）。近地 local tile 暂时退出飞行主路径，`-CosmTileSurface` 仅作回滚；EVA 仍使用 local tile 作为临时桥。
- **PQS 视觉/物理分离**：视觉块 `NoCollision`，碰撞块独立隐藏；默认 `CollisionGridRes=0`，两者使用同一高度、同一 LOD 邻居 fanning，保证形状统一。
- **飞船**：`AVessel` 双模式（rails / manual），数据驱动部件、分级、燃料、气动、SAS、再入、碎片。
- **自动转移**：节点链 + 有限点火；出发/中段/Lambert 扫描/捕获椭圆/圆轨；自动路径不使用时间跳转或直接状态写入。
- **调试**：`F10` 运行时架构窗口，显示操作调用树、调用图、反射结构；`CosmArchDump` 输出到 `Saved/CosmArchitecture.txt`。

更完整的模块与数据流说明见 [Docs/ARCHITECTURE.md](Docs/ARCHITECTURE.md)，一级模块状态见 [Docs/Modules/README.md](Docs/Modules/README.md)。

## 输入速查

| 按键 | 功能 |
|---|---|
| `F10` | 运行时架构调试器 |
| `M` | 3D 系统地图 |
| `B` | 打开/关闭 VAB 机库（需在飞船内） |
| `V` | 登上最近飞船 / 切换地表载具 |
| `L` / `E` | 着陆 / 进入地表 EVA |
| `1` / `2` / `3` | 月球转移 / 捕获 / 返回（固定任务） |
| `6` / `7` | 规划转移 / 自动转移到导航目标 |
| `K` | 创建机动节点 |
| `U/I`、`O/P` | 节点顺行/法向 ± |
| `[` / `]` | 选择节点阶段 |
| `PgUp/PgDn` | 节点时间前后 |
| `\` | 执行节点有限点火 |
| `Z` | rails / manual |
| `T` | SAS 开关 / 循环 |
| `Space` | 分级 |
| `X` | 切断油门 |

完整按键与开发命令见 [Docs/Archive/README-2026-11-26-legacy.md](Docs/Archive/README-2026-11-26-legacy.md)。

## VAB 操作

- `B` 进入机库；目录选部件后点击船体节点/`TOP` `BOTTOM` `RADIAL` 吸附放置。
- 选中部件后显示 3D gizmo：
  - 拖动红/绿/蓝轴：沿 X/Y/Z 平移选中部件及其子树；
  - 拖动青色偏航环：绕箭体 Z 轴旋转；
  - `SNAP`：节点吸附 + 中心线/10 cm 网格吸附开关。
- `LAUNCH`：在当前发射场生成**新的** `AVessel`（满燃料、stage 0），原飞船保留原轨道/位置。

## 文档

- [文档索引](Docs/README.md)
- [项目模块树](Docs/Modules/README.md)
- [项目规范](Docs/CONVENTIONS.md)
- [构建与测试](Docs/BUILD_AND_TEST.md)
- [版本管理](Docs/VERSIONING.md)
- [存档与飞船配方格式](Docs/SAVE_AND_CRAFT_FORMATS.md)
- [运行时架构调试器](Docs/RuntimeArchitectureDebugger.md)
- [自动转移与地图修复](Docs/AutoTransferAndMapFixes.md)
- [节点式月球任务](Docs/NodeOnlyLunarMission.md)
- [VAB 设计](Docs/VAB_Design.md)

## 版本与分支

- `main`：可构建、可运行基线。
- `feature/<topic>`：功能开发。
- `fix/<topic>`：缺陷修复。
- 每个可运行里程碑打 tag：`v0.1.0-c481` 形式。
- 提交信息遵循 Conventional Commits，见 [Docs/VERSIONING.md](Docs/VERSIONING.md)。

## 启动参数（近期）

| 参数 | 作用 |
|---|---|
| `-CosmPqsOnly` | 纯 PQS 近地路径；当前已是默认行为，保留兼容 |
| `-CosmTileSurface` | 恢复旧 local tile 接管，仅用于对比/回滚 |
| `-CosmNoSeamless` | 恢复旧的 100 km 关卡加载路径 |
| `-CosmInfiniteFuel` | 调试：燃料每 tick 补满 |
| `-CosmAutoTransferSmoke` | 无渲染自动转移启动 smoke |
| `-CosmPlanetTour` | 多星球视觉 QA：依次在 Foundry-1/Dustmoon/Ceria/Vesper/Ember 入轨并低空投放 |
| `-CosmStartBody=Vesper -CosmStartAlt=80` | 单天体快速 QA 探针 |
| `-CosmFixedLOD=5` | 关闭动态 LOD，六个面强制同一细分等级（QA） |
| `CosmFixedLOD <Level>` | 运行时切换固定 LOD；`-1` 恢复动态 |
| `-CosmFlatTerrain` | 隔离实验 A：高度=0 的纯球面 |
| `-CosmUnlitTerrain` | 隔离实验 D：无光照顶点色 |
| `-CosmFlatColor` | 顶点色全白，排除颜色/水面干扰 |
| `-CosmNoOcean` | 隐藏海洋球，区分蓝色水面与网格空洞 |
| `-CosmNoShell` | 隐藏远景球壳，只保留 PQS |
| `-CosmWireframe` | 使用引擎 WireframeMaterial 检查几何 |
| `-CosmLandingLog` | 记录触地前后 8 s 的 body-relative/相机/origin 状态 |
| `-CosmOriginLog` | 每秒记录 world/universe origin 与 frame drag |
| `-CosmHoldAlt=<km>` | 悬停在离地指定高度，适合检查接缝/接触 |
| `-CosmLookDown` | 初始相机俯视 |
| `-CosmNoSkirts` | 关闭未知边的水平 crack flange，用于对照 |
| `-CosmLoadSlot=<name>` | 启动 5 s 后读取存档槽 |
| `-CosmSaveAfter=<sec>` | QA：运行 N 秒后保存 `quick` 槽 |
| `-CosmCatalogCraft` | QA：8 s 后把当前飞船替换成目录火箭（含 decoupler） |
| `-CosmStageAfter=<sec>` | QA：运行 N 秒后自动按 Space 分级，用于演示分离 |
| `-CosmVesselLog` | QA：逐帧记录船只 universe/world/rel 状态、rails 标志和油门 |
| `-CosmVesselLogEvery` | QA：不做 30 Hz 节流，每帧记录（用于同一帧对比多艘船） |

存档控制台命令（游戏内 `~`）：

```text
CosmQuickSave
CosmQuickLoad
CosmSaveSlot <name>
CosmLoadSlot <name>
CosmSaveList
CosmNextVessel
```

多船 QA：`CosmNextVessel` 按名称顺序切换受控 `AVessel`；系统地图 `M` 会绘制所有船的轨道、标记和名称，面板显示 `VESSELS n`。**LMB 点击飞行器标记** 弹出菜单：`SWITCH CONTROL` / `SET AS TARGET` / `CANCEL`；设为目标后显示红色目标框和 `[TARGET]`，并作为 SAS Target 使用；切换控制才退出地图。菜单结构可直接扩展自动对接等操作。

## 注意

- 行星近地默认使用 PQS；EVA 仍会临时 spawn local tile，迁移计划见 [02 · Planet & Terrain](Docs/Modules/02_PlanetTerrain/STATUS.md)。
- `Content/CosmPlanetAssets/*.cosmplanet` 和 `*.cosmhydro` 是可再生成的烘焙缓存，默认不提交；需要时用 `-CosmRebakePlanets` 重新生成。
- 大型二进制资产（uasset/umap/图片/音频/模型）使用 Git LFS，首次克隆后执行 `git lfs install`。
- 自动转移主路径已去除 `SetUniverseTime` / 直接状态写入；旧调试命令仍保留，使用前请确认目的。

### Warp safety bands (2026-12-02)

- Per-planet `MaxSettledGroundWarpRate` / `MaxAtmosphereWarpRate` / `MaxSpaceWarpRate` / `SafeWarpAltitudeM` (`UPlanetDefinition` and `CosmSystem.json`; Foundry-1 110 km, Ceria 70 km, airless bodies 15-30 km).
- A craft settled on the ground (contact within 5 m, speed <2 m/s, zero throttle) can warp to the body's ground cap (default 1000x); the planet advances while the craft rests in the body frame.
- Above the atmosphere and safe altitude, a controlled manual craft is handed to analytic rails for high warp and returns to manual when warp drops to <=4x. Impact orbits stay at 4x (periapsis guard), and other bodies' safe zones cap warp to prevent tunneling.
- Initial demo: `-CosmDemoBase`; `Y` returns the view to Equator Base while the launched craft keeps flying; `CosmDemoOverview` shows the lit hangar at night; `CosmWarpInfo` logs the current band.

### Sunlit equator base and map occlusion (2026-12-02)

- The initial demo base is no longer fixed at 0,0. `PlaceSunlitEquatorBase()` projects the star direction into the planet's local equatorial plane, then scans the nearest equatorial longitude with land (height above sea), no high peak, and a gentle 500 m footprint. The chosen custom site is reused by the VAB and after launch.
- Map orbit curves are now clipped against solid body spheres in both the 3D debug pass and the 2D HUD fallback; lines behind a planet are hidden, lines in front remain visible. Added 4 occlusion tests (total 28).
