# 轨道大气、光源、地图镜面与外部监测修复（2026-12-30）

接续 [性能优化](PERFORMANCE_OPTIMIZATION_2026-12-30.md) 后的手动试玩反馈，本轮修复四类问题。

## 1. 轨道高度球壳被大气散射遮挡

- **原因**：`CosmLighting::BuildAtmosphereLook` 的三段高度混合（`GroundW/UpperW/OrbitW`）把 `RayleighScatteringScale` 设为 `Ground=0.085 → Upper=0.22 → Orbit=0.36`。相机在行星外（`H` 钳制到 1、轨道段权重为 1）时，垂直大气柱的 Rayleigh 光学厚度约为地面柱的 4 倍，整颗星球球壳被蓝色散射雾遮挡（1759 km 轨道实机可见）。
- **修改**（`Source/CosmFoundry/Private/CosmLighting.cpp`）：
  - `RayleighScatteringScale` 三段改为 `(0.085, 0.095, 0.060)`，轨道段比地面更薄（垂直蓝光光学厚度约 0.23–0.25），地表球壳可从轨道看清，同时掠射长路径仍保留可见的蓝色大气边缘。
  - 轨道段 `RayleighExponentialDistribution` 从 10 调整为 9。
  - 同步更新 `CosmLightingTest.cpp` 的断言：地面柱密度大于轨道观察柱密度。
- 自动测试：`CosmFoundry.Lighting.*` 全部通过（见 §4）。

## 2. 摄像头与飞行器上的多余光源

移除所有挂在相机/载具上的“补光灯”点光源（它们不投影、强度极大，会从观察者位置照亮机身/地形并在地图星球上形成高光热点）：

| 位置 | 移除对象 |
|---|---|
| `Plugins/CosmVessel/.../CosmVesselActor.cpp` | 相机子组件 `DesignFillLight`（5,000,000 强度，30 km 衰减） |
| `Source/CosmFoundry/Private/CosmSurfaceFlyer.cpp` | 相机子组件 `AircraftFillLight`（1,000,000，12 km） |
| `Source/CosmFoundry/Private/Cosm3DMapPawn.cpp/.h` | 相机子组件 `MapFillLight`（4e7，1e9 衰减） |
| `Source/CosmFoundry/Private/CosmColonyViewPawn.cpp/.h` | 相机子组件 `ColonyFill`（4e7，1e9 衰减） |

保留：太阳/天光/全局夜间 `FillLight`（方向光，不在相机上）、火箭/发动机尾焰灯（仅油门 >0.005 时点亮）、EVA 宇航服灯、机库/跑道照明。

## 3. 地图星球过于光滑的镜面反射

- 地图（`ACosm3DMapPawn`）用真实 `FarShell` 材质预览行星；旧实现的相机点光源 `MapFillLight` + 默认高光把行星球体打出明显的亮环/镜面高光。
- **修改**（`Cosm3DMapPawn.cpp`）：
  - 删除 `MapFillLight` 相机点光源。
  - `KeyLight->SetSpecularScale(0.0f)`：地图诊断视图只保留漫反射明暗，星球与占位球不再出现镜面高光/光环。

## 4. FlightMonitor / AeroMonitor 自动监测当前进程

### 4.1 FlightMonitor（`Tools/FlightMonitor`）

- 源文件按 `LastWriteTimeUtc` **降序**选择，而不是按文件名（旧实现多进程/新进程出现时可能停留旧 pid）。
- 默认自动跟随最新活跃的 `live-<pid>.json`；只有用户手动在顶部下拉框选择某进程时才固定，固定源文件过期/消失后自动恢复跟随最新。
- 未传 `--dir` 时，通过 `Win32_Process` 查询正在运行的 `UnrealEditor.exe` / `UnrealEditor-Cmd.exe -game` 的 `.uproject` 路径，自动定位其 `Saved\Telemetry` 目录（每 2 秒重试，游戏重启或换工程副本后自动切到新进程）。
- 导出的 CSV/JSONL 同步包含 `p999`、`low01`。
- `Start.cmd` 编译增加 `/r:System.Management.dll`。

### 4.2 AeroMonitor（`Tools/AeroMonitor`）

