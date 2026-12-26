# 手动操控滚转、天空过渡、太阳视觉与高变速光照验证（2026-12-27）

> 分支：`feat/lighting-pbr-20261226`（基线 `main` `5183482`）  
> 关联：[飞行控制状态](../Modules/07_FlightControl/STATUS.md)、[飞行控制测试](../Modules/07_FlightControl/TESTS.md)、[整箭力矩操控](../Modules/05_PhysicsSimulation/ATTITUDE_CONTROL.md)、[行星地形状态](../Modules/02_PlanetTerrain/STATUS.md)、[行星地形测试](../Modules/02_PlanetTerrain/TESTS.md)

## 1. 引擎喷火期间长按方向键 → 释放后持续滚转

### 1.1 根因

- **开环摆角 + 闭环轮控互相打架**：`AVessel::UpdateEngineGimbal` 在摇杆输入时把喷口推到固定满偏角（`Target = (-Pitch, Roll, Yaw) * MaxTan`），而 `StepAttitudeControl` 同时按 `RateCmd` 用反作用轮把船体稳定在指令角速率。到达指令角速率后摇杆仍按住，喷口仍满偏，持续产生推力力矩（演示火箭当前级 3 台 320 kN 发动机、质心相对推力作用点约 6 m，稳态约 408 kN·m）；反作用轮必须以等大反向力矩抵消并持续积累动量（容量 = 惯量 × 1 rad/s ≈ 416 kN·m·s），约 1 s 即饱和。长按数秒后释放，反作用轮已无自由力矩可用，而喷口只是回中，残余角速度无法消除，只能按反方向键用摆角力矩把角速度打回去。
- **SAS 关闭时无松杆阻尼**：`StepAttitudeControl` 在 `!bSasDemand && !bPilotAttitude` 时直接返回；`ATTITUDE_CONTROL.md §6.5` 设计的“SAS 关闭：松杆后 ω_cmd = 0 阻尼停止”未实现，真空里松杆后角速度永久保留。

### 1.2 修复

- **SAS 关闭松杆阻尼**（`StepAttitudeControl` / `UpdateEngineGimbal`）：用 `SasOffReleaseDampTimeSec` 2 s 窗口（只在摇杆姿态输入期间武装，松杆后递减）：SAS 关闭、无摇杆输入且窗口 >0、`ω > 1e-4 rad/s`（`bLandedSleep` 除外）时，以 `RateCmd = 0`、速率增益 6/s 继续走执行器分配（反作用轮/RCS）并在推力中由摆角共同阻尼，直到角速度低于静止阈值（随后清空窗口）或窗口超时。窗口机制保证 SAS 关闭且从未进行姿态操控时，偏置发动机等自然物理力矩仍会照常转动飞船（保持 `Baseline.PartMassAndThrust` 语义）。
- **推力期间摆角闭环**（`UpdateEngineGimbal`）：当 `Throttle > 0.01 && MaxThrustN > 0 && 有燃料` 时：
  - 摇杆输入：用与 `StepAttitudeControl` 相同的速率指令（俯仰 20°/s、偏航 15°/s、滚转 30°/s，受轮可保持速率一半限制）和惯量张量求期望力矩，再由新增 `SolveEngineThrustTorqueDeflectionLocal(DesiredTorque)` 代入线性化推力力矩模型 `tau(T) = Tau0 + J·T`（含质心配平 `Tau0`，按 `MaxThrustN·Throttle` 归一化）求摆角并限制在最大摆角内。稳态达到指令角速率后误差→0，摆角回到配平值，反作用轮不再长期抵消摆角力矩，避免饱和/长按 wind-up。
  - SAS/制导保持：仍用 `ComputeEngineTrimDeflectionLocal()`（对扭矩 0 求解），行为与之前一致。
  - SAS 关闭且无摇杆输入、推力中、阻尼窗口 >0、`ω > 1e-4 rad/s`：摆角直接按 `-I·6·ω` 阻尼力矩求解，与反作用轮共同制动残余滚转；转停后目标回零（喷口回中）。窗口只在摇杆输入期间武装，因此从未给过姿态输入的偏置发动机仍按原行为自然转动船体。
  - 无推力时保持原“摇杆→喷口”开环映射与回中/配平行为（`VectorEngineWheel` 的无推力摇杆视觉反馈不变）。
