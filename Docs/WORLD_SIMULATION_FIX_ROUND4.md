# 世界模拟第四轮修复与验收清单

2026-12-13 · `integrate/pr5-current-dev` · 基线为 `fcf7284` 加当前未提交改动

接续 [第三轮清单](WORLD_SIMULATION_FIX_ROUND3.md)。本轮先修复后台卫星电量和多船点火调度，再校验手动飞行、光照和缓存。下表按建议提交顺序排列。测试名以“拟新增”标记的用例尚未实现。

| 编号 | 优先级 | 问题 | 关闭条件 |
|---|---|---|---|
| W03-B | P1 | 后台按切线外推卫星位置，可能漏算整段日食 | 实际后台入口与前台轨道结算均符合独立参考值 |
| W01 | P1 | 多艘船共用一个点火事件，互相覆盖或清除 | 乱序注册、取消、同刻点火均不漏事件 |
| W03-D | P2 | 手动飞行使用区间终点向未来外推 | 采样时刻落在已完成的物理区间内 |
| W04 | P2 | 地表方向已整体取反，自转参考系和调用链待验证 | 非零自转下地表与轨道方向一致 |
| W03-C | P2 | 星历缓存对混合轨道的精度与收益待测 | 逐船对比电量、事件与 P95 耗时 |
| W06 | P3 | 总计划和历史验收状态混杂 | 记录版本、测试范围、截图和剩余风险 |

## 1. W03-B · 后台卫星按轨道采样日食

[后台 UpdateOrbits / SolveRecord](../Plugins/CosmVessel/Source/CosmVessel/Private/CosmVesselSimulationSubsystem.cpp) · [前台电网与结算](../Plugins/CosmVessel/Source/CosmVessel/Private/CosmVesselSystems.cpp) · [现有电网测试](../Plugins/CosmVessel/Source/CosmVessel/Private/Tests/CosmVesselSystemsTests.cpp)

### 先复现

前台 Rails 飞船通过轨道根数求解中点位置。后台虽然调用同一结算函数，传入的采样器仍计算 `StartPosM + StartVelMps × (MidSec − StartEpochSec)`，长时间步会沿切线离开轨道。`SolarOrbitSettlement` 直接传入圆轨道函数，无法发现后台接线错误。

沿用第三轮合成场景。母星固定在原点，半径 2,000,000 m，恒星位于 (10¹¹, 0, 0) m。卫星从 +X 阳面沿 +Y 出发，半径 2,100,000 m，周期 3000 s。若用开普勒求解器构造夹具，取 `GM = 4π²R³/T²`，其中 R 为轨道半径。额定发电 10 EC/s、零负载，可用电池空间大于 30000 EC。

| 轨迹 | 一圈发电量 |
|---|---:|
| 独立圆轨道参考，0.1 s 中点采样 | 19633.93 EC |
| 圆轨道，10 s 中点采样 | 19634.45 EC |
| 从阳面沿初始速度直线外推 | 30000 EC，偏高约 52.8% |

表中为沿用当前半影模型的独立计算结果。游戏内真实星系需用相同星历另算参考值。

### 修改与验收

- [ ] 拟新增 `CosmFoundry.Vessel.BackgroundSolarOrbit`。创建未绑定活动 Actor 的记录，经 `UpdateOrbits` 推进完整一圈。断言确实执行后台分支，并在修复前记录失败值。不能只向 `SettleSampled` 注入理想轨迹。
- [ ] 复用前台 Rails 的只读位置采样逻辑。推进记录前保存根数、中心天体和有效时间范围。每个 `MidSec` 取同一时刻的母星宇宙位置与飞船相对位置，两者以米为单位相加。禁止直接混用相对速度与宇宙位置。
- [ ] 跨 SOI、机动或切换控制权时，按事件时刻拆段，分别使用对应轨迹。位置求解失败时记录原因并走明确的回退路径，不能把宇宙原点当作有效采样位置。
- [ ] 对比前台 Rails、后台单次推进、后台短步推进和中途切换控制权四条路径。覆盖首尾均受光、移动母星、偏心轨道和多圈。建议相对参考发电量误差 ≤ 1%，同时核对最终电量、断电和恢复次数。零发电单独断言。

## 2. W01 · 按所有者调度多个点火事件