- 默认继续跟随 `Saved\AeroLab\Flight` 下按修改时间最新的 `flight-aero-*.csv`；新增与 FlightMonitor 相同的自动游戏目录发现（`Win32_Process` 读取 `-game` 工程路径，定位 `Saved\AeroLab\Flight` 及对应 `Saved\Telemetry\Flights`），未传 `--dir` 时每 2 秒检查并可自动切换工程。
- `Start.cmd` 同步增加 `/r:System.Management.dll`。
- 之前桌面上残留的两个监测窗口（PID 5056/20340）实际绑定的是另一工作副本 `D:\uep\AeroQA-08162de-1601\Saved\...`（其测试进程 0:41 已结束，且 AeroMonitor 空转占用较多 CPU），不会跟随当前 `E:\uep\CosmFoundry-DocsMain` 的游戏；已关闭这两个过期查看器，并用新编译的 E: 工具重新启动监测。

## 5. 实际执行的检查

| 检查 | 结果 | 日志/输出 |
|---|---|---|
| UE 构建（含平行会话最新星壳/地图改动 + 本轮修复，`-NoMutex -MaxParallelActions=8`） | **Succeeded**（182 actions，456 s） | `C:\Users\meowb\AppData\Local\Temp\opencode\f35\ubt_visual3.log` |
| 编辑器测试 `CosmFoundry.Lighting + CosmFoundry.Planetary` | **PASS 29/29** | `Saved/Logs/Tests-20261230-021856.log` |
| 编辑器测试 `CosmFoundry.Map` | **PASS 7/7** | `Saved/Logs/Tests-20261230-021938.log` |
| 游戏测试 `CosmFoundry.Flight.MapFocusAndPresentation + CosmFoundry.Flight.F35ALaunch` | **PASS 2/2** | `Saved/Logs/GameplayTests-20261230-022005.log` |
| `Tools\FlightMonitor\Test.ps1`（重连/回放/遥测/导出） | PASS（含新字段与自动选择代码编译） | `Monitor heartbeat, reconnect, malformed sample recovery... passed` |
| `Tools\AeroMonitor\Test.ps1`（实时/回放/流场/遥测/兼容） | PASS | `AeroMonitor live rotation, incremental tail... passed` |
| FlightMonitor 无 `--dir` 快照启动（旧游戏） | 自动发现 `Saved\Telemetry\live-35428.json`，CSV 中 `pid=35428`、含 `p999/low01` | 临时 `f35\fm_disc.csv` |
| AeroMonitor 无 `--dir` 快照启动（旧游戏） | 自动发现 `Saved\AeroLab\Flight\flight-aero-20261230-004013-694.csv` | 临时 `f35\aero_disc.json` |
| 重启新 DLL 游戏后 FlightMonitor 无 `--dir` 快照启动 | 自动发现新进程 `pid=31448`（`live-31448.json`），CSV 首行 `ms=7.03`、`p999=32.69`、`low01=30.59` | 临时 `f35\fm_disc2.csv` |
| 重启后正式监测窗口 | 已启动 `CosmFlightMonitor.exe --diagnostics`（无 `--dir`，PID 35756）与 `CosmAeroMonitor.exe`（无 `--dir`，PID 14128），自动指向 E: 当前游戏的 `Saved\Telemetry` / `Saved\AeroLab\Flight\flight-aero-20261230-022149-646.csv` | 进程列表 |

重启后的交互游戏实例：PID **31448**（`-game -windowed -ResX=1280 -ResY=720 -CosmDemoBase -CosmStartBody=Foundry-1 -CosmStartAlt=120 -CosmStream -CosmMonitor`，`t.MaxFPS 144`、`r.VSync 0`、低画质阴影/后处理/特效，日志 `Saved/Logs/Launch-demo-visual-fix-20261230.log`），首帧遥测 `ms≈6.95`、`gt≈4.2`、`rt≈3.6`。

## 6. 限制与说明

- 视觉修复（轨道大气厚度、移除补光灯、地图无高光）由自动测试与代码路径验证，最终观感需要在重启后的交互游戏中人工确认；如轨道大气边缘仍偏淡/偏浓，只需调整 `BuildAtmosphereLook` 轨道段 `RayleighScatteringScale`（0.06 附近）。
- 本轮重建使用了主工作树中平行会话在 2026-12-30 0:36–0:44 的最新改动（`CosmPlanetShellComponent` 屏幕 LOD、`CosmPlanetArt`、`Cosm3DMapPawn` 轨道缓存、`CosmPlantField` 等），并保持这些改动不回退。
- 监测工具自动发现依赖 WMI（`System.Management`），在 Windows 上可用；用 `--dir` 或 `--file` 显式指定目录/回放时不做自动发现，测试行为不变。

