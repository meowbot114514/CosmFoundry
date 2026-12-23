# 刚体物理系统完善方案（S24–S27，2026-12-23）

> 状态：S24、S25、S26、S27 均已实施并通过全量回归，见 [S24 验证](../Verification/S24_FIXED_STEP_RIGID_BODY_CORE_2026-12-23.md)、[S25 验证](../Verification/S25_CONTACT_CONSTRAINT_SOLVER_2026-12-23.md)、[S26 验证](../Verification/S26_MULTIBODY_FLEXIBLE_CLOSED_LOOP_2026-12-23.md)、[S27 验证](../Verification/S27_DAMAGE_FRACTURE_HANDOFF_PERSISTENCE_2026-12-23.md)。
> 基线：`3254528`（Phase 0–3、6–7 完成后的 HEAD）
> 关联：[S12 分部件刚体与结构破坏设计](PART_RIGID_BODY_S12.md) · [火箭部件物理重构方案](ROCKET_PART_PHYSICS_PLAN.md) · [S12 P0 力账本](../Verification/S12_P0_RIGID_BODY_LEDGER_2026-12-22.md) · [S12 P1 接头载荷与断裂](../Verification/S12_P1_JOINT_LOADS_FRACTURE_2026-12-22.md) · [耦合程度审计](RIGID_BODY_COUPLING_AUDIT_2026-12-23.md) · [AGENTS.md](../../AGENTS.md) · [CONVENTIONS.md](../CONVENTIONS.md)

## 1. 目标与非目标

**目标**

1. 把当前“整船单一刚体 + 逐部件力账本 + 每步后置载荷审计”的手动飞行物理，演进为**定步长、可复现、支持刚性簇 + 柔性连接 + 闭环 + 接触迭代 + 多刚体断层**的刚体物理核心；在不牺牲既有玩法基线（上升、着陆、转移、断裂、存读档）的前提下，把 S12 的 S12.5/S12.6 从设计变为可验证实现。
2. 解决当前已知的数值/结构边界：帧率相关尾步、旋转仅每步积分一次、接触用速度后处理补丁且无持久流形/预热、关节仅为静态刚度载荷而不是动力学约束、无多刚体相对运动、结构损伤按单步尖峰判定。
3. 每个能力都有解析/守恒/收敛/回归测试与性能预算，有可回滚特性开关，不改变旧存档的语义。

**非目标（本轮不做）**

- 不把游戏级物理宣称为飞行认证级；不引入通用软体/流体/布料；不做完整 3-DOF 连续介质火箭（梁/壳有限元）——未来可用 `Bauchau`/`Shabana` 的柔性多体扩展，但本轮柔性连接采用**刚体簇 + 6-DOF 柔性约束**的集中参数模型。
- 不替换 `UCosmTimeSubsystem`、轨道 rails 传播、PQS 地形数学、现有力账本与结构图 ID 体系；不重写渲染/UI；不改变自动转移、规划器、上升制导的对外契约。
- 不在一个提交中切换默认求解器：新求解器先以 CVar/内部模式影子运行，与旧路径比对通过后再按阶段启用。

## 2. 现状与缺口（基于当前代码）

| 维度 | 当前实现 | 主要缺口 |
|---|---|---|
| 时间推进 | `AVessel::Tick` 以固定 `1/120 s` 循环 `IntegrateManualFlight`，但把不足一步的余数也立即积分（`PendingManualSimSec` 清零）；`FCosmVesselDynamics::MakeManualSlice` 可再切子步 | 尾步变步长：柔度/阻尼/预热需按实际 dt 缩放；固定步长与渲染帧率未完全解耦，没有插值状态 |
| 平动/转动 | 平动半隐式欧拉（`AdvanceTranslation`，可多子步），转动在整步末尾用 RK4 积分完整欧拉方程（陀螺项保留，已验证 L/E 守恒至 1e-11） | 转动只在整步做一次、与接触子步不同步；仍有 1.8 rad/s 速度钳制与 1.4/s 气动角速度阻尼，属于玩法约束而非物理力矩；无每子步约束力/冲量对姿态的作用 |
| 刚体拓扑 | `AVessel` 是单一刚体；`FCosmGraph`/`FCosmJoint` 只表达部件父子与支撑杆；`CosmStructure` 在步后由力账本 + 运动学加速度求截面载荷；含支撑杆时解 6-DOF 刚度方程（≤128 件），>128 件回退树形 | 没有真正的多刚体：焊接、分离器、铰链、对接口、柔性接头全部被焊死在同一刚体里；支撑杆只参与静态载荷分配和断裂连通，不进入动力学；对接口靠 `FollowDockHost` 刚性跟随 |
| 接触 | 支腿由 `CosmRecovery::SolveGear` 弹簧/阻尼求出合力+力矩；腹部用全局弹簧/阻尼与速度后处理摩擦，接触点取质心；穿透 >1 m 才直接位置修正 | 无每部件碰撞代理/接触流形/多点接触；无持久接触点、warm start、法向冲量累积与库仑摩擦锥；法向/切向解耦且直接改速度/位置，能量与收敛性不可审计；腿与机腹并存时可能重复支撑 |
| 结构损伤 | 每步 `FindOverloadedJoints` 按单步四模式利用率 ≥1 立即断开全部超限边，再求连通分量并生成独立 `AVessel`/碎片；热与撞击走不同触发 | 无时间窗/疲劳累积、无接触冲量/吸能标定；撞击路径根指挥舱不能单独移除；接头容量与力臂仍为旧估算，`bStrutsEnabled` 为全局 2.6 倍乘子 |
| 休眠/托管 | `bLandedSleep` 用体固表面附着，手动→rails 切换；背景船按 `AVessel` 各自 Tick | 多刚体内部的相对运动/休眠/唤醒与托管交接尚无定义；约束缓存/求解岛生命周期未建立 |
| 观测 | 力账本 `cosm.physics.ledger_*`、`max_joint_utilization`、`ManualScale`；`CosmImpactTrace` 诊断 | 无约束残差、接触数、岛/刚体数、求解迭代、能量/动量审计；无 20/100/500 部件性能场景 |

