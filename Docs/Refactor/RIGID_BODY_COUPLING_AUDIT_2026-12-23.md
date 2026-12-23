# 刚体物理系统耦合程度审计（2026-12-23）

> 状态：审计完成（只读分析，未改代码）
> 基线：`6af74c9`（刚体物理完善方案已入库）
> 方法：对 `Plugins/CosmVessel` 与 `Source/CosmFoundry` 的源码做静态依赖/调用扫描与行数统计；调用频次为按 `AVessel` 公开方法名的正则匹配结果，属于量级估算，用于定位耦合热点，不作为精确覆盖率数据。
> 关联：[刚体物理系统完善方案](RIGID_BODY_PHYSICS_PLAN_2026-12-23.md) · [S12 分部件刚体设计](PART_RIGID_BODY_S12.md)

## 1. 结论摘要

**编译期/模块级耦合低且方向干净，但类级、状态级与运行时耦合高，且集中在 `AVessel` 与 `IntegrateManualFlight` 上。**

- 模块边界没有环：`CosmVessel` 只依赖 `Core/CoreUObject/Engine + CosmCore/CosmOrbital/CosmPlanetary`，不反向依赖游戏模块 `CosmFoundry`。重构不需要拆模块，但需要把“纯物理核心”从 `AVessel` 中剥出来。
- `AVessel` 是典型 god class：779 行头文件、132 个 `AVessel::` 方法定义（其中 93 个在 4,039 行的 `CosmVesselActor.cpp`）；同时承担刚体物理、接触、姿态/SAS、分级与资源、供电、热/烧蚀、对接、结构断裂、轨道 rails、相机与输入、HUD/调试展示。
- `IntegrateManualFlight` 单函数 706 行，内部混合约 20 项职责，并直接读写 Actor transform、世界子系统、全局 CVar/作弊开关、遥测与结构断裂。物理状态分散在 `ManualRel*`、`UniPosM/Vel`、Actor 四元数、`SurfaceAttachment`、`PendingManualSimSec` 等多处。
- 外部扇入高但主要为查询：非测试游戏代码中 `AVessel` 出现 **641** 次；按公开方法名统计约 **714** 次查询类调用、**196** 次命令/变更类调用。S24 必须保持 `AVessel` 对外 API 稳定（只增不改），在内部替换实现。

**严重度评分（1 低 – 5 很高）**

| 维度 | 评分 | 说明 |
|---|---|---|
| 模块依赖/循环 | **2** | 无环，插件依赖公开接口；仅 `CosmPlanetActor.h` 这处场景对象耦合需要收口 |
| 类职责内聚 | **5** | `AVessel` 混合物理/渲染/输入/资源/热/对接/轨道/UI |
| 物理状态归属 | **5** | 状态分裂在 Actor transform 与多个成员之间，积分器直接读写 render transform |
| 运行时世界/时钟耦合 | **4** | 物理步进挂在 Actor `Tick`，内部取 Time/Orbit/Origin/PlanetActor 与全局 CVar |
| 外部扇入/API 面 | **4** | 56/163 非测试文件含 vessel 头，641 次非测试引用；查询为主，改动状态布局影响面大 |
| 测试/夹具耦合 | **4** | 65 项 Baseline+Flight 回归与力学基线、19 个插件测试文件 53 个 `IMPLEMENT_` 声明、性能场景都依赖现有数值/世界夹具 |
| 存档/检查点耦合 | **3** | `FCosmVesselRuntimeState`/`FCosmFlightCheckpoint` 显式保存部分物理/控制状态，新多体状态需可选字段 |

## 2. 量化指标

