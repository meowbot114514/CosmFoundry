# 矢量喷口、动量轮、分离参考原点与残骸去抖验证（2026-12-25）

> 触发：矢量喷口引擎推力方向需与喷口方向一致并随方向输入偏转/回中；动量轮转向需按整体质量分布计算；分级后分离子船/部件转向中心不正确、残骸轨道碰撞抖动拖影、无 decoupler 分级全部散架。  
> 结论：**通过**。Build 成功；Flight 54/54（含 Landing 12/12、`InterplanetaryWindow`、`VectorEngineWheel`、`SeparationCollisionGrace`）、Editor 228/228、Baseline 29/29、Rendered 8/8、VisualizationWindows 1/1、`cosm.Chaos.SurfacePhysics=0` Landing 12/12、AutoTransfer smoke PASS；详见 §2。

## 1. 实现

### 1.1 矢量喷口与推力方向

- `AVessel::UpdateEngineGimbal`：将方向输入映射为 `EngineGimbalDeflectionRad`（X/Y 横向切线倾角；Z 为偏置发动机切向滚转分量），按 `CachedGimbalRangeRad` 限幅、按 `CachedGimbalRateRadPerSec` 限速；输入轴沿用旧 `FRotator` 杆量：X=roll、Y=pitch、Z=yaw，俯仰正值向局部 -X 偏转。无摇杆/无燃料/失去操作能力/无推力时目标回零（回中）。
- `AVessel::ComputeEngineTrimDeflectionLocal`：自动姿态保持（SAS 或制导有效且无摇杆输入）下，按当前级活动发动机安装点与质心位置求解线性化力矩方程，给出把推力合力线配平到湿质心的偏转目标；摇杆输入优先。这样横向质心偏置（如太阳板/电池不对称）产生的持续推力力矩由发动机摆角物理抵消，反作用轮不再整段燃烧积累动量至饱和。
- `ComputeEngineThrustDirectionLocal` / `GetEngineNozzleDirectionLocal(PartIndex)`：按各发动机自身摆角范围、安装半径与全局偏转给出实际喷口/推力方向；`UpdateEngineVisuals` 将小型非批处理船的发动机网格同步倾斜。
- 推力施加：解析路径与 Chaos 路径均按每个活动发动机安装点和 `DirLocal` 施力（Chaos 使用 `AddForceAtWorldCm`，N×100→kg·cm/s²），引擎力矩进入力台账/刚体力矩；`StepAttitudeControl` 计算需求总力矩后扣除 `ThrustTorqueLocalNm`，仅将剩余力矩分配给反作用轮/RCS，不再把摆角当作虚拟权限叠加。

### 1.2 动量轮与完整质量分布

- `CosmAttitude::TorqueCommandTensor`：用完整 3×3 `InertiaTensorLocalKgM2` 计算 `I·α + ω×(Iω)`（陀螺补偿）并逐轴限幅；`StepAttitudeControl` 使用该函数处理 SAS 目标姿态与手动速率指令（旧直接写姿态仅在 `!bTorqueAttitude` 保留）。
- `RebuildActuatorCache` 在 `UpdatePhysicsMass` 中随燃烧/分级后的湿质量分布刷新反作用轮能力（6 rad/s²、1 rad/s 存储，安装名义值为下限）与摆角范围/速率缓存；`WheelMomentumNms` 按 `IntegrateWheelMomentum` 积分并受饱和、动力与推进剂条件约束。
- `FCosmVesselSteeringState` 追加 `GimbalDeflectionRad`、`WheelMomentumNms`（USTRUCT 字段追加，旧档读取为零值），`CosmFlightCheckpoint` 加 NaN 与持久状态校验。

### 1.3 近地 Chaos 刚体质量/惯量与入场同步

- `ACosmChaosVesselBody` 根盒仅保留 1 g 质量；每个部件碰撞盒使用独立 `UPhysicalMaterial`，按部件当前质量（干重 + 该级填充燃料）和盒体积换算密度，并设 `RaiseMassToPower=1.0`（默认 0.75 会把形状质量压低约 8 倍）。`UpdateMassProperties` 在燃料消耗/烧蚀时刷新各盒密度，重新获取自动质心后用 `COMNudge` 对齐解析湿质心，使 Chaos 实际总质量、质心与惯量来自真实质量分布（修复前根盒 override + 焊接盒自动质量导致质量与惯量失真）。
- `AVessel` 满足 Chaos 近地条件后先 `bChaosEntryArmed` 待入 1 tick 再 `EnterChaosSurface`：PQS 运动学碰撞 twin 在创建后的首个物理步才建立表面速度，若同帧创建飞船刚体，首步会把共转速度在 6° 坡面法向上的 ~11 m/s 分量当成撞击（`SlopeSupport` 舱被弹飞），待入一帧后入场接触速度正常（`SlopeSupport` 12/12 通过）。