## 7. 第二轮修复（2026-12-30 02:40–03:00）

### 7.1 地图亮度过暗

- 去掉相机点光源后地图仅剩 `KeyLight`，暗面接近纯黑。改为在 `ACosm3DMapPawn` 中恢复一盏**不挂在相机上的** `FillLight`（`UDirectionalLightComponent`，`ForwardShadingPriority=0`，`KeyLight` 设为 1，避免双方向光前向着色告警），强度 2.2，冷色，`SpecularScale=0`；`KeyLight` 强度提高到 4.0，同样 `SpecularScale=0`。地图保持漫反射明暗、无镜面高光、无相机光源。

### 7.2 AeroMonitor 内存耗尽崩溃

- 原因：长航时 `flight-aero-*.csv` 持续增长（已见 17–68 MiB），AeroMonitor 切换最新文件时从头读取全部行，并将每个 `AeroSample`（含字符串与多组逐部件数组）无限保留在 `List<AeroSample>`，叠加游戏进程本身约 9–10 GB 内存后被系统/OOM 杀掉。
- 修改（`Tools/AeroMonitor/AeroMonitor.cs`）：
  - 实时跟随（`SwitchSource(..., tail=true)`）对大于 2 MiB 的文件只从末尾 2 MiB 定位到下一个完整换行开始读，不再全量载入历史。
  - `samples` 上限 `MaxSamples=8000`（10 Hz 约 13 分钟）；超过 `MaxSamples+200` 时批量裁掉最旧行并重建统计索引（`maxMachIdx` 等仍指向有效行）。
  - `StateKey` 将新鲜度窗口设为 `age ∈ [-5s, 5s)`，避免文件刚写完、`mtime` 略领先 `UtcNow` 时瞬间闪成 `IDLE`（测试中观测到 `age=-0.96 s`）。
- 验证：对 18 MB 旧 CSV 做 `--dir` 实时快照，0.65 s 结束、仅保留 1489 行；`Tools\AeroMonitor\Test.ps1` 通过。

### 7.3 110 km 处球壳与 PQS 地表样式突变

- 原因：轨道段切换时 PQS 在 `GetPqsPreheatAltitudeM()`（110 km，默认 `ShellPqsFadeStartM=100 km + buffer`）被隐藏、只显示 `FarShell`。此前球壳法线全部取径向 `Dir`，而 PQS 使用 `TerrainNormal` 斜率法线；球壳 `DetailRelief` 的坡度分量恒为 0，而 PQS 传 `1 - up·normal`，导致光照/材质细节与 PQS 明显不同。
- 修改（`CosmPlanetShellComponent.cpp`）：
  - 六边形网格分支按三角面顶点位置累计面积加权外向几何法线；水面保持径向法线；网格/采样回退分支在三角形生成时累计外向法线并在最后归一化。
  - 两条分支的 `HabitatTint` 及 `DetailRelief` 都改为使用实际坡度 `1 - dot(normal, radial)`；`UV0` 统一为 `Dir.XY`，`DetailPlanar`/`DetailHeightMask` 与 PQS 上传保持一致（`BodyM.XY`、`BodyM.Z` + 水/月掩码）。
- 验证：`CosmFoundry.Planetary`（含 PQS 壳/覆盖测试）29 项通过合集内全部通过；实际 110 km 视觉过渡仍需手动目视确认。

### 7.4 F-35A 一体部件“持续下压力、无法正常起飞”

