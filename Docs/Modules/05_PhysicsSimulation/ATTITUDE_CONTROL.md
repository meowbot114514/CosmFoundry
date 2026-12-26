# 05 · 整箭力矩操控（Attitude Control v2）

> 状态：P0–P2 已实现；2026-12-25 完成矢量喷口-推力对齐、全惯量张量轮控与分离参考原点修正
> 日期：2026-12-12（2026-12-25 更新）
> 关联：[物理设计](DESIGN.md) · [飞控设计](../07_FlightControl/DESIGN.md) · [零件清单](../03_PartSystem/ROSTER.md)
> 关键代码：
> `Plugins/CosmVessel/Source/CosmVessel/Private/CosmVesselActor.cpp`（`ApplySas` 2150、`IntegrateManualFlight` 1558、角速度积分 1884）
> `Plugins/CosmVessel/Source/CosmVessel/Private/CosmRcs.cpp`
> `Plugins/CosmVessel/Source/CosmVessel/Public/CosmVesselTypes.h`

## 1. 结论

把 SAS 和摇杆从"直接改旋转"换成"姿态指令 → PD → 力矩指令 → 执行器分配 → 刚体积分"，需要四步：

1. **抽控制器**：`ApplySas` 只产出目标姿态和速率指令，不再 `SetActorRotation`。
2. **给权限**：发动机摆角、指挥舱控制力矩、RCS 力矩分配，组成整箭的可用力矩包线。
3. **统一积分**：所有力矩（推力偏心、摆角、RCS、气动、地面对抗）进同一个 `ω` 积分，姿态只由 `ω` 推出来。
4. **保留两个明确的非物理例外**：rails 上的姿态展示、落地休眠。

不这么做的代价是现在这样：271 t 的重型箭和 0.6 t 的探针用同一个 35°/s 转向，SAS 关掉后角速度还在（`ApplySas` 只改旋转、不清 `ω`），RCS 装了也不参与姿态，滚转没有任何权限来源。

## 2. 现状：三条并行的姿态路径

| 路径 | 入口 | 行为 | 后果 |
|---|---|---|---|
| A 直接旋转（SAS） | `ApplySas` 2164 `SetActorRotation(Slerp)`；2286 `RInterpConstantTo` 35°/s | 与质量、惯量、推力、RCS 无关 | 重箭转向和探针一样快；无燃料成本 |
| B 直接旋转（摇杆） | `IntegrateManualFlight` 1868–1882 `AddActorLocalRotation`（俯仰 20°/s、偏航 15°/s、滚转 30°/s） | 同样绕过物理 | 满舵时 RCS/摆角没有意义 |
| C 力矩积分 | `ThrustTorqueLocalNm`（1660）、`IntegrateRcs`（1691）、气动压心（1702–1705）→ `ω += τ/I·dt`（1884） | 真实、但被 A/B 覆盖 | SAS 开着时 C 的 `ω` 还在累积，关掉 SAS 船会自己转 |

`InertiaTensorLocalKgM2` / `InverseInertiaTensorLocalKgM2` 已按零件张量、安装旋转与平行轴合成算好（`BuildMassDistributions`、`FCosmMassDistribution::Add`、`CosmInertia`）。`InertiaDiagonalLocalKgM2` 只是张量的对角视图，留给控制器增益和 HUD。刚体积分已经使用逆张量，只差"谁来给力矩"。

> 可直接复现的现象：真空中开 SAS 保持姿态 60 s，然后把 SAS 关掉，船会带着这 60 s 里累积的 `ω` 转起来——因为 `ApplySas` 从不清零、也不驱动 `ω`。

## 3. 目标数据流

```text
输入 / 制导
  ├── 摇杆（俯仰/偏航/滚转）         → 速率指令
  ├── SAS 模式（稳定/顺行/节点/…）   → 目标姿态
  └── 节点对准（AlignmentAxis）      → 相对旋转
                    │
                    ▼
         FCosmAttitudeController
           · 误差四元数 → 轴角
           · 速率指令 = axis·min(ω_max, kθ·θ)
           · 力矩指令 = I ⊙ kω·(ω_cmd − ω)
                    │
                    ▼
         FCosmControlAllocation
           · 摆角（只在该级点火时）→ 反作用轮/CMG → RCS
           · 逐轴限幅、残差传递、速率限制
                    │
                    ▼
         刚体：ω̇ = I⁻¹(τ − ω×Iω)，q̇ = ½q⊗ω
                    │
                    ▼
         SetActorRotation(q)（唯一一处写姿态）
```