### 1.4 分离参考原点、完整子级与残骸

- `CosmConstraintSolver`：解析刚体在纯力矩/气动阻尼更新角速度后，补偿参考原点速度 `v_ref = v_com − R(ω×c)`（`OffsetBefore - OffsetAfter`），旋转围绕真实质心而非旧参考原点。
- `AVessel::RecenterReferenceOriginToCenterOfMass`：平移活动部件 `RelTransform`、视觉网格/基变换、`AeroParts` 位置，并按 `+R*C`、`+R*(ω×C)` 更新参考原点位置/速度、湿质心/惯量/回收缓存/相机结构中心。
- 分级（`InputStage`）：母船保留原参考原点（避免 `InterplanetaryWindow`/上升/着陆制导出现位置阶跃）；父船受反向分离冲量时，角冲量带来的参考原点速度偏移被扣除，使质心速度改变量恰为线冲量/质量且线动量、系统角动量守恒。新释放的完整子船（≤128 部件）重定位到自身湿质心。
- 无 decoupler 的 ≤128 部件小级在 `InputStage` 合成完整子 `AVessel` 释放（默认冲量 `(0,0,-1.5)`，作用点取子级质心；`BuildSubVesselDefinition`）；>128 部件压力夹具沿用逐部件 `ACosmDebris` 批路径。
- 碰撞去抖：父子 `AVessel` 与残骸兄弟/残骸-母船通过 `SetSeparationCollisionGrace` / `SetSeparationGrace` 获得 2 s 分离碰撞豁免（残骸以 `Age`，船以宇宙时）；`ResolvePair` 接触点改为两表面点中点，仅在 `NormalSpeed ≤ 0.05` 时做 55% 温和位置修正；`ResolveCollisions` 结束立即 `SyncVisualTransform` 发布修正位姿，消除碰撞后一帧拖影/抖动；`JettisonFairings` 同样施加 2 s 豁免。

### 1.5 新增/更新测试

- `CosmFoundry.Attitude.TorqueCommandTensor`：非对角惯量耦合、陀螺补偿符号、逐轴限幅。
- `CosmFoundry.Part.StageWithoutDecouplerKeepsHull`：无 decoupler 分级产出完整 2 部件子船、父船保留原参考、子船质心重定位、零残骸、2 s 碰撞豁免生效并过期。
- `CosmFoundry.Flight.VectorEngineWheel`：物理 Up 键输入使喷口向局部 -X 偏转、喷口/推力方向一致、俯仰速率指令与角速度达到、反作用轮累积动量、松键后喷口回中。
- `CosmFoundry.Flight.SeparationCollisionGrace`：重叠分离残骸在 2 s 豁免期内无接触/冲量；豁免过期后恢复接触，视觉变换与修正后宇宙位姿一致。
- `SeparationConservation`：质心参考系线动量/角动量守恒与父船参考原点保留后的质心速度校正。

## 2. 自动化与实机结果

| 套件 | 命令 | 结果 | 日志 |
|---|---|---|---|
| 构建 | `Scripts\Build\Build.cmd` | **BUILD SUCCEEDED** | `Saved\Logs\Build-CosmFoundryEditor-Development-20261225-171724.log` |
| Flight 全量 | `Scripts\Test\RunTests.cmd -Game -TestFilter CosmFoundry.Flight` | **54/54 PASS** | `Saved\Logs\GameplayTests-20261225-163242.log` |
| Editor 全量 | `Scripts\Test\RunTests.cmd -TestFilter CosmFoundry` | **228/228 PASS** | `Saved\Logs\Tests-20261225-164559.log` |
| Baseline 全量 | `Scripts\Test\RunTests.cmd -Game -TestFilter CosmFoundry.Baseline` | **29/29 PASS** | `Saved\Logs\GameplayTests-20261225-164819.log` |
| Rendered 全量 | `Scripts\Test\RunTests.cmd -RenderedGame -TestFilter CosmFoundry.Rendered` | **8/8 PASS** | `Saved\Logs\RenderedGameplayTests-20261225-165015.log` |
| VisualizationWindows | `Scripts\Test\RunTests.cmd -RenderedGame -TestFilter CosmFoundry.Flight.VisualizationWindows` | **1/1 PASS** | `Saved\Logs\RenderedGameplayTests-20261225-165221.log` |
| Landing 回退（`cosm.Chaos.SurfacePhysics=0`） | `Scripts\Test\RunTests.cmd -Game -TestFilter CosmFoundry.Flight.Landing -Cvar "cosm.Chaos.SurfacePhysics 0"` | **12/12 PASS** | `Saved\Logs\GameplayTests-20261225-170949.log` |
| AutoTransfer smoke | `Scripts\Test\RunAutoTransferSmoke.cmd` | **PASS** | `Saved\Logs\AutoTransferSmoke-20261225-165937.log` |