- 根因：`CosmVesselAero::AircraftForce` 中机翼零升俯仰力矩项写作 `M.Y += -0.012 * ...`。在本机体坐标系里 `+Y` 力矩是抬头（日志 `torque_y=-78 kN·m` 对应 `omega_y=+0.33`、AoA 增大），负号实际是持续的**抬头**力矩；稳定俯仰导数使零操纵配平 AoA 落在约 **−1.8°**，即松杆时飞机自然配平在负升力/下压力状态，必须一直拉杆，稍一松杆就下压掉高度。
- 修改（`Plugins/CosmVessel/.../CosmVesselAero.cpp`）：零升力矩改为 `+0.012 * Qp * S * MAC * (1 + 0.5 sin²α)`（真正的低头力矩）；零操纵配平 AoA 变为约 **+1.8°**，有正升力。
- 验证：`CosmFoundry.Part.F35A`（`CosmF35AAircraftTest` 的静态裕度/阻尼/配平/阻力极曲线断言）与 `CosmFoundry.Flight.F35ALaunch` 游戏测试均通过；日志：`rotate 68.1 m/s at 236 m, liftoff 97.6 m/s at 509 m (lateral -0.3 m), max pitch 12.5 deg, climb 5.1 m, fuel 8227 kg`。

### 7.5 监测系统未实时更新当前飞行器气动部件显示

- 根因：`UCosmFlightAeroRecorder::Record` 只在 `Stage != GeometryVesselStage` 时写 `*.parts.csv`。从默认火箭（stage 0）切换到单件 `f35a`（stage 0）或同一级布局改变时不会重写旧 sidecar；AeroMonitor 只能看到旧火箭的 16 个部件几何，与当前 F-35A 数据错配。
- 修改（`CosmFlightAeroRecorder.h/.cpp`）：
  - 新增 `ComputeGeometrySignature(Vessel)`：对 `PersistentId` + 每个 `AeroParts` 的 `DefinitionIndex/RelPos/Dims/Orientation/WingArea/TopDiameter/Stage` 计算 CRC32。
  - 机体或布局签名变化（切换飞行器/编辑/分级导致部件集合变化）时**整体重写** `*.parts.csv`（header + 当前机体几何）；同一布局仅 stage 变化时追加新 stage 块。
  - `EnsureFile` 重置签名；写出行日志区分 `written to` / `appended to`。
- AeroMonitor `AeroFlow.EnsureGeometry` 已按 `parts.csv` 的长度/修改时间重载，重写后下一帧即取到新几何。
- 验证：游戏测试生成的 `flight-aero-20261230-025655-654.parts.csv` 首行即 `vessel_stage=0,...,"f35a",...,42.7,...`（271 B）；AeroMonitor 回放该 CSV 得到 `geometry.source=parts`、`part_count=1`、`part_forces_n=1`。

### 7.6 本轮实际检查

| 检查 | 结果 | 日志 |
|---|---|---|
| UE 构建（`-NoMutex -MaxParallelActions=8`） | **Succeeded**（`ubt_visual5.log`，修复 `N` 变量遮蔽后 6.88 s 增量） | 临时 `f35\ubt_visual5.log` |
| 编辑器 `CosmFoundry.Lighting + Planetary + Map + Part.F35A + AeroLab.F35A` | **PASS 40/40** | `Saved/Logs/Tests-20261230-025337.log` |
| 游戏 `Flight.F35ALaunch + Baseline.AssemblyLaunch + Flight.MapFocusAndPresentation` | **PASS 3/3** | `Saved/Logs/GameplayTests-20261230-025633.log` |
| `Tools\AeroMonitor\Test.ps1` | PASS（live rotation/tail/回放/流场/遥测/旧格式） | `TestAero-8c1f1deef2a74df9872fdbf4bcf65780` |
| `Tools\FlightMonitor\Test.ps1` | PASS | 临时 `Test-2b67e0a6e1e14e6d88671401f7525755` |
| 18 MB 大 CSV 实时尾随快照 | 0.65 s，`rows=1489`（≤8000 上限） | 临时 `f35\aero_big\big.json` |
| F-35A 游戏测试 parts.csv | 单行 `f35a` 几何（271 B），AeroMonitor 读出 `part_count=1` | 见 §7.5 |

新的交互游戏实例已用本轮二进制重启（PID **21460**，日志 `Saved/Logs/Launch-demo-visual-fix2-20261230.log`），监测窗口继续使用无 `--dir` 自动发现模式即可跟随到新 PID。

## 8. 110 km 球壳太阳光照修复（111 km 与 109/110 km 地表样式统一）

### 8.1 根因

