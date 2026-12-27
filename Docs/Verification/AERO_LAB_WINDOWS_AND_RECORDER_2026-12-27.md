# Aero Lab 独立窗口与飞行气动实时记录 · 2026-12-27

> 定位修正（同日后续）：本文中的 `-CosmAeroLab` 是“独立风洞窗口（开发用，可脱离 VAB）”。需求中的“游戏外独立程序窗口（类似监测系统）”指外部监测程序 `Tools/AeroMonitor`（`CosmAeroMonitor.exe`），见 [Aero Monitor 实测记录](AERO_MONITOR_2026-12-27.md) 与 [Aero Monitor 使用说明](../Design/AERO_MONITOR.md)。

环境 Win64、UE 5.8、CosmFoundryEditor Development；基线 `main` 的 `57ac622`。设计说明见 [Aero Lab 风洞与姿态响应](../Design/AERO_LAB.md)。

## 实现摘要

### 1. 独立风洞窗口（`-CosmAeroLab`）

- 新增开发入口 `-CosmAeroLab`（仅非 Shipping）：`CosmFoundryGameMode` 不创建飞行世界，调用 `CosmAeroLab::StartStandalone` 在独立程序窗口里显示同一套 Aero Lab Slate 界面（`CosmAeroLabWindow.h/.cpp`、`SCosmAeroLab.cpp` 的 `CreateStandalone`）。
- 天体列表直接由 `CosmSystemLoader::LoadSystem` 读取 `Config/CosmSystem.json` 中有表面的天体（`SampleAir` 与飞行一致，含 `atmosphereTemperature`；默认 Foundry-1）。
- 试件由 `CosmPartCatalog` + `CosmVesselAssembler::CreateCatalogRocket` 装配为 Foundry Launch Vehicle，并按 VAB 默认工艺补上天线、双电池、温度计与双太阳翼（5 天体 / 21 部件）。
- 顶栏按钮在独立模式下显示 STOCK CRAFT / TEST ADAPTERS 与 EXIT；VAB 内嵌模式的 BACK TO VAB / VAB DESIGN 行为保持不变。
- 启动脚本：`Scripts/Test/RunAeroLab.cmd` 或 `.\Scripts\Test\RunGame.ps1 -Scenario aerolab`。截图：`Saved/Screenshots/AeroLabStandalone.png`（副本 `Docs/Verification/AeroLabStandalone.png`）。

### 2. 游戏内独立信息窗口（AERO INFO / FLIGHT）

- 新增 `CosmAeroInfoWindow.h/.cpp`（Slate 浮窗）与 `ACosmPlayerController::CosmAeroInfo`（Exec）/ `OnToggleAeroInfo`；输入路由新增 `ToggleAeroInfo` 绑定 `O` 键。任意游戏视图中按 `O` 或控制台 `CosmAeroInfo` 开关，不依赖 VAB/风洞。
- 显示当前受控飞船的实时气动数据与 240 点滚动曲线（Mach、q、AoA）；顶部显示实时记录状态（`REC ON/OFF`、文件名、行数）并提供 `REC ON/OFF` 与 `CLOSE` 按钮。无受控飞船时显示占位提示。
- 截图：`Saved/Screenshots/AeroInfo.png`（由 `CosmFoundry.Rendered.AeroInfo` 在正常游戏世界截取，副本 `Docs/Verification/AeroInfo.png`）。

### 3. 飞行气动实时记录

- 新增 `CosmFlightAeroRecorder.h/.cpp`（`UCosmFlightAeroRecorder : UWorldSubsystem`），订阅 `UCosmTimeSubsystem::OnStepAdvanced()`。
- 控制台变量：`cosm.AeroRecord`（默认 1）、`cosm.AeroRecordHz`（默认 10，钳制 1–120）。
- 仅记录 `ACosmPlayerController::GetVizVessel()` 且 `!IsOnRails()` 的受控飞船；按模拟时间间隔采样并写入 `Saved/AeroLab/Flight/flight-aero-<stamp>.csv`，每 0.5 s 或 8 KB 追加刷新，飞行中可实时读取。
- 35 列：`universe_s,body,vessel,vessel_guid,stage,alt_m,air_density_kg_m3,air_pressure_pa,air_temperature_k,sound_speed_mps,speed_mps,mach,q_pa,aoa_deg,slip_deg,mass_kg,fuel_kg,throttle,thrust_n,drag_n,lift_n,induced_drag_n,load_n,torque_x_nm,torque_y_nm,torque_z_nm,cp_x_m,cp_y_m,cp_z_m,cd,cl,cm,ref_area_m2,ref_diameter_m,limited`。
- `FCosmAeroResult`（`CosmVesselAero.h`）新增 `SoundSpeedMps`、`SlipDeg`（`asin(V_y/|V|)`）与 `bLimited`（12 g 限幅触发）字段；系数与 Aero Lab 同口径（`Cd = Drag/(qA)`、`Cl = Lift/(qA)`、`Cm = 机体 Y 力矩/(qAD)`，参考面积/直径取最大非翼部件直径圆面积，纯翼面取翼面积）。

