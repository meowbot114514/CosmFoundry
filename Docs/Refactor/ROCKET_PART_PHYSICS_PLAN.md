# 火箭操控与部件物理重构方案

> 状态：**方案 / 待执行**
> 基线：`main` @ `356609c`（2026-12-12）
> 目标：把地表火箭与太空飞船统一到一套 6DOF 刚体装配动力学；补齐部件关节、级间分离、RCS 喷口位置、接触和交接状态。
> 相关文档：[PlayerController 拆分方案](PLAYER_CONTROLLER_SPLIT_PLAN.md)、[飞行助手设计](../Modules/07_FlightControl/DESIGN.md)、[存档格式](../SAVE_AND_CRAFT_FORMATS.md)

---

## 0. 一句话交接

当前存在两套火箭模型：

```text
发射台/地表：ACosmSurfaceRocket  → 点质量 + 直接姿态角
100 km 交接：FCosmFlightHandoff  → 换世界
太空：AVessel                    → 6DOF 整船刚体 + 部件质量/气动/RCS/对接
```

下一步**不要先做逐部件 Chaos 物理**。先做：

1. 抽出共享的 `FCosmVesselDynamics`；
2. 让 `AVessel` 使用共享动力学，行为不变；
3. 补全交接状态；
4. 再把地表火箭切换到同一套动力学；
5. 最后补关节、RCS 逐喷口、接触、热和损伤。

**下一位执行者只做 Phase 1：共享动力学抽取，不碰地表火箭。**

---

## 1. 硬性约束

1. **先统一，再加细节**：不要在两套模型上分别加部件物理。
2. **不使用 Chaos 逐部件刚体**：`CosmVesselActor.cpp` 已注明 Chaos 不支持 world origin rebasing；当前整船物理是自定义双精度积分。
3. **保持行为**：Phase 1 只搬积分核心，不改变轨迹、姿态、RCS、气动和着陆结果。
4. **状态单一归属**：飞行状态、部件运行时状态、关节图只能有一个 owner。
5. **不破坏 10k 数据记录**：`UCosmVesselSimulationSubsystem` 的 data-only 记录不能每艘创建部件 Actor/刚体。
6. **不改存档 schema 先做迁移**：新增角速度、部件状态、关节状态必须带版本和迁移。
7. **一次一个领域**：一个 PR 只做动力学、或只做交接、或只做关节。
8. **每步测试绿**：构建、`CosmFoundry` 85/85、`Baseline` 22/22、`Flight` 18/18、10k 部件 1/1。

---

## 2. 当前基线

### 2.1 体量

| 文件 | 行数 |
|---|---:|
| `Plugins/CosmVessel/Source/CosmVessel/Private/CosmVesselActor.cpp` | **2,948** |
| `Source/CosmFoundry/Private/CosmSurfaceRocket.cpp` | **781** |
| `Plugins/CosmVessel/.../Private/CosmVesselAssembler.cpp` | **817** |
| `Plugins/CosmVessel/.../Private/CosmVesselAero.cpp` | **234** |
| `Plugins/CosmVessel/.../Private/CosmVesselDocking.cpp` | **182** |
| `Plugins/CosmVessel/.../Private/CosmRcs.cpp` | **72** |
| `Plugins/CosmVessel/.../Private/CosmVesselRcs.cpp` | **50** |

当前有 **2 套飞行模型**（地表点质量、太空 6DOF 整船刚体）。

### 2.2 已有的能力

`AVessel` 已经具备：

- 整船 6DOF：位置/速度/姿态/角速度。
- 湿质量、质心、惯量：`CenterOfMassLocalM`、`InertiaDiagonalLocalKgM2`。
- 逐部件质量分布：`FCosmPartMassState`。
- 逐部件气动：`FCosmAeroPart`、阻力立方体、遮挡、压心。
- RCS：喷口方向、位置、湿质心、平衡求解。
- 对接：主船/从船，质量合并。
- 级间分离：生成子 `AVessel` 和碎片。
- 简单结构失效：气动载荷超过 `MinJointStrengthN`。