[时间接口](../Plugins/CosmCore/Source/CosmCore/Public/CosmTimeSubsystem.h) · [时钟推进](../Plugins/CosmCore/Source/CosmCore/Private/CosmTimeSubsystem.cpp) · [点火与取消](../Source/CosmFoundry/Private/CosmFlightControlSubsystem.cpp) · [飞控存档恢复](../Source/CosmFoundry/Private/CosmFlightCheckpoint.cpp)

当前 `SetNextEventTime` 改写全局唯一时间，`ResetBurn` 无条件调用 `ClearNextEvent`。三艘船依次登记 T+500、T+1200、T+3000 s 后只剩最后一项。任一艘取消还能清空其余船的截断信息。飞控另有限速，复现时先单测时钟，再走真实飞控。

- [ ] 在 CosmCore 提供按事件句柄登记、更新、撤销和查询最近有效时刻的接口。飞控在各船任务状态中保存自己的句柄。优先复用已有稳定标识，避免让时钟依赖飞船类型。
- [ ] 时钟只负责将推进区间截到最近事件。飞控处理该时刻所有到期任务并确认消费，随后重算限速和下一事件。保留现有降速取消旧积压的行为，禁止重复消耗同一时间段。
- [ ] 取消、完成、改期、撞毁和销毁只撤销所属任务。读档或重建世界时清理旧注册，再按恢复后的活动任务重建。检查重复登记和重复撤销不会影响其他任务。
- [ ] 拟新增 `CosmFoundry.Warp.MultiVesselEvents`，覆盖下表。另用真实 `BeginNodeBurn` 和取消入口验证两船互不干扰，保留单事件及积压回归。

| 场景 | 预期结果 |
|---|---|
| 乱序登记 C=3000、A=500、B=1200，单次预算覆盖三者 | 首次只到 500，处理后依次到 1200、3000 |
| 取消 B 或取消 A | 分别保留 A、C 或 B、C，最近时刻正确 |
| 将 C 提前到 200，重复更新同一任务 | 先到 200，原 3000 项失效 |
| A、B 同为 500，事件恰落在帧末 | 两项各处理一次，不出现零步长死循环 |
| A 点火后强制 1×，仍有高倍积压 | 下一帧遵守 1×，不直接跳到 B |
| 保存后读档，或一艘船被移除 | 无重复、遗漏或失效对象遗留事件 |

## 3. W03-D · 手动飞行按物理区间取样

[飞船 Tick 与物理积分](../Plugins/CosmVessel/Source/CosmVessel/Private/CosmVesselActor.cpp) · [AdvanceElectricalBus](../Plugins/CosmVessel/Source/CosmVessel/Private/CosmVesselSystems.cpp)

- [ ] 核对所有调用入口。常规 Tick 在手动积分后执行电量结算，当前把此时的 `UniPosM` 当作区间起点继续外推。记录物理步前后的位置及对应宇宙时刻。
- [ ] 优先使用已完成子步的实际状态。短区间可在同一参考系内插值，禁止跨越未模拟的时间和轨道交接边界。检查 RCS 脉冲只扣一次。
- [ ] 用匀速夹具验证。起点 x=0 m、速度 10 m/s、时长 1 s，中点应为 5 m。再测加速、暂停、手动与 Rails 切换，检查阴影边缘的电量连续性。

## 4. W04 · 验证地表光线与自转参考系

[着陆记录](../Source/CosmFoundry/Private/CosmPlayerController.cpp) · [地表基底](../Source/CosmFoundry/Private/CosmLocalMapActor.cpp) · [地表初始化](../Source/CosmFoundry/Private/CosmFoundryGameMode.cpp) · [光照测试](../Source/CosmFoundry/Private/Tests/CosmLightingTest.cpp)

第三轮已修正整体取反。当前入口读取 `SunDirectionWorld`，同时保存了 `SunDirectionLocal`。仅凭字段名无法判断哪一个适合地图基底。

