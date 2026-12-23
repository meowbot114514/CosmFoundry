# S27 损伤时间窗、断裂重构、托管交接与持久化设计（2026-12-23）

> 状态：已完成并通过全量回归，见 [S27 验证](../Verification/S27_DAMAGE_FRACTURE_HANDOFF_PERSISTENCE_2026-12-23.md)（S24–S27 全部完成）。
> 关联：[刚体物理方案](../Refactor/RIGID_BODY_PHYSICS_PLAN_2026-12-23.md) · [耦合审计](../Refactor/RIGID_BODY_COUPLING_AUDIT_2026-12-23.md) · [S26 设计](S26_MULTIBODY_FLEXIBLE_CLOSED_LOOP.md) · [S26 验证](../Verification/S26_MULTIBODY_FLEXIBLE_CLOSED_LOOP_2026-12-23.md)

## 1. 目标与边界

S27 是刚体物理方案（S24–S27）的收尾阶段：

1. **持续载荷损伤时间窗与冲量损伤**：把每步“单帧尖峰立即断裂”的判定升级为可配置的损伤累计模型（峰值包络 + 损伤 D），冲击走单步冲量等效损伤；极端超限仍立即断裂。
2. **连接边容量扩展**：`FCosmJoint` 增加可选剪切/弯曲/扭转容量覆盖，集中由 `JointCapacityForEdge` 解析；保留既有 `StrengthN` 与 `bStrut/bBrace` 语义。
3. **多体拆分守恒**：`FCosmMultibodySystem` 增加按失效关节移除并在步边界拆分连通分量、按 COM 合并分量与守恒审计的纯核心接口。
4. **多体 rails 交接/休眠重建**：`FCosmMultibodySystem` 增加进入 rails 前稳定性检查、内部相对运动归零与从 rails 恢复局部布局的纯核心接口，记录纠偏量且不产生损伤。
5. **可选持久化**：`FCosmVesselSystemsState` 与 `FCosmFlightCheckpoint` 增加向后兼容的关节损伤可选字段；旧档缺省视为无多体/无损伤，校验失败回退而不自动修复旧船。
6. **观测与性能**：新增 `CosmFoundry.Multibody.ScalePerformance`（20/100/500 部件纯核心 120 Hz 物理步 p50/p95/p99/max 报告与预算断言）、`CosmFoundry.Damage.*` 纯核心测试、`CosmFoundry.Flight.*` 交接/持久化回归；既有 5 项断裂/着陆回归与全量矩阵保持通过。

**不在本阶段**：不把 `AVessel` 默认手动路径切换为 S26 多体求解（普通焊接整船继续 S24/S25 单刚体快速路径 + S12 结构账本）；不新增部件碰撞代理/盒-盒 SAT/GJK；不改变既有存档 schema 版本号。S26 多体核心已可被后续阶段直接路由接入。

## 2. 损伤模型

### 2.1 纯核心 `CosmDamage.h/.cpp`

`CosmDamage::FCosmDamageOptions`：

| 字段 | 默认 | 含义 |
|---|---:|---|
| `bEnabled` | `true` | 关闭时 `Update` 只统计利用率，不累计/不返回失效 |
| `WindowSec` | `0.15` | 峰值包络指数衰减时间常数（秒） |
| `OverloadTimeSec` | `0.20` | 归一化时间尺度：包络超载量 `(U_env - 1)` 以 `(U_env - 1) / OverloadTimeSec` 的速率累计损伤 |
| `InstantBreakUtilization` | `2.0` | 单步原始利用率达到该值立即 `D = 1`（极端冲击/卡死） |
| `ImpulseDamageGain` | `0.5` | 冲量步损伤增益：`dD = max(0, U_raw - 1) * ImpulseDamageGain` |

每关节状态 `FCosmJointDamageState`（值类型，可序列化）：

