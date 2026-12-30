# Aero Monitor 内存/朝向/分凸包受力与 F-35A 矢量喷口（2026-12-31）

> 本轮同时处理四项连续需求：① 暂时关闭植被生成；② Aero Monitor 内存优化与 F-35A 横向飞行器摆正；③ F-35A 引擎改为矢量喷口；④ 增加分凸包/分部件受力显示。仓内未提交、未推送。

![Aero Monitor F-35A COMP LOADS](AERO_MONITOR_F35A_COMPONENT_LOADS_2026-12-31.png)

图为真实 F-35A 记录 `Saved/AeroLab/Flight/flight-aero-20261231-031206-993.csv`（约 37 MB，`--file ... --view flow --color comp --cursor maxq`）的回放：2D 侧视与 3D 均把 F-35A 按 +X 上 / +Z 机头摆正，COMP LOADS 模式显示 17 个气动分部件（覆盖 15 个碰撞凸包的对应区域）的受力箭头、独立载荷着色与右上角排名面板。

## 1. 植被生成暂时关闭

- `Plugins/CosmPlanetary/Source/CosmPlanetary/Private/CosmPlantField.cpp` 新增 `cosm.Vegetation`（默认 `0`）。`ACosmPlanetActor::UpdateVegetation()` 在变量为 0 时清空已生成的 `PlantField` 并隐藏 `PlantPatch`，不创建任何植被实例。
- 需要恢复时运行 `cosm.Vegetation 1`；无需改代码。地形着色/HabitatTint 不属于实例生成，未改动。

## 2. Aero Monitor 内存优化

目标：长时间实时跟随、超大历史回放和遥测联动不再随文件大小线性占用内存。

| 项目 | 优化前 | 优化后 |
| --- | --- | --- |
| CSV 读取 | `ReadWhole` 把整份文件/全部追加字节放入 `List<byte> pendingBytes`，再逐行复制 | 64 KiB 流式分块；只保留未完成行的 `MemoryStream pendingLine`（单行上限 1 MiB），逐块解析即释放 |
| 样本窗口 | 8000 样本 + 200 批次裁剪（已有） | 保留 8000 上限；同时按值复用重复元数据（`part_ids`、`part_limits_k`、`aircraft_component` 名称、`body/vessel/guid`），避免每行复制相同数组/字符串 |
| 遥测样本 | 读取最多 8 个整份 `*-samples.csv` 到字符串，再解析全部 GUID 到无界字典 | 逐行流式读取；用第三列 `vessel_guid` 原地匹配当前飞行器，其他飞行器行不构造对象；只保存当前 GUID，样本上限 12000、事件上限 2000（保留最新） |
| 遥测事件 | 整份 `*-events.csv` 读入内存，所有 GUID 无界累积 | 同一 GUID 过滤 + 流式解析 + 事件上限 2000 |
| 大回放/内存实测 | — | `Test.ps1` 生成 12000 行 89 列回放：裁剪后 `rows=8181`，Working Set **56.0 MB**，Managed **19.6 MB**；真实 37 MB F-35A 日志回放：`rows=8040`，Working Set **66.7 MB**，Managed **23.5 MB** |

同时新增 snapshot JSON 的 `memory.working_set_mb` / `memory.managed_mb` 便于回归比较。

## 3. F-35A 横向飞行器摆正

`Tools/AeroMonitor/AeroFlow.cs`：

- `.parts.csv` 出现 `parent_name,component_kind` 组件行时，`GeometryBlock.IsAircraft = true`。
- 航空部件坐标约定为 **+X 上 / +Y 右翼 / +Z 机头**，而监视器原渲染系以 +Z 为上（火箭轴向）。新增固定显示映射 `D(x,y,z) = (z, -y, x)`：
  - 机体 +X(上) → 渲染 +Z(上)
  - 机体 +Z(机头) → 渲染 +X(水平)
- 3D：姿态积分仍在机体坐标系；`ToCam` 在投影前应用 `D`，因此初始姿态就是水平摆正，随后按真实 `omega` 转动。`attitude.frame = "aircraft-up-x"`，火箭保持 `rocket-up-z`。
- 2D 侧视：飞机使用 `u=+Z`（机头向右）、`v=+X`（上为正），同时修正气流/阻力/升力箭头在屏幕坐标的符号；2D 标题改为 `AIRCRAFT SIDE VIEW (NOSE +Z / UP +X)`。
- `.parts.csv` 无组件行（火箭/旧记录）行为不变。