| 指标 | 数值 | 证据/位置 |
|---|---|---|
| `AVessel` 头文件规模 | 779 行；粗略 117 个成员函数声明、196 条成员样式行 | `Plugins/CosmVessel/Source/CosmVessel/Public/CosmVesselActor.h` |
| `AVessel::` 方法定义 | **132** 个：`CosmVesselActor.cpp` 93、`CosmVesselDocking.cpp` 16、`CosmVesselDamage.cpp` 12、`CosmVesselSystems.cpp` 7、`CosmVesselRcs.cpp` 3、`CosmVesselSimulationSubsystem.cpp` 1 | `Plugins/CosmVessel/Source/CosmVessel/Private/` |
| 最大实现文件 | `CosmVesselActor.cpp` **4,039** 行、**34** 个 include；`CosmStructure.cpp` 1,092 行；`CosmVesselDamage.cpp` 940 行 | 同上 |
| `IntegrateManualFlight` | **706 行**（2029–2734），单函数内约 20 类职责 | `CosmVesselActor.cpp` |
| 世界/子系统查询 | `CosmVesselActor.cpp` 中 `GetWorld()`/`GetSubsystem<...>` 共 **69** 处；插件内 7 个 cpp 共 96 处 | `Plugins/CosmVessel/.../Private/*.cpp` |
| Actor transform 直读直写 | `CosmVesselActor.cpp` 中 **35** 处 `GetActorQuat/GetActorLocation/SetActor*/AddActorLocalRotation`；`GetActorQuat()` 在插件内共 23 处（Actor 12、Docking 7、Damage 3、Rcs 1） | 同上 |
| 全局开关 | `CosmVesselActor.cpp` 6 个静态 `TAutoConsoleVariable`（ProfileTrace/HeatDamage/ActuatorAssist/SurfaceCorotation/ActuatorAuthority/ActuatorTrace）+ 命令行参数 + `CosmCheats::bInfiniteFuel`/`CosmPerf` | 同上 |
| 结构/账本耦合 | `CosmVesselActor.cpp` 中 `CosmStructure::`/`ForceLedger` 共 **31** 处；`FCosmForceLedger` 定义在 `CosmStructure.h`（380 行）内 | `CosmVesselActor.cpp`、`CosmStructure.h` |
| 游戏模块扇入 | 非测试 163 文件中 **56** 个包含 vessel 相关头；测试 39 文件中 **18** 个；非测试 `AVessel` 出现 **641** 次（含测试 792 次） | `Source/CosmFoundry/**` |
| 主要调用方 | `CosmPlayerController.cpp` 171、`CosmFlightControlSubsystem.h` 42、`CosmSaveSubsystem.cpp` 25、`CosmPlayerController.h` 25、`Cosm3DMapPawn.cpp` 16、`SCosmLandingControls.cpp` 13、`CosmFlightControlSubsystem.cpp` 12 | 同上 |
| 高频方法（非测试，正则近似） | 查询：`GetUniversePosMeters` 86、`IsOnRails` 73、`GetOrbitElements` 59、`GetPersistentId` 45、`GetStateUniverseTimeSec` 44、`GetVelocityReferenceBody` 42、`GetBodyRelativeState` 37、`GetCurrentStage` 25；变更：`ToggleManual` 23、`SetAutomationCommand` 14、`SetSasMode` 13、`SetLandedSleep` 11、`SetSasNodeTarget` 9、`CutThrottle` 9、`SetUniverseState` 8、`SetBodyRelativeState` 8、`ForceRailsStateAround` 6、`StageVessel` 6 | 同上 |
| 测试规模 | `CosmFoundry` 测试目录 39 个文件、175 个 `IMPLEMENT_` 声明；插件测试目录 19 个文件、53 个 `IMPLEMENT_` 声明；`Baseline+Flight` 玩法回归 65 项；完整验证含 180 项编辑器测试 | `Source/CosmFoundry/Private/Tests/`、`Plugins/Cosm**/Private/Tests/` |
| 物理测试接触面 | 玩法测试直接引用物理内部符号：`CosmLandingGuidanceTests.cpp` 6 处、`CosmHullDamageTests.cpp` 6 处（`FindOverloadedJoints`/`ComputeSectionLoads`/`GetLastFractureJointCount` 等） | 测试目录扫描 |

## 3. 依赖与数据流图

