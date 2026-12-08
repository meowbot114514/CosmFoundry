# CosmFoundry 架构总览

从 `v0.2.0` 演进后的模块职责、运行路径和验收见下文。重构前后的对应关系见 [架构对照](TARGET_ARCHITECTURE.md)。

## 1. 模块与依赖

```text
CosmFoundry → CosmCore、CosmOrbital、CosmPlanetary、CosmVessel、CosmColony、CosmSignal
CosmVessel → CosmCore、CosmOrbital
CosmSignal → CosmCore、CosmOrbital、CosmVessel
CosmOrbital、CosmPlanetary、CosmColony → CosmCore
```

| 模块 | 职责 | 关键类型 |
|---|---|---|
| `CosmCore` | 宇宙坐标、时间、浮动原点、事件总线、架构追踪 | `UCosmTimeSubsystem`、`UCosmOriginSubsystem`、`CosmArchTrace` |
| `CosmPlanetary` | 行星数据、地理/气候、地形采样、全球图、球壳、PQS | `UPlanetDefinition`、`UCosmPlanetGeography`、`UCosmTerrainLODComponent` |
| `CosmOrbital` | 天体注册、带时刻的星历、SOI、Kepler 二体和拼接圆锥曲线 | `UCosmOrbitSubsystem`、`CosmKepler` |
| `CosmVessel` | 飞船、部件、分级、燃料、气动、SAS、手动积分与解析轨道推进 | `AVessel`、`UVesselDefinition`、`CosmVesselAssembler` |
| `CosmColony` | 建筑定义、地表放置规则、实时时间施工和资源流 | `UBuildingDefinition`、`UCosmBuildManager` |
| `CosmSignal` | 深空链路预算、星球遮挡、多频段天线、中继路由 | `FCosmAntennaSpec`、`CosmSignal::EvaluateLink`、`UCosmSignalSubsystem` |
| `CosmFoundry` | 世界组装、场景同步、按船飞控、玩家交互、内容目录、会话与存档 | `ACosmFoundryGameMode`、`UCosmPlanetSceneSubsystem`、`UCosmFlightControlSubsystem`、`UCosmContentCatalog`、`UCosmSaveSubsystem` |

游戏模块把轨道和地形的值数据传给各域。`UCosmosEventBusSubsystem` 用于发布建造等通知。Mod 定义与稳定 ID 由会话内容目录统一解析。参见 [Mod 接口清单](MOD_INTERFACES.md)。

## 2. 坐标与时间

- **宇宙空间**：双精度米，惯性系，原点在恒星系统质心。
- **UE 世界**：厘米，浮点安全范围约 20 km。
- `UCosmOriginSubsystem`：
  - frame drag：世界跟随当前 SOI 天体，形成行星固定系；
  - origin rebasing：焦点离原点 >20 km 时重定位；
  - 地图/VAB 可临时关闭 rebase 或 frame drag。
- `UCosmTimeSubsystem`：
  - 唯一时间源，preset 1×…100000×；
  - `FCosmSimulationStep` 记录每次推进的首尾时刻和有效倍率，供星历与飞控读取；
  - 所有 rails 运动是 `UniverseTime` 的解析函数；
  - 控制器按当前飞船的地表、高度、速度和天体安全区计算环境倍率上限；
  - 世界飞控为全部运行中的自动转移计算点火与 SOI 接近的倍率上限。时钟取玩家请求及各上限中的最小值。

## 3. 轨道与飞船

- 天体在 rails 上，位置/速度由轨道根数解析求解。
- 任意点的重力来自最深 SOI 天体，KSP 式单方向二体。
- `AVessel` 两种模式：
  - rails：轨道根数解析传播，可高倍速；
  - manual：体相对双精度积分，近地/大气/接触使用。
- SOI 切换时以新天体为父体重根；相对新 SOI 双曲且无法表示时切 manual。
- 机动节点携带宇宙时刻、P/N/R Δv 和预测轨道。世界飞控子系统按飞船保存并推进点火和自动转移。
- `CosmTransferPlanner` 根据轨道和天体层级计算路线、节点与窗口。世界飞控接续出发点火、巡航修正、目标 SOI 进入、捕获与圆化。换船时，原船继续执行任务，游戏时钟的主动倍率请求交给当前受控飞船。

