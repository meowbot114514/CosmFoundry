# CosmFoundry 项目模块树

> [阶段进度、验证记录与合入清单](../PROGRESS.md) · 2027-01-01
> 本文是一级模块的唯一索引。每个模块固定维护五份文档：需求、技术设计、开发任务、测试用例、当前进度。

## 1. 模块树

```text
CosmFoundry
├── 01 Core Framework
│   ├── Universe Time
│   ├── Origin / Floating Origin
│   ├── Event Bus
│   ├── Session / Scene Handoff
│   └── Save / Load
├── 02 Planet & Terrain
│   ├── Cube Sphere
│   ├── PQS / Quadtree
│   ├── LOD / Neighbour Stitching
│   ├── Terrain Sampling / Geography
│   ├── Shell / Ocean
│   └── Collision Terrain
├── 03 Part System
│   ├── Part Definition
│   ├── Part Catalog
│   ├── Part Module / Lifecycle
│   └── Part Data Schema
├── 04 Assembly System
│   ├── Attach Graph
│   ├── Symmetry
│   ├── Staging
│   ├── Validation
│   └── Craft Save / Load
├── 05 Physics & Simulation
│   ├── Celestial Bodies / SOI
│   ├── Kepler / Patched Conics
│   ├── Rails / Manual Flight
│   ├── Aerodynamics / Reentry
│   └── Maneuver Nodes / Finite Burns
├── 06 Resource System
│   ├── Propellant
│   ├── Electric Charge
│   ├── Resource Containers
│   ├── Flow / Consumption
│   └── Colony Networks
├── 07 Flight & Control
│   ├── Input / Camera
│   ├── Throttle / Staging
│   ├── SAS / Attitude
│   ├── NavBall / HUD
│   ├── Map View
│   └── Surface Vehicles
├── 08 Agent & Evaluation
│   ├── Observation
│   ├── Action
│   ├── Task / Mission
│   ├── Scoring
│   ├── Replay
│   └── Headless Evaluation
└── 09 Signal System
    ├── Link Budget
    ├── Deep-Space Attenuation
    ├── Planet Occlusion
    ├── Relay Routing
    └── Antenna Parts
```

## 2. 代码落点

当前仓库没有为 8 个概念模块各建一个插件。下表是“目标模块 → 现有代码”的映射，新增代码应优先收敛到目标模块，而不是继续堆进 `ACosmPlayerController`。

| 一级模块 | 当前主要落点 | 目标形态 |
|---|---|---|
| 01 Core Framework | `Plugins/CosmCore`、`UCosmSessionSubsystem`、`ACosmFoundryGameMode` | `CosmCore` + `CosmSession` |
| 02 Planet & Terrain | `Plugins/CosmPlanetary` | `CosmPlanetary` |
| 03 Part System | `CosmVesselTypes.h`、`UCosmNoiseTerrainSampler` 之外的 `UPartDefinition`、`CosmVesselPartCatalog` | `CosmParts`（可从 CosmVessel 拆出） |
| 04 Assembly System | `CosmVesselAssembler`、`UCosmVabSubsystem`、`ACosmVabHangar`、`SCosmVabScreen` | `CosmAssembly` + `CosmVab`（游戏层） |
| 05 Physics & Simulation | `Plugins/CosmOrbital`、`AVessel`、`CosmVesselAero` | `CosmOrbital` + `CosmSimulation` |
| 06 Resource System | `AVessel::FuelKg` / `StageFuelKg`、`CosmColonyTypes` 的 `BuildCost` / `ProductionPerSec` | `CosmResources` |
| 07 Flight & Control | `AVessel` 控制/SAS、`ACosmPlayerController`、`SCosmNavBall`、`ACosm3DMapPawn` | `CosmFlight` + 游戏层 UI |
| 08 Agent & Evaluation | 仅 `ACosmPlayerController` 的 `Mission*` 固定流程 | `CosmAgent` + `CosmEval` |
| 09 Signal System | `Plugins/CosmSignal`、`UPartDefinition::Antenna`、`CosmSignalInfo` | `CosmSignal` |

### 依赖方向