## 3. 设计决策与文献依据

### 3.1 求解器选型：最大坐标 + 子步软约束顺序冲量（刚性簇归约）

**决定**：采用**最大坐标（maximal coordinates）**描述多刚体，焊接件先按“刚性簇”合并为单个刚体；簇之间以及接触/闭环/对接使用**速度级顺序冲量（Sequential Impulses / PGS）**求解，每个视觉/模拟步内做 `N` 个子步；硬约束用精确/软约束 + 位置级非线性 Gauss-Seidel（NGS/split impulse）纠偏，柔性连接用**柔度/自然频率 + 阻尼比**的参数化软约束。算法写成单一 `FCosmConstraintSolver`，未来可将特定岛屿替换为 Featherstone ABA/Lagrange 乘子求解器而不改上层数据模型。

**依据与取舍**

- Featherstone《Rigid Body Dynamics Algorithms》给出空间向量代数、RNEA/CRBA 与 O(n) ABA，适合树形铰接链；但本游戏拓扑随时因分级、断裂、对接、支撑杆改变，且存在闭环（带杆/对接）与单边接触/摩擦；闭环/不等式约束仍需额外的拉格朗日乘子或迭代求解（Baraff 1996 的线性时间乘子法、Featherstone 的闭环扩展），纯广义坐标还需处理接触 Jacobian 与重新参数化问题。
- 顺序冲量 / 投影 Gauss–Seidel 配合 warm starting、累积冲量限幅与子步，是游戏/交互刚体领域成熟方案；Catto 的 Solver2D 对比指出：子步（TGS/Soft Step）通常优于“每帧少量大步 + 多次迭代”，软约束参数（Hertz/阻尼比）可用少量系数实现且对质量比更宽容，位置级 NGS 或 relaxation 可移除 Baumgarte 引入的额外能量；Macklin 等（2019）也验证了“多小步、每步少迭代”对刚度/能量保持的优势。Catto 同时提醒：所有涉及位置差分求速度的方案在大坐标下会产生有效数字损失，因此本方案使用双精度体相对/求解器局部坐标与 `deltaPosition` 风格的增量更新。
- XPBD（Macklin 2016；Müller 2020）与本方案的软约束在**小步长极限**下等价（柔度 α = 1/k，拉格朗日乘子/累积冲量可给出约束力估计），因此把其作为**柔性关节参数化与力估计的数学依据**，而不是整船改用位置投影式求解：XPBD 的接触摩擦细节与长时间大坐标精度在 Catto 的对比样本中不如 Soft Step 稳定，且本游戏现有力账本/力矩控制需要显式冲量。
- 接触互补问题在理论上由 Stewart–Trinkle 时间步进与 Anitescu–Potra 的凸 QP/LCP 形式给出可解性保证；其多面体摩擦锥近似对应本方案的二维切向冲量/摩擦锥近似，作为接触模型正确性边界与测试基准（不直接实现全局 LCP 求解器）。
- 自由刚体转动：保留/推广现有 RK4 完整欧拉方程（已验证无力矩进动/守恒），远期可选 Dullweber–Leimkuhler–McLachlan 的辛分裂法或 Lie 群积分（Hairer–Lubich–Wanner）作为长时守恒选项；本方案先要求每子步一致、能量/角动量不增。

### 3.2 为什么保留刚性簇（而不是逐部件全刚体）

- 原版与绝大多数玩家火箭是刚性焊接树：把所有部件都变为独立刚体再靠硬约束绑定，会引入高刚度/大质量比迭代、抖动与 CPU 成本，并改变既有基线数值。将默认刚性边并查集合并为刚性簇，整船默认仍是一个刚体（复用现有单刚体快速路径）；只有柔性/铰链/分离/对接/支撑杆闭环等非刚性边才产生多刚体约束。这样既保持兼容与性能，又为 S12.5 的多刚体/柔性连接提供正确的增量入口。
- 轻附件（电池、天线、分离器等）默认随母体刚性运动，不单独占求解自由度；需要相对运动时在关节表中标记为柔性/铰接。