- `SurfaceHandoff` 在 111 km 处 PQS 被抑制、只绘制六边球壳时，111 km 截图整体呈深蓝/近黑，而 110/109 km 的 PQS 明亮；用调试材质逐项排除后确认：
  - 球壳顶点法线、顶点色、材质 MID、切线/无切线、云层与阴影均不是原因（`M_DbgBaseTint` 同样变暗，关闭太阳阴影、关闭逐像素大气透射、额外平行光分别验证）。
  - 真正原因：球壳为了在 95–110 km 重叠段始终位于 PQS 后面，顶点半径为 `Radius + Height - ShellInsetMeters`，详细六边球壳 `ShellInsetMeters=1500 m`，海面/低地顶点落到 `RadiusMeters - 300 m`，而 `UCosmosLightingSubsystem` / `GameMode` 用 `Spec.SurfaceRadiusM = PlanetDefinition->RadiusMeters`（不含海平面）配置 `SkyAtmosphere` 的底半径（2000 km）。落在底半径以内的壳面被逐像素太阳大气透射率判为“地下”，直接太阳光为 0，只剩天空环境光，所以海面和 1500 m 以下陆地全黑，只有更高山峰被照亮。
- 另外发现两处顺带问题并一并修正：
  - 球壳 `UV1/UV2`（DetailPlanar / HeightMask.x）使用约 ±2×10⁶ m 的原始体坐标，而 `UProceduralMeshComponent` 的 UV 通道以半精度（FP16，上限 65504）上传，会溢出为 inf/NaN；PQS 侧始终减去 4096 m 整数倍相位，球壳未做。现按 4096 m 周期折叠到 `[-2048, 2048)`（地表细节噪声周期与 4096 m 对齐）。
  - 六边球壳三角面环绕方向：单面材质（`M_Cosm_Terrain_Blend`，`two_sided=false`）要求 UE 顺时针正面（叉积朝内），与 `OceanSphere` 的既有注释一致；球壳 hex 路径、立方体回退 `PushTri` 与 `BuildCoarseShell` 粗 LOD 统一为叉积朝内，同时保持顶点法线朝外。

### 8.2 代码改动

- `Plugins/CosmPlanetary/Source/CosmPlanetary/Private/CosmPlanetShellComponent.cpp`
  - 有大气时球壳半径下限钳制为 `RadiusM + 50 m`（hex 路径与立方体回退路径）：海面/低地壳面仍在真实地形下方（详细球壳海面距 PQS 约 1.15 km，其余低地至少数百米），但始终位于 `SkyAtmosphere` 底半径之上，恢复直接太阳光。
  - 细节坐标按 4096 m 折叠；`AddDetail` 的 `UV0/UV3` 与 PQS 对齐；`PrepareScreenLods` 新建 tier 后立即 `SetMeshSectionVisible(Tier,false)`，避免粗 tier 与完整壳面 z-fighting；粗 tier 使用与完整壳面一致的顶点顺序（叉积朝内）。
  - 移除本轮排查期间加入的临时诊断开关/debug 材质加载代码。
- `Plugins/CosmPlanetary/Source/CosmPlanetary/Private/CosmPlanetArt.cpp`、`CosmTerrainLODComponent.cpp`：恢复为无诊断代码；删除临时资产 `Content/CosmTerrain/M_DbgNormalWS.uasset`、`M_DbgBaseTint.uasset`、`M_DbgVertexN.uasset`。

### 8.3 验证（实际执行）

- 构建：UBT `CosmFoundryEditor Win64 Development -DisableLiveCoding -NoMutex -MaxParallelActions=8`（`f35\ubt_visual27.log`）**Succeeded**；DLL 已拷回主工作树。
- 渲染测试：`Scripts\Test\RunTests.cmd -RenderedGame "CosmFoundry.Rendered.SurfaceHandoff"` **PASS**，日志 `Saved/Logs/RenderedGameplayTests-20261230-040900.log`；`G3 shell triangles=1813660 ... minGapM=812.664`；截图统计（G3_01/02/11/12/13/14）：

| 截图 | 平均 RGB | 中位 RGB | 对应 |
|---|---|---|---|
| `G3_01_111km.png`（仅球壳） | 23.1, 61.4, 62.6 | 5, 59, 63 | 与 110 km PQS 一致 |
| `G3_02_110km.png`（PQS） | 24.6, 62.2, 62.8 | 4, 59, 63 | — |
| `G3_12_111km.png`（仅球壳，高纬雪区） | 159.3, 141.7, 117.4 | 162, 144, 119 | 与 109 km PQS 一致 |
| `G3_13_109km.png`（PQS） | 161.7, 144.3, 121.5 | 165, 147, 124 | — |