```text
[编译期模块方向 — 无环]
CosmFoundry (游戏模块)
   ├─ CosmVessel (AVessel/部件/结构/对接/恢复/动力学)
   │     ├─ CosmCore (Time/Origin/EventBus)
   │     ├─ CosmOrbital (Orbit/Kepler/BodyInfo)
   │     └─ CosmPlanetary (CosmPlanetActor/PQS 数据)
   ├─ CosmColony / CosmSignal / ...
   └─ 其他插件

[运行时 — AVessel::Tick 是事实上的手动物理驱动器]
UE Actor Tick(DeltaTime)
  └─ AVessel::Tick
       ├─ TimeSubsystem: GetEffectiveWarpRate / GetUniverseTime / SetWarpIndex
       ├─ OrbitSubsystem: FindSOIBodyAtTime / GetBodyInfoAtTime
       ├─ IntegrateManualFlight (固定 1/120 循环 + 尾步余数)
       │    ├─ GetActorQuat()/GetActorUpVector()  (读取/写入 render transform)
       │    ├─ RecordVesselForce/RecordStepForce → FCosmForceLedger
       │    ├─ SampleAeroAcceleration / IntegrateRcs / AdvanceChuteDeployment / ApplyAblation
       │    ├─ CosmRecovery::SolveGear + 全局机腹弹簧/摩擦/位置修正
       │    ├─ StepAttitudeControl / FCosmVesselDynamics::AdvanceRotation
       │    ├─ FindOverloadedJoints/ResolveStructuralFailure → 生成/销毁 AVessel、Debris
       │    └─ UCosmOriginSubsystem::ToWorldCm → SetActorLocation
       ├─ FollowDockHost (Docked guest 跳过物理，直接跟随 Host)
       └─ 事件广播 OnTerrainContact / Universe 事件总线

[游戏模块写入物理的命令路径]
CosmPlayerController / CosmFlightControlSubsystem / Guidance(S13–S23)
   → ToggleManual / ForceRailsState* / SetAutomationCommand / StageVessel /
     SetSasMode / SetLandedSleep / CutThrottle / SetGroundContact / SetUniverseState …
```

## 4. 耦合热点（按对 S24–S27 的风险排序）

### H1. `AVessel` god class 与 `IntegrateManualFlight` 单体（最高）
- 同一类同时持有：**物理状态/求解器**（`ManualRel*`、`ManualAngularVelocityLocalRad`、`InertiaTensor*`、`ForceLedger`、`StructureGraph`）、**表现/相机**（`BodyMesh`、`PartMeshes`、`Camera`、`CameraBoom`、`PartFlex*`、`EnginePlume`）、**输入/SAS**（legacy axis handlers、`SasMode`、`Throttle`、`Virtual*`）、**资源/系统**（`StageFuelKg`、`ElectricalBus`、`Rcs*`）、**热/回收**（`HeatFluxWm2`、`ChutePhase`）、**轨道/模式**（`bOnRails`、`RailsElements`、`bLandedSleep`、`SurfaceAttachment`）、**对接/分离**（`DockHost`、`DockedHulls`、`ResolveStructuralFailure`、`CreateChildVessel`）。
- `IntegrateManualFlight` 从 sleep/wake 到 `SetActorLocation` 一气呵成：无法在不构造完整 UWorld/AVessel 的情况下单测新求解器；任何新子步、接触或质量属性改动都可能牵动 UI/事件/存档表现。
- **拆解约束**：S24 不直接重写 `AVessel` 公共 API，而是在其内部抽出“输入快照 → 纯物理核心 → 输出快照”的适配层；先按阶段函数化（sleep/wake、环境准备、力账本、接触/约束、结构/断裂、表现同步），再逐段迁移到新核心。