## 4. 目标架构与数据模型

新增纯 C++、无 UObject/无 World 依赖的物理核心（放在 `Plugins/CosmVessel/Source/CosmVessel/Public/CosmRigidBody*.h`，实现于 `Private/`）；`AVessel` 只保留对外控制/显示/资源接口，把手动飞行物理委托给核心，`UCosmVesselSimulationSubsystem` 只负责调度与托管。

| 对象 | 权威数据 | 说明 |
|---|---|---|
| `FCosmRigidBodyDef` | 质量、体坐标系原点（部件参考点）、局部质心 `c`、质心惯量张量/逆、部件索引列表、是否动态/运动学、初始休眠策略 | 每步由部件质量属性重新合成；`BodyId` 稳定单调，映射 `PartIndex → BodyId` |
| `FCosmRigidBodyState` | 体坐标系原点位置（双精度、求解器局部系）、姿态四元数、原点速度/体坐标角速度（或动量）、上一子步状态（用于渲染插值） | 积分以 COM 为主：`x_C = x_B + R c`、`v_C = v_B + R(ω×c)`；约束冲量统一作用于 COM，再反推 `v_B`；质量属性变化时由 `c_new` 恢复体原点，避免质心漂移造成伪冲量 |
| `FCosmJointConstraint` | 类型（`Weld/Fixed`、`Revolute`、`Prismatic`、`Spherical`、`FlexibleWeld`、`Docking`、`DecouplerLocked`）、两端 `BodyId` 与锚点/轴、静止相对位姿、每轴 DOF 掩码、刚度 `k`/阻尼 `c` 或 `(f_n, ζ)`、限位/马达（后续）、失效容量、释放阶段与状态 | 取代/扩展现有 `FCosmJoint`；刚性簇内部边不生成约束（进入内部载荷恢复），簇间边生成 6-DOF/单轴约束行；支撑杆/对接作为闭环约束行 |
| `FCosmContactManifold` | 两端（`BodyId` 或地形）、部件索引、特征 ID、局部锚点、法线、分离量、材料（μ、e、软约束 f_n/ζ）、累积法向/切向冲量、活跃标志 | 每个模拟步宽相/窄相生成一次，子步内更新局部锚点与分离量（TGS 风格）；跨步按特征 ID 缓存用于 warm start |
| `FCosmIsland` | 刚体集合、关节/接触行集合、休眠计时、求解中间量（有效质量块、残差、迭代统计） | 用并查集按活跃约束/接触分组；单刚体岛屿走快速路径；休眠按岛屿统一判定 |
| `FCosmForceLedger`（扩展） | 现有 `FCosmPartForceRecord` + `BodyId`；接触/关节反力可单独记录来源 | 推力/RCS/气动/腿/重力/控制仍先入账本；账本行按 `PartIndex→BodyId` 归并成体载荷（力+点力矩+纯力偶） |
| `FCosmIslandState` / 调度 | 固定步累加器、`SubstepsPerStep`、上一步/当前状态、待释放边集合、拓扑代数（generation） | 拓扑变化/唤醒时清空相关 warm start 缓存与接触流形 |

**文件/模块规划**（实施时再落地）：
- `CosmRigidBody.h/.cpp`：刚体状态、质量属性合成、COM/体原点转换、积分与姿态。
- `CosmConstraintSolver.h/.cpp`：约束/接触行、块求解、warm start、软约束/NGS/relaxation、残差。
- `CosmContact.h/.cpp`：部件碰撞代理、宽相（局部 AABB sweep/hash）、地形接触（复用 PQS 数学高度/法线/速度）、球/胶囊/盒/凸包窄相（GJK/EPA 或 SAT）、流形裁剪。
- `CosmMultibody.h/.cpp`：刚性簇合并、关节/闭环/岛屿、升降级（释放/合并）、质量流、托管重建。
- `CosmVesselDynamics.*` 保留为纯数学基线入口（旧测试兼容）；`AVessel::IntegrateManualFlight` 变薄，只做输入采集、力账本填充、调用核心与发布 HUD 状态。

## 5. 每个模拟步的数据流