关键约束：**全船只有一处 `SetActorRotation`**（每物理子步末尾），任何模式都不得直接改姿态。

## 4. 刚体模型

### 4.1 状态

```text
q     当前姿态（世界系，actor rotation）
ω     体轴系角速度 rad/s（已有 ManualAngularVelocityLocalRad）
I     体轴系完整 3×3 张量（InertiaTensorLocalKgM2）；I⁻¹ 已滤波（InverseInertiaTensorLocalKgM2）
I_d   对角视图（InertiaDiagonalLocalKgM2，供控制器/HUD 与旧接口使用）
```

### 4.2 积分（每个 1/120 s 子步）

```cpp
// 力矩汇总：控制力矩 + 推力偏心 + 气动
FVector Tau = Alloc.TorqueNm + ThrustTorqueLocalNm + AeroTorqueLocalNm;

// 欧拉方程（对角惯量下的陀螺项）
const FVector Gyro = FVector::CrossProduct(W, Inertia * W);
W += ((Tau - Gyro) / Inertia) * Dt;

// 气动阻尼只在有大气时存在
if (bInAtmosphere) { W *= FMath::Exp(-1.4 * Dt); }
W = W.GetClampedToMaxSize(1.8);

// 四元数积分（体轴增量）
if (W.SizeSquared() > 1e-12)
{
    Q = (Q * FQuat(W.GetSafeNormal(), W.Size() * Dt)).GetNormalized();
}
SetActorRotation(Q);
```

与现状的区别只有两点：`Tau` 里多了控制器输出；`Q` 由 `W` 推出来，而不是被 SAS 直接写。

### 4.3 惯量

- 现在是**体轴对角惯量**：对轴对称火箭是精确的，对偏置载荷（侧挂、不对称空间站）会有非对角项误差。
- 先保持对角：误差只影响横滚-俯仰耦合的手感，不影响稳定性（PD 用同一对角阵）。
- P2 再决定是否升级 3×3 张量：`FCosmMassDistribution` 需要同时累计 `Σm·x·y` 等三项，积分改用 `I⁻¹`（3×3 求逆，每步一次，成本可忽略）。

### 4.4 地面

- `bTouchingTerrain && Throttle < 0.05`：本子步不施加控制力矩，`ω *= exp(-10·dt)`，避免停在发射台上自己转。
- `bLandedSleep`：完全跳过（现有行为不变）。
- 有推力时允许偏转：起飞瞬间的倾斜是玩家输入，不是 bug。

## 5. 姿态控制器

### 5.1 误差

```cpp
// 体轴系误差：把当前姿态转到目标姿态的旋转
FQuat E = Current.Inverse() * Desired;
if (E.W < 0.0) { E = FQuat(-E.X, -E.Y, -E.Z, -E.W); }  // 最短弧
const double Angle = 2.0 * FMath::Acos(FMath::Clamp(E.W, -1.0, 1.0));
FVector Axis = (Angle > 1e-6)
    ? FVector(E.X, E.Y, E.Z) / FMath::Sin(Angle * 0.5) : FVector::ZeroVector;
```

### 5.2 速率指令 + PD

```text
ω_cmd  = Axis · min(ω_max, kθ · Angle)          kθ = 2.5 /s，0.4 s 时间常数
τ_cmd  = I ⊙ kω · (ω_cmd − ω)                   kω = 6.0 /s（ω_n=3、ζ=1）
τ_cmd  = clamp(τ_cmd, ±1.2·τ_max)               先限幅再分配，避免需求爆掉
```

- **按惯量缩放**：同一 `kω` 下，重箭和探针的角加速度都受各自 `τ_max` 限制，而不会出现"重箭更迟钝"以外的差异。
- **Stability 模式**：`ω_cmd = 0`，控制器自然把 `ω` 阻尼到零——顺带修掉 §2 的残留角速度问题。
- **死区**：`Angle < 0.3° 且 |ω| < 0.01 rad/s` 时 `τ_cmd = 0`，避免 RCS 每帧点喷。
- 不用积分项。静差由"速度指令 + PD"在 0.4 s 内消掉，加了积分反而在饱和时windup。

### 5.3 模式映射

