# CosmFoundry 架构总览

> 基线：C481。  
> 本文是跨模块地图；具体实现以源码和 ADR 为准。

## 1. 模块与依赖

```text
CosmCore
 ├── CosmPlanetary
 │    └── CosmOrbital
 │         ├── CosmVessel
 │         └── CosmColony
 └──────────────┴──────────────┴── CosmFoundry (Game)
```

| 模块 | 职责 | 关键类型 |
|---|---|---|
| `CosmCore` | 宇宙坐标、时间、浮动原点、事件总线、架构追踪 | `UCosmTimeSubsystem`、`UCosmOriginSubsystem`、`CosmArchTrace` |
| `CosmPlanetary` | 行星数据、地理/气候、地形采样、全球图、球壳、PQS | `UPlanetDefinition`、`UCosmPlanetGeography`、`UCosmTerrainLODComponent` |
| `CosmOrbital` | 天体注册、SOI、Kepler 二体、patched conics | `UCosmOrbitSubsystem`、`CosmKepler` |
| `CosmVessel` | 飞船、部件、分级、燃料、气动、SAS、碎片 | `AVessel`、`UVesselDefinition`、`CosmVesselAssembler` |
| `CosmColony` | 建筑定义、放置、施工、资源流 | `UBuildingDefinition`、`UCosmBuildManager` |
| `CosmFoundry` | 世界编排、玩家控制、地图/HUD、VAB、地表、会话 | `ACosmFoundryGameMode`、`ACosmPlayerController`、`ACosm3DMapPawn` |

扩展契约：其他 Cosm 插件只依赖 `CosmCore` 的类型/子系统；跨系统通信优先走 `UCosmosEventBusSubsystem`。

## 2. 坐标与时间

- **宇宙空间**：双精度米，惯性系，原点在恒星系统质心。
- **UE 世界**：厘米，浮点安全范围约 20 km。
- `UCosmOriginSubsystem`：
  - frame drag：世界跟随当前 SOI 天体，形成行星固定系；
  - origin rebasing：焦点离原点 >20 km 时重定位；
  - 地图/VAB 可临时关闭 rebase 或 frame drag。
- `UCosmTimeSubsystem`：
  - 唯一时间源，preset 1×…100000×；
  - 所有 rails 运动是 `UniverseTime` 的解析函数；
  - 手动飞行/大气内强制 1×；
  - warp safety cap 由控制器按最近天体、接近速度和安全高度计算。

## 3. 轨道与飞船

- 天体在 rails 上，位置/速度由轨道根数解析求解。
- 任意点的重力来自最深 SOI 天体，KSP 式单方向二体。
- `AVessel` 两种模式：
  - rails：轨道根数解析传播，可高倍速；
  - manual：体相对双精度积分，近地/大气/接触使用。
- SOI 切换时以新天体为父体重根；相对新 SOI 双曲且无法表示时切 manual。
- 机动节点：时间 + P/N/R Δv + 预测轨道；节点链支持多阶段。
- 自动转移：LCA 路线拆分（Local/Sibling/ParentReturn），Lambert/相位窗，有限点火，捕获椭圆，圆轨；不直接写飞船状态。

详见 [AutoTransferAndMapFixes.md](AutoTransferAndMapFixes.md) 和 [NodeOnlyLunarMission.md](NodeOnlyLunarMission.md)。

## 4. 行星与地表

四层管线：

```text
UPlanetDefinition
  → Geography / SurfaceProfile
  → UCosmGlobalSurfaceMap（hex/coarse 数据，可烘焙缓存）
  → UCosmPlanetShellComponent（远景球壳）
  → UCosmTerrainLODComponent（PQS）
  → ACosmLocalMapActor（近地 5 m tile + LOD rings + 水文）
```

- `UCosmTerrainSampler` 是未来体素后端的扩展缝。
- `UCosmPlanetGeography` 是行星尺度大陆/海洋/气候的确定性真值。
- 全球图先生成，球壳读取全球图，近地 tile 共享同一套 seed/高度函数。
- 烘焙缓存：`Content/CosmPlanetAssets/*.cosmplanet`、`*.cosmhydro`；默认不入库，可用 `-CosmRebakePlanets` 重建。

## 5. 世界与会话

- 只有一张空地图 `/Engine/Maps/Entry`。
- `ACosmFoundryGameMode` 按 `UCosmSessionSubsystem::bSurfaceMode` 启动太空层或独立地表层。
- 主着陆路径：太空世界内 seamless local tile + EVA。
- 独立地表层仍用于 100 km 地面火箭发射/再入交接。
- `UCosmSessionSubsystem` 只是内存数据桥：着陆记录、时间、手递状态、VAB 配方；不是存档系统。

## 6. UI 与调试

- `ACosmPlayerController`：输入、相机、地图、自动转移、VAB、地表、HUD 的编排者。
- `ACosm3DMapPawn`：缩放 1e-5 的 3D 系统地图，只读轨道子系统。
- `ACosmSystemMapHUD`：2D 轨道/信息覆盖层。
- `SCosmNavBall`：Slate 姿态球。
- 运行时架构调试器：F10；操作调用树 + 调用图 + 反射结构；见 [RuntimeArchitectureDebugger.md](RuntimeArchitectureDebugger.md)。

## 7. 已知架构债务

1. `ACosmPlayerController` 过大，后续按 Input/Camera、Map、Transfer、NodeBurn、Surface、VAB 拆分。
2. 无缝同世界 EVA 与独立地表层并存，需要统一会话模型。
3. 旧调试命令仍包含直接状态写入；自动转移路径已清理，但全项目“无传送”尚未完成。
4. 尚无完整存档/读档。
5. 自动化测试覆盖面仍小，优先补纯函数与无渲染 smoke test。

## 8. 验证基线

- 构建：`.\Scripts\Build\Build.cmd`
- 测试：`.\Scripts\Test\RunTests.cmd`
- 构建日志：`Saved/Logs/Build-*.log`
- 测试报告：`Saved/TestReports/`
- 架构追踪：`Saved/CosmArchitecture.txt`