```text
固定模拟步 dt_sim = 1/120 s（累加器；render alpha = accum/dt_sim）
  ├─ 1. 采集输入/控制/分级/资源：油门、姿态、分级命令、燃料消耗、质量流、
  │     部件质量/COM/惯量重算 → 更新各簇质量属性（保持动量一致）
  ├─ 2. 外力：重力(逐部件或COM+潮汐残差)、发动机/RCS、气动、伞、姿态控制力矩
  │     全部写入 FCosmForceLedger（按 BodyId/PartIndex）；求各体总力/力矩
  ├─ 3. （每模拟步一次）碰撞检测：宽相 → 窄相 → 生成/更新接触流形；拓扑/唤醒
  ├─ 4. 子步循环 s = 1..N_sub（默认 2，即 240 Hz；可配 1..4）：
  │     a. 预测速度：v += (F_ext/m + g) h；ω 受陀螺项/外力矩的半隐式预测
  │     b. warm start：对持久行施加累积冲量
  │     c. 速度约束求解（PGS，1–2 次迭代 + 可选 relaxation）：
  │        关节 6×6 块行(软/硬) + 接触法向/摩擦行；累积冲量限幅；
  │        柔性关节按 (k,c) 或 (f_n,ζ) 走软约束系数；接触按 f_n/ζ 软化
  │     d. 位置积分：x_C += v_C h；姿态按 ω h 的指数/四元数积分；
  │        体原点由 COM 与 c_new 恢复
  │     e. 位置级纠偏（NGS/split impulse，2 次迭代）：关节位姿误差、接触穿透；
  │        不把位置修正量计入物理速度/结构载荷
  │     f. 更新接触锚点与分离量（局部锚点跨子步保持），记录约束反力估计
  │     g. 若需：对高速薄件做连续/推测碰撞检查（parking）
  ├─ 5. 结构载荷/断裂评估（步边界）：内部刚性边用账本+惯性需求（树/刚度）；
  │     簇间关节直接用约束冲量/h（剔除位置项）；时间窗/冲击损伤累积；
  │     若有断裂/释放：本步结束统一改拓扑、分簇/分船、保持质量与线/角动量
  └─ 6. 发布状态：HUD/遥测/插值；休眠判定；本地→Universe/WorldCm 同步
```

**约束数学要点**

- 单行约束速度方程：`J v + b = 0`（或软约束 `J v + b + γ λ = 0`），有效质量 `m_eff = (J M⁻¹ Jᵀ)⁻¹`；冲量增量 `Δλ = -m_eff * (J v + bias + softness)`，累积量限幅（单边 `λ_n ≥ 0`，摩擦 `|λ_t| ≤ μ λ_n`）；warm start 使用上一子步/步的累积冲量。
- 关节 6-DOF 采用锚点处 6×6 有效质量块（3 平动 + 3 转动）做块求解，避免标量行在强耦合/大质量比下收敛慢；柔性轴以 `(f_n, ζ)` 软约束系数（Catto 2011/2024）或合规度 `α = 1/k` 等价形式实现；硬轴 `α=0` 走速度投影 + NGS 位置纠偏。
- 位置级纠偏只作用于伪速度/位置（NGS/split impulse），禁止用速度层 Baumgarte 大偏置注入能量；如需 bias 必须配合 relaxation（先带 bias 求解、积分，再关闭 bias 做一次速度修正）。
- 摩擦采用二维切向锚点或按圆/方锥求切向冲量，累积向量限幅到 `μ λ_n`；静摩擦阈值与动摩擦分开配置；材料组合规则（μ 几何平均、e 取小或按材料定义）固定并文档化。
- 接触/关节反应力估计 `λ/h` 直接作为结构载荷输入的一部分；位置纠偏量不参与载荷/损伤。

## 6. 关键子系统设计

### 6.1 定步长、子步与渲染插值

- `Tick` 只向累加器注入模拟时间（受 warp/安全上限/最大追帧限制），不再立即积分余数；每个固定步 `1/120 s` 跑完整物理（`N_sub` 子步），渲染用 `alpha = Pending/dt_sim` 在上一/当前体原点位姿之间插值（姿态用四元数 slerp）更新 Actor 变换。
- 控制/资源/分级命令在固定步边界采样一次；`StepAttitudeControl`、RCS、力账本在同一时刻取值；低帧率不丢物理时间（积压上限可配置并记录丢弃计数）。
- 兼容：保留 `FCosmVesselDynamics` 旧 API 供现有数学测试；通过 `cosm.RigidBody.FixedStep` 开关逐步切默认。

### 6.2 刚体簇、质量特性与质量流

- 每个模拟步（或质量变化时）由部件质量属性重建簇：`m = Σ m_i`，`c = Σ m_i c_i / m`，`I_C = Σ(R_i I_i R_iᵀ + m_i[(d_i·d_i)E − d_i d_iᵀ])`，求逆并做合理性检查；空/奇异质量回退为安全值并记录告警。
- 燃油/烧蚀消耗改变部件质量；推力已含排气动量通量，不再对废气重复施加冲量。质量变化后以新 `c_new` 由 COM 状态恢复体原点与速度；跨体燃料转移（对接后）按配对质量搬运并在接收点计入动量，未实现前禁止跨体燃料共享（当前仍按级共享，需在 S26/S27 处理）。
- 质量属性缓存按 `TopologyGeneration + 燃料/损伤版本` 失效；小质量附件（面积极小、无受力）默认并入母簇，不单独成体。

### 6.3 关节、柔性连接、闭环、对接与分级