| SAS 模式 | 目标 | 备注 |
|---|---|---|
| Stability | 激活时捕获的 `SasHoldRotation` | `ω_cmd = 0` |
| Prograde / Retrograde | `±UniVelMps` | 上参考用当地垂线 |
| RadialOut / RadialIn | `±(UniPos − BodyPos)` | 上参考用速度方向 |
| Normal / AntiNormal | `±(radial × velocity)` | |
| Node / AntiNode | 节点 Δv 方向 | |
| Target / AntiTarget | 目标方向 | |
| Node + `AlignmentAxis` | `FindBetweenNormals(q·axis, Guidance)` | 返回**相对**旋转，不构造绝对姿态 |
| 摇杆 | 体轴速率指令 | `ω_max` 按档位：俯仰 20°/s、偏航 15°/s、滚转 30°/s，再被权限裁 |

`Node + AlignmentAxis` 注意坐标系：`FindBetweenNormals` 给的是世界系旋转 `T`，体轴误差是 `q⁻¹·T·q`，要把轴转到体轴系再进控制器。

## 6. 执行器与分配

### 6.1 可用力矩

| 执行器 | 力矩 | 前提 | 成本 | 备注 |
|---|---|---|---|---|
| 发动机摆角 | `Σ Tᵢ·sinδ_max·力臂ᵢ` | 该级 `Throttle>0.05` 且有燃料 | 无（推力损失 0.4%） | 单台芯级发动机**没有滚转权限**（力臂在轴线上投影为 0） |
| 反作用轮 / CMG | 每轴 `τ_rw` | 有电（接入后） | EC | 唯一在滑行段长期可用的零燃料力矩源 |
| RCS | 由喷口布局解出 | 该级有燃料 | 推进剂 | 要求**零净力**纯力矩分配 |
| 气动舵面 | `q·S·C_L·臂` | 有大气、有翼面 | 无 | 本设计不做（现无舵面零件） |

### 6.2 分配顺序

```text
τ_remain = τ_cmd
1. 摆角：按轴限幅，τ_remain -= τ_gimbal
2. 反作用轮：按轴限幅，τ_remain -= τ_rw
3. RCS：零净力最小二乘解 τ_remain，残差丢弃
```

- 顺序理由：摆角免费、CMG 只费电、RCS 费燃料。
- **逐轴限幅**而不是整体缩放：滚转权限通常最小，不能因为滚转需求把俯仰力矩也砍掉。
- 分配结果写回 `FCosmRcsSolution`（复用现有 HUD 的力/剩余力矩显示）和摆角状态（给喷口/发动机模型做视觉偏转）。

### 6.3 权限 vs 惯量：四台参考箭

按 `I = m·L²/12`、摆角 3–5°、力臂 0.35 L、RCS 4 块、CMG 2/10/40/120 kN·m（指挥舱内置）估算：

| 参考箭 | I (kg·m²) | 摆角 τ | 90° 用时 | RCS τ | 90° 用时 | CMG τ | 90° 用时 |
|---|---|---|---|---|---|---|---|
| R0 0.625 | 4.7e2 | 0.7 kN·m | 2.1 s | — | — | 2 kN·m | 1.2 s |
| R1 1.25 | 3.3e5 | 103 kN·m | 4.5 s | 17 kN·m | 11 s | 10 kN·m | 14 s |
| R2 2.5 | 5.7e6 | 1 281 kN·m | 5.3 s | 67 kN·m | 23 s | 40 kN·m | 30 s |
| R3 3.75 | 9.8e7 | 6 040 kN·m | 10 s | 158 kN·m | 62 s | 120 kN·m | 72 s |

结论：

1. **点火段靠摆角**：R1–R3 都能在 5–10 s 内转 90°，和现在的手感差得不多。
2. **滑行段只能靠 CMG/RCS**：R3 转 90° 要 1 分钟以上，这是物理结果，不是 bug。
3. **滚转是最弱轴**：单芯级发动机滚转权限为 0，R3 仅靠 RCS 滚 90° 要 3 分钟。需要把 CMG 力矩做进指挥舱（见 §7），或接受"大箭滚转慢"。
4. 现在的 35°/s 手感，对 R3 等价于 **60 000 kN·m** 的力矩——是摆角权限的 10 倍。这就是"魔法"的量级。

### 6.4 RCS 纯力矩分配

现有 `CosmRcs::Allocate` 是"沿平移方向 + 平衡力矩"。新增一个对偶入口：

```cpp
// 目标：τ ≈ τ_des，ΣF ≈ 0，喷口只开不反
FCosmRcsSolution AllocateTorque(
    TConstArrayView<FCosmRcsJet> Jets, const FVector& WetCenterM,
    const FVector& DesiredTorqueNm, TConstArrayView<double> StageFuelKg);
```