- `Damage`（`D ∈ [0,1]`）：累计损伤，不自动恢复。
- `Envelope`：峰值保持包络。每步 `U_env = max(U_raw, U_env * exp(-dt / WindowSec))`。
- `LastUtilization`：本步最大模式利用率 `U_raw = max(axial, shear, bending, torsion)`，沿用 `CosmStructure::EvaluateJointUtilization`。
- `bFailed`：`D >= 1` 后置位，直到 `Reset`/拓扑重建。

`sustained` 步（`bImpulse=false`）：

```text
U_env = max(U_raw, U_env * exp(-dt / WindowSec))
if U_raw >= InstantBreakUtilization: D = 1
else if U_env > 1: D += (U_env - 1) * dt / OverloadTimeSec
clamp D to [0,1]; fail if D >= 1
```

`impulse` 步（`bImpulse=true`，如硬接触冲击）：

```text
U_env = max(U_env, U_raw)
if U_raw >= InstantBreakUtilization: D = 1
else if U_raw > 1: D += (U_raw - 1) * ImpulseDamageGain
clamp D to [0,1]; fail if D >= 1
```

性质：短于时间窗的单步尖峰（低于 `InstantBreakUtilization`）不会立即断裂，只留下少量损伤；持续过载按时间窗累积直到失效；重复冲击累计；低于额定的载荷不产生损伤（`U_raw <= 1`）。

`FCosmDamageTracker` 接口：`Configure/Reset/SetJointCount/Find/GetDamage/GetEnvelope/IsFailed/Update/CaptureStates/RestoreStates/IsValidState/ApplyImpulseDamage`。`Update` 返回 `FCosmDamageStepResult`（`NewlyFailedJoints`、`MaxUtilization/MaxEnvelope/MaxDamage`、计数），按 `JointIndex` 确定性排序；关节数量变化时 `SetJointCount` 重置（避免旧索引污染）。`RestoreStates` 要求数量一致、所有值有限、`Damage ∈ [0,1]`、`Envelope >= 0`，失败时返回 `false` 且不修改现有状态。

### 2.2 连接边容量扩展

`CosmStructure::FCosmJoint` 追加（向后兼容，默认 0 表示沿用 `StrengthN` 推导）：

- `double ShearStrengthN = 0`
- `double BendingStrengthNm = 0`
- `double TorsionStrengthNm = 0`

新增纯函数：

```cpp
FCosmJointCapacity JointCapacityForEdge(const FCosmJoint& Joint, double MomentArmM = 1.0, double FallbackStrengthN = 0.0);
```

先按 `StrengthN`（或回退强度）生成 `JointCapacityN`，再用正的非零覆盖字段替换对应模式；既有 `bStrutsEnabled` 强化保留为调用方传入的容量缩放，不再改动 `StrengthN` 本体。

### 2.3 `AVessel` 集成

- 新增 CVar `cosm.RigidBody.DamageWindow`（默认 `1`；`0` 回退旧单步 `FindOverloadedJoints(..., 1.0)` 行为）。
- `AVessel` 持有 `CosmDamage::FCosmDamageTracker JointDamageTracker`；`BuildModularAssembly`、`ResetHullSystems` 重置；每步末更新。
- 非冲击路径：每固定步用当前力账本截面载荷/边容量调用 `Update(SimSeconds, EdgeLoads, Capacities, false)`；`NewlyFailedJoints` 非空才触发 `ResolveStructuralFailure(false)`，将 `LastJointUtilization` 保持为原始最大利用率用于 HUD。
- 冲击路径：`ResolveStructuralFailure(false, ImpactAccelLocalMps2)` 以 `bImpulse=true` 更新同一 tracker；极端冲击仍由 `InstantBreakUtilization` 立即断裂，保留 `HardContact/RepeatImpact` 行为。
- 热损伤路径 `ResolveStructuralFailure(true)` 不经过时间窗，保持 `LocalFracture/BraceRetainsBranch/CommandOverheat` 语义。
- 新增只读/持久化 API（仅新增，不改既有签名）：`GetJointDamage(int32 EdgeIndex)`、`CaptureJointDamageState()`、`RestoreJointDamageState(...)`、`GetLastDamageStep()`（最近一步 `FCosmDamageStepResult`，供调试/测试）。