- **刚性簇内边**（默认焊接）：不生成动力学约束，沿用 S12 P1 的账本截面载荷（树形或 ≤128 部件的刚度方程）；>128 件保持回退策略并输出明确诊断。
- **柔性焊接/悬挂/减震器**：6-DOF 软约束，按平动/转动分别给 `(f_n, ζ)` 或刚度-阻尼；默认参数由材料/部件类型表给出并标注“估算值”；用于演示“火箭弯曲/助推器摆动/着陆腿悬挂”，不得通过统一放大强度遮盖误差。
- **铰链（Revolute）/滑块（Prismatic）/球铰（Spherical）**：轴约束 + 限位（单边冲量），可用于展开机构/着陆腿（后续阶段）；第一版先支持固定轴/轴向锁定与锁定/解锁，不要求马达。
- **闭环（支撑杆、多连接支撑、对接）**：每条冗余边生成约束行，与主关节一起迭代；当闭环静态/准静态时收敛结果应与 P1 刚度方程解一致（测试用 `BraceLoadSharing` 的 6000 N 例子做动/静对照）。`bStrutsEnabled` 的全局 2.6 倍乘子改为显式支撑杆约束/容量，不混入主连接强度。
- **分级/分离器**：释放命令在步边界移除对应边，簇/岛屿重分，子体初始速度由 `v + ω×(c_i−c)` 继承；可选的分离冲量必须成对施加并计入能量；生成 `AVessel`/残骸的规则沿用 P1（多部件→独立 `AVessel`，单件→Debris），禁止从视觉网格重建图。
- **对接**：锁定端口生成硬 Docking 约束（或合并为刚性簇，锁定条件满足后），保留端口状态/资源/控制权；解锁先移除约束再按约束冲量给两体反向相对速度；读档验证沿用 `SAVE_AND_CRAFT_FORMATS.md`。

### 6.4 接触与碰撞

- **碰撞代理**：基于 `FCosmPartPhysicsSpec` 的尺寸/形状（现有枚举与盒/胶囊/圆柱/球；凸包留扩展）为每个部件生成 1–k 个代理；支腿有独立足端代理与悬挂轴；机腹接触归属到具体部件代理，不再用整船全局弹簧。
- **宽相**：岛屿内局部 AABB 排序扫描/网格哈希；只对活动岛屿与地形/近邻体执行；休眠岛跳过。
- **地形**：用与 `CosmFlightSurface` 相同的 PQS 数学高度/法线与表面速度（含天体自转 `ω×r`）；接触法线取地形法线，摩擦目标速度为地表共转速度；不读取可见 LOD/相机高度。
- **体间接触**：不同刚体/碎片/对接船之间；同一刚性簇内与相邻绑定部件按“连接图 + 间隙恢复”过滤自碰撞（分离后按实际间隙恢复）。
- **窄相**：解析球/胶囊/盒-平面与盒-盒 SAT，通用凸体用 GJK/EPA（van den Bergen；Gilbert–Johnson–Keerthi）；流形最多 4 点并给稳定特征 ID；连续/推测接触用于高速小部件与薄件，避免隧穿。
- **摩擦/恢复**：二维切向锚点（Box2D 风格）或圆/方锥近似；静摩擦阈值、动摩擦、滚动阻力（可选）分别配置；恢复系数仅对法向相对速度高于阈值生效，避免静止抖动；能量耗散可审计（接触冲量 · 相对速度）。
- **迁移路径**：S25 先用新接触求解器复现既有四腿/机腹/斜坡/硬着陆场景并做 120/240 Hz 收敛；通过后将 `SolveGear` 退为兼容模式，最终仅保留为旧路径/参考模型。

### 6.5 力账本与执行器接入

- 保留 `FCosmForceLedger` 为唯一施力记录：扩展 `BodyId` 与接触/关节反力来源；发动机按喷口位置/推力份额入账（质量流也入账），RCS 按喷口、气动按部件（含局部空速 `v_rel + ω×r` 与方向面积/压心）、降落伞按伞绳挂点、姿态控制作为纯力偶、重力可逐部件入账并输出潮汐残差；`SumAbout` 以体 COM 汇总到求解器初始速度。
- 每个力产生点都必须能追溯 `PartIndex/InstanceId/BodyId/Source`，HUD/调试面板可下钻；禁止任何绕过账本的直接速度/位置改写（除明确的调试命令与位置纠偏伪速度）。

### 6.6 结构载荷、损伤时间窗与断裂

- **双路径载荷**：
  - 簇内刚性边：沿用并完善 P1 账本载荷（外力 + 惯性需求 `m a`、`I α + ω×Iω`），含支撑杆时解刚度方程；刚度求解器可升级为稀疏 PCG/分块求解以覆盖 >128 件（或保留回退并明确告警）。
  - 簇间动态关节：结构载荷直接取求解器累积冲量/h 投影到关节轴（拉压/剪切/弯曲/扭转），与位置纠偏无关。