### 2.3 当前测试基线

| 测试 | 结果 |
|---|---|
| `CosmFoundryEditor` 构建 | 通过 |
| `CosmFoundry` 全量编辑器 | **85/85** |
| `CosmFoundry.Baseline` | **22/22** |
| `CosmFoundry.Flight` | **18/18** |
| `CosmFoundry.Rendered + Swarm` | **5/5** |
| `CosmFoundry.Part.TenThousandPartPhysics` | **1/1** |

---

## 3. 问题清单

### 3.1 地表火箭是简化点质量模型

`ACosmSurfaceRocket` 当前状态：

```text
FlightX / FlightY / FlightZ
VelocityX / VelocityY / VelocityZ
ThrustYawDeg / ThrustPitchDeg
Throttle
DryMassKg / FuelKg / MaxThrustN / IspSec
```

缺失：

- 角速度、转动惯量、力矩
- 质心、逐部件质量
- 气动、热、结构载荷
- RCS、SAS、发动机 gimbal
- 逐部件接触/起落架
- 子船/碎片级间分离

它的姿态由输入直接改变：

```cpp
ThrustYawDeg += Input * 40.0 * DT;
ThrustPitchDeg += Input * 40.0 * DT;
```

这是**运动学姿态**，不是刚体动力学。

### 3.2 地表级间分离只是删网格

`ACosmSurfaceRocket::InputStage`：

```cpp
CosmVesselAssembler::RemoveReleasedVisuals(CurrentStage, PartMeshes, PartStages);
```

它只删除视觉部件，不生成子船、碎片或分离冲量。

`AVessel::InputStage` 则会生成子船/碎片并更新质量和惯量。两条路径行为不一致。

### 3.3 交接会丢状态

`FCosmFlightHandoff` 当前字段大约只有：

```text
BodyPositionM / BodyVelocityMps
BodyAttitude
Stage / FuelKg / StageFuelKg
```

没有：

- 角速度
- 油门/节流状态
- SAS 模式/保持角
- RCS 剩余脉冲
- 逐部件状态
- 结构/热状态
- 对接口/对接状态
- 发动机状态

所以 100 km 交接不是“同一个飞行器继续飞”，而是“换成一个近似的飞行器”。

### 3.4 部件仍是整船刚性焊接

`AVessel` 有逐部件质量和气动，但没有真正的关节图：

- `FCosmAeroPart::JointStrengthN` 只是单值。
- 没有 `FCosmJointEdge` 拓扑。
- 结构失效只看 `LastAero.LoadN`，不看发动机推力、接触、分离冲击。
- 失效后不能定位是哪条 joint 断裂。
- `bStrut` 只是强度乘数，不是并联结构边。

### 3.5 发动机是整船单推力

当前 `MaxThrustN` + 整船姿态决定推力方向：

- 没有逐发动机安装点/安装角。
- 没有 gimbal。
- 没有节流响应。
- 没有逐发动机燃料供给。
- 偏心发动机的力矩只通过 `StageThrustCenter` 近似。

### 3.6 RCS 是“部件原点”，不是逐喷口位置

当前 RCS 可用，且算法确实按位置与湿质心算力矩：

```cpp
ArmM = Jet.PositionM - WetCenterM;
Torque = Cross(ArmM, Jet.ForceN);
```

但 `Jet.PositionM` 来自：

```cpp
Mount.RelTransform.GetTranslation()
```

即 RCS **部件安装点**，不是每个喷口的出口位置。

限制：

- 一个 RCS 部件的 6 个方向喷口共用同一个位置。
- 自定义部件只能定义 `RcsJetDirections`，不能定义每个方向的偏移。
- 偏心喷口力矩不精确。
- `ACosmSurfaceRocket` 没有 RCS。
- 自动飞控接管时 RCS UI 禁用；在 map/colony 视图下 RCS 面板不可见。