- 人工检查截图：`G3_01_111km.png` 与 `G3_02_110km.png` 显示同一片青绿海面、同位置的棕黄色岛屿与同一云层/右下方太阳反光；`G3_16_111km.png` 与 `G3_13_109km.png` 均为高纬雪原色调，消除 111 km “黑夜”跳变。
- 最终包含 F-35A 组件化改动的二进制复跑：`CosmFoundry.Rendered.SurfaceHandoff` **PASS**（`Saved/Logs/RenderedGameplayTests-20261230-043252.log`），截图统计与上表一致。

## 9. F-35A 单件部件组件化气动模型与监测显示

### 9.1 问题

- 用户反馈：F-35A 是单件目录部件并不意味着物理/气动计算可以退化为一个方块，气动模型需要符合建模。此前 `FCosmPartAircraftSpec` 只有整机集中系数（`AircraftForce` 在单个作用点累加升力/阻力/尾翼/垂尾），AeroMonitor 的 `parts.csv` 也只有一行 `f35a`，3D/2D 视图把整架飞机画成一个包围盒。

### 9.2 实现

- 数据（`CosmVesselTypes.h`、`CosmVesselPartCatalog.cpp`）：新增 `ECosmAirframeComponent`（Fuselage/Intake/LERX/Wing/Stabilator/VerticalTail/Nozzle/Other）与 `FCosmAirframeComponent`（部件中心/尺寸/朝向 + 升力面积/侧面积/零升阻力面积/波阻面积），`FCosmPartAircraftSpec::Components` 为 F-35A 写入 **17 个**建模部件：
  - 机身 5 段（机头/座舱/中段/后段/喷口）、两侧 DSI 进气道、两侧 LERX；
  - 4 块机翼面板（内/外 × 左/右，后掠角 4°/15°），面积和为 42.7 m²，面积加权气动中心位于 CG 前 0.417 m；
  - 2 块全动平尾（后掠 10°），面积和 10.5 m²，力臂 5.0 m 与 `TailArmM` 一致；
  - 2 片外倾 25° 垂尾，面积和 6.0 m²；
  - 总侧面积 23.0 m²、零升阻力面积（Cd0·S）0.9394 m²、波阻面积 1.281 m²，与既有标定值逐项相等；全部盒体经旋转变换后落在 3.323 × 10.722 × 15.670 m 模型包络内。
- 求解（`CosmVesselAero.cpp`）：`AircraftComponentForce` 对每个部件用局部来流 `D*V + Ω×r` 计算局部迎角/侧滑角：机翼面板产生局部升力 + 总诱导阻力分摊 + 失速分离阻力 + 部件零升/波阻 + 零升俯仰力矩分摊 + 俯仰/滚转阻尼分摊；平尾带下洗和俯仰角速度阻尼；垂尾按局部侧滑和偏航/滚转角速度产生侧力并给出偏航/滚转力矩；机身各段产生非线性侧向力与侧阻并叠加各自零升/波阻。`Components` 为空时回退旧集中模型，兼容旧存档与其他飞行器。
- 输出：`SolveParts` 在 `FCosmAeroResult::AircraftLoads` 中发布每个部件的原始载荷（部件名、力、作用点、局部迎角、局部 Cl），12 g 限幅时同步缩放；`AVessel::GetLastAircraftComponentLoads()` 供遥测读取。
- 遥测（`CosmFlightAeroRecorder`）：主 CSV 末尾追加第 89 列 `aircraft_components`（`name:fx:fy:fz:px:py:pz:cl`，`|` 分隔）；`parts.csv` 末尾追加 `parent_name,component_kind,component_index` 三列，并在 `f35a` 部件行后追加 17 行部件几何（旋转变换为世界部件姿态，flags=32，父名为 `f35a`）。
- 监测（`Tools/AeroMonitor`）：`AeroFlow.cs` 读取部件行并在存在部件时隐藏父级粗盒；按部件类型着色（机身/进气道/LERX/机翼/平尾/垂尾/喷口），2D 平面图与 3D 气流图按真实机体布局绘制；部件的温度/载荷着色通过 `parent_name` 映射到父部件遥测状态；`LOAD HEAT` 3D 视图为每个部件绘制载荷箭头并标注最大的三个（如 `WingInnerR 42.4 kN`、`WingOuterR 30.0 kN`）。

