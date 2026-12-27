# Aero Monitor 三项飞行数据扩展——实现与验证（2026-12-28）

在 `main`（基线 `c74d413`）上完成 [AERO_MONITOR.md](../Design/AERO_MONITOR.md) 末尾已确认的三项扩展：热/结构层、姿态/真实力矢量/逐件力、联动 `Saved/Telemetry/Flights/*-samples.csv` 与 `*-events.csv`。不改存档格式、`Config/CosmSystem.json`、既有气动常量或游戏逻辑（仅记录器导出字段、AVessel 只读访问器与外部监测程序新增能力）。

## 1. 游戏端导出（`CosmFlightAeroRecorder` + `AVessel`）

- `Plugins/CosmVessel/Source/CosmVessel/Public/CosmVesselActor.h`
  - 新增 `GetLastAeroForcesLocalN()` / `GetLastAeroPointsLocalM()`，只读暴露 `ApplyAeroLoads` 中 `CosmVesselAero::SolveParts(AeroParts, Flow, &AeroForcesLocalN, &AeroPointsLocalM)` 的逐件力/作用点缓存（箭体系 N / m，已含 12 g 限幅）。真空/休眠时记录器按 `LastAero.DensityKgM3 <= 0` 或数组长度不符填零，不沿用旧缓存。