### 3.7 接触只有整船 clearance

`AVessel` 使用 `GroundContactClearanceM` 和整船根节点接触：

- 没有起落架/单腿接触点。
- 没有逐部件碰撞。
- 没有局部着陆冲击/损伤。
- 斜坡着陆无法表现单腿先触地。

### 3.8 燃料只有 stage 池

当前是 `StageFuelKg`：

- 没有 tank → engine 的供给图。
- 没有 crossfeed。
- 没有泵/管路容量。
- 没有断供顺序。
- 分离后供给关系靠 stage 索引，不是图。

### 3.9 热/损伤是整船级

- `HeatTempK` 是整船温度。
- `bStructuralFailure` 是整船 bool。
- 没有逐部件热流、失效、烧毁。

### 3.10 `AVessel` 物理、表现、调试混在一起

`CosmVesselActor.cpp` 2,948 行，包含：

- 6DOF 积分
- 气动
- RCS
- 对接
- 级间分离
- 碎片
- 相机/网格/调试显示

需要拆成动力学、装配图、力模型和表现层。

---

## 4. 方案选择

| 方案 | 内容 | 代价 | 兼容 origin rebasing | 建议 |
|---|---|---|---|---|
| A | 地表保持街机式，明确不是完整物理 | 低 | 是 | 只适合 Demo |
| B | 统一 6DOF 刚性装配 | 中 | 是 | **推荐** |
| C | 逐部件 Chaos 刚体 | 高 | **否** | 不推荐 |

### 推荐 B 的理由

- KSP 式刚性装配足够表现火箭操控、级间分离、结构失效和 RCS 力矩。
- 保留自定义双精度积分，兼容浮动原点。
- 10k data-only 记录仍可用聚合状态，不创建部件 Actor。
- 逐部件 Chaos 会带来：
  - origin rebasing 冲突；
  - 高部件数性能问题；
  - 存档/确定性/回放复杂度；
  - 与现有整船飞行模型重复。

**目标不是“每个零件都是刚体”，而是“整船是刚体，部件有质量/力/关节载荷，可断裂”。**

---

## 5. 目标架构

```text
FCosmVesselDynamics
├── FCosmVesselDynamicsState
├── FCosmVesselMassProperties
├── FCosmVesselForceAccumulator
└── Step(State, Mass, Forces, Dt)

FCosmVesselPartGraph
├── FCosmPartNode
├── FCosmJointEdge
├── FCosmFuelFeedEdge
└── Stage / Subtree

FCosmVesselForceProducer
├── EngineForce
├── RcsForce
├── AeroForce
├── ContactForce
├── GravityForce
├── DockingForce
└── ParachuteForce

FCosmFrameAdapter
├── LaunchPad
├── SurfaceTangent
├── BodyCentredInertial
└── Universe
```

### 5.1 动力学状态

```cpp
struct FCosmVesselDynamicsState
{
    FVector PositionM;
    FVector VelocityMps;
    FQuat Attitude;
    FVector AngularVelocityRad;
};

struct FCosmVesselMassProperties
{
    double MassKg;
    FVector CenterM;
    FVector InertiaKgM2;
};
```

积分：

```cpp
void FCosmVesselDynamics::Step(
    FCosmVesselDynamicsState& State,
    const FCosmVesselMassProperties& Mass,
    const FCosmVesselForceAccumulator& Forces,
    double Dt);
```

要求：

- 固定子步，确定性。
- 平动/转动统一。
- 不在 Controller 或 Actor 里再写一份积分。

### 5.2 部件图

