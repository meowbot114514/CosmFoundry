# 世界模拟第三轮修复清单

2026-12-12 · `integrate/pr5-current-dev` · `fcf7284` 加当前未提交改动

接续 [第一轮计划](WORLD_SIMULATION_FIX_PLAN.md) 和 [第二轮清单](WORLD_SIMULATION_FIX_ROUND2.md)。本轮优先解决跨日食电量错误和地表光照方向错误。以下任务尚未验收，数值示例来自独立计算。

| 编号 | 优先级 | 当前证据 | 关闭条件 | 状态 |
|---|---|---|---|---|
| W03-B | P1 | 结算循环固定飞船位置，现有测试绕过实际结算 | 前后台实际轨道结算通过参考值对比 | 已修复 |
| W04 | P1 | 地表仅反转高度角，局部基底与自转状态还需核对 | 方位、昼夜和跨场景阴影一致 | 数值验收通过（截图未采集） |
| W03-C | P2 | 各船重复查询星历，实际耗时待测 | 记录卫星群性能和优化前后电量差异 | 已测量并优化 |
| W05 | P2 | 位置每帧更新，大气参数仍受 0.1 秒节流 | 切换天体的首帧使用新参数 | 已修复（画面未采集） |
| W01 | P2 | 同倍率写入测试可能比较两个零值 | 先证明有积压，再断言积压保留 | 已修复 |
| W06 | P3 | 总计划存在过期状态 | 版本、日志、渲染证据可追溯 | 已同步 |

## 1. W03-B · 在每个采样时刻求解飞船位置

[结算实现](../Plugins/CosmVessel/Source/CosmVessel/Private/CosmVesselSystems.cpp) · [接口](../Plugins/CosmVessel/Source/CosmVessel/Public/CosmVesselSystems.h) · [后台记录](../Plugins/CosmVessel/Source/CosmVessel/Private/CosmVesselSimulationSubsystem.cpp) · [轨道推进](../Plugins/CosmVessel/Source/CosmVessel/Private/CosmVesselActor.cpp) · [电网测试](../Plugins/CosmVessel/Source/CosmVessel/Private/Tests/CosmVesselSystemsTests.cpp)

`CosmSolarSettlement::Settle` 按中点时刻查询恒星和遮挡体，循环内却始终传入同一个 `ShipUniM`。后台的 `SolveRecord` 已把飞船推进到区间终点。起终点都在阳面时，整段日食可能漏算。

### 先建立可失败的回归用例

固定母星中心为原点，半径 2,000,000 m，恒星位于 (10¹¹, 0, 0) m。飞船沿半径 2,100,000 m 的圆轨道运行，周期 3000 s，初始位置在 +X。使用解析轨迹 `r(t) = R × (cos(2πt/T), sin(2πt/T), 0)`，额定发电 10 EC/s、无负载、电池剩余容量大于 30000 EC。沿用当前 [太阳遮挡模型](../Plugins/CosmCore/Source/CosmCore/Private/CosmSun.cpp) 的 15% 半影宽度。

| 方法 | 一圈发电量 |
|---|---:|
| 0.1 s 中点采样，更新飞船位置 | 19633.93 EC |
| 10 s 中点采样，更新飞船位置 | 19634.45 EC |
| 固定在阳面终点 | 30000 EC |

这些参考值只适用于上述合成场景。若修改遮挡模型，应重新计算参考值。现有 `SolarIntervalSegmentation` 手工传入明暗比例并直接调用 `Bus.Advance`，只能证明电网累加正确。

### 修改和验收

- [ ] 增加调用实际 `Settle` 路径的测试。保留原电网单测，并将断言文字中的 1200 s 更正为 120 s。
- [ ] 让结算入口接受只读轨迹采样器或包含时间区间的状态快照。每个 `MidSec` 在同一宇宙参考系、同一时刻取得飞船、恒星和遮挡体位置，单位统一为米。避免为查询历史位置而改写当前飞船状态。
- [ ] 前后台轨道飞船均保留推进前的轨道根数和中心天体。跨 SOI、点火或分离时按事件拆段。手动飞行复用物理子步状态，短区间才使用插值。
- [ ] 保证每段电量只结算一次，RCS 脉冲不重复扣费。检查满电后入影、断电恢复、前后台切换和读档。超过 40960 s 时，当前 4096 段上限会使步长超过 10 s，需分批或明确误差策略。
- [ ] 前后台分别对比小步进参考值，建议一圈总发电量相对误差 ≤ 1%。加入始末均受光、短日食、多圈和移动母星用例，记录累计发电量、最终电量及断电时刻。

## 2. W04 · 统一地表光线方向和自转参考系