## 实测记录

| 检查 | 结果 | 日志 / 证据（`Saved/` 下） |
|---|---|---|
| 编辑器构建（最终代码） | 成功 | `Logs/Build-CosmFoundryEditor-Development-20261227-212542.log` |
| 编辑器全量（含 `AeroLab.Loads/ReducerPhysics/StandaloneWindow/FlightRecorder`） | **273/273 通过** | `Logs/Tests-20261227-212910.log` |
| 离屏（`Rendered.AeroInfo`、`Rendered.AeroLab`、`Rendered.VabEditor`） | **3/3 通过** | `Logs/RenderedGameplayTests-20261227-212751.log`；`Screenshots/AeroInfo.png` |
| 玩法（AscentPlanner、CF25RAscentToOrbit/Pathfinder、ThermalEntry、ReentryProbe、Baseline.Vab、LegacyCraft、AdapterCompound） | **9/9 通过** | `Logs/GameplayTests-20261227-213001.log` |
| 独立窗口手动启动（`-Scenario aerolab`） | 窗口打开：日志 `AeroLab: standalone window opened (5 bodies, 21 parts)`，界面显示 Foundry Launch / 21 部件 / 5 km / M 0.8 / AoA 6° 结果 | `Logs/Launch-aerolab-20261227-210751.log`；`Screenshots/AeroLabStandalone.png` |
| 飞行实时记录（玩法 `CosmFoundry.Flight.AscentPlanner`） | 生成 `Flight/flight-aero-20261227-211106-014.csv`：3379 行、1.19 MB；首行 0.017 s / 1201 m / 1.2249 kg/m³ / 288.14 K，上升段含推力、攻角、q、Cd/Cl/Cm 等 | `Logs/GameplayTests-20261227-211049.log`；`AeroLab/Flight/` |
| 飞行实时记录（`-Scenario reentry` 实机窗口 21:19–21:21） | 生成 `Flight/flight-aero-20261227-211949-779.csv`：1216 行；再入段样例 `q=8950.96 Pa, drag=164.6 kN, lift=102.7 kN, AoA=131.46°, Cd=…`（含 12 g 限幅列） | `Logs/Launch-reentry-20261227-211928.log`；`AeroLab/Flight/` |

说明：本机测试期间关闭了先前手动打开的风洞窗口以释放二进制；所有构建、测试均在最终代码上重跑。

## 复测命令

```powershell
./Scripts/Build/Build.cmd
./Scripts/Test/RunTests.cmd -TestFilter "CosmFoundry.AeroLab"
./Scripts/Test/RunTests.cmd -RenderedGame -TestFilter "CosmFoundry.Rendered.AeroInfo+CosmFoundry.Rendered.AeroLab+CosmFoundry.Rendered.VabEditor"
./Scripts/Test/RunTests.cmd
./Scripts/Test/RunTests.cmd -Game -TestFilter "CosmFoundry.Flight.AscentPlanner+CosmFoundry.Flight.CF25RAscentToOrbit+CosmFoundry.Flight.CF25RPathfinder+CosmFoundry.Flight.ThermalEntry+CosmFoundry.Flight.ReentryProbe+CosmFoundry.Baseline.Vab+CosmFoundry.Baseline.LegacyCraft+CosmFoundry.Flight.RigidBody.AdapterCompound"
./Scripts/Test/RunGame.ps1 -Scenario aerolab
./Scripts/Test/RunGame.ps1 -Scenario reentry   # 进入后按 O 打开 AERO INFO / FLIGHT
```

注：该工作树构建/测试需 `UE_5_8_ROOT=D:\CosmFoundry-RunnerTransfer`。记录器默认开启（`cosm.AeroRecord 1`），若不需要飞行 CSV 可在控制台执行 `cosm.AeroRecord 0`。