- **损伤模型**（S27）：持续载荷用物理时间窗（如 0.1–0.2 s 低通/峰值包络）计算利用率；冲击用接触冲量/相对动能与实际压溃/悬挂行程换取“等效损伤增量”，避免单帧速度或单点尖峰误断；每个接头有独立容量（拉/剪/弯/扭）与损伤值 `D`，`D ≥ 1` 或单步极端超限时失效；`bStrutsEnabled` 不再全局乘强度。
- **断裂执行**：只在固定步边界统一移除失效边、重算连通分量与刚体簇；拆分保持质量、线动量与关于同一惯性点的角动量（相对误差门槛 ≤ 1e-8，近零量用绝对容差）；下一子步允许继续断裂；清空相关 warm start/接触缓存；保持 `GetLastDetachedVesselCount` 与守恒审计。
- 现有 `HardContact`/`RepeatImpact`/`LocalFracture`/`BraceRetainsBranch`/`FractureFleetRoundTrip` 作为回归门槛；新增损伤时间窗/冲量标定测试。

### 6.7 岛屿、休眠、多船、轨道托管与存档

- **岛屿**：按约束/接触合并，只求解活跃岛；未接触/无力/无控制输入的孤立刚体可直接滑行（解析/单体积分）。休眠判定用线/角速度与约束残差低于阈值持续 `T_sleep`（如 0.5–1 s），躺在地表时相对体固系为零；外部冲量/力/拓扑/时间推进唤醒。
- **多船**：只有受控、近场或有接触/交互风险的船进入多刚体求解；其余船保持现有 rails/简化 manual；10k 后台记录不建立刚体岛屿。
- **手动↔rails 交接**：切 rails 前要求内部相对速度/约束满足阈值（否则延迟到稳定或记录强制交接告警）；从 rails 恢复时从轨道根数重建各刚体局部姿态/速度（零内部相对速度），先做一次位置纠偏并记录纠偏量（不计损伤/破坏）；保留现有 `CosmFlightControlSubsystem` 的 warp 倍率上限与轨道事件契约。
- **存档**：仅当存在非刚性关节/多刚体相对状态时写入可选的局部状态（体 ID 对应 InstanceId/EdgeId、局部位姿/速度、关节损伤/锁定/释放状态）；旧档缺省全部视为刚性焊接，走现有路径加载；新档校验失败回退兼容模式并记录，不自动修复旧损伤。`CosmFlightCheckpoint` 增加对应可选字段与有限性检查。

### 6.8 性能与可观测性

- **性能策略**：刚性簇默认单刚体快速路径保持现有 `ManualScale` 水平；岛屿求解、休眠、活跃接触数上限、按岛屿自适应子步（1–4，记录选择原因）；所有内循环用平铺数组/预分配 scratch，禁止逐子步堆分配；求解顺序按稳定 ID 保证确定性（不依赖 `TMap` 遍历顺序）。
- **新增 gauges/指标**：`cosm.physics.bodies/islands/contacts/constraint_rows/solver_iterations/solver_residual/manual_substeps/max_penetration`、结构/接触能量与动量误差、休眠岛数、warm-start 命中率；`PERF-004` 追加多刚体场景（20/100/500 部件）与分位数（p50/p95/p99、max）。
- **性能门槛（待标定，先作为目标）**：默认刚性整船手动积分 p95 相对现基线不劣化 >5%；20/100/500 部件典型场景在 120 Hz 下满足实时预算（例如单次物理步 p99 分别 ≤0.5/2.0/8.0 ms，具体数值以本机基准冻结并写入性能报告）；10k 后台船不因新系统产生常驻求解成本。

## 7. 实施阶段与验收门槛

每一阶段独立提交、可单独回滚；新求解器先通过内部开关并行/影子运行，与旧路径对比日志与守恒误差达标后再切默认。

| 阶段 | 内容 | 交付物 | 必须通过 |
|---|---|---|---|
| **S24 定步长与刚体核心** | 固定步累加器（去掉尾步积分）、渲染插值、`FCosmRigidBodyState` 与质量属性/COM 转换、每子步一致的平动/转动骨架；旧单刚体路径委托新核心 | `CosmRigidBody.*`、`AVessel::Tick/IntegrateManualFlight` 拆分、CVar `cosm.RigidBody.FixedStep` | 帧率无关性（30/60/144/240 FPS 同一模拟时间轨迹一致）；无力矩不对称体 L/E 误差不劣于现值；自由落体/四腿/机腹基线不变；`ManualScale` 无回归 |
| **S25 接触与约束求解器** | 软约束顺序冲量、6-DOF 硬/软行、接触流形/摩擦锚点/warm start/NGS 或 split 位置纠偏；把腿/机腹/地形接触迁移进求解器 | `CosmConstraintSolver.*`、`CosmContact.*`、CVar `cosm.RigidBody.Solver` | 球/盒解析碰撞、斜面静/动摩擦、恢复系数、四腿偏载/斜坡/弹跳/硬着陆；120 与 240 Hz 冲量/压缩峰值差 <2%；无穿透超限/能量不增；现有 Landing/HardContact 通过 |
| **S26 多刚体、柔性连接与闭环** | 刚性簇合并；簇间柔性/铰链/滑块约束；支撑杆/对接闭环行；多体岛屿与休眠；按体汇总力账本与关节反力 | `CosmMultibody.*`、`FCosmJoint` 扩展、对接/分离接入 | 自由落体零内力（<1e-6 相对）；偏心推力力矩解析一致；悬臂/双体弹簧-阻尼解析与衰减；`BraceLoadSharing` 6000 N 静力对照；闭环无自增能；对接/解锁冲量守恒误差 ≤1e-8；1:100 质量比稳定 |
| **S27 断裂损伤、托管与存档** | 约束反力载荷/时间窗与冲量损伤、连接边扩展容量、多体拆分守恒、rails 交接与休眠重建、可选多体存档、性能场景与指标 | 损伤/断裂重构、`CosmFlightCheckpoint` 可选字段、CVar/监控看板 | `HardContact/RepeatImpact/LocalFracture/BraceRetainsBranch/FractureFleetRoundTrip` 通过；100 次手动↔rails 交接、原点重定位、183 天飞行；20/100/500 部件性能报告达标；旧档读取兼容与回滚验证 |