做法复用现有的有界最小二乘（`CosmRcs.cpp` 47–71 的迭代），把目标从"力"换成"力矩 + 零净力惩罚"：

```text
最小化  w_f·|ΣF|² + |τ_des − Σ(rᵢ×Fᵢ)|²   s.t. 0 ≤ aᵢ ≤ 1
```

6 向喷口块在四个象限对称布置时，俯仰/偏航/滚转都可解；只有单侧喷口的船会在某个轴上留残差——这是正确行为，HUD 应该显示残差而不是假装转过去了。

### 6.5 摇杆

摇杆不再是 `AddActorLocalRotation`，而是 `ω_cmd`：

```text
PitchInput → ω_cmd.x = ±20°/s
YawInput   → ω_cmd.z = ±15°/s
RollInput  → ω_cmd.y = ±30°/s
```

SAS 关闭时：摇杆给速率，松杆后 `ω_cmd = 0`（阻尼停止），而不是像现在这样松杆即停、满舵瞬时转。

## 7. 数据模型

### 7.1 `UPartDefinition` 新字段

| 字段 | 类型 | 默认 | 用途 |
|---|---|---|---|
| `GimbalRangeDeg` | double | 0 | 摆角上限；液体发动机 3–5°，SRB 0 |
| `GimbalRateDegPerSec` | double | 20 | 摆角速率，防止瞬时满偏 |
| `ControlTorqueNm` | double | 0 | 指挥舱内置 CMG/反作用轮力矩（每轴） |
| `ControlECPerSec` | double | 0 | 控制力矩的耗电（06 接入后生效） |

推荐值：

| 零件 | 摆角 | 控制力矩 |
|---|---|---|
| `engine_spark` / `engine_mite` | 3° | — |
| `engine_terrier` / `kestrel` / `vac_m` / `vac_xl` | 3° | — |
| `engine_reliant` / `forge` / `mainsail` / `heavy` | 5° | — |
| `srb_hammer` / `srb_kickback` | 0° | — |
| `probe_octo` / `probe_mini` | — | 2 kN·m |
| `pod_mk1` / `lander_can` | — | 10 kN·m |
| `pod_mk2` | — | 40 kN·m |
| `pod_mk3` | — | 120 kN·m |

> 这张表会改动 [ROSTER](../03_PartSystem/ROSTER.md) 的两条结论：发动机要带摆角、指挥舱要带控制力矩。ROSTER §10 里"不做反作用轮"的前提是"SAS 直接插值"；力矩模型落地后，滑行段唯一的零燃料力矩源就是它，需要重新评估（指挥舱内置是最省零件的做法）。

### 7.2 与零件清单的关系

- 79 件不需要新增件：摆角进发动机、CMG 进指挥舱，零件数不变。
- 如果要做空间站姿态控制，再加 1 件 `cmg_module`（2.5 m，120 kN·m，费电），作为 W4 可选项。
- 数据仍然走 ROSTER §8 的内容 schema v2；旧 craft 读档时按 PartId 重新解析定义，自动获得新字段，不需要逐船迁移。

### 7.3 状态与存档

`FCosmVesselSteeringState` 增加：

```cpp
UPROPERTY() FVector GimbalDeflectionRad = FVector::ZeroVector;  // 每轴等效偏角
UPROPERTY() FVector WheelMomentumNmS = FVector::ZeroVector;     // CMG 角动量（P2）
UPROPERTY() FVector RateCommandLocalRad = FVector::ZeroVector;  // HUD/遥测
```

旧档缺字段按零值读，`FCosmFlightCheckpoint` 的 NaN/归一化校验同步加三条。控制器本身是纯函数（状态 + dt → 力矩），固定 1/120 s 子步，可重放。

## 8. 明确的非物理例外

| 场景 | 处理 | 理由 |
|---|---|---|
| rails 上的姿态 | 保留运动学对齐（`SetActorRotation`），速率降到 15°/s | rails 上没有力矩积分；姿态只影响展示，不影响轨道；地图 SAS 需要它 |
| `bLandedSleep` | 跳过控制 | 静止状态，等价于锁定 |
| 无任何权限 | 不旋转，HUD 显示 "NO ATTITUDE CONTROL" | 物理正确；比偷偷转更诚实 |
| demo/自动化回退 | `CosmCheats::bArcadeAttitude` 恢复旧 35°/s | 只给测试/演示，默认关 |