```cpp
struct FCosmPartNode
{
    int32 PartIndex;
    FTransform LocalTransform;
    int32 Stage;
};

struct FCosmJointEdge
{
    int32 A;
    int32 B;
    double AxialStrengthN;
    double ShearStrengthN;
    double BendingStrengthNm;
    double StiffnessNPerM;
    bool bStrut;
};

struct FCosmVesselPartGraph
{
    TArray<FCosmPartNode> Nodes;
    TArray<FCosmJointEdge> Joints;
    TArray<int32> StageRoots;
    TArray<FCosmFuelFeedEdge> FuelEdges;
};
```

### 5.3 交接帧

```cpp
enum class ECosmVesselFrame
{
    LaunchPad,
    SurfaceTangent,
    BodyCentredInertial,
    Universe
};

struct FCosmVesselFrameAdapter
{
    ECosmVesselFrame Frame;
    FName BodyName;
    double EpochSec;
    FTransform ToUniverse;
    FTransform FromUniverse;
};
```

要求：

- 同一 `FCosmVesselDynamicsState` 在不同 frame 之间转换。
- 100 km 交接只换 frame，不换物理模型。
- 角速度、姿态、油门、SAS、RCS、部件状态全部保留。

---

## 6. 状态归属

| 状态 | 唯一 owner |
|---|---|
| 位置/速度/姿态/角速度 | `FCosmVesselDynamics` |
| 质量/质心/惯量 | `FCosmVesselMassProperties` |
| 部件节点/关节/级树 | `FCosmVesselPartGraph` |
| 发动机/RCS 运行时 | `FCosmVesselPartRuntime` |
| 气动 | `FCosmVesselAeroModel` |
| 接触 | `FCosmVesselContactModel` |
| 任务/点火 | `UCosmFlightControlSubsystem` |
| 交接 | `FCosmFlightHandoff`（完整运行时快照） |
| UI | `UCosmUIControllerComponent` |
| 地表/太空模式 | `UCosmPlayerModeComponent` |

**Controller 不再持有飞行状态；`ACosmSurfaceRocket` 不再持有独立积分状态。**

---

## 7. 各模块设计

### 7.1 统一动力学

Phase 1 把 `AVessel::IntegrateManualFlight` 的平动/转动核心搬到 `FCosmVesselDynamics`：

- 重力/推力/气动/RCS/接触仍由 `AVessel` 先收集。
- `Step` 只做积分和状态更新。
- `AVessel` 同步 Actor Transform。

验收：

- 现有 `CosmFoundry.Flight` 18/18。
- 同一初始状态，10 秒轨迹与旧实现一致（容差内）。

### 7.2 地表发射

Phase 3 把 `ACosmSurfaceRocket` 改为：

```text
AVessel + LaunchPadFrame
```

或：

```text
FCosmVesselDynamics + UCosmSurfaceFlightMode
```

`ACosmSurfaceRocket` 只保留：

- 发射台约束/夹持
- 地表相机
- 地表 HUD
- 输入适配

删除：

- `FlightX/Y/Z`
- `VelocityX/Y/Z`
- `ThrustYawDeg/PitchDeg`
- 独立 `DryMassKg/FuelKg/MaxThrustN/IspSec` 积分

验收：

- 发射台到 100 km 与当前轨迹一致。
- 交接前后状态连续。
- 地表 RCS/SAS/气动可用。

### 7.3 发动机

逐发动机：

```cpp
struct FCosmEngineRuntime
{
    int32 PartIndex;
    double MaxThrustN;
    double IspSec;
    double GimbalRangeDeg;
    double ThrottleResponseSec;
    FVector MountDirectionLocal;
    bool bActive;
};
```

- 在安装点施加推力。
- 支持 gimbal。
- 节流响应。
- 按 fuel feed graph 消耗。
- 产生偏心力矩。
- 过热/损坏失效。

### 7.4 RCS

保留当前 `CosmRcs::Allocate` 的数学：

```cpp
ArmM = Jet.PositionM - WetCenterM;
Torque = Cross(ArmM, Jet.ForceN);
```