- 未改动 `FCosmVesselSteeringState`、`FCosmManeuverNode` 等存档 schema。

### 1.3 验证

- 新增 `CosmFoundry.Flight.ManualReleaseDampsSpin`：演示火箭点火 + 长按 `A` 4 s：
  - SAS 关闭：释放瞬间滚转角速度 0.5000 rad/s，1.5 s 后 `|ω| = 0.00010 rad/s`、摆角 `0.000°`；
  - SAS Stability：再点火 + 长按 `A` 4 s，释放后 1.5 s `|ω| = 0.00000 rad/s`。
- 既有 `CosmFoundry.Flight.VectorEngineWheel` 通过（无推力时俯仰摇杆仍使喷口偏转 >1.5°，松杆回中 <0.25°，轮动量累计正常）。
- 回归：`CosmFoundry.Baseline.PartMassAndThrust` 通过（SAS 关且无姿态输入时，偏置发动机自然力矩仍为 `-91633.57 N·m / throttle` 并转动船体）；`CosmFoundry.Flight.RCSImpulsePoint` 通过（RCS 脉冲后自由滑行 60 步 `LErr = 6.2e-16`、`EErr = 0`，无输入时 SAS-off 阻尼不会吞掉自由自转）。

## 2. 100 km 附近大气散射与银河天空盒突变

### 2.1 根因

- `ACosmSpaceSky` 的银河穹顶使用引擎不透明 `EmissiveTexturedMaterial`，`UpdateAtmosphereVisibility` 只做二值 `SetVisibility`：`SpaceVisibility > 0.02`（`AtmosphereSpaceVisibility` 线性段 90→190 km，对应约 92 km）就整块显示；`AtmosphereOpacity` / `BrightnessScale` 从未作用到材质。不透明穹顶在约 92 km 下一帧直接盖住 SkyAtmosphere 天空，因此表现为 ~100 km 附近大气散射突然消失、银河和星空一次性弹出；地面夜晚也是 `NightFactor > 0.35` 硬切显示。

### 2.2 修复

- 新增 `Tools/PlanetArt/BuildSkyMaterials.py`，生成 `/Game/Cosm/Materials/Sky/M_Cosm_GalaxyDome`（Unlit + Additive + TwoSided，`Texture` × `Brightness` 标量参数）与 `M_Cosm_StarPhotosphere`（见 §3）；`Config/DefaultGame.ini` 增加 `/Game/Cosm/Materials/Sky` 常驻 cook。
- `ACosmSpaceSky`：
  - 优先加载项目加法穹顶材质并创建 MID（资产缺失时回退旧引擎不透明材质与旧阈值逻辑）；`BuildDome` 只输出单绕序（双面加法材质若仍有反向副本会叠加两次亮度）。
  - `DomeBrightness = clamp(max(SpaceVisibility, SmoothStep(0.35, 0.85, NightFactor)), 0, 1)`（地图压暗时 0）：90→190 km 随高度线性淡入，地面随暮光平滑出现；`Brightness ≤ 0.002` 才隐藏穹顶，否则每帧仅在变化 >0.001 时写标量参数；`GalaxyAmbient` 的 0.32–0.78 渐变保持不变。

### 2.3 验证

- `CosmFoundry.Rendered.SkyAudit` 在 Foundry-1 同一地点取 85/95/99/101/105/120/150/185/250 km 视角截图（`Saved/Screenshots/WindowsEditor/Sky_Alt*.png`）：全图均值依次约 `[0.02,0.23,1.49] → [0.04,0.09,0.62] → [0.18,0.22,0.60] → [0.28,0.31,0.65] → [0.53,0.56,0.89] → [1.95,2.04,2.72] → [5.54,5.85,7.50] → [9.64,10.22,12.89] → [10.21,10.83,13.63]`，银河星空与大气边缘弧线均逐渐变化，不再在 92 km 出现整块不透明穹顶；地面夜晚 `Sky_NightAfterWarp.png` 银河平滑可见。

## 3. 星球地表太阳过小与缺少光效

### 3.1 根因

- 地表看到的太阳是 SkyAtmosphere 太阳圆盘（`UDirectionalLightComponent::LightSourceAngle` 默认 0.5357°）叠加星体视觉光球（`visualRadius = 29,000 km` 在 Foundry-1 处约 0.537°）；角度与真实太阳相同，在 75°/90° FOV 下仅约 8 px，且星体光球是 LDR 纹理自发光、无 HDR 泛光。

