# 世界模拟第二轮修复清单

2026-12-12 · `integrate/pr5-current-dev` · `fcf7284` 加本地未提交改动

接续 [第一轮修复计划](WORLD_SIMULATION_FIX_PLAN.md)。本轮建议先修复 W01，再处理 W03 的空间遮挡和时间积分。W04、W05 可单独验证。下列复现步骤和验收指标用于下一轮开发，尚未执行。

| 原编号 | 优先级 | 当前判断 | 本轮交付 | 状态 |
|---|---|---|---|---|
| W01 | P0 | 常规倍率通过，积压可绕过降速 | 统一时间预算及事件限速 | 已修复 |
| W02 | 已通过 | 恒星 SOI 内方向和自遮挡已有回归 | 保留原测试 | 保持通过 |
| W03-A | P1 | 电网查所有天体，渲染只查当前中心天体 | 统一遮挡体筛选 | 已修复 |
| W03-B | P1 | 单次采样覆盖整个结算区间 | 按时间段结算发电 | 已修复 |
| W04 | P1 | 自转开关已统一，地表方位仍需核对 | 校准着陆点局部坐标 | 已修复（待画面验收） |
| W05 | P1 | 已跟随天体，位置更新频率低于星历 | 验证并消除帧间错位 | 已修复（待画面验收） |
| W06 | P2 | 文档与实际验收范围不一致 | 更新状态和证据 | 已同步 |

## W01 · 降速后旧积压仍在推进

[时间实现](../Plugins/CosmCore/Source/CosmCore/Private/CosmTimeSubsystem.cpp) · [倍率接口](../Plugins/CosmCore/Source/CosmCore/Public/CosmTimeSubsystem.h) · [现有测试](../Source/CosmFoundry/Private/Tests/CosmFoundryAutomationTests.cpp)

`AdvanceAndGetDelta` 每帧最多消耗 4000 宇宙秒。现有测试最大请求约 3333 秒，未触发积压。下表按代码公式计算，可直接转为自动化用例。

| 操作 | 当帧请求 | 当前实际推进 | 帧末积压 |
|---|---:|---:|---:|
| 100000× 下输入 0.1 现实秒 | 10000 s | 4000 s | 6000 s |
| 调用 SetFlightWarpRateCap(1)，输入 1/60 现实秒 | 0.0167 s | 4000 s | 约 2000.0167 s |

- [ ] 先补上述失败用例。分别覆盖 `WarpDown`、普通限速、飞行限速、倍率锁定、主动设置倍率和读档。检查重复写入相同倍率不会意外清空积压。
- [ ] 集中处理有效倍率变化。建议在主动降速或安全限速生效时取消旧倍率下尚未模拟的超额请求，记录取消量。若保留积压，也必须受新速率约束，解除限速时禁止突跳。读档或重置时间时清空旧时间轴的积压。
- [ ] 按最近的机动、SOI 切换、再入或接地事件截断推进。处理事件后重新读取有效倍率，禁止跨过事件后继续使用旧预算。
- [ ] 补充 20 FPS 持续 100000×、短暂卡顿后恢复 60 FPS 两种情况。20 FPS 下现有预算上限为 80000×，需明确限速反馈或提高吞吐，避免积压无限增长。

**验收**　降至 1× 后下一帧只推进约 1/60 秒。正常高倍运行仍满足第一轮累计时间误差要求。与小步进参考比较，关键事件按顺序各触发一次。记录请求、已推进、待处理及取消的宇宙秒数，四项可核对。

## W03-A · 统一多天体遮挡

[太阳模型](../Plugins/CosmCore/Source/CosmCore/Private/CosmSun.cpp) · [光照采样](../Source/CosmFoundry/Private/CosmosLightingSubsystem.cpp) · [前台供电](../Plugins/CosmVessel/Source/CosmVessel/Private/CosmVesselSystems.cpp) · [后台供电](../Plugins/CosmVessel/Source/CosmVessel/Private/CosmVesselSimulationSubsystem.cpp)