补：

1. `UPartDefinition` 增加逐喷口安装位置：
   ```cpp
   TArray<FCosmRcsJetMount> RcsJets;
   ```
2. `FCosmRcsJet` 使用真实喷口位置，而不是 `Mount.RelTransform.GetTranslation()`。
3. 逐喷口方向/推力/比冲。
4. 每次子步使用当前湿质心（含燃料/对接质量）。
5. 保留 `bBalance` 有界最小二乘。
6. 增加测试：
   - 单喷口偏心点火产生预期力矩。
   - 对称喷口力矩抵消。
   - 对接后重心变化导致同一喷口力矩变化。
   - 燃料消耗后重心移动，力矩变化。
7. 地表 `AVessel` 同样可用 RCS。

### 7.5 气动

`CosmVesselAero` 已有逐部件阻力立方体/遮挡/压心。保留并扩展：

- 逐部件力施加位置。
- 逐部件热流。
- 降落伞/翼面/控制面。
- 逐部件失效。

### 7.6 接触与起落架

新增 `FCosmVesselContactPoint`：

```cpp
struct FCosmVesselContactPoint
{
    int32 PartIndex;
    FVector LocalPositionM;
    double RadiusM;
    double SpringNPerM;
    double DamperNsPerM;
    double Friction;
};
```

- 起落架/着陆腿提供接触点。
- 无起落架时可由部件包围盒生成。
- 逐点法向/摩擦冲量。
- 硬着陆损伤按接触速度/载荷。

### 7.7 燃料供给图

```cpp
struct FCosmFuelFeedEdge
{
    int32 TankPartIndex;
    int32 EnginePartIndex;
    double MaxFlowKgPerSec;
    int32 Priority;
};
```

- 同级串联。
- crossfeed。
- 断供。
- 分离时删除子树边。

### 7.8 级间分离/结构失效

统一走 `FCosmVesselPartGraph::DetachSubtree`：

- 计算 joint 载荷：
  ```text
  F = 推力 + RCS + 气动 + 接触
  M = r × F + 推力偏心 + 气动力矩
  ```
- 超过强度 → 标记 joint 失效。
- 子树生成新 `AVessel` 或 `ACosmDebris`。
- 继承线速度、角速度、姿态、燃料、级号。
- 施加分离冲量。
- 父船更新质量/质心/惯量。

### 7.9 交接/存档

`FCosmFlightHandoff` 扩展到完整运行时状态：

```cpp
FCosmVesselDynamicsState Dynamics;
double Throttle;
ECosmVesselSasMode SasMode;
FQuat SasHoldAttitude;
FVector RcsRemaining;
TArray<FCosmPartRuntimeState> Parts;
double HeatTempK;
bool bStructuralFailure;
FGuid DockHostId;
```

要求：

- 交接只做 frame 变换。
- 存档 schema 增加版本；旧存档迁移到“无角速度/无部件状态”默认值。
- 读档先校验引用，再恢复。

---

## 8. 分阶段实施

### Phase 0：基线与决策

- [ ] 确认采用方案 B：6DOF 刚性装配。
- [ ] 记录当前 85/85、22/22、18/18、1/1。
- [ ] 录一段发射/交接/级间分离/着陆基线。
- [ ] 明确不采用 Chaos 逐部件。

### Phase 1：抽共享动力学（只做这个）

- [ ] 新建 `FCosmVesselDynamics` / `FCosmVesselDynamicsState`。
- [ ] 把 `AVessel::IntegrateManualFlight` 的平动/转动核心搬入。
- [ ] `AVessel` 仍负责收集重力/推力/气动/RCS/接触力。
- [ ] 行为不变。
- [ ] 加轨迹 parity 测试。

验收：

- `CosmFoundry` 85/85
- `Baseline` 22/22
- `Flight` 18/18
- `Part.TenThousandPartPhysics` 1/1
- 同一初始状态 10 秒轨迹误差在容差内。