第一条例外必须写进文档和 HUD 提示，否则玩家会以为"在轨转向不用燃料"。

## 9. 迁移计划

| 阶段 | 内容 | 行为变化 | 验收 |
|---|---|---|---|
| P0 ✅ | 抽出 `CosmAttitude` 纯函数（误差/轴角/PD/限幅）+ 单测；`ApplySas` 改为"产出目标姿态"但仍 `SetActorRotation` | 无 | 现有 62+17 项测试全绿；转向时序逐帧一致 |
| P1 ✅ | 加 `FCosmControlAuthority` + 合成力矩，SAS 改走完整分配+积分，保留 `bTorqueAttitude` 回退 | 无（数值等价） | 基线测试通过；新增"关 SAS 后不再自转" |
| P2 ✅ | 真实权限：摆角/CMG/RCS 权限模型、零件字段，严格权限成为默认 | 严格模式下手感比旧合成路径重一档；`cosm.ActuatorAuthority=0` 可回退 | `CosmFoundry.Vessel.ActuatorAuthority`；编辑器 150/150、玩法 50/50、渲染 4/4 |

P2 进度（2026-12-15）：`CosmActuators` 给出摆角/RCS/反作用轮的逐轴上限、电力与推进剂门槛、轮动量饱和与逐轴钳制；`StepAttitudeControl` 每次计算权限并在 HUD 显示 `AUTH`/`RW sat`。严格权限已是默认（`cosm.ActuatorAuthority=1`）：
反作用轮在 `RebuildActuatorCache` 中按船体惯量定级（6 rad/s²、1 rad/s），角速度指令限制在轮可保持值的一半，`cosm.ActuatorAssist` 默认回到 1，只作细调。早期“翻默认即燃料不足”的真正原因是默认飞船部件没有摆角/反作用轮（权限恒为 0），不是助力倍率；补齐并按惯量定级后，严格模式全量转绿、既有基线数值不变。详见 [S3c 验证记录](../../Verification/S3C_ACTUATOR_ROOT_CAUSE_2026-12-15.md)。
| P3 | 调参（kθ/kω/ω_max、CMG 数值）、HUD 权限条、遥测字段、重录基线 | 最终手感 | 手工飞完 M0–M4；`Tests/Stage0Baseline.md` 复跑 |

P1 的"合成力矩"是关键：它把管线换掉但输出和现在完全一致，任何回归都能确定是管线问题而不是调参问题。

## 10. 测试

### 10.1 纯函数

```text
CosmFoundry.Attitude.ErrorShortestArc    // q 与 -q 给同一轴角，不出现 358°
CosmFoundry.Attitude.PDResponse          // 一阶惯性对象 2 s 内收敛到 0.5°
CosmFoundry.Attitude.Saturation          // 需求超权限时输出被限幅，无 NaN
CosmFoundry.Attitude.InertiaScaling      // 惯量 ×2，角加速度 ×0.5
```

### 10.2 执行器

```text
CosmFoundry.Vessel.ActuatorAuthority      // 摆角/RCS/轮上限、电力与燃料门槛、动量饱和、逐轴钳制
CosmFoundry.Attitude.GimbalScalesWithThrottle  // 油门 0 → 摆角力矩 0（并入 ActuatorAuthority）
CosmFoundry.Attitude.RollNeedsCmgOrRcs         // 单芯级发动机滚转权限为 0，残差非零
CosmFoundry.Attitude.RcsTorqueZeroForce        // 纯力矩分配 ΣF < 1% 推力
CosmFoundry.Attitude.ZeroAuthorityNoRotation   // 无权限时不转（不是慢转）
```

### 10.3 集成

```text
CosmFoundry.Attitude.SettleToPrograde     // 从 90° 偏差出发，3 s 内 <2°
CosmFoundry.Attitude.NoResidualSpin       // SAS 保持 60 s 后关闭，ω < 0.01 rad/s
CosmFoundry.Attitude.GroundNoSpin         // 台架满舵不自转
CosmFoundry.Attitude.StageInertiaJump     // 分级瞬间惯量突变不振荡
```

### 10.4 基线

`CosmFoundry.Baseline.*` 的上升、节点点火、对接接近三条要重录；预期差异只来自"对准时间变长"，`AdvanceBurn` 的 5° 门限（`CosmFlightControlSubsystem.cpp` 219）本来就等待对准，不需要改逻辑。