### H2. 物理状态分裂与 render transform 混用（高）
- `GetActorQuat()` 被积分器当作物理姿态读取（Actor.cpp 12 处）；`SetActorLocation/SetActorRotation/AddActorLocalRotation` 同时被物理结果同步、输入转向（街机姿态）与调试/生成路径使用（Actor.cpp 35 处 transform 调用）。
- 同一时刻的真实状态可能位于：`ManualRelPosM/ManualRelVelMps`、`ManualAngularVelocityLocalRad`、Actor 四元数、`UniPosM/UniVelMps`、`LastStateUniverseTimeSec`、`BodyAngularVelocity`、`SurfaceAttachment`、`PendingManualSimSec`、`bLandedSleep`/`bGroundContactValid`/`bHasLaunchPadSupport`。
- **拆解约束**：新核心只接受/返回纯值 `FCosmRigidBodyState`（双精度、体相对求解器系、quaternion+ω），禁止在核心内读 `GetActorQuat`/写 Actor；AVessel 只做“采集输入 → 调核心 → 发布姿态/插值到 Actor”。`BodyAngularVelocity`、`Origin/ToWorldCm` 等环境量由适配层一次性注入。

### H3. 对世界子系统与场景对象的直接依赖（高）
- 物理路径直接调用 `UCosmTimeSubsystem`（时间、warp、`SetWarpIndex`）、`UCosmOrbitSubsystem`（SOI/星历/轨道根数）、`UCosmOriginSubsystem`（世界坐标转换）、在背景船的接触半径回退处遍历 `ACosmPlanetActor` 并调用 `SampleSurface`、广播 `OnTerrainContact`、写 `CosmPerf`/`GEngine` 消息。
- 时钟路径有两条：Actor `Tick` 用 `DeltaTime` + `Time->GetUniverseTime()` 的差作为 `PhysicsDelta`；同时 `UCosmFlightControlSubsystem` 通过 `UCosmTimeSubsystem::OnStepAdvanced` 推进制导/节点/自动转移。两者执行先后依赖事件/注册顺序，重构时若移动步进所有权很容易引入双积分或漏积分。
- **拆解约束**：S24 先在适配层集中收集环境（时间戳、warp、SOI 体信息、重力、行星自转速度、接触采样结果），核心只接收这些纯数据；移除积分器内的 `ACosmPlanetActor` 遍历（由上层提供 `GroundContactRadiusM` 缓存/回调）。固定步倒计时归属仍需在 S24 明确：建议由 `AVessel` 的薄驱动器保持累计器，后续可迁到独立调度器/`UCosmVesselSimulationSubsystem`，但核心不感知 `DeltaTime`。

### H4. 接触/支腿与结构断裂耦合（高）
- 接触逻辑与积分循环交织：`CosmRecovery::SolveGear` 返回的合力/力矩直接改 `StepAccel` 并向账本写 `Gear` 行；机腹接触不经过账本点而是直接改 `StepAccel` + `RecordVesselForce`；摩擦/位置修正直接改 `RelVelMps/RelPosM`；`ObserveContact` 内调用 `ApplyContactDamage`、更新 `ImpactAccelLocalMps2`，随后在步末驱动 `ResolveStructuralFailure`，后者可能重建装配、销毁/生成 Actor。
- `ResolveStructuralFailure` 在积分后半段执行并会改变 `VesselDefinition`/`StructureGraph`/`LegTipLocalM` 等积分器后续循环所依赖的数据（代码已有注释提示 rebuid 会使腿部数组失效）。
- **拆解约束**：S25 把接触作为独立阶段输出“接触冲量/接触力列表 + 事件”，由统一求解器消费；结构损伤只在步边界读载荷快照，不在子步内改拓扑/销毁 Actor；在适配层把断裂/生成子船动作收集为“步后命令队列”。