### 3.2 修复

- `CosmLighting.h` 新增 `SunVisualDiameterDeg = 1.6`、`SunDiskBrightnessScale = 16.0`。
- `ACosmosLightingRig` 构造：`SunLight->SetLightSourceAngle(1.6)`、`SetAtmosphereSunDiskColorScale(16,16,16,1)`：SkyAtmosphere 圆盘视角增大 3 倍（立体角 ×8.9），亮度补偿为约 1.8× 并达到 HDR 白热，Mie 前向散射在周围形成柔和光晕。
- 新增 `/Game/Cosm/Materials/Sky/M_Cosm_StarPhotosphere`（Unlit Opaque，`Texture × Tint × Intensity`，默认 `Intensity=8`）；`ACosmBodyVisualActor` 星体使用该 HDR 材质，`CreateStarSurfaceTexture` 把星色向白热色 `(1.0, 0.93, 0.78)` 混合 55%，且 `UpdateLocation` 每帧按相机距离把星体光球缩放为恒定 1.6° 视直径（与 SkyAtmosphere 圆盘重合，任意天体上看大小一致）。

### 3.3 验证

- `Sky_SurfaceSun.png` / `Sky_SunAfterWarp.png`：太阳为暖白圆盘，中心约 `[250,246,234]`，直径约 21–24 px（1.6°，720p / FOV 75°），盘外 12 px 处约 `[67,86,116]`、背景角落 `[5,28,55]`，可见蓝白雾状光晕；`Sky_HorizonAfterWarp.png` 中白昼天空、太阳与地面受光方向一致。

## 4. 长时间高倍率变速后太阳位置与光照不一致

### 4.1 根因

- **太阳方向 0.1 s 节流滞后**：`UCosmosLightingSubsystem::Tick` 用 0.1 s 节流刷新全部状态；在 observer 模式下 100000x 变速时太阳方向约 2.3°/s，恒星光球/视差体每帧更新，而 `SunLight`（进而 SkyAtmosphere 太阳圆盘与散射）最多滞后 0.1 s。`SkyAudit` 在变速中采样 141 帧测得最大 `visualVsLight = 0.2056°`（约太阳直径 38%），足够看出两个太阳/光晕错位。
- **夜间曝光 look 不随太阳位置更新**：`ACosmPlayerController::UpdateAtmosphereForAltitude` 只在高度变化 ≥0.02 H（或换天体/是否有大气变化）时提交 look；固定高度长时间变速（或正常自转地表）跨过晨昏后，`Look.ExposureBias` 中的夜间偏置（最高 -2 EV）不会重新提交，导致天黑后曝光/光照观感与太阳位置不符。

### 4.2 修复

- `UCosmosLightingSubsystem::Tick`：每帧构建 `FCosmLightingState` 并调用 `ACosmosLightingRig::Apply(State)`（太阳/补光方向与强度、SkyLight 昼夜/日食调制）；只有大气散射参数、天空光基强度与 PostProcess 的 look 仍按 0.1 s 全量更新（`ApplyEnvironment` + `ApplyPostProcess`）。
- `ACosmPlayerController` 新增 `LastAtmosphereExposureBias`：`UpdateAtmosphereForAltitude` 计算 look 后，除原有 regime 判断外，若 `|Look.ExposureBias - LastAtmosphereExposureBias| ≥ 0.05` 也提交 look（仍受 1 Hz / 800 m 节流）。

### 4.3 验证

- `SkyAudit` 100000x 变速期间 141 帧采样：`maxVisualVsLight = 0.0022°`、`maxLightVsUni = 0.0022°`（修复前 0.2056°）；停止后 `0.0001° / 0.0001°`。
- 变速 235001 s 后停在白昼（太阳高度 +30.56°）：`Sky_SunAfterWarp.png`、`Sky_HorizonAfterWarp.png` 中太阳圆盘/光晕/地面受光一致，`AutoExposureBias = -2.10`。
- 继续变速到夜间（太阳高度 -22.59°）：`AutoExposureBias` 自动更新为 **-4.10**（日间 -2.10 + 夜间 -2.0），`Sky_NightAfterWarp.png` 银河清晰、地面暗；`lightVsUni/visualVsLight = 0.0001°`。

