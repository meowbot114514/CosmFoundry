# CosmFoundry 项目模块树

> 基线：v0.2.0（2026-12-02）  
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

成熟度：

- `Planned`：只有设计，没有运行时代码。
- `Skeleton`：类型/接口存在，主路径未打通。
- `Alpha`：主路径可运行，边界条件/存档/测试不完整。
- `Beta`：主路径稳定，有自动化回归，仍有已知缺口。
- `Stable`：接口、存档、测试、性能基线均受控。

| 模块 | 成熟度 | 完成度 | 最近验证 | 主要风险 |
|---|---|---:|---|---|
| 01 Core Framework | Beta | 72% | 构建、28 项自动化测试、schema 2 多船存档、地图多船标记、warp 区间、地图遮挡、origin smoke | 殖民地/任务未入档；场景切换仍靠内存 handoff |
| 02 Planet & Terrain | Beta | 86% | 8 项本模块 + 全局 28 项测试；PQS-only；跨面 fan；固定 LOD；近地 540 chunks/200 FPS；落地 step=0；日面赤道基地选点 | EVA 仍用 tile 桥接；低 LOD 海岸颜色待改 |
| 03 Part System | Alpha | 58% | PartModule 骨架/状态/聚合；3 项 Part 测试；PartStates 入档 | OnStart/OnTick 未接资源；数据资产未完全落盘 |
| 04 Assembly System | Beta | 78% | VAB 编辑、3D gizmo/节点吸附、LAUNCH 新建发射台飞行器、DecouplerLink/冲量、独立子级 AVessel、初始 Demo | 径向挂点图、子装配、物理接头未完成 |
| 05 Physics & Simulation | Beta | 68% | Kepler/Lambert/SOI/自动转移 smoke | 无 n-body；碰撞/热/结构仍是近似 |
| 06 Resource System | Skeleton | 25% | 分级燃料、无限燃料 cheat、殖民地流量 | 只有 LFO；无 EC/资源流/存档 |
| 07 Flight & Control | Beta | 62% | SAS、节点、自动转移、相机 clamp | 控制器过大；Enhanced Input 未迁移 |
| 08 Agent & Evaluation | Planned | 8% | 无 | 无观测/动作/评分/回放；固定 Mission 流程 |
| 09 Signal System | Alpha | 70% | 7 项 Signal 测试 + 卫星样式测试；全局 58 项编辑器 + 17 项玩法；运行时自动 DSN + 240 卫星压力测试 | 天线指向、链路调度、地面站存档未做 |
| 跨模块性能 | Beta | - | 4 项 Perf API；25 次场景运行（PERF-000…011）；全量编辑器 62/62、玩法基线 17/17；同机基线/阈值/比较器；GitHub Actions run `48301322485` PASS | 打包 baseline 未重跑；CI 阈值待多机校准；GPU/线程时间不可用 |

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

| 优先级 | 事项 | 模块 | 原因 |
|---|---|---|---|
| P0 | PQS 视觉/物理统一、LOD 滞回、邻居边重建、跨面 fan | 02 | 直接影响无缝降落与地表可信度 |
| P0 | PQS-only 默认路径稳定，tile 仅保留为 EVA 临时桥 | 02/07 | 三层结构简化为 shell + PQS |
| P1 | 全局存档与版本迁移 | 01 | 当前只有内存 handoff 和 VAB craft |
| P1 | PartModule 生命周期 | 03/04 | 零件行为无法数据驱动扩展 |
| P1 | 统一资源容器与 EC | 06 | 燃料/电力/殖民地经济需要同一套模型 |
| P2 | 观测/动作/评分/回放接口 | 08 | 为自动评测和 Agent 训练提供稳定边界 |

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