## 11. 风险与取舍

1. **手感变慢**：R3 滑行段 90° 要 1 分钟。缓解：CMG 数值按档位调、HUD 显示权限、接受"大箭就是慢"；不接受就上 `bArcadeAttitude`。
2. **滚转是硬伤**：单发动机没有滚转权限。必须靠指挥舱 CMG 或 RCS；零件表要把 CMG 数值当一等参数。
3. **测试时长**：物理收敛需要真实秒数，单测要用固定 dt 快进，不能等实时。
4. **旧 craft**：读档按 PartId 重新解析，自动拿到摆角/CMG；只有自定义 Mod 发动机缺省 0，需要在内容 schema 里给默认值。
5. **气动舵面**：本设计不做，再入段的姿态仍靠 RCS/CMG；等有舵面零件再补一条力矩源。
6. **对接组合体**：客船的 RCS/发动机目前不参与母船权限（`BuildJets` 只读本船定义）。P2 先把母船做对，组合体权限作为 P3。

## 12. 和现有文档的关系

- [05 DESIGN](DESIGN.md) §6 气动/热/结构之后接本文；刚体姿态从"直接旋转"升级为"力矩驱动"。
- [07 DESIGN](../07_FlightControl/DESIGN.md) §2 SAS 的"每帧计算目标旋转并施加角速度/姿态修正"改为"计算目标姿态，由控制器输出力矩"。
- [03 ROSTER](../03_PartSystem/ROSTER.md)：发动机补 `GimbalRangeDeg`、指挥舱补 `ControlTorqueNm`；§10"不做反作用轮"待重新评估。

## 13. 实现状态

### P0（已完成）

| 文件 | 内容 |
|---|---|
| `Plugins/CosmVessel/Source/CosmVessel/Public/CosmAttitude.h` | `ErrorQuat` / `ToAxisAngle` / `RateCommand` / `TorqueCommand` / `IntegrateRate` / `IntegrateRotation` / `FCosmControlAuthority` |
| `Plugins/CosmVessel/Source/CosmVessel/Private/CosmAttitude.cpp` | 纯函数实现；最短弧、四元数归一化、对角惯量 + 陀螺项 |
| `Private/Tests/CosmAttitudeTest.cpp` | 5 项测试（见下） |
| `CosmVesselActor.h/.cpp` | `ApplySas` 拆成 `BuildAttitudeDemand` + 运动学应用；模式逻辑原样搬移 |

`BuildAttitudeDemand` 产出 `FCosmVesselAttitudeDemand`（目标旋转、目标四元数、速率上限、是否相对对准）。`ApplySas` 仍按旧行为 `SetActorRotation`，所以 P0 对飞行数值没有影响。

### P1（已完成）

- `AVessel::StepAttitudeControl` 在 `IntegrateManualFlight` 内、`ω` 积分之前运行：
  `误差 → 速率指令 → 力矩 → 加入本步 TorqueLocalNm`。
- 合成权限 `τ_max = I · 100 rad/s²`（`CosmVesselSyntheticAngularAccelRadPerSec2`）：足以在一个 1/120 s 步内把角速度设到 35°/s，因此轨迹与旧的 `RInterpConstantTo` 等价，同时把 `ω` 归零——顺带修掉"关 SAS 后自转"。
- `bTorqueAttitude`（默认 true）保留运动学回退；rails 仍走 `ApplySas`（§8 的例外）。
- 手动摇杆仍直接旋转（P2 才改速率指令），因此 P1 不改变操控手感。

### 验证

```text
CosmFoundry.Attitude.ErrorShortestArc
CosmFoundry.Attitude.RateCommand
CosmFoundry.Attitude.TorqueCommand
CosmFoundry.Attitude.Integrate
CosmFoundry.Attitude.SettleWithoutOvershoot
```

结果：编辑器自动化 90/90、玩法基线 22/22 通过；`CosmFoundryEditor` Win64 Development 编译通过。

- `-TestFilter CosmFoundry.Attitude`：5/5
- `-TestFilter CosmFoundry`：90/90
- `-Game -TestFilter CosmFoundry.Baseline`：22/22

### P2（已完成）