## 3. 多体拆分与 rails 交接（`CosmMultibody`）

### 3.1 断裂拆分守恒

`FCosmMultibodySystem::BreakJointsAndSplit(JointIndices, bRemoveJoints=true)`：

- 先记录全体原始刚体的总质量、总线动量与关于求解器原点的总角动量（同时记录各项模长和作为归一化尺度）。
- 移除指定关节（若 `bRemoveJoints`），按剩余关节做确定性连通分量分组（升序体索引）。
- 每个分量用 COM 参考状态合并（`MergeBodiesInternal(..., bComReference=true)`），保留质量/COM/惯量/线动量/角动量；不生成视觉 Actor（纯核心拆分模型）。
- 输出 `FCosmMultibodySplitResult { Components[], MassError, LinearMomentumError, AngularMomentumError, bConserved }`；误差按 `max(1, scale)` 归一，门槛 `<= 1e-8`。清空 `Islands`/唤醒状态，下一次 `Step` 重新建岛；对应“步边界统一改拓扑、下一子步允许继续断裂”。

### 3.2 rails 交接与恢复

`FCosmMultibodySystem` 新增快照式接口：

```cpp
struct FCosmMultibodyHandoffReport
{
    bool bStable = false;
    double MaxRelativeSpeedMps = 0.0;
    double MaxRelativeAngularSpeedRadPerSec = 0.0;
    double PositionCorrectionM = 0.0;
    int32 Bodies = 0;
    int32 Cycles = 0;
};

bool PrepareRailsHandoff(double MaxRelativeSpeedMps, double MaxRelativeAngularSpeedRadPerSec,
                         FCosmMultibodyHandoffReport& OutReport);
bool ResumeRailsHandoff(const FVector& CommonComPositionM, const FVector& CommonComVelocityMps,
                        const FQuat& CommonAttitude, const FVector& CommonAngularVelocityLocalRadPerSec,
                        FCosmMultibodyHandoffReport& OutReport);
```

- `PrepareRailsHandoff`：
  - 求当前质心加权 COM 位置/速度与复合刚体角速度（`MergeBodiesInternal`），测量每体 COM 相对速度与角速度差；`bStable` 表示是否低于阈值。
  - 把系统记为 rails 快照：记录各体相对参考 COM 的局部位置/姿态（以参考体姿态为局部系）；把各体速度重写为共同刚体速度 `V_com + Ω × r_i`、角速度重写为共同角速度（内部相对运动归零），保留总质量/线动量/角动量；`PositionCorrectionM = 0`（交接不移动位置）。
  - 清空 Islands/休眠，返回报告；再次调用在已有快照时先按上次快照恢复相对布局，避免丢失内部布局。
- `ResumeRailsHandoff`：
  - 要求存在快照；以传入的新共同 COM 状态重建各体：`x_i = C_com + R_new * snapPos_i`、`R_i = R_new * snapAtt_i`、`v_i = V_com + Ω × (x_i - C_com)`、`ω_i_local = R_i⁻¹ Ω`。
  - 记录 `PositionCorrectionM = max_i |x_i_new - x_i_old|`（相位/原点平移造成的布局变化，不作为损伤）；清空 Islands/快照保留可再次交接；`Cycles` 递增。
- 纯核心测试覆盖多次 100 次交接、原点平移、质量/动量保持、无 NaN、恢复后布局与共同速度一致。

### 3.3 持久化（可选字段）