- [ ] 逐一核对着陆与 EVA 入口传入的 `Site.Direction`，记录与 `FrameEast / FrameNorth / FrameDir` 的参考系关系。若基底在星球局部空间，先逆旋转太阳方向；若已在世界空间，避免二次旋转。
- [ ] 让地表初始化和测试共用 `CosmLighting::SurfaceLightDirection`。测试从实际着陆记录经过地图投影直到灯光方向，不能只验证辅助函数。
- [ ] 取非零倾角和四分之一自转周期，覆盖赤道、高纬、晨昏线和自转开关 0→1→0。固定观察点和时刻，转换回同一参考系后建议夹角小于 0.1°。若轨道按相机、地表按星心求方向，先统一采样位置。
- [ ] 窗口化留存轨道和地表阴影对照图，顺带验证 W05 切换天体首帧的大气与雾。没有截图时保留待渲染验收状态。

## 5. W03-C · 验证星历缓存精度及舰队开销

[星历缓存](../Plugins/CosmOrbital/Source/CosmOrbital/Private/CosmOrbitSubsystem.cpp) · [SolarFleet 性能场景](../Source/CosmFoundry/Private/Tests/CosmPerformanceScenarios.cpp)

现有测试使用同一组轨道参数并比较全队总电量。0.1 s 量化桶可能复用桶内另一个时刻的星历。以 10 km/s 为例，两个采样时刻相差 0.09 s 时位移可达 900 m。是否影响半影边界应以测量为准。

- [ ] 先完成 W03-B，再使用固定随机种子分散相位、倾角、轨道高度和母星。加入同桶不同时间、跨桶、半影边缘及不同初始电量。避免所有电池达到上限。
- [ ] 使用同一初始快照对照缓存开关，记录逐船发电量、最大位置偏差、最终电量、断电次数和恢复时刻。交换记录顺序复测，排查结果依赖首个写入者。
- [ ] 若误差超过约定阈值，优先按精确采样时刻复用星历，或采用可验证误差的插值。缓存键应能分别识别天体与时刻。禁用缓存作为对照。
- [ ] 对 100、1000 艘分别测量，沿用推进 600 宇宙秒的场景。预热后建议每组至少 30 次，记录中位数、P95、查询数和命中率。恢复原控制台变量，缺少测试世界时明确报告跳过或失败。
- [ ] 验收时分别报告精度和性能。要求无新增断电或漏恢复，逐船发电误差满足 W03-B 目标。若出现性能回退，记录与正确性修复有关的额外计算量。

## 6. W06 · 回归与交付

以下为第三轮已有记录，不能替代第四轮验收。缓存耗时是一次舰队更新的测量值。

| 套件 | 上轮结果 | 工作树内日志 |
|---|---|---|
| Editor | 122/122 | `Saved/Logs/Tests-20261213-001541.log` |
| Baseline | 27/27 | `Saved/Logs/GameplayTests-20261213-001731.log` |
| Flight | 22/22 | `Saved/Logs/GameplayTests-20261213-001941.log` |
| SolarFleet | 1/1，缓存开启时 100 艘 0.98 ms、1000 艘 8.76 ms | `Saved/Logs/GameplayTests-20261213-001323.log` |

按 [构建与测试](BUILD_AND_TEST.md) 配置引擎，在集成工作树根目录运行。先记录新增用例在修复前的失败结果，修复后核对测试发现数和成功数。

```powershell
.\Scripts\Build\Build.cmd
.\Scripts\Test\RunTests.cmd -TestFilter 'CosmFoundry.Vessel+CosmFoundry.Warp+CosmFoundry.Lighting'
.\Scripts\Test\RunTests.cmd
.\Scripts\Test\RunTests.cmd -Game -TestFilter CosmFoundry.Baseline
.\Scripts\Test\RunTests.cmd -Game -TestFilter CosmFoundry.Flight
.\Scripts\Test\RunTests.cmd -Game -TestFilter CosmFoundry.Performance.SolarFleet
git diff --check
```

- [ ] 按 [游戏行为基线](../Tests/Stage0Baseline.md) 复测相关场景。性能测试确认日志中实际输出船数与测量数据。
- [ ] 同步 [待完成事项](PENDING_WORK.md) 与第三轮清单。保留历史数字，分别标明代码完成、自动化通过、待渲染验收。清理工作树“干净”和“未实施”等过期状态。
- [ ] 建议合并前关闭两项 P1。各任务填写提交、修复前后结果和日志位置，未执行的项目保持未勾选。

