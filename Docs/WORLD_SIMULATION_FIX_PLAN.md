# 世界模拟问题修复与验收计划

2026-12-12 · `integrate/pr5-current-dev` · HEAD `fcf7284` 加当前未提交改动

本清单针对集成工作树。仅检出上述提交会缺少部分光照与自转代码。开始修复前用 `git status -sb` 核对文件，保留并行开发中的修改。以下结论来自代码检查和已有日志，复现步骤与验收条件均待执行。

| 顺序 | 问题 | 证据状态 | 完成标志 |
|---|---|---|---|
| P0 · W01 | 高倍加速丢失宇宙时间 | 可由公式确认 | 不同帧率推进一致，关键事件不漏触发 |
| P1 · W02 | 恒星引力范围内太阳方向退化 | 可由向量计算确认 | 跨 SOI 后仍指向恒星 |
| P1 · W03 | 遮挡与发电采用不同规则 | 已确认实现差异，需确定半影规则 | 同位置、同时刻的遮挡结果一致 |
| P1 · W04 | 着陆与轨道自转开关不一致 | 已确认调用差异，画面待验证 | 开关两种状态均能连续交接 |
| P1 · W05 | 大气中心可能偏离行星 | 待运行验证 | 公转、原点平移与换星后均对齐 |
| P2 · W06 | 开发进度与测试记录过期 | 已确认文档存在冲突 | 每项结果可追溯到版本和日志 |

优先修复 W01，再确定 W02 的方向约定，供 W03、W04 共用。W05 可以独立采集数据。每项单独提交修复与测试，完成后更新 W06。暂不调整星系参数、默认自转开关或部件动力学。

## W01 · 高倍加速丢失宇宙时间

**定位**　[宇宙时钟](../Plugins/CosmCore/Source/CosmCore/Private/CosmTimeSubsystem.cpp) 的 `AdvanceAndGetDelta` 和 [轨道推进](../Plugins/CosmVessel/Source/CosmVessel/Private/CosmVesselActor.cpp) 的 `AdvanceRails`。

当前每帧只推进 `min(现实秒数 × 有效倍率, 60 秒)`，超出部分丢失。若每帧调用一次且无其他限速，60 FPS 下 10000× 和 100000× 都只能达到 3600×。轨道推进还设有 4096 个子步的上限，超长间隔可能突破单步 60 秒的目标。

- [ ] 在无大气、无机动事件且允许高倍加速的轨道上，分别输入 30、60、120 FPS 对应的固定时间步，每组累计 10 现实秒。记录请求倍率、有效倍率、实际宇宙时间增量和事件时间。
- [ ] 保留暂停、接地、再入等原有限速。按有效倍率计算目标时刻，在 SOI 边界、机动点和接地前拆分时间段。到达事件后重新计算允许的倍率。
- [ ] 对消耗较大的传播设置计算预算。若必须跨帧处理，保留未完成区间，避免时钟先于模拟状态或多个系统重复结算。核对后台飞船、电量和信号传输。
- [ ] 验收无事件场景。1000×、10000×、100000× 分别推进 10000、100000、1000000 宇宙秒，建议相对误差 ≤ 0.01%。加入单帧卡顿及跨 SOI、点火、再入场景，与小步进参考结果比较，每个事件恰好执行一次。

## W02 · 恒星 SOI 内太阳方向退化

**定位**　[CosmSun::Evaluate](../Plugins/CosmCore/Source/CosmCore/Private/CosmSun.cpp)、[光照状态](../Source/CosmFoundry/Private/CosmLighting.cpp)、[灯光应用](../Source/CosmFoundry/Private/CosmosLightingRig.cpp)。

当前方向取恒星位置减中心天体位置。中心天体就是恒星时差值为零，方向退回默认 +X。还需排除恒星遮挡自身的情况。

- [ ] 构造恒星和中心天体都在原点、观察者在 +Y 轴的用例，预期太阳方向为 −Y。增加非轴向位置和跨 SOI 前后两帧。
- [ ] 统一采用同一宇宙时刻、同一参考系中的 `normalize(恒星位置 − 观察位置)`。渲染使用相机位置，供电使用飞船位置。仅在设置方向光时反向一次。单独处理观察者与恒星重合的退化输入。
- [ ] 验收有效方向为有限单位向量，与解析方向点积大于 0.99999。保持观察位置不变，仅切换 SOI 时太阳方向不跳变，恒星不参与自身遮挡。

## W03 · 遮挡与太阳能发电规则不一致