**推荐起点**：S24（定步长与刚体核心）优先——它风险低、可立即用现有测试钉住无回归，并为 S25/S26 提供干净的每子步状态；S25 与 S26 可按“先关节约束、后接触迁移”或“先接触、后多体”并行拆分，但任何阶段不应把旧路径删除。

## 8. 测试与验证矩阵

- **数学/守恒**：无力矩刚体（含不对称主轴）L/E 相对误差；四元数归一化误差；质量属性平行轴定理；无外力 COM 匀速直线；自由落体内部载荷≈0；约束冲量块与标量等价性；软约束单自由度解析解（频率/阻尼比）。
- **接触**：单点法向恢复系数解析；斜面临界角 `tanθ = μs`；两盒/球堆叠静置 10 s 穿透与漂移；四腿偏载静态分配（与力/力矩平衡方程对照）；不同子步/采样收敛；摩擦锚点跨步保持。
- **多体/柔性**：双体弹簧-阻尼自由响应 vs 解析（频率、衰减率、能量单调）；悬臂端载荷位移；支撑杆三点闭环对照 P1 刚度解；铰链/滑块约束误差；对接冲量/解锁动量；1:100 质量比链；确定性同输入同结果。
- **断裂/运行时**：现有 5 项断裂/着陆回归；单步极端冲击与长时间过载时间窗；拆分守恒（质量/线动量/角动量）；手动↔rails 100 次；EVA/原点重定位；旧档/新档往返；warp 上限与后台船。
- **可视化/遥测**：守恒审计（`CosmFractureConservation` 风格）、`CosmImpactTrace`、HUD 下钻（部件/接头载荷、失效原因与单位）、F4/桌面 Monitor 新指标导出。
- **性能**：`ManualScale` 回归 + 20/100/500 部件岛屿场景；p50/p95/p99/max 物理步耗时、求解残差、穿透/接触点数、内存分配；报告写入 `Saved/TestReports/Performance/` 并在验证文档记录。

## 9. 兼容性、回滚与风险

| 风险 | 缓解 |
|---|---|
| 高刚度/大质量比抖动或收敛慢 | 子步优先于迭代（Macklin 2019；Catto 2024）；软约束/6×6 块；warm start；必要时按岛屿回退 ABA/Lagrange（Featherstone/Baraff） |
| 数值耗散/自增能 | 位置纠偏只走 NGS/split impulse；避免大 Baumgarte bias 或加 relaxation；能量审计；自由转动用守恒格式 |
| 旧玩法/数值回归 | 阶段 CVar 开关、影子对照、逐阶段全量 `Tests`/`Baseline+Flight`/`ManualScale`/smoke；默认切换最后做 |
| 断错/漏断 | 载荷滤波时间窗 + 冲量/吸能；保留旧策略开关做 A/B；标定参数集中配置并注明来源 |
| 性能爆炸（500 件/10k 船） | 刚性簇归约、岛屿/休眠、只求解活跃接触、后台船不建岛屿；性能门槛不通过不切默认 |
| 存档/读档破坏 | 可选字段带缺省；旧档视为焊接；校验失败回退并记录；多体状态仅在非刚性时写出 |
| 坐标/精度（远地点、原点重定位、星系尺度） | 双精度体相对求解器坐标 + delta 更新；原点切换只改渲染/世界边界；与 `UCosmOriginSubsystem` 同步只在边界发生 |
| Unity build/命名冲突 | 新物理核心使用独立命名空间 `CosmRigidBody`/`CosmContact`，避免匿名命名空间全局常量（S18–S20 已有教训） |

回滚：每个阶段一个提交/一组提交，默认关闭新求解器；如出现回归，切回旧 CVar 路径并单独回退阶段提交；新存档字段可选且旧档可读，保证不阻断 S13–S23 现有功能。

## 10. 待确认 / 建议