回滚：只新增动力学类，保留旧路径开关；失败可切回。

### Phase 2：交接状态完整化

- [ ] 扩展 `FCosmFlightHandoff`。
- [ ] 加角速度、油门、SAS、RCS、部件状态、对接。
- [ ] 加 `HandoffContinuity` 测试。
- [ ] 存档 schema 版本/迁移。

验收：

- 99 km → 101 km 状态连续。
- 地表→太空→地表往返不丢状态。

### Phase 3：地表统一

- [ ] 删除 `ACosmSurfaceRocket` 独立积分。
- [ ] 改为 `AVessel + LaunchPadFrame` 或 dynamics + surface mode。
- [ ] 地表 6DOF、RCS、SAS、气动。
- [ ] 发射台夹持/释放。
- [ ] 地表级间分离生成子船/碎片。

验收：

- 发射轨迹与当前一致。
- 地表 RCS 可用。
- 级间分离物理正确。

### Phase 4：部件图/关节/结构

- [ ] `FCosmVesselPartGraph`。
- [ ] joint edge 强度/刚度。
- [ ] 载荷按子树累加。
- [ ] 统一 `DetachSubtree`。
- [ ] 结构失效测试。

验收：

- 过载断裂位置正确。
- 子船质量/速度/角速度/燃料正确。
- 分离后父船质心/惯量更新。

### Phase 5：RCS 逐喷口、接触、热

- [ ] `RcsJets` 逐喷口位置。
- [ ] 起落架接触点。
- [ ] 逐部件热/损伤。
- [ ] 发动机 gimbal/过热。
- [ ] 降落伞。

验收：

- 单喷口偏心点火力矩正确。
- 单腿着陆/斜坡着陆。
- 硬着陆损伤。
- 再入热失效。

### Phase 6：清理

- [ ] 删除 `ACosmSurfaceRocket` 旧状态。
- [ ] 删除重复 `Stats` 聚合路径。
- [ ] 把 `AVessel` 物理/表现/调试拆开。
- [ ] 更新文档/测试/STATUS。
- [ ] 重新统计行数。

---

## 9. 第一个 PR 的执行提示

> **只做 Phase 1：共享动力学抽取。不要动地表火箭、RCS、气动和存档。**

### 分支

```powershell
git switch main
git pull --ff-only
git switch -c refactor/vessel-dynamics-phase1
```

### 允许改

- 新建 `CosmVesselDynamics.h/.cpp`
- `CosmVesselActor.h/.cpp` 中把积分核心改为调用 dynamics
- 测试/文档

### 不允许改

- `ACosmSurfaceRocket`
- `FCosmFlightHandoff`
- 存档 schema
- RCS/气动/接触行为
- 地图/UI/Controller

### 完成条件

- [ ] 构建通过
- [ ] `CosmFoundry` 85/85
- [ ] `Baseline` 22/22
- [ ] `Flight` 18/18
- [ ] `Part.TenThousandPartPhysics` 1/1
- [ ] 轨迹 parity 测试通过
- [ ] 没有任何行为变化

### 提交信息

```text
refactor(vessel): extract shared 6dof dynamics
```

### 停止条件

- `CosmVesselActor.cpp` 有其他人未提交改动；
- 轨迹 parity 失败；
- 需要改存档/交接才能继续；
- 需要改地表火箭才能继续。

---

## 10. 技术债登记表