```text
CosmCore
├── CosmPlanetary
│   └── CosmOrbital
│       ├── CosmVessel
│       │   └── CosmSignal
│       └── CosmColony
└── CosmResources（目标）
    ├── CosmParts（目标）
    └── CosmAssembly（目标）

CosmFoundry (Game)
  └── 依赖以上所有插件；插件不得反向依赖 Game。
```

规则：

1. 纯数学/坐标/时间/资源容器放在插件，不放在 Game。
2. 跨模块通信优先 `UCosmosEventBusSubsystem` 或 `CosmCore` 中的稳定类型。
3. 新增一级模块前先加目录、接口和这五份文档，再写实现。
4. 不允许 `CosmPlanetary` 依赖 `CosmVessel`，也不允许任何插件依赖 `CosmFoundry`。

## 3. 状态总览

实现与验收分开记录。各模块的早期估算保留在对应阶段记录中。

| 模块 | 工作区能力 | 待验收或开发 |
|---|---|---|
| [01 核心框架](01_CoreFramework/STATUS.md) | 世界存档 schema 7，兼容读取 1–6。浮动原点、变速与多船状态已有回归记录。 | 用旧档跨场景验证船只、站点和运输任务恢复。 |
| [02 星球与地形](02_PlanetTerrain/STATUS.md) | PQS 地形、Planet Painter 导入、生态水文场与按星球种子选样的植被已接入。 | 复查跨种子植被分布和旋转地表着陆。 |
| [03 部件](03_PartSystem/STATUS.md) | F-35A 与 F/A-18D 已有目录、气动和部件测试。模型检查覆盖 85 个 GLB 部件。 | 逐项核对新资产依赖、凸包轮廓、活动面和打包加载。 |
| [04 机库与装配](04_AssemblySystem/STATUS.md) | 三列模型预览、节点吸附、自由拖移、整流罩绘制和相机操作已有实现。 | 复查分级后重建、发动机显示和首次打开机库的停顿。 |
| [05 物理模拟](05_PhysicsSimulation/STATUS.md) | 轨道传播、局部来流、热传导与烧蚀已接入。F/A-18D 高迎角失速和力矩记录有专项回归。 | 近地接管、四腿支撑、甲板稳定和再起飞已过无渲染回归，待多帧率实机复验。 |
| [06 资源与殖民地](06_ResourceSystem/STATUS.md) | 推进剂、电量、RCS 消耗、对接调拨、殖民地生产与工业生涯已接入。 | 地月工业全流程需贯通存读档、本地制造、再次发射和成品验收。 |
| [07 飞控与地图](07_FlightControl/STATUS.md) | 地图交互、SAS/RCS、机动和 D01 连续交会已接入。三种起点均有自动对接记录；自动转移有限点火按发动机 Δv 计量（`PadToDustmoon`、`BackgroundTransferAfterSwitch`、`InterplanetaryWindow` 通过）；D01 上面级换用 Vesta 后双发射锁定余量 3,790.82 kg；RCS 姿态辅助与蓝白喷流已接入。 | 成品包 Flight 批三项（`LaunchPadCoRotation`、`PadToDustmoon` 超时余量、`ScreenPriority` 批内挂起）待修复复验；有画面对接与性能验收未做。 |
| [08 智能体与评测](08_AgentEvaluation/STATUS.md) | 处于规划阶段。现有任务脚本、自动化测试和遥测可复用。 | 独立观测、动作、评分与回放接口仍待实现。 |
| [09 通信](09_SignalSystem/STATUS.md) | 第 4 轮已接入逐流调度、站点供电预算、解析天气和可选链路模型，配置随存档恢复。 | 生涯仅一条活动下行流。站点未逐秒扣电，旧雷达站注册表未重建。 |
| [跨模块性能](../Performance/SPECIAL_SCENARIOS.md) | 十项基线和 LOD 对照已有记录。 | 地形调整后需同版重跑十项。 |

## 4. 文档契约

每个模块目录必须包含：

```text
REQUIREMENTS.md   需求：目标、非目标、功能/非功能需求、验收标准
DESIGN.md         技术设计：现状、数据流、关键类型、边界与失败模式
TASKS.md          开发任务：里程碑、优先级、状态、依赖、验收
TESTS.md          测试用例：自动化、手工、缺口
STATUS.md         当前进度：成熟度、完成项、风险、下一里程碑
```

