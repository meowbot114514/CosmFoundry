# 火箭操控与部件物理重构方案

> 当前分部件刚体、接触、载荷与断裂设计见 [S12 实施方案](PART_RIGID_BODY_S12.md)。

> 2026-12-13 更新　[共享 PQS 地表迁移](SHARED_PQS_WORLD.md) 已移除独立地表火箭。下文对 `ACosmSurfaceRocket` 的现状分析保留作历史对照。后续刚体重构以 `AVessel` 为唯一飞船入口。

> 状态：**Phase 1A 已验收，Phase 1B 已实现（2026-12-13）**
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

1. Phase 1A 抽出共享的 `FCosmVesselDynamics`，保持 `AVessel` 的数值行为；
2. Phase 1B 扩展到完整 3×3 惯量，验证不对称组合体；
3. 补全交接状态；
4. 再把地表火箭切换到同一套动力学；
5. 最后补关节、RCS 逐喷口、接触、热和损伤。

地表火箭在 Phase 3 接入共享动力学。

### 0.1 外部资料结论

本方案参考了 KSP/KSP2、Kerbal Joint Reinforcement（KJR）、kRPC、MechJeb 和 Unreal Chaos 的公开资料，结论如下：

1. **KSP 的 vessel 是“部件树 + 有限强度 joint”**：joint 的断裂力/力矩取两端较弱值，并按 attachment node 尺寸缩放；一个连接可能由多条 physics joint 组成。
   来源：[kRPC Parts 文档](https://krpc.github.io/krpc/0.8.0/js/api/space-center/parts.html)
2. **RCS 必须按每个 nozzle 的位置对 COM 求力矩**：KSP 的 RCS block 有多个 thruster transform，kRPC 的 `RCS.Force/Torque` 明确是“每个 nozzle 的推力对整船 COM 求和”，不同位置喷口会产生 off-axis coupling。
   来源：[kRPC PR #1080](https://github.com/krpc/krpc/pull/1080)、[KSP Wiki RCS](https://wiki.kerbalspaceprogram.com/wiki/Reaction_Control_System)
3. **KSP2 把“wobbly rockets”列为重大问题**：他们通过调整 inertia tensor、增加 multi-joint augmentation 来减少高 mass ratio 连接的过柔性；目标是串联部件几乎没有 flex。
   来源：[KSP2 — A Word About Wobbly Rockets](https://store.steampowered.com/news/posts/?feed=steam_community_announcements&appids=954850&enddate=1687461912)
4. **KJR 的经验是“关节强度 + physics easing + launch clamp easing”三者缺一不可**：从 rails/加载进入物理时要缓慢施加外部力，发射台夹持要防漂移，interstage 要额外加强；夹持过多会产生 phantom force。
   来源：[Kerbal Joint Reinforcement README](https://github.com/KSP-RO/Kerbal-Joint-Reinforcement-Continued)
5. **Unreal Chaos 不作为逐部件刚体后端**：UE 暴露 `FPhysScene_Chaos::SupportsOriginShifting` API；本项目当前代码注释明确按不支持 origin rebasing 处理，继续使用自定义双精度积分。
   来源：[UE FPhysScene_Chaos::SupportsOriginShifting](https://dev.epicgames.com/documentation/en-us/unreal-engine/API/Runtime/Engine/Physics/Experimental/FPhysScene_Chaos/SupportsOriginShifting?application_version=5.5)

因此本方案的核心不是“复制 KSP 的逐部件 PhysX joint”，而是：

```text
整船 6DOF 刚体
+ 完整 3×3 惯量张量
+ 多 edge / 面积强度的部件关节图
+ 组合载荷利用率
+ physics easing / 发射台夹持
+ 逐喷口 RCS
```

---

## 1. 硬性约束

1. **先统一，再加细节**：不要在两套模型上分别加部件物理。
2. **不使用 Chaos 逐部件刚体**：`CosmVesselActor.cpp` 已注明 Chaos 不支持 world origin rebasing；当前整船物理是自定义双精度积分。
3. **保持行为**：Phase 1A 只搬积分核心，沿用现有轨迹、姿态、RCS、气动和着陆规则。Phase 1B 单独验证完整惯量引起的角响应变化。
4. **状态单一归属**：飞行状态、部件运行时状态、关节图只能有一个 owner。
5. **不破坏 10k 数据记录**：`UCosmVesselSimulationSubsystem` 的 data-only 记录不能每艘创建部件 Actor/刚体。
6. **不改存档 schema 先做迁移**：新增角速度、部件状态、关节状态必须带版本和迁移。
7. **一次一个领域**：一个 PR 只做动力学、或只做交接、或只做关节。
8. **每步测试绿**：构建、`CosmFoundry` 85/85、`Baseline` 22/22、`Flight` 18/18、10k 部件 1/1。
9. **惯量必须是 3×3 张量**：Phase 1B 为不对称捆绑、对接组合体和高 mass ratio 引入完整张量。
10. **关节必须支持多 edge**：一个 attachment 允许多条 joint，强度按 attachment area/node size 缩放，并取两端较弱值；strut 是并联 edge。
11. **进入物理必须 easing**：从 rails、加载、发射台释放、对接和级间分离进入物理时，要 ramp 外部力/约束，不能一帧内全部生效。
12. **RCS 必须逐喷口**：位置、方向、推力、比冲都按 nozzle 定义；部件原点只能作为旧内容 fallback。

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

### 3.11 惯量只有对角分量

当前 `AVessel` 使用：

```cpp
FVector InertiaDiagonalLocalKgM2;
```

这是对角惯量，只对轴对称、局部轴对齐的飞行器足够。以下情况会明显不足：

- 不对称捆绑助推器；
- 对接后的组合体；
- 大型空间站；
- 偏置发动机/RCS；
- 高 mass ratio 部件。

KSP2 官方把“调整 inertia tensor”作为减少 joint 问题的缓解手段之一；KJR 历史也专门修复过 inertia tensor。我们应直接使用完整 3×3 张量，而不是先对角近似再打补丁。

来源：[KSP2 — A Word About Wobbly Rockets](https://store.steampowered.com/news/posts/?feed=steam_community_announcements&appids=954850&enddate=1687461912)、[KJR README](https://github.com/KSP-RO/Kerbal-Joint-Reinforcement-Continued)

### 3.12 进入物理/发射台没有 easing

当前没有统一的：

- 从 rails 进入物理的力 ramp；
- 场景加载后的稳定帧；
- 发射台夹持释放冲量；
- 对接完成后的约束稳定；
- 级间分离后的短暂稳定。

KJR 的 Physics Easing / Launch Clamp Easing 专门解决这些问题。没有 easing 时，一帧内完整重力/气动/推力会把 joint 推到极限，表现为“加载即抖/发射台炸船/分离瞬间乱飞”。

来源：[Kerbal Joint Reinforcement README](https://github.com/KSP-RO/Kerbal-Joint-Reinforcement-Continued)

### 3.13 关节强度只有单值，没有 attachment 语义

当前 `FCosmAeroPart::JointStrengthN` 是单值，缺少：

- attachment area / node size；
- 多 joint 叠加；
- 取两端较弱值；
- strut 并联；
- decoupler/interstage 增强；
- launch clamp 单独约束。

KSP 的 joint 断裂力取两端较低值并按 node 尺寸缩放；KJR 还会在 stack 上增加额外的弱但硬的 multi-joint。我们的单值模型无法表达这些。

来源：[kRPC Parts 文档](https://krpc.github.io/krpc/0.8.0/js/api/space-center/parts.html)、[KJR README](https://github.com/KSP-RO/Kerbal-Joint-Reinforcement-Continued)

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
    /** Full 3x3 inertia about CenterM, assembly-local axes. */
    FMatrix3d InertiaLocalKgM2;
    FMatrix3d InverseInertiaLocalKgM2;
};
```

要求：

- 惯量必须从逐部件质量、位置、局部惯量/包围盒累加；
- 使用平行轴定理；
- 世界空间逆惯量按姿态变换：
  ```text
  I_world^-1 = R * I_local^-1 * R^T
  ```
- 对角惯量只能作为旧存档/缺失数据的 fallback，不能作为新装配的目标模型；
- 对接合并质量时必须重新计算质心、惯量和逆惯量。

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
    /** Attachment node size / contact area used to scale strength. */
    double AttachmentAreaM2;
    /** Lower of A's and B's rated strength, already node-scaled. */
    double BreakingForceN;
    double BreakingTorqueNm;
    double StiffnessNPerM;
    bool bStrut;
    bool bDecoupler;
    bool bLaunchClamp;
};

struct FCosmJointLoad
{
    double AxialForceN;
    double ShearForceN;
    double BendingMomentNm;
    double TorsionNm;
    double Utilization;
};

struct FCosmVesselPartGraph
{
    TArray<FCosmPartNode> Nodes;
    /** One attachment may have multiple parallel edges. */
    TArray<FCosmJointEdge> Joints;
    TArray<int32> StageRoots;
    TArray<FCosmFuelFeedEdge> FuelEdges;
};
```

规则：

- 一个 attachment 允许多条 joint edge；
- 强度取两端较低值，并按 attachment node 尺寸/面积缩放；
- strut 是并联 edge，增加刚度与强度；
- decoupler 两侧允许额外 interstage 增强；
- launch clamp 是单独的约束 edge，不参与普通级树；
- 每条 edge 输出 `FCosmJointLoad.Utilization`，用于断裂/调试/UI。

来源：[kRPC Parts 文档](https://krpc.github.io/krpc/0.8.0/js/api/space-center/parts.html)、[KJR README](https://github.com/KSP-RO/Kerbal-Joint-Reinforcement-Continued)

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
| 过渡 easing | `FCosmVesselTransitionState` |
| 任务/点火 | `UCosmFlightControlSubsystem` |
| 交接 | `FCosmFlightHandoff`（完整运行时快照） |
| UI | `UCosmUIControllerComponent` |
| 地表/太空模式 | `UCosmPlayerModeComponent` |

**Controller 不再持有飞行状态；`ACosmSurfaceRocket` 不再持有独立积分状态。**

---

## 7. 各模块设计

### 7.1 统一动力学

Phase 1A 把子步计算、平动积分和基于对角惯量的转动积分抽到 `FCosmVesselDynamics`。`AVessel` 继续持有飞行状态，按原顺序采样重力、推力、气动和 RCS，处理积分前后的地形接触，再同步 Actor Transform。

用 `CosmFoundry.Part.ManualDynamicsParity` 对比 10 秒的平动和姿态积分与旧离散公式，覆盖短子步、接触步长上限、角速度阻尼和限幅。整船飞行与接触再由 `CosmFoundry.Flight` 回归测试覆盖。

Phase 1B 在质量属性中引入完整 3×3 惯量。用对称船验证旧轨迹，用不对称组合体和对接夹具验证角响应和参考坐标系。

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

发射台必须显式建模，而不是 `bOnPad` 一个 bool：

```cpp
struct FCosmLaunchClamp
{
    int32 PartIndex;
    FVector LocalPositionM;
    double BreakingForceN;
    bool bReleased;
};
```

要求：

- 夹持是独立约束 edge，不参与普通级树；
- 夹持释放有 ramp/冲量，不能瞬间全部放开；
- 夹持数量/强度有限，避免过约束产生 phantom force；
- 从 rails/加载/发射台释放进入物理时使用 physics easing。

验收：

- 发射台到 100 km 与当前轨迹一致。
- 交接前后状态连续。
- 地表 RCS/SAS/气动可用。
- 发射台加载/释放不抖动、不炸船。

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

KSP 的 RCS 放置规则和 kRPC 的 force/torque 实现都说明：RCS 的力矩来自**每个 nozzle 的实际位置**，不是整个 block 的位置。KSP Wiki 明确建议把喷口放在远离 COM 的位置以获得力矩，平移时在 COM 两侧对称布置以抵消力矩；kRPC 的 `RCS.Force/Torque` 按每个 nozzle 对 COM 求和。
来源：[KSP Wiki RCS](https://wiki.kerbalspaceprogram.com/wiki/Reaction_Control_System)、[kRPC PR #1080](https://github.com/krpc/krpc/pull/1080)

保留当前 `CosmRcs::Allocate` 的数学：

```cpp
ArmM = Jet.PositionM - WetCenterM;
Torque = Cross(ArmM, Jet.ForceN);
```

补：

1. `UPartDefinition` 增加逐喷口安装位置：
   ```cpp
   struct FCosmRcsJetMount
   {
       FVector LocalPositionM;
       FVector LocalDirection;
       double ThrustN;
       double IspSec;
   };

   TArray<FCosmRcsJetMount> RcsJets;
   ```
2. `FCosmRcsJet` 使用真实喷口位置，而不是 `Mount.RelTransform.GetTranslation()`。
3. 逐喷口方向/推力/比冲。
4. 旧内容只有 `RcsJetDirections` 时，按“部件原点 + 六方向”生成 fallback，并在日志/UI 标记为近似。
5. 每次子步使用当前湿质心（含燃料/对接质量）。
6. 保留 `bBalance` 有界最小二乘。
7. 增加测试：
   - 单喷口偏心点火产生预期力矩。
   - 对称喷口力矩抵消。
   - 对接后重心变化导致同一喷口力矩变化。
   - 燃料消耗后重心移动，力矩变化。
   - 同一 block 两个不同位置喷口产生不同力矩。
8. 增加 UI 预览（可选）：六轴可用推力/力矩、当前 COM、偏心喷口警告。
9. 地表 `AVessel` 同样可用 RCS。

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

- 按子树累加 joint 载荷：
  ```text
  F = 推力 + RCS + 气动 + 接触 + 分离冲量
  M = r × F + 推力偏心 + 气动力矩 + 接触力矩
  ```
- 每条 joint edge 计算：
  ```text
  Utilization = max(
      AxialForceN    / BreakingForceN,
      ShearForceN    / BreakingForceN,
      BendingMomentNm / BreakingTorqueNm,
      TorsionNm       / BreakingTorqueNm);
  ```
- `Utilization >= 1` → 标记该 edge 失效；
- 多 edge 同时受载时，按 edge 分别判定；
- 取子树中第一条失效 edge 作为断裂位置；
- 子树生成新 `AVessel` 或 `ACosmDebris`；
- 继承线速度、角速度、姿态、燃料、级号；
- 施加分离冲量；
- 父船更新质量/质心/完整惯量张量。

不能只看：

```cpp
LastAero.LoadN > MinJointStrengthN
```

因为气动只是载荷来源之一；发动机推力、RCS、接触和分离冲量同样能断 joint。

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

### 7.10 Physics Easing / 发射台夹持

参考 KJR 的 Physics Easing / Launch Clamp Easing：

```cpp
struct FCosmVesselTransitionState
{
    double RampRemainingSec;
    double GravityFactor;
    double AeroFactor;
    double ThrustFactor;
    double JointStrengthFactor;
};
```

触发场景：

- 从 rails 进入 manual；
- 场景加载完成；
- 发射台夹持释放；
- 对接完成；
- 级间分离；
- 从地表切换到太空。

要求：

- `GravityFactor`/`AeroFactor`/`ThrustFactor` 在 N 帧内 0→1；
- 过渡期间 joint 可临时增强，但不能永久改变物理参数；
- 发射台夹持是独立约束，释放时逐夹持点解除；
- 夹持不能无限多；过约束会产生 phantom force（KJR 明确警告）；
- 记录 `easing_active`/`easing_remaining` 到飞行日志，便于复现。

来源：[Kerbal Joint Reinforcement README](https://github.com/KSP-RO/Kerbal-Joint-Reinforcement-Continued)

---

## 8. 分阶段实施

### Phase 0：基线与决策

- [ ] 确认采用方案 B：6DOF 刚性装配。
- [ ] 记录当前 85/85、22/22、18/18、1/1。
- [ ] 录一段发射/交接/级间分离/着陆基线。
- [ ] 明确不采用 Chaos 逐部件。

### Phase 1A：共享动力学抽取

- [x] 新建 `FCosmVesselDynamics`，抽出 `AVessel::IntegrateManualFlight` 的子步划分与平动、转动积分。
- [x] `AVessel` 持有飞行状态，保留 120 Hz 外层子步、余步、力采样和地形接触顺序。
- [x] 沿用对角惯量，加入 10 秒积分一致性测试。

验收见第 9 节。

### Phase 1B：完整惯量

- [x] 引入 `FCosmVesselMassProperties` 的完整 3×3 惯量字段。
      → 实际落在 `FCosmInertiaTensor`（`CosmInertia.h`）与 `AVessel::InertiaTensorLocalKgM2` / `InverseInertiaTensorLocalKgM2`。
- [x] 保留对角路径，验证对称船的姿态结果。
      → `InertiaDiagonalLocalKgM2` 为张量对角视图；`CosmFoundry.Vessel.InertiaTensor` 断言对称堆叠张量与旧对角数值一致，且张量/对角两条 `AdvanceRotation` 入口结果相同。Baseline+Flight 50/50 未变。
- [ ] 对不对称装配和对接组合体验证惯量参考点、轴向和角响应。
      → 偏心装配已验证（XZ 惯性积 2250 kg·m²，绕 Z 力矩产生 X 角速度）；对接组合体已改为按关节旋转合成访客张量，逐项夹具仍待补。
- [x] 近奇异保护：`FCosmInertiaTensor::Inverse` 用 Jacobi 特征分解并把特征值下限夹到 1e-3，针状装配的角加速度有界。

### Phase 2：交接状态完整化

- [ ] 扩展 `FCosmFlightHandoff`。
- [ ] 加角速度、油门、SAS、RCS、部件状态、对接。
- [ ] 加 `HandoffContinuity` 测试。
- [ ] 存档 schema 版本/迁移。

验收：

- 99 km → 101 km 状态连续。
- 地表→太空→地表往返不丢状态。

### Phase 3：地表统一 + 发射台约束

- [x] 删除 `ACosmSurfaceRocket` 独立积分。
- [ ] 改为 `AVessel + LaunchPadFrame` 或 dynamics + surface mode。
- [ ] 地表 6DOF、RCS、SAS、气动。
- [ ] 发射台夹持/释放：独立 constraint edge、逐夹持点解除。
- [ ] 实现 physics easing：rails/加载/发射台/对接/分离。
- [ ] 地表级间分离生成子船/碎片。

验收：

- 发射轨迹与当前一致。
- 地表 RCS 可用。
- 级间分离物理正确。
- 发射台加载/释放不抖动、不炸船。
- easing 期间无 phantom force/能量注入。

### Phase 4：部件图/多 edge 关节/结构

- [ ] `FCosmVesselPartGraph`。
- [ ] 一个 attachment 支持多条 joint edge。
- [ ] edge 强度按 attachment area/node size 缩放，取两端较弱值。
- [ ] strut 并联 edge、decoupler/interstage 增强。
- [ ] 组合载荷利用率：轴向/剪切/弯曲/扭转。
- [ ] 载荷按子树累加。
- [ ] 统一 `DetachSubtree`。
- [ ] 结构失效测试（气动 + 推力 + RCS + 接触 + 分离冲量）。

验收：

- 过载断裂位置正确。
- 高 mass ratio 连接不出现异常抖动。
- 子船质量/速度/角速度/燃料正确。
- 分离后父船质心/完整惯量更新。
- 单看气动载荷会漏掉的失效用例能触发。

### Phase 5：RCS 逐喷口、接触、热

- [ ] `RcsJets` 逐喷口位置/方向/推力/比冲。
- [ ] 旧内容 `RcsJetDirections` 的部件原点 fallback。
- [ ] `RcsJets` 使用当前湿质心（含对接质量）。
- [ ] 起落架接触点。
- [ ] 逐部件热/损伤。
- [ ] 发动机 gimbal/过热。
- [ ] 降落伞。

验收：

- 单喷口偏心点火力矩正确。
- 同 block 不同位置喷口的力矩不同。
- 对称喷口力矩抵消。
- 对接/耗油后同一喷口力矩变化。
- 单腿着陆/斜坡着陆。
- 硬着陆损伤。
- 再入热失效。

### Phase 6：清理

- [x] 删除 `ACosmSurfaceRocket` 旧状态。保留存档导入字段。
- [ ] 删除重复 `Stats` 聚合路径。
- [ ] 把 `AVessel` 物理/表现/调试拆开。
- [ ] 更新文档/测试/STATUS。
- [ ] 重新统计行数。

---

## 9. 第一个 PR 的执行提示

> Phase 1A 的改动集中在 `AVessel` 的积分核心。

### 分支

```powershell
git switch main
git pull --ff-only
git switch -c refactor/vessel-dynamics-phase1
```

### 允许改

- 新建 `CosmVesselDynamics.h/.cpp`
- `CosmVesselActor.h/.cpp` 中把积分核心改为调用 dynamics
- 沿用对角惯量和已有飞行行为
- 测试/文档

### 不允许改

- `ACosmSurfaceRocket`
- `FCosmFlightHandoff`
- 存档 schema
- RCS/气动/接触行为
- 地图/UI/Controller

### 完成条件

- [x] `CosmFoundryEditor` Win64 Development 构建通过
- [x] `CosmFoundry` 86/86
- [x] `Baseline` 22/22
- [x] `Flight` 18/18
- [x] `Part.TenThousandPartPhysics` 1/1，包含在编辑器套件中
- [x] `Part.ManualDynamicsParity` 1/1，包含在编辑器套件中
- [x] `CosmFoundry.Rendered + Swarm` 5/5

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
| TD-RKT-06 | 无 joint 拓扑/多 edge | `JointStrengthN` 是单值 | 无法定位断裂/子树 | Phase 4 |
| TD-RKT-07 | 结构失效只看气动 | `LastAero.LoadN` | 发动机/接触载荷不参与 | Phase 4 |
| TD-RKT-15 | 惯量只有对角分量 | `FVector InertiaDiagonalLocalKgM2` | 不对称/对接组合体角加速度错误 | Phase 1B |
| TD-RKT-16 | 无 physics easing | rails/加载/发射台一帧内加载全部力 | 抖动/炸船/phantom force | Phase 3 |
| TD-RKT-17 | 发射台只有 `bOnPad` | 无夹持约束/释放 ramp | 发射台漂移/过约束 | Phase 3 |
| TD-RKT-18 | 无组合载荷利用率 | 只看 `LastAero.LoadN` | 推力/接触/RCS 导致的断裂漏判 | Phase 4 |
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
.\Scripts\Test\RunTests.ps1 -RenderedGame -TestFilter 'CosmFoundry.Rendered+CosmFoundry.Baseline.Swarm'
```

### 专项

```powershell
.\Scripts\Test\RunTests.ps1 -TestFilter CosmFoundry.Part.TenThousandPartPhysics
.\Scripts\Test\RunTests.ps1 -TestFilter CosmFoundry.Part.ManualDynamicsParity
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
10. **过约束 phantom force**：发射台夹持/多 joint 不是越多越好；KJR 明确警告过多 clamp 会互相打架，产生 phantom force。需要限制夹持数量/强度。
11. **惯量病态**：极小部件/极大质量比会让逆惯量数值不稳；需要惯性下限/求解器稳定化，但不能伪造主惯量。
12. **KSP2 的教训**：即使 AAA 团队也被 wobbly rockets 困住；不要把“软 joint + 视觉 flex”当成目标。inline 部件应尽量刚硬，视觉 flex 只做表现。
13. **不要一次修复所有**：先动力学、再交接、再地表、再关节、最后 RCS/接触/热。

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
- [ ] 部件 joint 图/多 edge/面积强度/结构失效/级间分离统一。
- [ ] 完整 3×3 惯量张量可用。
- [ ] physics easing / 发射台夹持可用。
- [ ] RCS 逐喷口位置可用。
- [ ] 起落架/逐部件接触可用。
- [ ] 发动机 gimbal/节流/燃料供给可用。
- [ ] 逐部件热/损伤可用。
- [ ] 组合载荷利用率可解释断裂。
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

## 附录 D：外部参考

- [KSP Wiki — Reaction Control System](https://wiki.kerbalspaceprogram.com/wiki/Reaction_Control_System)：RCS 放置远离 COM 以获得力矩；平移时对称布置以避免力矩；至少两个喷口。
- [kRPC PR #1080 — RCS force and torque](https://github.com/krpc/krpc/pull/1080)：`RCS.Force/Torque` 是每个 nozzle 对 COM 求和；不同位置喷口产生 off-axis coupling。
- [kRPC Parts 文档](https://krpc.github.io/krpc/0.8.0/js/api/space-center/parts.html)：joint breaking force/torque 取两端较弱值、按 attachment node 尺寸缩放、可能由多条 physics joint 组成。
- [Kerbal Joint Reinforcement README](https://github.com/KSP-RO/Kerbal-Joint-Reinforcement-Continued)：physics easing、launch clamp easing、interstage stiffening、multi-part joints、按面积/MOI 强度；过多夹持会产生 phantom force。
- [KSP2 — A Word About Wobbly Rockets](https://store.steampowered.com/news/posts/?feed=steam_community_announcements&appids=954850&enddate=1687461912)：wobbly rockets 是重大问题；通过 inertia tensor、multi-joint augmentation 缓解；目标是 inline 部件几乎没有 flex。
- [Juno Feedback — weak joints and high aerodynamic forces](http://www.simplerockets.com/Feedback/View/Y6bOj7/2-rotator-1-wing-bug)：弱 joint + 高气动载荷会导致爆炸，支持组合载荷利用率。
- [Unreal FPhysScene_Chaos::SupportsOriginShifting](https://dev.epicgames.com/documentation/en-us/unreal-engine/API/Runtime/Engine/Physics/Experimental/FPhysScene_Chaos/SupportsOriginShifting?application_version=5.5)：Chaos origin shifting API；当前项目代码按不支持处理，继续自定义双精度积分。

---

## 15. 给下一位执行者的提示

Phase 1A 验收后，按第 7.1、8 节实施 Phase 1B 的完整惯量。以现有对角路径为对称船基线，先验证不对称装配和对接组合体的惯量与角响应，再接入运行时。随后依次推进 Phase 2 → 3 → 4 → 5 → 6。