- `CosmActuators` 按轴给出摆角/RCS/反作用轮上限（含电力、推进剂、轮动量饱和与逐轴钳制）。
- `RebuildActuatorCache` 按当前级活动发动机刷新摆角范围/速率，反作用轮按船体惯量定级（6 rad/s²、1 rad/s，随 `UpdatePhysicsMass` 在燃烧/分级后刷新），轮容量不小于安装的部件名义值。
- `StepAttitudeControl` 在严格权限模式下统一处理 SAS 与手动摇杆（`BuildAttitudeDemand` 返回 false 时仍按摇杆速率指令走力矩路径）；旧运动学旋转仅在 `!bTorqueAttitude` 回退时保留。

### 矢量喷口与动量轮（2026-12-25 已完成）

- **喷口方向**：`AVessel::UpdateEngineGimbal` 把方向输入（现有摇杆轴映射：X 滚转、Y 俯仰、Z 偏航）映射为 `EngineGimbalDeflectionRad`（X/Y 横向倾角切线，Z 为偏置发动机的切向滚转分量），按 `CachedGimbalRangeRad` 与 `CachedGimbalRateRadPerSec` 限幅限速；无输入、无燃料、损坏或无推力部件时目标回零（回中）。自动姿态控制（SAS/制导且无摇杆输入）下，`ComputeEngineTrimDeflectionLocal` 用活动发动机的线性化力矩方程求配平偏角，使推力线穿过当前湿质心（横向质心偏置不再由反作用轮长期抵消而饱和）；摇杆输入优先，松杆后回中/回配平。`ComputeEngineThrustDirectionLocal` 与 `GetEngineNozzleDirectionLocal(PartIndex)` 给出与喷口视觉一致的推力方向；小型船（非批处理视觉）在 `UpdateEngineVisuals` 同步倾斜发动机网格。
- **推力一致**：解析与 Chaos 路径均按每个活动发动机的安装点与 `DirLocal` 施加真实推力（Chaos 用 `AddForceAtWorldCm` 在安装点施加 N→kg·cm/s² 力），引擎力矩进力台账；`StepAttitudeControl` 从需求总力矩中扣除 `ThrustTorqueLocalNm`，仅将残差分配给反作用轮/RCS，摆角力矩不再作为虚拟权限叠加。
- **动量轮/完整惯量**：`TorqueCommandTensor` 用全 3×3 `InertiaTensorLocalKgM2` 计算 `I·α + ω×(Iω)`（陀螺补偿）；`StepAttitudeControl` 的速率误差与限幅按该张量计算，`WheelMomentumNms` 按 `CachedWheelTorqueNm/CachedWheelMomentumNms` 积分并受饱和约束。
- **Chaos 刚体质量/惯量**：`ACosmChaosVesselBody` 每个部件碰撞盒的 `UPhysicalMaterial` 按部件当前质量（干重 + 该级填充燃料）设置密度且 `RaiseMassToPower=1.0`，根盒仅 1 g；`UpdateMassProperties` 在燃料消耗时刷新各盒密度并用 COMNudge 对齐解析湿质心，使 Chaos 实际质量/惯量与质量分布一致（此前根盒 override + 子盒自动质量导致 26 t vs 17 t 及惯量失真）。
- **参考原点**：分级时母船保留原参考原点（避免上升/制导出现位置阶跃）；新释放的完整子船若为小型（≤128 部件）则调用 `RecenterReferenceOriginToCenterOfMass` 把自身原点移到湿质心；`CosmConstraintSolver` 在纯力矩/气动阻尼改变角速度后补偿参考原点速度 `v_ref = v_com − R(ω×c)`，刚体绕真实质心旋转。
- **完整子级分离与残骸**：无 decoupler 的 ≤128 部件小级合成为完整子 `AVessel` 释放（默认冲量 `(0,0,-1.5)`，作用点取子级质心）；分离后的父子/残骸兄弟获得 2 s 碰撞豁免（`AVessel::SetSeparationCollisionGrace` / `ACosmDebris::SetSeparationGrace`），`ResolvePair` 接触点改为两表面点中点且仅在 `NormalSpeed ≤ 0.05` 时做 55% 温和位置修正；碰撞后立即 `SyncVisualTransform` 消除一帧拖影。
- **测试/状态**：`FCosmVesselSteeringState` 追加 `GimbalDeflectionRad`/`WheelMomentumNms`（老档按零读，校验加 NaN 检查）；新增 `CosmFoundry.Attitude.TorqueCommandTensor`、`CosmFoundry.Part.StageWithoutDecouplerKeepsHull`、`CosmFoundry.Flight.VectorEngineWheel`、`CosmFoundry.Flight.SeparationCollisionGrace`。

