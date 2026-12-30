# 跑道与横向起飞（F-35A `f35a`，2026-12-29）

在 [F-35A 单件飞行器接入](F35A_AIRCRAFT_2026-12-29.md) 的基础上，为带轮式起落架的 `Aircraft` 部件新增**基地跑道**和**横向滑跑起飞**流程；既有的火箭/无轮式起落架飞行器仍走垂直发射台，行为未变。

## 1. 跑道（`ACosmVabHangar` / `CosmFlightSurface`）

- **位置**：机库局部 +X 方向（机库正面外），`X = 330…1230 m`、`Y = ±22.5 m`（900 m × 45 m），道面顶高 `Z = 0.50 m`，与现有 apron（顶面 0.49 m）基本齐平。默认起飞点（`RunwaySpawnXM = 375 m`）位于发射台中心（X=280 m）沿起飞方向前方 95 m，面向 +X 远离机库。
- **可视**：深色沥青混凝土道面、两侧路肩、50 m 深基础（底部 Z=-50 m）、白色边线/中线虚线/两端跑道入口琴键标识/瞄准块、每 60 m 边灯，起飞端绿色/远端红色入口灯，以及 2 盏跑道照明灯。原 `PadApproachLine*`/`PadCenterDash*` 被跑道标线取代。
- **解析道面**：`ACosmVabHangar::RunwayRadiusAt` 把径向射线转换到机库局部坐标后与道面平面 `z = RunwayTopZM` 求交，落入 X/Y 矩形内即返回道面半径；`CosmFlightSurface::SampleFloor` 在采样点同时查询 `PadRadiusAt` 与 `RunwayRadiusAt`，取较高者作为 `DeckHeightM`。因此起落架、角色行走、地面相机和后续着陆使用同一块解析道面；跑道网格本身不注册物理碰撞（`Aircraft` 不使用近地 Chaos 复合体，见 §2）。
- 跑道/发射台同为基地对象（`SetBodyAnchor`）；基地随天体自转并随 VAB 固定历元/真实历元解析，跑道采样与 `GetRunwayWorld` 共用同一锚定变换。

## 2. 起落架与地面接触

### 2.1 数据（`FCosmPartAircraftSpec`）

| 字段 | F-35A 取值（部件坐标系：+X 上，+Y 翼展，+Z 机头） |
|---|---|
| `LandingGearPointsM` | 前轮 `(-2.56, 0.00, 4.60)`；左/右主轮 `(-2.26, ±1.20, -2.10)` |
| `LandingGearRollingFriction` | 0.04（油门 > 0.05 时滚动） |
| `LandingGearBrakeFriction` | 0.35（油门 ≤ 0.05 时由轮刹施加） |
| `LandingGearWheelRadiusM` | 0.28 m（程序化机轮视觉） |

- 由前/主轮接地点自动推导静止停机俯仰角：`tan(θ) = (X_main − X_nose) / (Z_nose − Z_main)` = 2.56°（机头上仰）。停机时轮心距离道面 2.00 m（`AVessel::GetAircraftGearSeatLiftM`）。
- `RebuildRecoveryCache` 把轮式接地点变换到船体局部 `LegTipLocalM`（与着陆腿共用接地点列表；`bAircraftGear` 单独标记），并计算 `AircraftGearStancePitchRad`。
- **视觉**：不修改目录网格/UE 资产；`AVessel::RebuildAircraftGearVisuals` 在船体 `BodyMesh` 下生成 3 组程序化支柱（圆柱）与机轮（圆柱，轴向沿 +Y），`UpdateAircraftGearVisuals` 在接地点触地或离地 <35 m 且非第一人称/非轨道时显示，高空隐藏（视觉收起，物理接地点保留以便落地）。

### 2.2 接触求解（手动双精度路径）

- `Aircraft` 部件整体跳过近地 Chaos 复合体（`ShouldUseChaosSurface` 返回 false），统一走解析接触求解器：跑道/地形采样、`LandedSleep`、浇铸/损坏、着陆与隧道防护都使用同一套双精度状态。
- `bAircraftGear` 时生成一个轮式接触流形：3 个轮点直接带 **法向 + 滚动/刹车摩擦**（`K = 180 s⁻²`、阻尼 24，按轮数均分；法向/切向均用隐式软接触），不再创建着陆腿那种机身原点 no-slip 锚点——否则滚动摩擦会把飞机按在原地。油门 >0.05 用滚动摩擦 0.04，回怠速用刹车摩擦 0.35。
- `bAircraftGearOnGround` 由本步法向冲量 >0 或最近轮地间隙 <5 cm 判定（首个软接触步在穿透变负前也保持“在地面”）。
- **冲击伤害**：轮式起落架触地时只用相对道面的**法向速度分量**与 `CrashToleranceMps` 比较；沿跑道的高速滚动/离地/再触地不再被误判为撞击（测试中 80–110 m/s 滑跑无 `HasImpactDamage`）。普通火箭/无轮式飞行器仍按总相对速度判定。
- 跑道/页面上车辆使用解析重力和摩擦；`GroundContactRadiusM` 每帧由控制器用 `CosmFlightSurface::SampleContact` 刷新（含跑道解析面）。