### 9.3 验证（实际执行）

| 检查 | 结果 | 日志/证据 |
|---|---|---|
| 构建 `CosmFoundryEditor` | **Succeeded**（首次全量重编 467.79 s，增量 6–9 s） | `f35\ubt_aero1.log`…`ubt_aero4.log` |
| 编辑器 `CosmFoundry.Part.F35A`（Catalog/Aero/Components/Performance） | **PASS 4/4**；`pitch margin 0.0879 MAC`、`yaw margin 1.1650 MAC`、`11 km M0.8 trim AoA 5.39°, CL 0.416, Cd 0.0470, L/D 8.85` | `Saved/Logs/Tests-20261230-042720.log` |
| 编辑器 `CosmFoundry.AeroLab.F35A` | **PASS**；`Cd 0.0516, Cl 0.4629, Cm -0.0227, pitch margin 0.0817 MAC` | `Saved/Logs/Tests-20261230-042750.log` |
| 编辑器 `CosmFoundry.AeroLab.FlightRecorder`（新列契约/部件行） | **PASS** | `Saved/Logs/Tests-20261230-042816.log` |
| 编辑器 `CosmFoundry.Part`（全部目录/部件气动） | **PASS 36/36** | `Saved/Logs/Tests-20261230-043043.log` |
| 编辑器 `CosmFoundry.AeroLab` | **PASS 5/5** | `Saved/Logs/Tests-20261230-043118.log` |
| 编辑器 `CosmFoundry.Planetary` | **PASS 20/20** | `Saved/Logs/Tests-20261230-043143.log` |
| 编辑器 `CosmFoundry.Lighting` / `CosmFoundry.Map` | **PASS 9/9** / **7/7** | `Tests-20261230-043339.log` / `043406.log` |
| 游戏 `CosmFoundry.Flight.F35ALaunch` | **PASS**；`rotate 68.1 m/s at 236 m, liftoff 97.6 m/s at 509 m (lateral -0.3 m), max pitch 12.5 deg, climb 5.0 m, fuel 8227 kg` | `Saved/Logs/GameplayTests-20261230-042846.log` |
| 游戏三件套 `F35ALaunch + MapFocusAndPresentation + Baseline.AssemblyLaunch` | **PASS 3/3** | `Saved/Logs/GameplayTests-20261230-043220.log` |
| 渲染 `CosmFoundry.Rendered.SurfaceHandoff` | **PASS**（§8 修复保持） | `Saved/Logs/RenderedGameplayTests-20261230-043252.log` |
| `Tools\AeroMonitor\Test.ps1` | PASS | `Saved\Tools\TestAero-a39b1c544ecb474c9ad8bbcc5d231ec0` |
| F-35A 实际 flights CSV | 89 列；飞行中 `aircraft_components` 含 17 个部件，例如 `WingInnerR:571.206:…:0.1776`；`parts.csv` 19 行（1 行 f35a + 17 部件 + 表头） | `Saved/AeroLab/Flight/flight-aero-20261230-042906-972.*` |
| AeroMonitor 回放 F-35A | `geometry.source=parts, part_count=18, length_m=15.45, max_radius_m=1.84`；2D/3D 视图显示机身+机翼+尾翼布局，LOAD HEAT 显示 17 个部件箭头 | 快照 `f35\f35a_mon.png`、`f35\f35a_load.png` |
| AeroMonitor 内存 | 实时窗口 WorkingSet 约 **36.6 MB**；23.6 MB CSV 回放 `rows=8070` 正常退出 | 本轮实测 |

### 9.4 内存不足异常复核

- 旧 `AeroMonitor` 进程（3:12 启动的旧 exe）已由新一轮替代；新 `CosmAeroMonitor.exe`（137 KB，2026-12-30 04:29 构建）在跟随实时目录（106 行 F-35A 飞行数据）时 WorkingSet 约 36.6 MB，回放 23.6 MB 大 CSV 稳定裁到 ≤8070 采样并正常退出，未再出现 .NET 内存不足。
- `FlightMonitor` 仍为 02:49 构建（含自动 PID/目录发现与 CSV 分位数修复），运行 WorkingSet 约 50 MB。