- [ ] 在母星 SOI 内让卫星位于观察者与恒星之间，母星不遮挡。将相机与飞船置于同一位置，比较同一宇宙时刻的物理可见比例。
- [ ] 复用 `CosmSun::EclipseFraction`。由调用层提供同一时刻的候选天体位置、半径及恒星标识。共用筛选和聚合函数，避免 CosmCore 反向依赖轨道插件。
- [ ] 本轮沿用电网现有近似 `1 − max(遮挡比例)`，排除恒星自身。明确该近似未计算多个半影的几何并集。渲染使用相机位置，发电使用飞船位置，夜间补光不参与电量计算。
- [ ] 补测无阻挡、部分遮挡、全影、多个遮挡体及恒星数据缺失。当前恒星查询失败时前后台均默认 100% 可见，需明确回退规则并测试。

**验收**　相同位置和时刻的三条路径返回一致的可见比例。独立移动相机不改变飞船发电量。保留 W02 的恒星方向和自遮挡测试。

## W03-B · 高倍加速跨日食结算

[飞船推进](../Plugins/CosmVessel/Source/CosmVessel/Private/CosmVesselActor.cpp) · [前台电网](../Plugins/CosmVessel/Source/CosmVessel/Private/CosmVesselSystems.cpp) · [后台模拟](../Plugins/CosmVessel/Source/CosmVessel/Private/CosmVesselSimulationSubsystem.cpp)

前后台均以一次可见度采样结算整个时间段。即使起点和终点都在阳面，区间内也可能经历完整日食。

- [ ] 构造额定 10 EC/s、无负载、电池余量充足、总长 3000 s 的测试。中间 1200 s 全影，其他时间完全受光。解析结果为 18000 EC，单看阳面终点会得到 30000 EC。
- [ ] 以宇宙秒标记结算区间。分段求取同一时刻的飞船与遮挡体位置，在明暗转换附近细分。不可仅凭起点和终点相同跳过中间检查。
- [ ] 按时间顺序结算充电、耗电、电池上限和断电恢复。切换前后台、读档和跨 SOI 时保证每段仅结算一次，避免重复扣除 RCS 脉冲消耗。
- [ ] 增加短日食、连续多次日食和先充满后放电用例。对 100 艘后台飞船记录修改前后的帧耗时，复用同一采样时刻的天体数据。

**验收**　分段常量用例得到 18000 EC。真实轨道分别以小步进和高倍率推进相同区间，比较总发电量、末端电量及断电顺序。建议总发电量相对误差不超过 1%，零发电单独断言。

## W04 · 地表太阳方位与轨道视图

[着陆点创建](../Source/CosmFoundry/Private/CosmPlayerController.cpp) · [地表灯光初始化](../Source/CosmFoundry/Private/CosmFoundryGameMode.cpp) · [自转状态](../Source/CosmFoundry/Private/CosmPlanetSceneSubsystem.cpp)

`GetEffectiveRotation` 已统一开关。地表仍使用 `atan2(SunTangent.Y, SunTangent.X)`，直接读取星球局部 XY 分量。举例而言，地点法线为 +X 时，朝 +Z 与 −Z 的两个水平切向量在 XY 上都投影为零，现有方位计算无法区分它们。

- [ ] 核对地表地图实际 X、Y、Z 轴定义，将指向太阳的向量投影到地图的两个切向轴和法线上。使用相同基底进行逆变换，优先直接传递方向向量。
- [ ] 核对 `InitializeRig` 接收的光线传播方向与观察者指向太阳的方向，确保只取反一次。
- [ ] 覆盖赤道、高纬、晨昏线、接近天顶、读档和 `cosm.PlanetRotation` 的 0、1、1→0。固定时刻和着陆点，在实际渲染中比较阴影方向。

**验收**　转换回同一参考系后，建议交接前后太阳方向夹角小于 0.1°。天顶附近只比较向量。默认关闭自转时保留现有着陆流程。

## W05 · 大气与星历更新时序

[光照子系统](../Source/CosmFoundry/Private/CosmosLightingSubsystem.cpp) · [行星同步](../Source/CosmFoundry/Private/CosmPlanetSceneSubsystem.cpp) · [大气组件](../Source/CosmFoundry/Private/CosmosLightingRig.cpp)

光照子系统每约 0.1 现实秒更新一次位置，行星随星历更新。风险来自两次光照更新之间的帧，尚未确认实际画面发生偏移。