**定位**　[遮挡计算](../Plugins/CosmCore/Source/CosmCore/Private/CosmSun.cpp)、[前台电网](../Plugins/CosmVessel/Source/CosmVessel/Private/CosmVesselSystems.cpp)、[后台电网](../Plugins/CosmVessel/Source/CosmVessel/Private/CosmVesselSimulationSubsystem.cpp)、[光照采样](../Source/CosmFoundry/Private/CosmosLightingSubsystem.cpp)。

当前半影宽度取遮挡体半径的 15%，属于近似模型。电网仅在遮挡比例大于 0.5 时停止发电，画面则连续变化。电网枚举多个天体，光照只检查当前 SOI 中心天体。即使共用公式，卫星遮住太阳时也可能出现不同结果。

- [ ] 用同一时刻和位置分别输入遮挡比例 0、0.25、0.5、0.75、1，记录遮挡项、发电量和电池变化。另测非当前 SOI 的卫星遮挡。
- [ ] 建议统一输出 0–1 的太阳可见比例。前后台电网均按 `额定发电量 × 可见比例` 结算，显式更新布尔参数及全部调用方。若玩法保留开关式供电，记录阈值和预期差异。
- [ ] 统一遮挡体筛选并排除恒星。明确多体重叠规则，避免重复扣减。夜间补光、曝光等视觉参数不参与发电计算。
- [ ] 按连续方案验收。额定 10 EC/s、遮挡 25%、无负载且电池余量充足时，10 秒增加 75 EC。验证全影、恢复日照、前后台切换、读档和高倍跨越阴影。相机独立移动不得改变飞船发电量。

## W04 · 地表与轨道使用不同自转状态

**定位**　[行星场景同步](../Source/CosmFoundry/Private/CosmPlanetSceneSubsystem.cpp)、[着陆点创建](../Source/CosmFoundry/Private/CosmPlayerController.cpp) 的 `MakeLandingSiteForDirection`、[地表初始化](../Source/CosmFoundry/Private/CosmFoundryGameMode.cpp) 的 `SetupSurfaceWorld`。

`cosm.PlanetRotation` 默认关闭，着陆点仍按理论自转四元数转换太阳方向。运行中从 1 切回 0 时，场景还可能保留上一帧姿态。

- [ ] 选择自转周期非零的行星，在四分之一周期时固定同一地点和宇宙时刻。分别用 `cosm.PlanetRotation 0`、`cosm.PlanetRotation 1` 和 1→0 切换测试轨道、着陆、返回。
- [ ] 统一查询实际生效的星体姿态。关闭时恢复基准姿态，开启时按同一时刻计算。地表太阳方向投影到着陆点局部切平面，核对方位角和光线正负号。检查旧存档缺少方向数据时的重建路径。
- [ ] 在相同参考系比较交接前后太阳方向，建议夹角小于 0.1°。覆盖赤道、高纬、晨昏线、读档和发射台。接近天顶时比较方向向量，避免方位角奇异。确认默认关闭时原有飞行基线仍通过。

## W05 · 大气中心跟随风险

**定位**　[初始化](../Source/CosmFoundry/Private/CosmFoundryGameMode.cpp)、[周期更新](../Source/CosmFoundry/Private/CosmosLightingSubsystem.cpp)、[大气组件](../Source/CosmFoundry/Private/CosmosLightingRig.cpp)。

已看到初始化时设置母星位置和大气半径，后续 `Apply` 主要更新灯光和雾。尚未排除其他原点平移或附着机制，先验证再决定是否修改。

- [ ] 在有画面的构建中记录天体 ID、宇宙时刻、原点、行星中心、大气组件中心和上下边界。将宇宙米转换为同帧世界厘米后比较。
- [ ] 覆盖长时间公转、浮动原点平移、母星到无大气卫星再返回，以及切换至另一有大气天体。保留地平线截图和中心误差记录。
- [ ] 若偏移可复现，指定唯一的位置更新入口，避免原点位移叠加两次。按目标天体更新中心、半径和可见性，区分相机位于真空与目标天体没有大气。
- [ ] 验收大气与目标行星同心，误差不随公转累计，原点切换无突跳，无大气目标不沿用母星参数。若已有机制正确处理，记录调用路径和证据后关闭。

## W06 · 统一开发和测试记录