## 4. F-35A 引擎矢量喷口

- 目录 `f35a`：`GimbalRangeDeg = 20.0`、`GimbalRateDegPerSec = 60.0`（俯仰/偏航 ±20°，60°/s）。
- `FCosmPartAircraftSpec::NozzlePivotM` 新增，F-35A 设为实测模型喷口中心 `(0, 0, -6.95) m`；相对湿质心 `z=-0.735 m` 的力臂约 **6.215 m**。
- 单件飞机没有独立引擎部件 transform；新增 `AVessel::GetEnginePivotLocalM()`，推力/力矩/结构载荷统一作用在喷口枢轴，而不是机体包围盒原点（原点的力臂方向甚至相反）。
- 飞机操纵轴与火箭不同：物理轴 +X 上（偏航）、+Y 右（俯仰）、+Z 机头（滚转）。`PilotRateCommandLocal()` 在 `UpdateEngineGimbal` 与 `StepAttitudeControl` 中统一映射（X=偏航、Y=俯仰、Z=滚转），避免摇杆与喷口/反作用轮互相打架。
- 起落架地面滑跑期间沿用 45–70 m/s 的速度门限缩放矢量偏转，避免停驻/低速时喷口产生抬头力矩；离地后全权限。
- 单件飞机不加入 `GimbalMeshIndices`，`UpdateEngineVisuals` 也跳过 `IsAircraft()`，防止把整架 F-35A 网格当作喷口一起旋转。
- 自动测试：`CosmFoundry.Part.F35A.Catalog` 断言 20°/60° 与喷口枢轴/力臂；`CosmFoundry.Flight.F35ALaunch` 在抬头离地过程中断言 `GetEngineGimbalDeflectionRad().X < -0.5°` 且 `GetEngineNozzleDirectionLocal(0)` 倾斜 > 0.5°，并在日志输出 `vectoring %.1f deg`。

## 5. 分凸包 / 分部件受力显示

F-35A 气动解算器 `CosmVesselAero::AircraftComponentForce` 对 17 个建模分部件（4 段机身、喷口、2 进气道、2 LERX、4 片机翼、2 平尾、2 垂尾）逐件求力并导出到 CSV 第 89 列 `aircraft_components`；其中 15 个区域与 `CosmF35ACollisionHulls.inl` 的 15 个碰撞凸包一一对应。

Aero Monitor：

- 新颜色模式 **COMP LOADS / 分凸包受力**（FLOW 顶栏第三按钮，或 `--color comp`，或 FLOW 模式按 `C` 循环）。`color_mode = "component"`。
- **2D 侧视**：每个分部件在自身气动中心绘制投影力箭头（颜色 = 载荷/最大载荷，蓝→青→琥珀→红），标注前 5 个最大部件。
- **3D**：每个分部件绘制真实三维力箭头；COMP LOADS 下标前 8 个，并在右下角绘制 `COMPONENT LOADS n=..` 排名面板（部件名、kN、色条）；同时按各分部件自身载荷而不是父部件载荷给部件盒着色。
- LOAD HEAT 模式下仍显示全部分部件箭头并标注前 3（原行为），便于与逐件热/载荷表配合。
- snapshot JSON 新增顶层 `aircraft_components`（`name/force_mag_n/force_n/point_m/cl`），`geometry.is_aircraft`，`attitude.frame`；`Test.ps1` 第 10 节断言 `WingInnerR` 力 4176 N、CL 1.2 与作用点。
- 实测真实 `maxq` 截图数据（M1.76, q=116.9 kPa）：`WingInnerL/R 72.9 kN`、`WingOuterL/R 51.9 kN`、`StabilatorL/R 33.7 kN`、`FuselageCenter 33.6 kN`、`FuselageAft 28.2 kN`（左右镜像对称）。

游戏内调试叠加：

- `cosm.Vessel.DrawAero 1`：保留原总阻力/升力箭头。
- `cosm.Vessel.DrawAero 2`：额外在每个 `LastAero.AircraftLoads` 气动中心画受力箭头和 `名称 力(kN)` 标签，颜色按 `sqrt(F/maxF)` 蓝→红；只对受控、非轨道模式且 `q>0` 的飞机生效。