1. **默认物理 tick 与子步**：维持 `1/120 s` 模拟步 + 2 子步（240 Hz 等效）是否满足性能/手感目标，或需要 1 子步 + 迭代？建议 S24 先 benchmark 再定。
2. **多刚体默认开放范围**：默认只对“含非刚性关节/分离器/支撑杆闭环/对接”的船启用多体，还是允许 VAB 中显式设置柔性段？建议先用部件/关节属性隐式启用，避免玩家无意触发高成本。
3. **柔性参数表**：初始 `(f_n, ζ)`/刚度来自估算值，需要后续材料标定与 UI 说明；先从着陆腿悬挂与分离器连接两类开始试点。
4. **是否在 S26 引入对接后的软/硬约束合并**，还是沿用手动锁定的刚性簇切换；建议用 Docking 硬约束保持连续，锁定后再延迟合并并清除缓存。

## 11. 参考文献

1. R. Featherstone, *Rigid Body Dynamics Algorithms*, Springer, 2008. （空间向量代数、RNEA/CRBA/ABA、浮动基与闭环章节）
2. R. Featherstone, D. E. Orin, "Dynamics", in *Springer Handbook of Robotics*, 2008/2016；及 R. Featherstone, D. E. Orin, "Robot Dynamics: Equations and Algorithms", Proc. IEEE ICRA 2000.
3. E. Catto, "Solver2D", Box2D blog, 2024-02-05. https://box2d.org/posts/2024/02/solver2d/ （PGS/NGS/soft constraints/TGS/XPBD 对比、warm start、累积冲量、子步、relaxation、远坐标精度）
4. E. Catto, "Soft Constraints: Reinventing the Spring", GDC 2011. https://box2d.org/files/ErinCatto_SoftConstraints_GDC2011.pdf
5. E. Catto, "Iterative Dynamics with Temporal Coherence", GDC 2005；"Fast and Simple Physics using Sequential Impulses", GDC 2006.
6. M. Macklin, M. Müller, N. Chentanez, "XPBD: Position-Based Simulation of Compliant Constrained Dynamics", ACM MIG 2016.
7. M. Macklin, K. Storey, M. Lu, P. Terdiman, N. Chentanez, S. Jeschke, M. Müller, "Small Steps in Physics Simulation", ACM SCA 2019.
8. M. Müller, M. Macklin, N. Chentanez, S. Jeschke, T.-Y. Kim, "Detailed Rigid Body Simulation with Extended Position Based Dynamics", Computer Graphics Forum 39(8):101–112, 2020. DOI: 10.1111/cgf.14105.
9. J. Bender, M. Müller, M. Macklin, "A Survey on Position Based Dynamics, 2017", Eurographics Tutorials, 2017.
10. M. Anitescu, F. A. Potra, "Formulating Dynamic Multi-Rigid-Body Contact Problems with Friction as Solvable Linear Complementarity Problems", Nonlinear Dynamics 14(3):231–247, 1997. DOI: 10.1023/A:10082923289091.
11. D. E. Stewart, J. C. Trinkle, "An Implicit Time-Stepping Scheme for Rigid Body Dynamics with Inelastic Collisions and Coulomb Friction", International Journal for Numerical Methods in Engineering 39(15):2673–2691, 1996.
12. D. Baraff, "Linear-Time Dynamics using Lagrange Multipliers", SIGGRAPH 1996, pp. 137–146.
13. J. Baumgarte, "Stabilization of Constraints and Integrals of Motion in Dynamical Systems", Computer Methods in Applied Mechanics and Engineering 1(1):1–16, 1972. DOI: 10.1016/0045-7825(72)90018-7.
14. A. Dullweber, B. Leimkuhler, R. McLachlan, "Symplectic Splitting Methods for Rigid Body Molecular Dynamics", Journal of Chemical Physics 107(15):5840–5851, 1997. DOI: 10.1063/1.474310.
15. E. Hairer, C. Lubich, G. Wanner, *Geometric Numerical Integration: Structure-Preserving Algorithms for Ordinary Differential Equations*, Springer, 2002/2006.
16. E. G. Gilbert, D. W. Johnson, S. S. Keerthi, "A Fast Procedure for Computing the Distance Between Complex Objects in Three-Dimensional Space", IEEE Journal on Robotics and Automation 4(2):193–203, 1988；G. van den Bergen, "Proximity Queries and Penetration Depth Computation on 3D Game Objects", GDC 2001 / *Collision Detection in Interactive 3D Environments*, Morgan Kaufmann, 2003.
17. O. A. Bauchau, *Flexible Multibody Dynamics*, Springer, 2011；A. A. Shabana, *Dynamics of Multibody Systems*, Cambridge University Press.（未来柔性体/梁壳扩展参考）
18. 项目内部：[S12 分部件刚体设计](PART_RIGID_BODY_S12.md)、[S12 P0](../Verification/S12_P0_RIGID_BODY_LEDGER_2026-12-22.md)、[S12 P1](../Verification/S12_P1_JOINT_LOADS_FRACTURE_2026-12-22.md)、[S4 结构图验证](../Verification/S4C_STRUCTURE_GRAPH_2026-12-15.md)。