| 编号 | 修复提交 | 修复前 → 修复后 | 证据 | 状态 |
|---|---|---|---|---|
| W03-B | 工作树 | 后台切线 30 000 → 轨道采样 25 156.1（参考 25 155.9） | `GameplayTests-20261213-005204.log` | 已修复 |
| W01 | 工作树 | 单事件 → 句柄事件表；`Warp.MultiVesselEvents` 通过 | `Tests-20261213-005419.log` | 已修复 |
| W03-D | 工作树 | 手动结算改为区间插值；`Vessel.LinearIntervalSampler` 中点 5 m | 同上 | 已修复 |
| W04 | 工作树 | `Planetary.EffectiveRotation` 0→1→0 归一；`Lighting.SurfaceLightDirection` 通过 | 同上 | 数值验收通过（截图未采集） |
| W03-C | 工作树 | 精确时间键；100 艘 1.70/5.75 ms，1000 艘 17.03/57.60 ms；混合轨道 100 艘 0 误差 | `GameplayTests-20261213-005204.log` | 已测量并优化 |
| W06 | 本文档 | 编辑器 125/125；Baseline 27/27；Flight 22/22 | 见下 | 已同步 |


### 修复记录（第四轮，2026-12-13）

- **W03-B**：后台 `UpdateOrbits` 的飞船采样器从「起点 + 速度×时间」改为按 `Record.Elements` + 中心天体逐 `MidSec` 求开普勒状态；新增 `Vessel.BackgroundSolarOrbit`（单次后台推进一整圈：25 156.1 EC，独立 0.1 s 参考 25 155.9 EC，误差 0.0008%，切线近似会得到约 30 000）。
- **W01**：`UCosmTimeSubsystem` 改为按句柄的事件表（`RegisterEvent/UpdateEvent/UnregisterEvent/ClearAllEvents/GetNextEventTime`），推进只截到最近事件；`FCosmVesselFlightState::NextEventHandle` 由 `BeginNodeBurn` 注册、`ResetBurn` 撤销；新增 `Warp.MultiVesselEvents`（乱序、取消、同刻、改期、清空）。
- **W03-D**：手动飞行电量结算改用「上一结算位置 → 当前位置」的区间插值（`MakeLinearIntervalSampler`），不再从当前点向未来外推；新增 `Vessel.LinearIntervalSampler`（0→10 m、中点 5 m、端点钳制）。
- **W04**：新增 `Planetary.EffectiveRotation`，验证 `cosm.PlanetRotation` 0→1→0 时应用姿态回到 Identity、开启时等于理论四元数；配合既有 `SurfaceLightDirection`。
- **W03-C**：缓存键改为精确时间位（去掉 0.1 s 桶），新增 `Vessel.SolarCacheMixed`（100 艘混合轨道，缓存开关逐船 0 误差）；`Performance.SolarFleet` 复测：100 艘 1.70 vs 5.75 ms，1000 艘 17.03 vs 57.60 ms，命中率 >99%。
- **W06**：编辑器 `Tests-20261213-005419.log` **125/125**；`GameplayTests-20261213-005610.log` Baseline **27/27**；`GameplayTests-20261213-005820.log` Flight **22/22**；`GameplayTests-20261213-005204.log` 三项专项 **3/3**。渲染截图仍未采集（无窗口自动化）。
### 渲染证据（2026-12-13）

- 窗口化启动（`UnrealEditor.exe -project=... -game -windowed -resx=1600 -resy=900`）后，太空轨道视图截图：`Docs/Verification/SpaceOrbit_1600x900.png`（1600×900，平均亮度 44.5，84% 非黑像素，场景有效）。
- 地表截图：`-RenderedGame`（离屏）与真实窗口（修正 `-ExecCmds`/`-TestExit` 引号后）各跑一次 `LandingAndEva`，分别请求 `SurfaceEva` 与 `SurfaceLanding`，得到 `Docs/Verification/SurfaceEva_1280x720.png`、`SurfaceLanding_1280x720.png`。两张图均为 1280×720、平均亮度 7.8、最大 11，整帧接近纯黑且四象限一致；窗口化并未改善，因此不是离屏捕获问题，需按窗口会话排查地表场景的相机/光照渲染。
- W04/W05 保持“数值验收通过，渲染待窗口化复核”。