- `FCosmVesselSystemsState` 追加 `TArray<double> JointDamage`、`TArray<double> JointDamageEnvelope`（旧档为空）。`IsValid` 校验有限性、`Damage ∈ [0,1]`、`Envelope >= 0`。
- `AVessel::CaptureSystemsState` 在 tracker 非空时写入数组；`RestoreSystemsState` 仅在两个数组都匹配 `StructureGraph.Joints.Num()` 且逐项合法时恢复 tracker，否则清空 tracker（旧档/拓扑变化/损坏数据回退兼容，不自动修复旧损伤）。
- `FCosmFlightCheckpoint` 追加 `UPROPERTY() TArray<double> JointDamage`、`JointDamageEnvelope`；`Resolve` 增加有限性/范围/长度一致校验；`UCosmFlightControlSubsystem::CaptureProgram` 从 `AVessel` 采集，`RestoreProgram` 新增重载在恢复 program 时同时恢复损伤数组（旧档空数组为 no-op）。
- 不改变 `UCosmSaveGame::CurrentSchema`（仍为 6）；新增字段是 USTRUCT 可选属性，旧档缺失取默认空值。存档/读档回归由 `Baseline.LegacySaveRestore` 与新增 `DamagePersistence` 测试覆盖。

## 4. 测试与验收计划

1. **`CosmDamageTest.cpp`（纯核心，Editor）**
   - `TimeWindow`：低于 1 无损伤；单步 1.6 峰值不立即断裂且包络衰减；持续 1.3 过载在解析预期时间附近失效；`U_raw >= 2.0` 立即断裂；`bEnabled=false` 无损伤。
   - `ImpulseAccumulation`：单次冲量 `U=1.4` 只增加 `0.2*Gain` 不失效；重复冲量累计到失效；`U<=1` 无损伤；`ApplyImpulseDamage` 精确累加。
   - `CapacityAndSnapshot`：`JointCapacityForEdge` 模式覆盖（剪切/弯曲/扭转）生效；`RestoreStates` 拒绝 NaN/越界/长度不匹配并保持原状态；`SetJointCount` 重置。
2. **`CosmMultibodyTest.cpp` 追加**
   - `BreakJointsAndSplit`：三体链/闭环移除关节后分量质量/线动量/角动量误差 ≤1e-8；继续 `Step` 正常。
   - `RailsHandoffCycles`：100 次 `PrepareRailsHandoff`/`ResumeRailsHandoff`、原点平移、布局/动量/无 NaN；不稳定相对速度报告 `bStable=false` 且强制归零。
   - `ScalePerformance`：20/100/500 部件链（柔性关节 + 周期支撑杆）120 Hz 纯核心步，记录 p50/p95/p99/max ms 与守恒/有限性，断言预算 ≤0.5/2.0/8.0 ms，写出 CSV 报告到 `Saved/TestReports/Performance/`。
3. **`CosmFlightDataTests.cpp` 追加**
   - `CheckpointJointDamage`：旧 checkpoint 空数组通过；合法数组往返；NaN/越界/长度不一致拒绝。
   - `LongCoast183Days`：Kepler 183 天（15,811,200 s）滑行数值有限、能量/角动量/轨道周期解析一致。
4. **玩法/编辑器回归**
   - 新增 `CosmFoundry.Flight.DamagePersistence`：在真实 `AVessel` 上设置/捕获关节损伤、保存/读档往返并校验；旧档默认空值清空。
   - 既有 `HardContact/RepeatImpact/LocalFracture/BraceRetainsBranch/FractureFleetRoundTrip`、`StructuralLoads`、`Landing.*`、`Baseline.EphemerisAndRebase` 等全量通过。
   - 100 次手动↔rails 交接在真实 `AVessel` 上验证（`CosmFoundry.Flight.RailsHandoff100`），检查每轮状态有限、rails/manual 切换稳定、质量守恒；原点重定位沿用并复跑 `Baseline.EphemerisAndRebase`。
   - 全量矩阵：Editor 全量、玩法 `Baseline+Flight`、RenderedGame 三项、ManualScale、smoke、FlightMonitor、`cosm.RigidBody.DamageWindow 0` 回滚测试。