## 5. 自动化验证

最终构建：`Scripts/Build/Build.cmd` → `Result: Succeeded`（`Saved/Logs/Build-CosmFoundryEditor-Development-20261227-010409.log`；`Tools/PlanetArt/BuildSkyMaterials.py` 生成 `M_Cosm_GalaxyDome` / `M_Cosm_StarPhotosphere`，stdout `SKY MATERIAL SAVED`）。

| 检查 | 命令/filter | 结果 | 日志 |
|---|---|---|---|
| Editor 全量 | `RunTests.cmd` | **239/239 通过** | `Saved/Logs/Tests-20261227-004716.log` |
| 玩法基线全量 | `RunTests.cmd -Game -TestFilter CosmFoundry.Baseline` | **29/29 通过**（含 `PartMassAndThrust` 偏置引擎自然力矩回归） | `Saved/Logs/GameplayTests-20261227-004758.log` |
| 渲染全量（含 `Rendered.SkyAudit`） | `RunTests.cmd -RenderedGame -TestFilter CosmFoundry.Rendered` | **11/11 通过** | `Saved/Logs/RenderedGameplayTests-20261227-004942.log` |
| 飞行全量 | `RunTests.cmd -Game -TestFilter CosmFoundry.Flight` | **67/67 通过** | `Saved/Logs/GameplayTests-20261227-005212.log` |
| 手动松杆滚转阻尼 | `RunTests.cmd -Game -TestFilter CosmFoundry.Flight.ManualReleaseDampsSpin` | **1/1 通过**；`peakRoll=0.5000 sasOffRelease=0.5000 sasOffAfter=0.00010 sasOnRelease=0.5000 sasOnAfter=0.00000 gimbalDeg=0.000` | `Saved/Logs/GameplayTests-20261227-004526.log` |
| 喷口跟随/回中 | `RunTests.cmd -Game -TestFilter CosmFoundry.Flight.VectorEngineWheel` | **1/1 通过** | `Saved/Logs/GameplayTests-20261227-004549.log` |
| RCS 自由自转守恒回归 | `RunTests.cmd -Game -TestFilter CosmFoundry.Flight.RCSImpulsePoint` | **1/1 通过**；`freeCoast omega=0.02925 LErr=6.163e-16 EErr=0.000e+00` | `Saved/Logs/GameplayTests-20261227-004612.log` |
| 偏置引擎力矩回归 | `RunTests.cmd -Game -TestFilter CosmFoundry.Baseline.PartMassAndThrust` | **1/1 通过** | `Saved/Logs/GameplayTests-20261227-004637.log` |
| 天空/太阳/变速渲染验收 | `RunTests.cmd -RenderedGame -TestFilter CosmFoundry.Rendered.SkyAudit` | **1/1 通过**；15 张截图 + `SkyAudit` 对齐/曝光日志（见 §2–§4） | `Saved/Logs/RenderedGameplayTests-20261227-002101.log` |

> 说明：首次全量 Flight 运行（`GameplayTests-20261227-002858.log`）中出现两处失败——`RCSImpulsePoint` 自由自转守恒被当时“始终生效”的 SAS-off 阻尼破坏，改为仅在有摇杆输入后开启的 2 s 阻尼窗口后通过；`LaunchPadCoRotation` 接触计数 2（既有偶发 flake，单测重跑通过）。最终 Flight 全量以表格日志为准。

## 6. 已知限制

- 太阳 1.6° 是艺术放大值；`CosmLighting::SunVisualDiameterDeg` 同时驱动 `LightSourceAngle` 与恒星光球缩放，修改时两者自动同步。`M_Cosm_StarPhotosphere` 的 `Intensity=8` 为当前曝光下的取值（地面 bias -2.1 / 太空 -0.95）。
- 夜间曝光仍由 1 Hz 节流平滑；在 100000x 变速中每 0.1 s 级晨昏可能只触发一次 look 更新，停止变速 1 s 内收敛。
- 银河加法穹顶依赖 `/Game/Cosm/Materials/Sky/M_Cosm_GalaxyDome` 资产；若缺失会回退旧的不透明二值显示。
- 高变速时 `SunLight` 每帧写变换（60 Hz），大气散射参数仍 10 Hz；后续光照性能阶段可只在方向变化超阈值时写。