| ID | 债务 | 证据 | 影响 | 阶段 |
|---|---|---|---|---|
| TD-RKT-01 | 两套飞行模型 | `ACosmSurfaceRocket` 781 行 vs `AVessel` 2,948 行 | 地表/太空行为不一致 | Phase 3 |
| TD-RKT-02 | 地表无 6DOF | 只有 `FlightX/Y/Z`、`ThrustYaw/Pitch` | 无角速度/惯量/力矩 | Phase 3 |
| TD-RKT-03 | 交接丢状态 | `FCosmFlightHandoff` 无角速度/SAS/RCS/部件状态 | 100 km 换船感 | Phase 2 |
| TD-RKT-04 | 地表无部件质量 | 只有 `DryMassKg + FuelKg` | 无质心/惯量/偏心力矩 | Phase 3 |
| TD-RKT-05 | 地表级间分离只删网格 | `RemoveReleasedVisuals` | 无子船/碎片/冲量 | Phase 3 |
| TD-RKT-06 | 无 joint 拓扑 | `JointStrengthN` 是单值 | 无法定位断裂/子树 | Phase 4 |
| TD-RKT-07 | 结构失效只看气动 | `LastAero.LoadN` | 发动机/接触载荷不参与 | Phase 4 |
| TD-RKT-08 | 发动机整船单推力 | `MaxThrustN` + 整船 up | 无 gimbal/安装角/逐发动机 | Phase 5 |
| TD-RKT-09 | RCS 位置是部件原点 | `BuildJets` 用 `RelTransform` | 单喷口力矩不精确 | Phase 5 |
| TD-RKT-10 | 地表无 RCS | `ACosmSurfaceRocket` 无 RCS | 发射段不能 RCS | Phase 3 |
| TD-RKT-11 | 接触只有整船 clearance | `GroundContactClearanceM` | 无单腿/局部碰撞 | Phase 5 |
| TD-RKT-12 | 燃料只有 stage 池 | `StageFuelKg` | 无 crossfeed/断供 | Phase 4 |
| TD-RKT-13 | 热/损伤整船级 | `HeatTempK` / `bStructuralFailure` | 无逐部件失效 | Phase 5 |
| TD-RKT-14 | `AVessel` 物理+表现+调试混合 | 2,948 行 | 难测试/难替换 | Phase 6 |

---

## 11. 测试矩阵

### 每次提交

```powershell
.\Scripts\Build\Build.ps1 -Target CosmFoundryEditor -Configuration Development -UseUBA
.\Scripts\Test\RunTests.ps1 -TestFilter CosmFoundry
.\Scripts\Test\RunTests.ps1 -Game -TestFilter CosmFoundry.Baseline
.\Scripts\Test\RunTests.ps1 -Game -TestFilter CosmFoundry.Flight
```

### 专项

```powershell
.\Scripts\Test\RunTests.ps1 -TestFilter CosmFoundry.Part.TenThousandPartPhysics
.\Scripts\Test\RunTests.ps1 -Game -TestFilter CosmFoundry.Part.TenThousandPartPhysics
```

### 新增场景

1. `SurfaceAscent6DOF`
   - 点火、离架、重力转弯、MaxQ。
   - 角速度、推力力矩、质心变化。

2. `HandoffContinuity`
   - 99 → 101 km。
   - 位置/速度/姿态/角速度/油门/SAS/RCS/级燃料一致。

3. `RcsSingleJetTorque`
   - 单喷口偏心点火，力矩 = `r × F`。
   - 对称喷口力矩抵消。
   - 对接/耗油后重心变化。

4. `StagingJoints`
   - 助推器分离、级间分离、结构失效。
   - 子船质量/速度/角速度/燃料正确。

5. `PartContact`
   - 单腿先触地、斜坡、硬着陆。
   - 逐接触点力/损伤。

6. `EngineGimbal`
   - 偏心发动机、gimbal、节流响应、燃料供给。

7. `ReentryHeat`
   - 逐部件热流/温度/失效。

8. 确定性
   - 固定 120 Hz 子步，地表/太空同状态积分 N 秒一致。

---

## 12. 风险与陷阱