### RCS 总开关与按住平移（2026-12-25 已完成）

- `FCosmVesselSteeringState` 末尾追加 `bRcsEnabled = true`（旧档缺字段默认开启），`CaptureSteeringState`/`RestoreSteeringState` 往返，`CosmFlightCheckpoint` 的持久状态判据包含关闭状态。
- `SetRcsEnabled(false)` 立即调用 `StopRcs()` 清空定时脉冲与按住平移；`BuildActuatorAuthority` 在关闭时不传入 `RcsJets`，SAS/手动姿态的 RCS 权限归零；`GetRcsAuthority`、`RequestRcsPulse`、`SetRcsTranslationInput` 与 `IntegrateRcs` 同步门控。
- 持续平移输入 `SetRcsTranslationInput(LocalTranslation, bBalance)` 在本地轴限幅 1，首次激活时退出 rails/时间加速；`IntegrateRcs` 优先处理持续输入（不扣脉冲计时），按供电/燃料/损伤/对接门控与湿质心平衡分配喷口并记入力台账；非玩家控制时清除输入。
- 近地 Chaos 路径 `TickChaosSurface` 在发动机后调用同一 `IntegrateRcs`，按 `LastRcsStepFraction × JetFractions` 用 `AddForceAtWorldCm` 在每个喷口安装点施加力，获得与解析路径一致的平移和配平力矩。验证见 [RCS 操作方案验证](../../Verification/RCS_CONTROLS_2026-12-25.md)。

### 手动滚转与摆角闭环（2026-12-27 已完成）

- **问题**：旧 `UpdateEngineGimbal` 在摇杆输入时开环输出满偏角，`StepAttitudeControl` 又同时用反作用轮维持指令角速率；到达指令角速率后喷口仍满偏，持续产生推力力矩（演示火箭约 408 kN·m，反作用轮容量 ≈ 416 kN·m·s，约 1 s 饱和）。长按后释放，反作用轮无自由力矩可用，只能按反向键用摆角抵消残余滚转。SAS 关闭时无输入早退，`§6.5` 设计的“松杆 ω_cmd=0 阻尼停止”未实现。
- **修复**：`StepAttitudeControl` 在 SAS 关闭、无摇杆输入、`ω > 1e-4 rad/s` 且松杆阻尼窗口（`SasOffReleaseDampTimeSec`，2 s，只在摇杆输入期间武装）未过期时按 `RateCmd=0`、6/s 增益走执行器阻尼，角速度低于静止阈值后清空窗口，避免把 SAS 关且无操控时的自然偏置推力力矩（`Baseline.PartMassAndThrust`）也抵消；`UpdateEngineGimbal` 在推力中（`Throttle>0.01 && MaxThrustN>0 && 有燃料`）改用 `SolveEngineThrustTorqueDeflectionLocal(DesiredTorque)`：以线性化模型 `tau(T) = Tau0 + J·T`（按 `MaxThrustN·Throttle` 归一化，含质心配平 `Tau0`）求解摆角——摇杆输入时取与 `StepAttitudeControl` 相同的速率指令与惯量张量，SAS/制导时 `Desired=0`（等价配平），SAS 关闭且推力中无输入时用 `-I·6·ω` 参与残余滚转阻尼；无推力时保留原摇杆→喷口开环视觉映射。`ComputeEngineTrimDeflectionLocal()` 现为 `SolveEngineThrustTorqueDeflectionLocal(0)` 的包装。
- **验证**：`CosmFoundry.Flight.ManualReleaseDampsSpin`（SAS 关与 SAS Stability 各点火长按 `A` 4 s，释放 1.5 s 后 `|ω|` 分别为 0.00010 / 0.00000 rad/s，摆角回中）、`CosmFoundry.Flight.VectorEngineWheel` 通过。详见 [SKY_AND_MANUAL_CONTROL_2026-12-27](../Verification/SKY_AND_MANUAL_CONTROL_2026-12-27.md)。

### 后续待办

1. 摆角/CMG 高阶分配（摆角力矩闭环响应、RCS 零净力最小二乘）与 HUD 权限条。
2. `BuildAuthority` 取代合成常量；按轴限幅 + 优先级分配（摆角 → CMG → RCS）。
3. RCS 纯力矩分配 `CosmRcs::AllocateTorque`。
4. 摇杆改 `ω_cmd`，删除 `AddActorLocalRotation` 分支。
5. 摆角视觉、HUD 权限条、`FCosmVesselSteeringState` 新字段。