维护规则：

1. 代码行为变化时，同一个提交内更新对应 `STATUS.md` 和 `TESTS.md`。
2. 需求变化先改 `REQUIREMENTS.md`，再改 `DESIGN.md`，最后改代码。
3. 任务状态只用 `TODO` / `DOING` / `DONE` / `BLOCKED`，不写模糊描述。
4. 测试用例必须有稳定 ID（如 `PLAN-01`），自动化测试同时写 Unreal 测试名。
5. 任何模块的“完成”必须同时满足：主路径可运行、失败模式有处理、自动化或手工验收可复现、文档已更新。

## 5. 当前跨模块优先级

按[阶段清单](../PROGRESS.md)先核清分散工作树与资产，再进行同一构建的回归和打包验证。性能复测、工业生涯与后续接口分别跟踪。

## 6. 模块文档

- [01 Core Framework](01_CoreFramework/REQUIREMENTS.md)
- [02 Planet & Terrain](02_PlanetTerrain/REQUIREMENTS.md)
- [03 Part System](03_PartSystem/REQUIREMENTS.md)
- [04 Assembly System](04_AssemblySystem/REQUIREMENTS.md)
- [05 Physics & Simulation](05_PhysicsSimulation/REQUIREMENTS.md)
- [06 Resource System](06_ResourceSystem/REQUIREMENTS.md)
- [07 Flight & Control](07_FlightControl/REQUIREMENTS.md)
- [08 Agent & Evaluation](08_AgentEvaluation/REQUIREMENTS.md)
- [09 Signal System](09_SignalSystem/REQUIREMENTS.md)

## 7. 性能测试索引

性能测试是跨模块验收，不单独建一级模块；入口固定为：

| 文档 | 内容 |
|---|---|
| [性能交接文档](../Performance/HANDOFF.md) | 当前状态、已完成/未完成、风险、复现命令、交接清单 |
| [性能系统设计](../Performance/SYSTEM_DESIGN.md) | 采集架构、指标目录、线程/缓冲、导出格式、验证结果 |
| [性能 CI 实测](../Performance/CI.md) | GitHub Actions run、runner、artifact、VM 说明 |
| [Phase 0 审计](../Performance/CODE_AUDIT.md) | 现有基线/计时/日志盘点与差异 |
| [性能测试计划](../../Tests/PerformancePlan.md) | PERF-000…PERF-011 场景、命令、状态、已知缺口 |
| [Runner 说明](../../Scripts/Test/Performance/README.md) | JSON 场景、variants、时钟模式、报告目录 |
| [基线目录](../../Tests/PerformanceBaselines/README.md) | 同机基线生成与回归比较 |
| [阈值配置](../../Scripts/Test/Performance/Thresholds.json) | 每指标方向、WARNING/FAIL、噪声下限 |

模块级入口：

- [01 Core Framework · TESTS](01_CoreFramework/TESTS.md) / [STATUS](01_CoreFramework/STATUS.md)
- [02 Planet & Terrain · TESTS](02_PlanetTerrain/TESTS.md) / [STATUS](02_PlanetTerrain/STATUS.md)
- [05 Physics & Simulation · TESTS](05_PhysicsSimulation/TESTS.md) / [STATUS](05_PhysicsSimulation/STATUS.md)
- [07 Flight & Control · TESTS](07_FlightControl/TESTS.md) / [STATUS](07_FlightControl/STATUS.md)

对应自动化：

| 范围 | 测试 |
|---|---|
| API/导出 | `CosmFoundry.Performance.ApiLifecycle`、`ThreadSafety`、`BufferOverflow`、`ExportReports` |
| 世界/时间/原点 | `CosmFoundry.Performance.WorldSmoke`、`TimeWarpSweep`、`OriginRebase` |
| 轨道/转移 | `CosmFoundry.Performance.SOITransition`、`BackgroundTransfer` |
| PQS | `CosmFoundry.Performance.PQSSmoke` |
| 飞船 | `CosmFoundry.Performance.ManualScale` |
| 殖民地 | `CosmFoundry.Performance.ColonyScale` |