- `Source/CosmFoundry/Private/CosmFlightAeroRecorder.h/.cpp`
  - `FCosmFlightAeroSample` 新增姿态/真实力矢量、轨道/垂直速度/级段燃料/质量、热摘要、结构摘要与逐件数组。
  - 主 CSV 从 35 列扩到 **85 列**，前 35 列列序与格式完全不变（旧监测程序/回放仍可读前 35 列）；新增列顺序与含义写入 [AERO_LAB.md](../Design/AERO_LAB.md#飞行气动实时记录)：
    - 35–49：`omega_x/y/z_rad_s`（`GetAngularVelocityLocalRad()`）、`drag_dir_*`/`lift_dir_*`、`drag_f*_n`/`lift_f*_n`（`LastAero.DragDirLocal/LiftDirLocal/DragForceLocalN/LiftForceLocalN`）。
    - 50–60：`vertical_mps`、`apo_m/peri_m/ecc/inc_deg/orbit_bound`（`GetOrbitElements`，仅相对当前参考天体的束缚椭圆置 1）、`stage_fuel_kg/stage_fuel_cap_kg/stage_fuels_kg`（当前级与 `GetStageFuelKgArray()`）、`mass_nonfuel_kg`、`payload_mass_kg`。
    - 61–72：`hottest_shield_k,peak_flux_wm2,total_loss_kg,ablator_fraction,shield_coverage,critical_k,critical_limit_k,critical_part_id,critical_shield_prot,chute_too_hot,heat_flux_wm2,heat_temp_k`（`GetThermal()` + 飞船热表）。
    - 73–75：`min_joint_strength_n`（`LastAero.MinJointStrengthN`）、`joint_utilization`（`GetLastJointUtilization()`）、`damaged_joint_count`（`GetDamagedJointCount()`）。
    - 76–84：`part_ids,part_temps_k,part_ablated_kg,part_limits_k,part_core_k,part_mass_kg,part_fuel_kg,part_forces_n,part_points_m`，全部与活动 `AeroParts` 同序；前 7 列 `|` 分隔，力/作用点为每个部件 `x:y:z` 三元组。温度/烧蚀取 `GetThermal().Parts()`（`PartId/TemperatureK/AblatedKg`），核心温度 `CoreTemperatureK`（-1 无热芯），限值取部件 `MaxTemperatureK`，质量/燃料按 `DefinitionIndex` 对齐 `GetPartMassStates()`。
  - 格式实现使用编译期格式字面量（`JoinFixed2/JoinFixed6/JoinSixG/JoinVectors`），避免 UE 5.8 `FString::Printf` 对运行期格式串的编译期校验报错。

## 2. Aero Monitor 外部程序（`Tools/AeroMonitor/`）

### 2.1 热 / 结构层
- 解析并显示 61–75 列与 76–84 列逐件层；告警逻辑：临界温度比 ≥ 0.8 警告 / ≥ 0.95 红色 / ≥ 1.0 `OVERHEAT`、`chute_too_hot` `CHUTE HOT`、接头利用率 ≥ 0.75 `STRESS` / ≥ 1.0 `JOINT OVERLOAD`、受损接头 `JOINT DAMAGE xN`；窗口标题栏右侧告警胶囊、PARTS 面板告警胶囊同步。
- 2D/3D 着色：
  - 默认 `TEMP HEAT`：按 `part_temps_k` 热图（300 K 蓝灰 → 500 K 棕黄 → 800 K 橙 → 1100 K 红 → 1500 K 近白）；隔热盾超过 600 K 叠加橙/黄发光（2D 轮廓外扩椭圆、3D 面片前光晕并提亮面片）。
  - `LOAD HEAT`：按 `part_forces_n` 模长相对最大受力部件热图；3D 绘制受力最大的至多 4 个部件力箭头与 `F<序号> <载荷>` 标签。
- 右栏 `AERO FORCES` 新增常显 `THERMAL`（临界温度/限值 + 峰值热流）、`SHIELD`（最高温、烧蚀余量/损失、覆盖率）、`STRUCT`（接头利用率、最小接头强度、受损接头数）三行；小窗口自动压缩行距，优先保留热/结构行。
- 新增 `PARTS / 热 · 结构 · 逐件` 视图：左栏逐件表（可按 `LOAD / TEMP / ORDER` 排序、滚轮滚动；显示温度/限值百分比与温度条、载荷与载荷条、力三分量、质量/燃料/烧蚀质量）；右栏 `THERMAL · STRUCTURE · ORBIT` 面板完整显示 `CriticalPartId/CriticalK/LimitK/HottestShieldK/PeakFluxWm2/HeatFluxWm2/HeatTempK/TotalLossKg/AblatorFraction/ShieldCoverage/bChuteTooHot`、结构载荷、姿态/轨道、质量/级段燃料、联动遥测与事件。

### 2.2 姿态 / 真实力矢量 / 逐件力
- 解析 `omega_*` 并对样本序列积分姿态四元数（体轴角速度，前后样本平均，`q_next = q_prev ⊗ exp(ωΔt/2)`，间隔异常时冻结/复制）；3D 几何顶点、流线、激波锥、COM/CP 与力矢量统一经该姿态旋转到渲染参考系；2D/3D 页脚/画布显示三轴角速度。
- 2D 力箭头使用 `drag_dir_*` / `lift_dir_*` 在 Z–X 的投影（旧 CSV 回退到 AoA/气流构造）；3D 从 CP（无 CP 用 COM）沿真实 `DragDirLocal/LiftDirLocal` 旋转后的方向画 D/L 箭头并标真实载荷，沿 +Z 画推力箭头；旧 CSV 回退到气流方向。
- 逐件力/作用点缓存用于 LOAD 热图/3D 箭头、PARTS 表与快照 `parts`；同时导出并显示轨道要素（apo/peri/ecc/inc/`orbit_bound`）、垂直速度、当前/各级段燃料、非燃料质量/有效载荷与逐件质量/燃料。
- `V3` 四元数积分与热图/载荷热图实现位于 `AeroFlow.cs`；姿态解析/显式列解析与遥测联动在 `AeroMonitor.cs`。

### 2.3 联动 `Saved/Telemetry/Flights/`
- 新增 `--telemetry-dir`（默认由 `--dir` 上溯 `..\..\Telemetry\Flights`，或 EXE 目录 `..\Telemetry\Flights`）；纯监测程序只读解析 `*-samples.csv`（29 列）与同名 `*-events.csv`，不改游戏输出。
- 找文件：按遥测文件修改时间与气动 CSV 的接近程度排序扫描全部 `*-samples.csv`，先 GUID 文本快筛再完整解析（至多 8 个匹配会话/分段及对应事件文件），随后按字节偏移增量尾读；历史回放即使目录内有大量更新会话也能找到旧遥测。
- 对齐：GUID 归一化 32 位大写十六进制；对当前气动样本取同 GUID 最近 `universe_sec`，`|Δt| ≤ 0.30 s` 才算 linked（`delta_s = telemetry_time - aero_time`）。
- 显示/导出：`vertical_mps`、`apo_m/peri_m/ecc/inc_deg`、`accel_mps2`、`heat_flux_wm2/heat_k`、`ec/ec_cap`、`sas_mode`（映射名称）、`guidance_kind/phase`（映射名称/阶段，如 `ASCENT / GravityTurn`）、`node_dv_mps`；事件进入 PARTS 面板 `EVENTS` 最近事件与底部时间轴菱形刻度（警告粉色、普通青绿）；快照 `links.telemetry` 含文件、linked、delta、sample 对象、events_total 与最近事件。
- `--view parts`、`--color temp|load` 新参数；快照 JSON 新增 `color_mode`、扩展 `stats`、`latest` 列表数组、`alarms`、`parts`、`thermal`、`structure`、`attitude`、`orbit`、`links.telemetry`，详见 [AERO_MONITOR.md](../Design/AERO_MONITOR.md)。

## 3. 自动化验证

| 项目 | 结果 | 证据 |
| --- | --- | --- |
| 编辑器构建 | **成功** | `Saved/Logs/Build-CosmFoundryEditor-Development-20261228-045152.log`（`UnrealEditor-CosmFoundry.dll` 链接通过） |
| `CosmFoundry.AeroLab`（含 FlightRecorder 85 列/逐件数组/缓存力断言） | **4/4 通过** | `Saved/Logs/Tests-20261228-045209.log` |
| 编辑器全量自动化 | **285/285 通过** | `Saved/Logs/Tests-20261228-045525.log` |
| 玩法基线（AscentPlanner/CF25RAscentToOrbit/CF25RPathfinder/ThermalEntry/ReentryProbe/Vab/LegacyCraft/AdapterCompound） | **9/9 通过** | `Saved/Logs/GameplayTests-20261228-045635.log` |
| 热控玩法（Thermal/CommandOverheat/LocalFracture/BraceRetainsBranch） | **5/5 通过** | `Saved/Logs/GameplayTests-20261228-045936.log` |
| `Tools/AeroMonitor/Test.ps1`（6 组：实时轮换、尾读、回放、几何/视图、三项扩展、旧 35 列兼容） | **通过** | 输出 `... thermal/structure layer, attitude/force vectors, per-part loads, telemetry link and legacy compatibility passed.`，目录 `Saved/Tools/TestAero-c55d2980769a46e88bf810c1e980dbdd` |
| 实机冒烟 `RunGame.ps1 -Scenario reentry` + 外部快照 | **通过** | 启动日志 `Saved/Logs/Launch-reentry-20261228-045331.log`；会话 `flight-aero-20261228-045356-002.csv`（85 列）+ `.parts.csv`（16 部件）；遥测 `flight-20261228-045347-1BAA4A-samples.csv` / `-events.csv` |

### 实机快照摘要（再入段，`--file ... --cursor maxq --telemetry-dir Saved/Telemetry/Flights`）

- 气动记录：869 行、skipped 0、10.0 Hz；`cursor=488`（T+48.7 s），Mach 0.768、q 7.82 kPa、AoA +128.03°、Slip −49.66°、16 部件几何（`parts`），姿态四元数由 ω 积分得到（`attitude.quat_*` 非单位）。
- 逐件层：16 项，`booster_tank` 当前载荷最高（110 kN），温度 300 K（限 1200 K，25%）；`landing_leg` 为临界部件 301/1200 K（25%）；无隔热盾飞船 `hottest_shield_k=0`、`peak_flux_wm2=3.1 kW/m²`、`ablator_fraction` 0、`coverage` 0；结构利用率 0.1%、受损接头 0；无告警（NOMINAL）。
- 联动遥测：`linked=true`、`delta_s=+0.0917 s`、`sas_name=OFF`、`guidance=NONE/manual`、`vertical_mps=-213.39`、`apo 15.67 / peri -1999.46 km`、`e 0.99946`、`i 55.55°`、`events_total=1`（`T+0.1 [CONTACT] terrain contact`）。
- 额外实机数据：热控玩法测试会话 `flight-aero-20261228-045958-412.csv` 记录到 `pod_mk1 + heat_shield_m`（`heat_shield_m` 600 K / 限 1200 K、`ablator_fraction=0.994`、`total_loss_kg=2.0`、`shield_coverage=0.99`），验证真实热摘要/逐件烧蚀导出。
- 快照图：`Docs/Verification/AeroMonitorFlowExt.png`（FLOW TEMP HEAT，16 部件、真实姿态/力矢量）与 `Docs/Verification/AeroMonitorParts.png`（PARTS 视图：逐件表 + 热/结构/轨道 + 联动遥测/事件）。

复跑命令：

```powershell
# 编辑器构建 + 全量/玩法/AeroMonitor 测试
.\Scripts\Build\Build.cmd
.\Scripts\Test\RunTests.cmd
.\Scripts\Test\RunTests.cmd -Game -TestFilter 'CosmFoundry.Flight.AscentPlanner+CosmFoundry.Flight.CF25RAscentToOrbit+CosmFoundry.Flight.CF25RPathfinder+CosmFoundry.Flight.ThermalEntry+CosmFoundry.Flight.ReentryProbe+CosmFoundry.Baseline.Vab+CosmFoundry.Baseline.LegacyCraft+CosmFoundry.Flight.RigidBody.AdapterCompound'
.\Scripts\Test\RunTests.cmd -Game -TestFilter 'CosmFoundry.Flight.Thermal+CosmFoundry.Flight.CommandOverheat+CosmFoundry.Flight.LocalFracture+CosmFoundry.Flight.BraceRetainsBranch'
powershell -NoProfile -ExecutionPolicy Bypass -File Tools\AeroMonitor\Test.ps1

# 外部监测程序回放/实时
.\Tools\AeroMonitor\Start.cmd --topmost
.\Tools\AeroMonitor\Start.cmd --file "Saved\AeroLab\Flight\flight-aero-20261228-045356-002.csv" --view parts --cursor maxq
```