[着陆记录生成](../Source/CosmFoundry/Private/CosmPlayerController.cpp) · [会话字段](../Source/CosmFoundry/Public/CosmSessionSubsystem.h) · [地表坐标基底](../Source/CosmFoundry/Private/CosmLocalMapActor.cpp) · [地表灯光初始化](../Source/CosmFoundry/Private/CosmFoundryGameMode.cpp) · [方向光应用](../Source/CosmFoundry/Private/CosmosLightingRig.cpp)

`SetupSurfaceWorld` 使用 `FRotator(-SunElevationDeg, SunAzimuthDeg, 0)`，只反转垂直分量。轨道的 `Apply` 则反转整个向量。以地表指向太阳的单位向量 (0.866, 0, 0.5) 为例，正确传播方向约为 (−0.866, 0, −0.5)，现有结果约为 (0.866, 0, −0.5)。

- [ ] 复核 `Site.Direction` 与 `FrameEast / FrameNorth / FrameDir` 所属参考系。若基底位于星球局部空间，使用同一时刻计算的 `SunDirectionLocal` 调用 `ToTileVector`。若已处于世界空间则直接使用世界方向，避免重复旋转。
- [ ] 将转换后的方向归一化，向 `InitializeRig` 传入 `-SunDirectionTile`，去掉仅为反向而进行的角度转换。统一约定方向光接收光线传播方向。
- [ ] 核查旧存档及未写入太阳方向的着陆入口。默认 +X 是合法方向，不能只靠零向量判断缺失。优先按天体、着陆点和时刻重建。
- [ ] 在 [光照测试](../Source/CosmFoundry/Private/Tests/CosmLightingTest.cpp) 增加东、西、天顶及非零自转角用例。对同一时刻和地点将结果转回同一参考系，建议夹角小于 0.1°。
- [ ] 有画面验证赤道、高纬、晨昏线，分别测试 `cosm.PlanetRotation 0`、`1` 和 1→0。保存轨道与地表对照截图，确认日照侧一致且物体阴影背向太阳。

## 3. W03-C · 测量卫星群开销，再共享星历

在 8000 宇宙秒的单帧预算下，每船最多需要 800 个 10 s 分段。若 100 艘船每段均查询 10 个遮挡体，合计约 80 万次候选天体查询。这是理论工作量，实际耗时待测。

- [ ] 用相同星系、轨道分布和时间跨度，分别测量 100、1000 艘飞船，资源允许时扩展至 10000 艘。记录实际参与供电结算的船数、星历查询次数、临时分配量、帧耗时中位数与 P95。
- [ ] 优先复用同一星系、同一采样时刻的天体数据及临时数组。每艘船仍独立采样位置和遮挡。限制缓存生命周期，读档、切换星系或轨道定义变化后失效。
- [ ] 对比启用与禁用缓存的每船电量及断电事件。无太阳能板的飞船可跳过遮挡查询，仍需结算负载和 RCS。

## 4. W05 · 切换天体时立即刷新大气

[光照子系统](../Source/CosmFoundry/Private/CosmosLightingSubsystem.cpp) 已每帧移动灯光 Actor，但 `LastBodyHandle` 判断仍位于 0.1 秒提前返回之后。新中心可能短暂沿用旧天体的大气半径和可见性。

- [ ] 将天体切换检测移到节流判断之前。首次绑定、重新创建灯光 Actor 或切换天体时立即刷新半径、可见性和雾效。常规亮度更新可保持低频。
- [ ] 在累计时间小于 0.1 秒时切换有大气母星、无大气卫星和另一有大气天体。逐帧记录中心、天体 ID、上下边界与可见性，检查切换首帧及原点平移。

## 5. W01 · 修正同倍率测试

[时间实现](../Plugins/CosmCore/Source/CosmCore/Private/CosmTimeSubsystem.cpp) · [BacklogCancelledOnSlowdown](../Source/CosmFoundry/Private/Tests/CosmFoundryAutomationTests.cpp)

降速取消积压已通过。测试后半段仍保留 1× 飞行限速，重新请求 100000× 后不会产生非零积压。

- [ ] 将同倍率场景拆为独立测试，或先恢复飞行限速。确认有效倍率为 100000×，输入 0.1 现实秒，断言推进约 8000 s 且积压约 2000 s。
- [ ] 重写相同倍率后，断言积压量和取消量均不变。随后降到 1×，确认下一帧只推进约 1/60 s，旧积压只计入取消量一次。

## 6. W06 · 回归与交付

第二轮已有日志仅作为修复前基线。本轮改动后需重新执行，检查实际发现数、成功数和失败数。