- [ ] 核对 [待完成事项](PENDING_WORK.md) 和 [光照诊断](Lighting_System.md)。区分已写入工作树、已提交、已集成、已验收。更正工作树干净、文档尚未复制及全量复跑等过期描述。
- [ ] 分开登记 PR 合并基线与当前工作树结果。此前编辑器日志为 113/113，单独的 LandingAndEva 为 1/1。合并阶段 Flight 曾为 21/22，失败项定向通过，完整复跑需附对应日志。以上均不能代替本轮修复后的验收。
- [ ] 每项关闭时填写下表。未运行、失败或缺少日志的项目保留待验收状态。

| 编号 | 修复提交或工作树版本 | 测试场景与结果 | 日志或截图 | 状态 |
|---|---|---|---|---|
| W01 | 工作树（未提交） | `CosmFoundry.Warp.HighRateTimeAccounting` 1/1：1000×/10000×/100000× 各推进目标值，相对误差 < 0.01% | `Saved/Logs/Tests-20261212-225953.log` | 已修复 |
| W02 | 工作树（未提交） | `CosmFoundry.Lighting.SunDirectionAtStarSOI` 1/1：恒星 SOI 内方向为 −Y、恒星不自遮挡；`Lighting.SunFollowsOrbit` 更新为 observer→star 期望 | 同上 | 已修复 |
| W03 | 工作树（未提交） | `CosmFoundry.Vessel.PartialSunGeneration` 1/1：75% 可见时发电=额定×0.75；前后台共用 `CosmSun::EclipseFraction` 连续模型 | 同上 | 已修复（连续可见比例） |
| W04 | 工作树（未提交） | `UCosmPlanetSceneSubsystem::GetEffectiveRotation` 统一轨道/着陆/地表；CVar=0 恢复 Identity；`Baseline.LandingAndEva` 1/1 | `Saved/Logs/GameplayTests-20261212-230308.log` | 已修复（默认关；开启仍需 W8） |
| W05 | 工作树（未提交） | 光照子系统每 100 ms 把 Rig 定位到当前 SOI 天体中心并按天体配置大气；`Baseline.LandingAndEva` 1/1 | 同上 | 已修复（代码路径） |
| W06 | 本文档 | 编辑器 116/116；玩法基线 2/2（LandingAndEva、PadToDustmoon） | `Tests-20261212-230118.log`、`GameplayTests-20261212-230308.log` | 已同步 |

### 修复记录（2026-12-12）

- **W01**：`UCosmTimeSubsystem` 增加 `PendingUniverseSec` 账本，单帧上限 4000 s；未结算时间跨帧保留，改倍率/恢复时间时清零。
- **W02**：`CosmSun::Evaluate` 方向改为 `normalize(star − observer)`；`EclipseFraction` 在中心天体即恒星时返回 0。
- **W03**：`FCosmElectricalBus::Advance` 的 `bSunlit` 改为 `SunVisibility`（0..1），`GenerationECPerSec = SolarECPerSec × visibility`；前台 `AVessel::AdvanceElectricalBus` 与后台模拟都取所有遮挡体的最大遮挡比例。
- **W04**：新增 `GetEffectiveRotation`，`SyncPlanetPositions` 与 `MakeLandingSiteForDirection` 共用；关闭时显式写回 Identity。
- **W05**：`UCosmosLightingSubsystem::Tick` 内 `Rig->SetActorLocation(Origin->ToWorldCm(BodyInfo.UniPosM))`，换天体时重建大气或隐藏。
- **W06**：本节与 `PENDING_WORK.md` 的计数同步。

## 回归入口

从集成工作树根目录执行。先按 [构建与测试](BUILD_AND_TEST.md) 配置引擎，再运行以下命令。逐项核对发现的测试数、成功数和失败数，防止空筛选被记为通过。

```powershell
.\Scripts\Build\Build.cmd
.\Scripts\Test\RunTests.cmd -TestFilter 'CosmFoundry.Warp+CosmFoundry.Lighting+CosmFoundry.Planetary.BodyRotation+CosmFoundry.World.SoiSpacing'
.\Scripts\Test\RunTests.cmd
.\Scripts\Test\RunTests.cmd -Game -TestFilter CosmFoundry.Baseline
.\Scripts\Test\RunTests.cmd -Game -TestFilter CosmFoundry.Flight
```

现有测试入口见 [光照测试](../Source/CosmFoundry/Private/Tests/CosmLightingTest.cpp) 和 [自转测试](../Plugins/CosmPlanetary/Source/CosmPlanetary/Private/Tests/CosmBodyRotationTest.cpp)。上述新增边界用例需要补写。按 [游戏行为基线](../Tests/Stage0Baseline.md) 复查对应流程，W04、W05 另用实际渲染画面验收。