关键观测：

- 矢量喷口/动量轮（`VectorEngineWheel`）：正俯仰输入下喷口偏转约 `-0.0698 rad`（-4.0°），`GetEngineNozzleDirectionLocal` 给出 `(-0.0696, 0, 0.9976)`，速率指令 `(0, 0.3491, 0) rad/s`，艇体达到同向角速度，轮动量增量 ~1.4e5 N·m·s；松键 1.5 s 内偏转回到 `<0.25°` 且喷口方向回到 `(0,0,1)`。
- 着陆（Flight 全量中 Landing 12/12）：`Atmosphere` 8.69 m / -0.36 m/s 垂直 / 0.00 m/s 水平；`Vacuum` 1.94 m / -0.35 m/s / 0.00 m/s；`PadStability` 121 samples / 0.0122 cm 最大漂移 / 1 次接触；`SlopeSupport` 通过（待入一帧后进入 Chaos）。
- 行星际（`InterplanetaryWindow`）：逃逸点火目标 3368 m/s 完成 3367.8 m/s（84.6 s），Ceria 捕获 418.8 m/s（7.3 s）及后续 5.9/7.3 m/s 修正全部交付并进入 Ceria 束缚捕获轨道；摆角配平使反作用轮不再饱和。
- 分离（`SeparationConservation` / `StageWithoutDecouplerKeepsHull` / `SeparationCollisionGrace`）：系统质心系角动量守恒（约 0.000）；完整子船 2 部件、无残骸；分离豁免期内 0 接触/0 冲量，2 s 后恢复接触且视觉同步一致。
- 回退：`cosm.Chaos.SurfacePhysics=0` 时 `FourLegSupport` 按旧解析弹簧腿压缩 0.3627 m（`< LegStrokeM`）通过，Chaos 开启时仍断言刚体腿足压缩 `-0.0000 m`；其余 Landing 11 项两种路径一致通过。
- 实机正常启动：`Scripts\Test\RunGame.ps1 -Scenario normal -Width 1600 -Height 900` 日志出现 `CosmSystem: space world ready` 与 `CosmVessel: assembled 'Vessel_0' stage=0 parts=16 meshes=16`（`Saved\Logs\Launch-normal-20261225-171612.log`），随后正常关闭窗口进程。

## 3. 边界与回退

1. **回退开关**：`cosm.Chaos.SurfacePhysics=0` 保留解析近地路径；`cosm.ActuatorAuthority=0` 保留旧合成姿态权限；`bChaosEntryArmed` 仅延迟一帧进入 Chaos，不改变解析回退结果。
2. **摆角配平范围**：`ComputeEngineTrimDeflectionLocal` 仅在自动姿态保持且无摇杆输入时生效，受当前级发动机摆角/速率与 `ComputeEngineThrustDirectionLocal` 的范围缩放约束；单芯级发动机无 yaw 权限，yaw 残差仍由反作用轮/RCS 承担；多发动机偏置集群可用切向分量配平。
3. **Reaction wheel**：仍按船体惯量 6 rad/s² 与 1 rad/s 存储定级（安装名义值下限）；滑行段零燃料力矩源，长时间持续外扰若超过摆角权限仍需 RCS/CMG（当前测试舰无 RCS 的配置已由摆角配平覆盖）。
4. **参考原点**：母船不在分级时重定位以保持制导/遥测坐标连续；其质心偏移在旋转积分、相机目标和分离冲量补偿中显式处理。≤128 部件压力阈值以外部夹具规模为准，>128 部件仍走残骸批处理。
5. **兼容性**：`FCosmVesselSteeringState` 仅追加字段并有默认零值，旧存档/检查点可读；`CosmFlightCheckpoint` 对新字段做 NaN/归一化校验。