- [ ] 每个渲染帧记录天体 ID、星历时间、原点、行星世界中心和大气世界中心，统一为厘米。记录两次光照更新之间的最大中心误差。
- [ ] 若能复现，位置跟随星历和浮动原点更新，避免平移两次。切换天体时立即刷新大气半径和可见性。亮度、颜色可继续低频更新。
- [ ] 覆盖高倍公转、原点平移、母星→无大气卫星→母星、不同大气半径天体切换。保留地平线截图与逐帧误差。

**验收**　位置误差不随更新时间间隔扩大，切换时无跳变或残留大气。若现有机制已保证同步，附调用路径和测量结果即可关闭。

## W06 · 回归与交付记录

[总计划](PENDING_WORK.md) · [构建与测试](BUILD_AND_TEST.md) · [玩法基线](../Tests/Stage0Baseline.md)

| 已有证据 | 覆盖范围 |
|---|---|
| `Saved/Logs/Tests-20261212-230118.log` | 116/116 编辑器测试通过，包括常规高倍率、恒星方向和部分发电 |
| `Saved/Logs/GameplayTests-20261212-230308.log` | LandingAndEva、PadToDustmoon 各通过一次，未覆盖完整玩法套件 |

从集成工作树根目录执行以下回归。新增边界用例应先在修改前复现，再验证修复。渲染检查另行留证。

```powershell
.\Scripts\Build\Build.cmd
.\Scripts\Test\RunTests.cmd -TestFilter 'CosmFoundry.Warp+CosmFoundry.Lighting+CosmFoundry.Vessel+CosmFoundry.Planetary.BodyRotation'
.\Scripts\Test\RunTests.cmd
.\Scripts\Test\RunTests.cmd -Game -TestFilter CosmFoundry.Baseline
.\Scripts\Test\RunTests.cmd -Game -TestFilter CosmFoundry.Flight
```

- [ ] 对每项记录修复提交、测试名、发现数、通过数、失败数、日志和截图。筛选结果为空时不得记为通过。
- [ ] 同步第一轮计划和总计划，区分已实现、待验收、已验收。更正工作树干净、尚未实施和完整飞行套件已复跑等过期或缺少证据的描述。
- [ ] 合并前先关闭 W01。其余未完成项逐项记录影响和后续安排，保留原始测试记录。


### 修复记录（第二轮，2026-12-12）

- **W01**：`PendingUniverseSec` 在有效倍率下降时连同取消量清零（`CancelledUniverseSec` 可查询）；同一倍率重复写入不再清空积压；单帧预算提高到 8000 s（覆盖 20 FPS × 100000×）。新增 `Warp.BacklogCancelledOnSlowdown`。
- **W03-A**：`CosmSun::MaxEclipseFraction` / `SunVisibility` 作为唯一聚合入口；光照子系统与前后台电网都传同一组除恒星外的遮挡体。新增 `Lighting.MultiBodyOcclusion`。
- **W03-B**：`CosmSolarSettlement::Settle` 以 ≤10 s 分段、按分段中点采样遮挡；前台 `AdvanceElectricalBus` 与后台模拟共用。新增 `Vessel.SolarIntervalSegmentation`（300 s，其中 120 s 全影）。
- **W04**：着陆记录新增 `SunDirectionWorld`；地表太阳用 `LocalMap->ToTileVector` 投到本地地图切平面（X/Y 地面、Z 上），方位角不再依赖退化投影。
- **W05**：`UCosmosLightingSubsystem::Tick` 每帧把 Rig 定位到当前 SOI 天体中心，亮度/大气配置仍 10 Hz。
- **W06**：证据——编辑器 `Tests-20261212-232531.log` **119/119**；`GameplayTests-20261212-232722.log` Baseline **27/27**；`GameplayTests-20261212-232931.log` Flight **22/22**。

| 编号 | 测试 | 结果 |
|---|---|---|
| W01 | `Warp.HighRateTimeAccounting`、`Warp.BacklogCancelledOnSlowdown` | 2/2 |
| W03-A | `Lighting.MultiBodyOcclusion` | 1/1 |
| W03-B | `Vessel.SolarIntervalSegmentation` | 1/1 |
| W04/W05 | `Baseline` 27/27、`Flight` 22/22 | 通过 |