### H5. 力账本与结构图的职责交叠（中高）
- `FCosmForceLedger`、`FCosmSectionLoad`、`FCosmJointCapacity`、`FCosmGraph` 都在 `CosmStructure.h`；AVessel 同时是账本生成者、结构载荷消费者、断裂执行者。`StepForceRecords` 被遥测/记录器/HUD/测试读取。
- `CosmStructure` 在 P1 已具有强纯函数资产（`ComputeSectionLoadsWithBraces`、`EvaluateJointUtilization`、`FindFailedPrimaryJoints`），是拆分的好边界；但 `FCosmJoint`/图构建又与装配、VAB、分级、存档紧密相连，修改 `FCosmJoint` 字段会同时影响 VAB/存档/测试。
- **拆解约束**：S24–S26 保留 `FCosmGraph`/`FCosmJoint` 的公共语义，新增关节动力学字段用独立结构或向后兼容扩展；把力账本数据定义移到独立头（或保留源文件但只依赖纯类型），让 `CosmStructure` 只读取账本/载荷输入，不反向调用 `AVessel`。

### H6. 对接/控制权与物理所有权混合（中高）
- `Tick` 开头 `if (DockHost.IsValid()) { FollowDockHost(); AdvanceElectricalBus(); return; }`：从船物理完全由主船 host 驱动，物理、控制权和显示归属同一分支；`TryDock/Undock` 在 `CosmVesselDocking.cpp` 与 `UCosmFlightControlSubsystem`/`PlayerController` 之间有控制权切换测试。
- `UCosmVesselSimulationSubsystem::CanDemote` 依赖 `AVessel::IsDocked/RcsRemainingSec/ShouldRetainActor`（由游戏模块 `CosmFlightControlSubsystem` 绑定回调）；promote/demote 与 Actor Tick 生命周期相互影响。
- **拆解约束**：S26 将“对接约束”放到多体约束层、由统一的刚体岛屿驱动主/从船，避免 `FollowDockHost` 单边复制；S24 保持该分支原样，不触碰对接行为。

### H7. 全局可变配置与平台/帧率耦合（中高）
- 6 个 `TAutoConsoleVariable` + 命令行参数 + `CosmCheats::bInfiniteFuel` + `CosmPerf` 在函数内直接读取；`CVarHeatDamage` 决定是否走热断裂、`CVarSurfaceCorotation` 决定共转速度/摩擦目标、`bStrutsEnabled` 影响结构强度。
- 手动物理以 `AActor::Tick(DeltaTime)` 驱动；当前虽以 1/120 定步循环，但尾步余数立即积分，`PhysicsDelta` 还取决于 `Time` 的状态切换与 `SetWarpIndex(3)`。
- **拆解约束**：S24 把物理选项收敛为传给核心的 `FCosmPhysicsOptions`（只读快照）；固定步累加器留在薄适配层（或后续独立调度器），渲染插值由适配层处理；测试可直接注入确定性选项。

### H8. 测试与夹具耦合（中高，但也是安全网）
- 65 项 `Baseline+Flight` 玩法测试依赖真实 `UWorld` 与固定装配夹具（`CreateDemoRocket` 等），覆盖上升、着陆、RCS、转移、断裂、对接、存读档、监控/可视化；已有纯函数测试覆盖 `FCosmVesselDynamics`（陀螺/RK4）、`CosmStructure`、`CosmRecovery`、`CosmRcs`、`CosmInertiaTensor` 等，但 `IntegrateManualFlight` 本身没有脱离世界的单测。
- `CosmVisualizationTests`、`CosmMonitorTests`、`CosmFlightControlSubsystem` 还依赖 `ForceLedger`/`GetLastJointUtilization`/`GetLastDetachedVesselCount` 等物理公开只读字段。
- **拆解约束**：新核心必须具备独立纯值测试；旧路径保留为 `LegacySingleBody` 通过 CVar 对照；任何默认切换前先通过全量回归、ManualScale、RenderedGame 与 smoke。

## 5. 可直接复用的解耦资产