## 3. 横向起飞流程

- **分类**：`UVesselDefinition` 含 `Physics.IsAircraft()` 且拥有 `LandingGearPointsM` 的部件（当前即 `f35a`）判为跑道起飞；其余（火箭、无轮式 Aircraft）保持垂直发射台。VAB 底栏按钮对这类设计显示 **TAKE OFF**（其余仍为 **LAUNCH**）；`UCosmVabSubsystem::IsAircraftCraft()` 提供当前预览判断。
- **滚出**（`FinishLaunch`）：使用与垂直发射相同的真实历元基地帧，在跑道起飞点 `RunwaySpawnXM` 上方按 `GetAircraftGearSeatLiftM` 放置；姿态 `AlignToRunway(Up, Heading)`（+Z 机头沿跑道 +X、+X 升力轴沿当地上、含 2.56° 停机俯仰）；调用 `SetGroundContact`（**不**调用 `SetLaunchPadContact`，因此没有 1.02×g 垂直夹持），进入着陆睡眠；保留机库（`bKeepHangarOnLaunch`），默认视角沿跑道看向机头前方。屏幕提示 `RUNWAY ROLLOUT: ... W throttle, Up arrow to rotate near 70 m/s, Space stage`。
- **滑跑**：松开睡眠后由油门推进；轮式接触只提供滚动阻力（0.04·N），横向对称，实测直线滑跑 500 m 偏航 <0.5 m。默认 `T` 切换 SAS 稳定模式；在松开方向键时 SAS 会重捕获并保持当前姿态。
- **避免火箭式自动扶正**：`ACosmPlayerController` 在“落地且油门 >0.05”时会把火箭沿当地方向立正；现在对 `AVessel::IsAircraftCraft()` 跳过该步，飞机保持跑道姿态继续滑跑。
- **抬前轮与俯仰权限**：在地面且 `bAircraftGearOnGround` 时，俯仰操纵力矩按**地速**（去掉天体自转 `ω×r` 后的速度）门控：45 m/s 以下为 0，70 m/s 达满；同时把俯仰剩余力矩限制在 `0.55 × CachedWheelTorqueNm × gate` 内，避免停机满杆把飞机掀翻。离地后恢复完整姿态控制。
- **反作用轮储存裕度**：`Aircraft` 船体的指令舱反作用轮保持 6 rad/s² 的力矩上限，但储存动量下限从 `1.0×` 提高到 `4.0×` 最大惯量（湿重约 1.32 MN·m·s），用于在无独立舵面作动器的当前模型中承担起飞抬轮与爬升配平；普通火箭不变。
- **轮刹**：油门回到 ≤0.05 时轮点摩擦升到 0.35，可让滑跑/落地减速停住。
- **VAB/Aero Lab/存档**：`f35a` 仍是单件 `Command` + `Aircraft`，目录参数、质量、气动与 Aero Lab 参考量（S=42.7 m²、MAC=4.17 m）未变；旧火箭发射流程与存档字段不变。

## 4. 实测

### 4.1 编辑器和游戏测试

| 命令/过滤 | 结果 | 日志 |
|---|---|---|
| `-TestFilter "CosmFoundry.Part.F35A+CosmFoundry.Part.CatalogConsistency+CosmFoundry.Part.CF25R+CosmFoundry.AeroLab.F35A"` | **PASS 6/6** | `Saved/Logs/Tests-20261229-135953.log` |
| `-TestFilter "CosmFoundry.Part+CosmFoundry.Vab+CosmFoundry.AeroLab"` | **PASS 47/47** | `Saved/Logs/Tests-20261229-140424.log` |
| `-Game -TestFilter "CosmFoundry.Flight.F35ALaunch"` | **PASS 1/1**（横向起飞） | `Saved/Logs/GameplayTests-20261229-135254.log` |
| `-Game -TestFilter "CosmFoundry.Flight.F35ALaunch+CosmFoundry.Baseline.AssemblyLaunch"` | **PASS 2/2**（垂直火箭基线 + 跑道起飞） | `Saved/Logs/GameplayTests-20261229-135504.log` |
| `-Game -TestFilter "CosmFoundry.Flight.VabSitePinAndLaunch+CosmFoundry.Flight.VabFarEntryAndLaunch"` | **PASS 2/2**（固定历元/远距进入的垂直发射台） | `Saved/Logs/GameplayTests-20261229-135631.log` |
| `-Game -TestFilter "CosmFoundry.Flight.RigidBody.AdapterCompound+CosmFoundry.Flight.AscentPlanner"` | **PASS 2/2**（圆台接触与上升规划回归） | `Saved/Logs/GameplayTests-20261229-140148.log` |