## 6. 构建与测试记录

> 测试期间保持 Aero Monitor（PID 9316，新二进制，FLOW 实时）与 Flight Monitor（PID 24096）双窗口运行；本轮未提交、未推送。

- **C++ 构建**：`CosmFoundryEditor Win64 Development` 增量构建 **Result: Succeeded**（`C:\Users\meowb\AppData\Local\Temp\opencode\f35build\f35\ubt_vectoring4.log`；修复 `CosmVesselActor.cpp` 的 `Origin` 影子变量 C4456 后 `[6/6]` 通过）。首次全量编译 `ubt_vectoring3.log` 因该 C4456 失败，其余 242 个 action 均通过；已回拷主模块、CosmVessel、CosmPlanetary、CosmSignal 的 DLL/modules/pdb/target 到仓库。
- **Aero Monitor**：`Tools/AeroMonitor/Test.ps1` **PASS**（`Saved/Tools/TestAero-39c3adf19a814c73b76269714562531a`）：实时轮转、增量 tail、畸形行、回放、2D/3D、遥测过滤、遗留 35 列兼容、大回放裁剪（`rows=8181`，Working Set **56.1 MB**，Managed **19.6 MB**）、飞机摆正（`geometry.is_aircraft=true` / `attitude.frame=aircraft-up-x`）、COMP LOADS 及 89 列 `aircraft_components` JSON 全部通过。
- **真实 F-35A 日志回放**：`Saved/AeroLab/Flight/flight-aero-20261231-031206-993.csv`（约 37 MB）→ `rows=8040`、89 列、`aircraft_components=17`，Working Set **66.7 MB**，Managed **23.5 MB**；截图 `AERO_MONITOR_F35A_COMPONENT_LOADS_2026-12-31.png`（M1.76、q=116.9 kPa，最大 `WingInnerL/R 72.9 kN`）。
- **Editor 自动测试**：`RunTests.cmd -TestFilter "CosmFoundry.Part+CosmFoundry.Vab+CosmFoundry.AeroLab"` **PASS 50/50**（`Saved/Logs/Tests-20261231-040202.log`）；`ModelConsistency: checked 85 GLB parts, 24 multi/convex-hull parts, 0 failures`，含新增 `F35A.Catalog` 矢量喷口/枢轴/力臂断言。
- **玩法测试 1**：`RunTests.cmd -Game -TestFilter "CosmFoundry.Flight.F35ALaunch+CosmFoundry.Baseline.AssemblyLaunch"` **PASS 2/2**（`Saved/Logs/GameplayTests-20261231-040452.log`）；F-35A：`rotate 68.1 m/s at 236 m, liftoff 104.2 m/s at 588 m (lateral -0.4 m), max pitch 12.6 deg, climb 5.0 m, fuel 8215 kg, vectoring 11.8 deg`；日志逐秒记录 `nozzleTilt=2.98`（t=8.1 s，抬头时）及地面滑跑 `0.00`（门限生效）。
- **玩法测试 2（回归）**：`RunTests.cmd -Game -TestFilter "CosmFoundry.Flight.VectorEngineWheel+CosmFoundry.Flight.CF25RAscentToOrbit"` **PASS 2/2**（`Saved/Logs/GameplayTests-20261231-040609.log`）；`CF25R Pathfinder orbit: Pe=145.5 km e=0.0039 stage=1 fuel=5389 kg maxQ=39.4 kPa`，`VectorEngineWheel` 通过（火箭 gimbal/反作用轮路径不受影响）。
- **植被开关**：`RunTests.cmd -TestFilter "CosmFoundry.Planetary.HabitatSeeds+CosmFoundry.Planetary.EcologyField+CosmFoundry.Planetary.ScreenLod"` **PASS 3/3**（`Saved/Logs/Tests-20261231-040533.log`）；`CosmPlanetary` 已随本轮构建。运行时 `cosm.Vegetation=0` 使 `UpdateVegetation()` 立即清空 `PlantField/PlantBatches` 并隐藏 `PlantPatch`（恢复用 `cosm.Vegetation 1`）。