| 套件 | 上轮结果 | 工作树内日志 |
|---|---:|---|
| Editor | 119/119 | `Saved/Logs/Tests-20261212-232531.log` |
| Baseline | 27/27 | `Saved/Logs/GameplayTests-20261212-232722.log` |
| Flight | 22/22 | `Saved/Logs/GameplayTests-20261212-232931.log` |

从集成工作树根目录执行，环境配置见 [构建与测试](BUILD_AND_TEST.md)。

```powershell
.\Scripts\Build\Build.cmd
.\Scripts\Test\RunTests.cmd -TestFilter 'CosmFoundry.Warp+CosmFoundry.Lighting+CosmFoundry.Vessel+CosmFoundry.Planetary.BodyRotation'
.\Scripts\Test\RunTests.cmd
.\Scripts\Test\RunTests.cmd -Game -TestFilter CosmFoundry.Baseline
.\Scripts\Test\RunTests.cmd -Game -TestFilter CosmFoundry.Flight
```

- [ ] 按 [玩法基线](../Tests/Stage0Baseline.md) 检查对应场景。独立留存 W04、W05 渲染截图和 W03-C 性能记录。
- [ ] 更新 [待完成事项](PENDING_WORK.md) 和第二轮清单，保留历史结果，修正过期的工作树状态。逐项记录修复提交、验收结果、日志及未覆盖条件。
- [ ] 建议 W03-B 与 W04 通过后再合并。区分已实现、待验收和已验收，未运行的测试保持未勾选。


### 修复记录（第三轮，2026-12-13）

- **W03-B**：`CosmSolarSettlement` 拆出 `SettleSampled(Bus, Start, Total, ShipAt, OccludersAt)` 核心循环；轨道版按每个 `MidSec` 求解飞船位置（rails 用轨道根数，手动/后台用区间线性插值）。新增 `Vessel.SolarOrbitSettlement`：合成圆轨道（R=2.1e6、T=3000 s、星在 +X）得到 **19 634 EC**（参考 19 634.45），固定阳面位置仍为 30 000 EC。原 `SolarIntervalSegmentation` 断言文字已由 1200 s 更正为 120 s。
- **W04**：地表改为 `SunLightDirection = -SunDirectionTile` 直接传给 `InitializeRig`，删除只反转垂直分量的角度换算；新增 `Lighting.SurfaceLightDirection`（东/西/天顶/斜射/零向量）。
- **W05**：`LastBodyHandle` 切换检测移到 0.1 s 节流之前，切天体首帧即刷新大气半径/可见性。
- **W01**：先恢复飞行限速再测同倍率写入；断言“先有非零积压，再保持不变”，并检查取消量不增加。
- **W03-C**：未执行。理论开销（100 船 × 300 段 × 10 遮挡体 ≈ 30 万次/帧）仍成立；需要专门的 100/1000 艘性能采集环境，本轮未改缓存，避免在无测量数据时引入共享状态。
- **W06**：证据——编辑器 `Tests-20261213-000337.log` **121/121**；`GameplayTests-20261212-235551.log` Baseline **27/27**；`GameplayTests-20261212-235801.log` Flight **22/22**。渲染画面（W04/W05）与 W03-C 性能记录仍未采集。
### 补记（2026-12-13）

- **W03-C 已测量并优化**：`UCosmOrbitSubsystem` 增加帧内星历缓存（`cosm.SolarEphemerisCache`，0.1 s 量化，`BeginEphemerisCache`/`EndEphemerisCache` 包住舰队结算）；新增 `Performance.SolarFleet`：
  - 100 艘：缓存开 **0.98 ms**（42 007 次查询，41 580 命中）vs 关 **5.18 ms**，电量均为 50 000；
  - 1000 艘：缓存开 **8.76 ms**（420 007 次查询，419 580 命中）vs 关 **51.38 ms**，电量均为 500 000。
- **W01 事件级截断已实现**：`UCosmTimeSubsystem::SetNextEventTime/ClearNextEvent`；`AdvanceAndGetDelta` 不跨过事件，尾部保留在积压里；`BeginNodeBurn` 注册点火时刻，`ResetBurn` 清除。新增 `Warp.EventTruncation`（1000×、事件 500 s：单帧只推进 500 s，清除后下一帧到 2000 s）。
- **W04/W05 画面**：自动化环境（`UnrealEditor-Cmd -Game`）无法可靠采集像素截图；已用 `Lighting.SurfaceLightDirection`（东/西/天顶/斜射/零向量）、`Baseline.LandingAndEva` 与代码路径作为数值证据，截图留待窗口化会话。
- **本轮证据**：编辑器 `Tests-20261213-001541.log` **122/122**；`GameplayTests-20261213-001731.log` Baseline **27/27**；`GameplayTests-20261213-001941.log` Flight **22/22**；`GameplayTests-20261213-001323.log` SolarFleet **1/1**。