详见 [AutoTransferAndMapFixes.md](AutoTransferAndMapFixes.md) 和 [NodeOnlyLunarMission.md](NodeOnlyLunarMission.md)。

## 4. 行星与地表

当前飞行主路径是两层：

```text
UPlanetDefinition
  → Geography / SurfaceProfile
  → UCosmGlobalSurfaceMap（hex/coarse 数据，可烘焙缓存）
  → UCosmPlanetShellComponent（远景球壳 / 流式兜底）
  → UCosmTerrainLODComponent（PQS，从轨道直到地面）
```

- `UCosmTerrainSampler` 是未来体素后端的扩展缝。
- `UCosmPlanetGeography` 是行星尺度大陆/海洋/气候的确定性真值。
- 全球图先生成，球壳读取全球图，PQS 共享同一套 seed/高度函数。
- PQS 默认 `CollisionGridRes=0`：视觉与碰撞使用同一 `GridRes`、同一邻居 fanning；碰撞是独立组件但几何统一。
- 球壳/PQS 交接使用覆盖率去抖（0.35 s 进入、0.50 s 丢失宽限），避免流式单帧空洞来回切换造成地表亮度闪烁；实时 `SkyLight` 不再每帧 `RecaptureSky`，银河环境光在 0.32–0.78 空间可见度间平滑过渡。
- 近地 local tile 暂时退出飞行/着陆主路径；`-CosmTileSurface` 可恢复旧路径。
- `ACosmLocalMapActor` 提供 EVA、基地及独立地表层所需的局部地表，并负责飞行快照与切平面坐标之间的变换。
- 烘焙缓存：`Content/CosmPlanetAssets/*.cosmplanet`、`*.cosmhydro`；默认不入库，可用 `-CosmRebakePlanets` 重建。

详见 [02 · Planet & Terrain](Modules/02_PlanetTerrain/DESIGN.md)。

## 5. 世界与会话

- 只有一张空地图 `/Engine/Maps/Entry`。
- `ACosmFoundryGameMode` 按 `UCosmSessionSubsystem::bSurfaceMode` 启动太空层或独立地表层。
- 主着陆路径：太空世界内 seamless local tile + EVA。
- 独立地表层仍用于 100 km 地面火箭发射/再入交接。
- `UCosmSessionSubsystem` 交接稳定天体名、飞船 GUID、历元、天体相对位姿和速度、分级、燃料及装配数据。
- `UCosmSaveSubsystem` 负责文件持久化，先检查包版本与实体引用，再恢复世界。独立地表读档会加载存档中的着陆点并恢复飞行中的火箭。世界存档写入 schema 4，支持读取 schema 1、2 和 3。参见 [存档与配方格式](SAVE_AND_CRAFT_FORMATS.md)。

## 6. UI 与调试

- `ACosmPlayerController` 处理玩家输入、Pawn 占有、地图、相机、任务入口和界面。地图、HUD、控制台沿用原来的查询与指令入口。
- `ACosm3DMapPawn`：缩放 1e-5 的 3D 系统地图，只读轨道子系统。
- `ACosmSystemMapHUD`：2D 轨道/信息覆盖层。
- `SCosmNavBall`：Slate 姿态球。
- 运行时架构调试器：F10；操作调用树 + 调用图 + 反射结构；见 [RuntimeArchitectureDebugger.md](RuntimeArchitectureDebugger.md)。

## 7. 已知架构债务

1. 玩家控制器内还保留固定演示任务的编排。
2. 同世界 EVA 使用局部地表。PQS 的跨立方体面拼接使用裙边。
3. 全局资源与电力网络、PartModule 生命周期仍待完整实现。

模块状态与任务见 [项目模块树](Modules/README.md)。

## 8. 验证基线

- 构建：`.\Scripts\Build\Build.cmd`
- 测试：`.\Scripts\Test\RunTests.cmd`
- 玩法与成品包验收见 [游戏行为基线](../Tests/Stage0Baseline.md)。
- 构建日志：`Saved/Logs/Build-*.log`
- 测试报告：`Saved/TestReports/`
- 架构追踪：`Saved/CosmArchitecture.txt`