1. `FCosmVesselDynamics`（`CosmVesselDynamics.h/.cpp`，114 行）：已是纯数值函数（`MakeManualSlice`、`AdvanceTranslation`、`AdvanceRotation`），可扩展为 `AdvanceRigidBody` 子步接口并保留旧重载。
2. `CosmStructure` 的纯函数：`FCosmForceLedger::SumAbout`、`SumPartForces`、`ComputeSectionLoads*`、`EvaluateJointUtilization`、`FindFailedPrimaryJoints`、`CompareConservation`、`FCosmGraph` 解析函数；有专门单测。
3. `CosmRecovery::SolveGear`、`CosmInertia`、`CosmAttitude`、`CosmRcs` 等纯函数可被新接触/执行器直接复用或作为解析对照。
4. `FCosmVesselRuntimeState`/`FCosmFlightCheckpoint` 是显式数据边界：新增多体状态可先做可选字段，不影响旧档。
5. `UCosmVesselSimulationSubsystem` 已有记录/推广/降级/轨道更新/性能指标框架，可作为未来固定步调度与多体岛生命周期的落点。
6. `CosmVessel` 模块依赖本身已通过 `CosmVessel.Build.cs` 与 `CosmFoundry` 隔离，无需先改模块依赖。

## 6. 对 S24 的直接要求（由本审计导出）

1. **先抽纯核心与输入/输出契约，不先改外部 API**：新增核心头文件不得包含 `GameFramework/`、`Camera/`、`Components/`、`Materials/`、`Engine/Engine.h`、`CosmPlanetActor.h`；不得调用 `GetWorld()`/`GetActorQuat()`/`SetActorLocation()`/`GEngine`；环境与时间由 `AVessel` 适配层注入，CVar/作弊只读值通过 options 传入。
2. **保持 `AVessel` 公共表面稳定**：现有 56 个游戏文件与 65 项玩法测试依赖的查询/命令方法名与行为不变；新增能力只加接口，不删除/改签名。
3. **拆分 `IntegrateManualFlight` 为阶段函数**：目标每个阶段 ≤120–150 行，阶段间只通过明确的 `FCosmStepContext`/纯输入输出交互；S24 先完成固定步累加器与单刚体委托，接触/结构继续调用现有纯函数或原逻辑，行为与旧路径对齐（差值门槛记录在测试中）。
4. **固定步与渲染解耦**：去掉尾步立即积分，保存上一步/当前步位姿用于渲染插值；`AVessel::Tick` 仅负责累加器、输入采样、适配与发布。
5. **接触/断裂边界先收集后执行**：S24 不在触碰断裂/子船生成逻辑（保留现有行为），但要为其留出步后命令切点，避免在子步中改拓扑成为新核心的硬依赖。
6. **验证**：新增纯核心单测；对同一输入比较旧单刚体路径与新核心（位姿/速度/能量/账本）一致或差异在记录的门槛内；全量 `Tests`、`Baseline+Flight`、`RenderedGame`、`ManualScale`、smoke 通过。

## 7. 目标耦合指标（S24–S27 验收用）

| 指标 | 当前 | 目标 |
|---|---|---|
| 新物理核心文件对 `GetWorld()`/Actor transform/Camera/UI 的引用 | 集中在 `AVessel`（69 处世界查询、35 处 transform 调用） | **0**（全部在适配层） |
| `IntegrateManualFlight` 单函数行数 | 706 行 | 删除或降为 ≤30 行适配入口；阶段函数 ≤150 行 |
| 物理状态权威来源 | Actor 四元数 + 多个分散成员 | 单一 `FCosmRigidBodyState` / `FCosmIslandState`（纯值、双精度） |
| `AVessel` 外部公开 API 变更 | — | 仅新增；既有查询/命令与 65 项玩法基线不变 |
| 纯物理核心单测覆盖 | 仅 `CosmVesselDynamics`/`CosmStructure` 等局部纯函数 | 核心/求解器/接触/多体全路径可脱离 UWorld 单测，新增测试覆盖守恒/收敛/能量 |
| 性能回归 | `ManualScale` 手动积分 median 0.0161 ms / max 1.399 ms（S23 最终） | 默认刚性整船路径 p95 不劣化 >5%；新多体场景单独报告 |