1. **Chaos 与 origin rebasing 冲突**：不要用逐部件 Chaos 替换整船积分。
2. **两套状态同时存在**：Phase 3 必须删除表面火箭的独立积分，否则又变成两份状态。
3. **10k 性能**：data-only 记录不能创建部件 Actor；只对 active vessel 做部件物理。
4. **存档迁移**：角速度、部件状态、关节状态新增字段必须版本化；旧档默认值要明确。
5. **交接顺序**：先恢复 frame/位置/速度，再恢复任务/控制/部件状态。
6. **RCS 力矩**：不要假设 `bBalance` 能完全消除偏心；单喷口本来就会转。
7. **结构失效级联**：限制一次断裂的子部件数/碎片数，避免连锁爆船。
8. **并发改动**：`CosmVesselActor.cpp` 和 `CosmSurfaceRocket.cpp` 是热点，先同步工作区。
9. **测试基线**：任何 Phase 不得降低 85/85、22/22、18/18、10k 部件结果。

---

## 13. 非目标

- 不做逐部件 Chaos 软体/刚体。
- 不修改世界存档 schema 5 而不加迁移。
- 不重写气动/轨道算法。
- 不做多人/网络同步。
- 不做视觉重制。
- 不在 Phase 1 改地表火箭。

---

## 14. 完成定义

- [ ] 只有一套 6DOF 动力学。
- [ ] `ACosmSurfaceRocket` 不再拥有独立飞行积分。
- [ ] 交接状态完整，100 km 前后连续。
- [ ] 部件 joint 图/结构失效/级间分离统一。
- [ ] RCS 逐喷口位置可用。
- [ ] 起落架/逐部件接触可用。
- [ ] 发动机 gimbal/节流/燃料供给可用。
- [ ] 逐部件热/损伤可用。
- [ ] `CosmFoundry` 85/85
- [ ] `Baseline` 22/22
- [ ] `Flight` 18/18
- [ ] `Part.TenThousandPartPhysics` 1/1
- [ ] 性能不退化。
- [ ] 文档/STATUS/TESTS 更新。

---

## 附录 A：当前 RCS 事实

- RCS 仅在 `AVessel` 可用。
- 需要 RCS 部件、对应级燃料、非自动飞控接管。
- 面板：`0 → RCS TRANSLATION`。
- 单次脉冲 0.25 s。
- 单喷口力矩：
  ```cpp
  ArmM = Jet.PositionM - WetCenterM;
  Torque = Cross(ArmM, Jet.ForceN);
  ```
- `Jet.PositionM` 当前等于 RCS 部件安装点，不是喷口出口。
- `bBalance` 使用有界最小二乘，尽量减小剩余力矩，但不能让单喷口零力矩。
- 地表 `ACosmSurfaceRocket` 没有 RCS。

## 附录 B：当前交接缺口

`FCosmFlightHandoff` 缺少：

```text
AngularVelocity
Throttle
SAS mode / hold attitude
RCS remaining
Part runtime states
Heat / structural state
Dock host
Engine state
```

## 附录 C：统计复现

```powershell
(Get-Content Plugins/CosmVessel/Source/CosmVessel/Private/CosmVesselActor.cpp | Measure-Object -Line).Lines
(Get-Content Source/CosmFoundry/Private/CosmSurfaceRocket.cpp | Measure-Object -Line).Lines
```

---

## 15. 给下一位执行者的提示

**只做 Phase 1。不要碰地表火箭。**

顺序：

1. 读第 0、1、5、8、9、14 节。
2. 建 `refactor/vessel-dynamics-phase1`。
3. 新建 `FCosmVesselDynamics`，把 `AVessel` 积分核心搬进去。
4. 保留所有 force producers 在原处。
5. 跑 85/85、22/22、18/18、10k 部件。
6. 确认轨迹 parity。
7. 提交 `refactor(vessel): extract shared 6dof dynamics`。

如果 Phase 1 完成，再按 Phase 2 → 3 → 4 → 5 → 6 推进。
任何阶段都不允许同时改两套模型。