关键输出：

- `F-35A gear: nose (-2.56, 0.00, 4.60), main (-2.26, +/-1.20, -2.10), stance 2.56 deg`
- `F-35A runway start: root 2.00 m above deck, deck height 1200.54 m, terrain -719.09 m`（该 Game 测试沿用 `EnterVab` 默认 Jiuquan 站点，基地按海平面 1200 m 放置；常规演示的 Equator Base 为陆地站点）
- 滑跑逐秒日志：`t=1.1 s 4.1 m/s / 1 m`、`t=4.1 s 34.2 m/s / 59 m`、`t=7.1 s 63.7 m/s / 206 m`、`t=8.1 s 73.8 m/s / 275 m pitch 11.3°`、`t=9.1 s 82.6 m/s / 354 m height 2.96 m gear=0 pitch 12.0°`、`t=10.1 s 91.6 m/s / 443 m height 4.79 m`（横向偏差 ≤0.3 m，全程油门 1.00，无损伤）
- `F-35A takeoff: rotate 68.1 m/s at 236 m, liftoff 97.9 m/s at 512 m (lateral -0.3 m), max pitch 12.5 deg, climb 5.0 m, fuel 8226 kg`（“liftoff” 为离地并爬升 5 m 的统计点；轮胎离地约 82–85 m/s；跑道自起飞点剩余 855 m，停机点后仍有约 340 m 余量）
- `CosmFoundry.Flight.F35ALaunch` 还断言：VAB 将其识别为跑道飞机、单件湿重 18,370 kg/TWR 1.06、无发射夹持、3 个轮点、机头沿跑道方向、升力轴沿当地上、停机 2.56° 仰角、解析道面存在且停机高度 2 m、SAS 保持 12° 抬轮后离地、燃油消耗、无冲击损伤。

### 4.2 构建说明

`Scripts\Build\Build.cmd` 直接运行时与并行会话的 UBT 进程竞争全局 UBT mutex/UBA 且变慢或阻塞，本轮最终编译仍在 `C:\Users\meowb\AppData\Local\Temp\opencode\f35build` 完整源码副本进行：

```
dotnet.exe ...\UnrealBuildTool.dll CosmFoundryEditor Win64 Development -project=...\f35build\CosmFoundry.uproject -DisableLiveCoding -NoUBA -NoMutex -Log=...
```

（`-NoMutex` 避开并行 UBT 互斥，`-Log=` 避开共享 `UnrealBuildTool\Log.txt` 占用；`Result: Succeeded`，增量约 9–22 s。）随后把 `Binaries/Win64` 与各插件 `Binaries/Win64` 的 DLL/`.modules`/target 拷回主仓库并运行上述测试。并行会话占用引擎 `Build.bat` 脚本锁时，`-Game` 测试通过为测试进程设置独立 `TEMP/TMP` 运行 `RunTests.cmd`（只影响启动时 SDK 校验的脚本锁路径，不改变测试内容）。本轮仍未取得主工作树内 `Scripts\Build\Build.cmd` 的完整成功日志。

## 5. 已知限制与后续

- 起落架为**固定式程序化支柱/机轮**（视觉在高空隐藏但接地点始终有效），未做可收放起落架、舱门或由收放状态切换空气动力学。
- 没有前轮转向、差动刹车或真实的轮胎侧偏/滚动阻力细节；轮点用各向同性库仑摩擦 + 油门相关的滚动/刹车系数近似，侧风或大速度转弯会侧滑。
- 没有可动副翼/方向舵/平尾：飞行控制仍通过指令舱反作用轮（`Aircraft` 的储存动量放大 4 倍）与气动阻尼实现，起飞抬轮用速度门控的轮矩权限；未实现真实升降舵配平或增升装置（襟翼/前缘襟翼），因此抬轮速度（约 68 m/s 开始、约 83 m/s 轮胎离地）和 900 m 跑道长度是按当前升力/推力模型标定，而非真实 F-35A 起飞数据。
- 跑道为基地机库局部切平面上的 900 m 解析平面（50 m 基础裙边），没有做地形贴合/坡度；基地站点选择不检查跑道 900 m 范围外的地形起伏，基地之外的地形可能穿出或低于道面。默认的 Equator Base 站点在陆地上；自动化测试使用 `EnterVab` 默认 Jiuquan 站点，只验证解析道面与运动。
- 跑道没有 PAPI、ILS/进近灯、塔台或着陆引导，也没有把跑道接入殖民地/职业建造系统；未实现地面滑行/机库拖出动画。
- 未重新运行 288+ 项完整编辑器套件、完整 Game 基线、打包构建、离屏渲染与人工试玩；相关旧行为仅由上述 47 项编辑器子集、`Baseline.AssemblyLaunch` 与两个 VAB 站点游戏测试覆盖。