## 5. 已知边界与风险

- 默认 `AVessel` 仍是单刚体 + 结构账本快速路径；S26 多体协同/`CosmMultibody` 拆分与交接为核心能力，游戏默认多体路由仍留后续（S27 不改变既有焊接整船与对接权威状态）。
- 损伤参数（窗口 0.15 s、过载时间 0.20 s、瞬时阈值 2.0、冲量增益 0.5）为估算原型值，集中配置并由 CVar/单元测试固定；真实材料标定与 UI 调参留给后续。
- `bStrutsEnabled` 的既有 2.6 倍强化保留为调用方容量缩放兼容行为，未重写 VAB 支撑杆模型。
- 性能场景为纯核心无渲染/无 UWorld 基准，与 `PERF-004 ManualScale` 的整机手动积分口径不同；两者分别记录。

## 6. 实施记录（2026-12-23）

落地与验证结果见 [S27 验证](../Verification/S27_DAMAGE_FRACTURE_HANDOFF_PERSISTENCE_2026-12-23.md)，实现时确定的细节：

- **损伤核心**：`CosmDamage::FCosmDamageTracker` 按 §2.1 公式实现；峰值包络在卸载后仍大于 1 的衰减窗口内会继续少量累计损伤（与峰值保持/时间窗定义一致），包络低于 1 后损伤停止增长且不愈合；`ApplyImpulseDamage` 为直接增益接口（不计 `ImpulseDamageGain` 二次缩放）。
- **容量缓存**：`AVessel` 按 `StructureGraph.Joints` 拓扑哈希（父/子索引、`bBrace`、`Type`、`bStrutsEnabled`、`CurrentStage`）缓存 `JointDamageCapacities`，只在变化时重建；每固定步仅做一次 tracker 更新。`FindOverloadedJoints` 与断裂日志也改用 `JointCapacityForEdge`，与损伤更新使用同一套边容量覆盖。
- **回路与回滚**：`cosm.RigidBody.DamageWindow` 默认 `1`；`0` 时所有载荷判定回到旧单步阈值逻辑，回滚验证 4/4 通过。
- **多体拆分/交接**：`BreakJointsAndSplit` 返回 COM 参考的分量合并态，原 `Bodies` 保持单体状态供下一步继续积分；`RailsHandoffCycles` 的 `Cycles` 在每次成功 `ResumeRailsHandoff` 时递增；`PrepareRailsHandoff` 的稳定性按相对共同刚体运动（`V_com + Ω×(C_i-G)`、`Ω`）比较，而不是简单与总 COM 速度比较（刚体整体旋转时各体 COM 速度本就不同）。
- **持久化**：`FCosmVesselSystemsState` 与 `FCosmFlightCheckpoint` 的损伤数组均为可选 `UPROPERTY`，未提升存档 schema；旧档缺省空数组清空 tracker。`FCosmVesselSystemsState::IsValid` 会把非法数组（NaN/越界/长度不一致）视为损坏状态，由既有读档校验拒绝；长度匹配但数量与当前关节数不一致时清空 tracker 并记录 `CosmDamage` 警告。
- **测试**：新增 8 项 Editor 测试（`Damage.*` 3、`Multibody.BreakJointsAndSplit/RailsHandoffCycles/ScalePerformance` 3、`FlightData.CheckpointJointDamage/LongCoast183Days` 2）与 2 项玩法测试（`Flight.DamagePersistence`、`Flight.RailsHandoff100`）；全量 213/68/3/1、smoke、Monitor 全部通过；20/100/500 部件纯核心 p99 为 0.049/0.301/1.778 ms（预算 0.5/2.0/8.0 ms），CSV 写入 `Saved/TestReports/Performance/S27_MultibodyScale_20261223-231452.csv`；`PERF-004-20261223-152553-001` p95 0.011802 ms（与 S25 持平）。
