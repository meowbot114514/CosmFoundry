# 地月工业生涯验收记录

2026-12-26，Win64 Development，UE 5.8。对照[设计与验收](../Docs/COLONY_PROGRESSION_PLAN.md)、[玩家入口](../Docs/Career.md)和[玩法基线](Stage0Baseline.md)。测试在当前工作区执行，原有其他模块的未提交修改保留在内。下列日志文件名相对于本机 `Saved/Logs`，生成物不纳入版本控制。

## PR #6 对接与运输回归

- 跑编辑器测试 `CosmFoundry.Career.Interbody` 和 `CosmFoundry.Colony.InterbodyLedger`。无船世界应能计算转移窗口。取消货运后，每名待回收乘员仍占 90 kg，读档不重复计重。
- 货船初始有 1000 kg 燃料，中途输入 700 kg、输出 50 kg，抵达时剩 850 kg，航次应记录 800 kg 消耗。此数包含分离时丢弃的余油。允许交货，但凡接收过外船燃料，手动派遣和自动复飞都应被拒绝，直到另飞一次不依赖补给的航次。
- 跑游戏测试 `CosmFoundry.Flight.VesselApproach.D01`。连接后给客船增加 200 kg 金属，检查主船质心变化。沙盒存档不接受工业货单，因此单独保存运输快照，卸货并读回沙盒对接存档后恢复运输快照，再核对质心。读档后客船送出 80 kg、收回 25 kg，货单分别记录两笔，任务进度计净额 55 kg。
- 旧存档缺少历史燃料收支，只能从恢复后开始记录。既有航线无法追溯此前的补给。

## 游戏内证据

| 问题 | 工况 | 可观察结果 |
|---|---|---|
| 改动前的行为还能运行吗 | 改动前先编译并运行玩法基线。实现后再跑同一过滤器 | 原有 29 项全部通过。新增 3 项随基线运行，合计 32 项。 |
| 玩家能否从装配追到缺料 | `ColonyManagementFlow` 使用已解锁阶段，点击 B、Q 的 Slate 按钮 | 检查精密部件和稀有矿物、供需图层、运输、三维基地、跨天体切换。返回机库后项目身份与已归集量不变。 |
| 首航和返航能否分别证明 | `InterbodyRoundTrip` 预设前置进度、发射区储备与两端接地位置。使用实际机库和任务按钮 | 月面实收 1 水、6 食品、2 空气。无矿或无燃料不能返航。开采后 3 箱矿物给原船增加 150 kg，卸货只记录一次。去程和返程独立验证。 |
| 委托是否继续工作 | 上述测试让客货双向调度，关闭管理界面 | 前 190 秒新增居民抵达、优先补水。再过 350 秒，累计补水达到至少 4 吨，收到指定进口的食品，返运矿物也已交付。 |
| 发射是否实际使用月矿 | `IndustrialRollout` 在精密部件缺 1 时创建临时世界存档。先运行 60 秒，再从同一存档恢复并用测试清单调用实际卸货接口，再运行 60 秒 | 断航仍缺 1。到货后车间消耗 2 箱矿物，产出 1 个精密部件，项目收到 1 件月矿来源的成品。真实发射消耗该项目，不再扣水，任务只在项目船升高超过 100 m 后达成。 |
| 能否撤销或重试 | 部分归集时序列化，缩减需求，重复撤销，模拟生成失败调回滚入口，重新发射 | 保护量不动，超额材料可原地取回，重复请求无法多领。读盘后可恢复设计，普通库存与项目库存分开核对。 |

## 构建与自动化

| 入口 | 结果 | 本次日志 |
|---|---|---|
| 改动前 `CosmFoundry.Baseline` | 29 / 29 | `GameplayTests-20261226-220426.log` |
| `Scripts/Build/Build.cmd` | CosmFoundryEditor 成功 | `IndustrialBuild9.log` |
| `Scripts/Test/RunTests.cmd` | 253 / 253 | `Tests-20261226-222456.log` |
| 其中 `CosmFoundry.Colony` 与 `CosmFoundry.Career` 单独复跑 | 31 / 31 和 4 / 4 | `Tests-20261226-222529.log`、`Tests-20261226-222548.log` |
| `-Game -TestFilter CosmFoundry.Baseline` | 32 / 32 | `GameplayTests-20261226-222604.log` |
| `-Game -TestFilter CosmFoundry.Flight` | 68 / 68 | `GameplayTests-20261226-222735.log` |
| `-RenderedGame` 三项工业、VAB、地图和卫星群 | 7 / 7 | `RenderedGameplayTests-20261226-223818.log` |
| `-RenderedGame -TestFilter CosmFoundry.Rendered+CosmFoundry.Baseline.Swarm` | 12 / 12 | `RenderedGameplayTests-20261226-223918.log` |
| Mod 设备与本地部件发射 | 2 / 2 | `GameplayTests-20261226-224121.log` |
| `TestPackagedTestInventory.ps1` | 8 组清单和 6 个拒绝用例通过 | 由源码注册清单生成预期值 |
| `Scripts/Build/Package.cmd -ArchiveDir D:\CosmFoundry\Saved\Package\Industrial-Development` | 打包成功 | `IndustrialPackage.log` |

不同组包含重复运行的用例，不累计为独立用例数。首轮成品检查中三部件飞船夹具未随 Stage0 复制，已让验收脚本同时准备 PartPhysics。首轮缺少报告模板，已在本机测试包的 Engine/Content/Automation 中补入 UE 5.8 同名 Report-Template.html。自动化清单从 JSON 核验。飞行组整体进程等待上限设为 1800 秒，保留各场景原有超时与检查项。

## Win64 成品复验

运行 `Scripts/Test/RunPackagedChecks.ps1 -PackageArchive D:\CosmFoundry\Saved\Package\Industrial-Development -FlightTimeoutSeconds 1800`。日志为 `IndustrialChecks.log`，报告目录为 `Saved/TestReports/Packaged-20261226-223256`。

| 组别 | 通过 | 失败 | 未运行 |
|---|---:|---:|---:|
| 游戏行为基线 | 32 | 0 | 0 |
| 飞行 | 68 | 0 | 0 |
| 渲染地图菜单 | 1 | 0 | 0 |
| Mod 发射、重启、缺失拒绝 | 3 | 0 | 0 |
| 地表存档与重启 | 2 | 0 | 0 |
| 合计 | 106 | 0 | 0 |

自动转移烟雾测试另行通过。106 项中 105 项为带警告成功，三项新增工业场景中的警告均为既有 `CosmVis` 可见性输出。

成品飞行组耗时 1081.2 秒。上一项 `SasRetrogradeHold` 结束后，自动化控制器发出 `ScreenPriority` 到工作线程接收相隔约 473 秒。该段的多次调用栈采样位于 UE 的 `ULineBatchComponent::TickComponent` 释放过期绘线、收缩数组的路径。主线程随后自行恢复，界面优先级测试本身约 1.8 秒，单独复跑也成功。本轮未修改引擎、飞行场景的时间限制或断言。长时间停顿保留为性能问题，当前结果只说明功能检查通过。

## 验收边界

- 完整航天操作由多个场景分段检查。飞行组覆盖起飞至 Dustmoon、自动转移、着陆及返回。工业往返采用受控落位，工业发射使用受控前置凭据。尚未从零开始连续手飞同一艘载货船往返并再发射。
- 直接行星间窗口测试使用合成星历，验证可用与错过窗口两种相位。高倍速覆盖相同初态的分步与读档对照、前哨 20 万秒仓容及守恒，不代表复杂星际网络可长时间维持 100000 倍实时结算。
- 既有沙盒和旧生涯采用兼容规则，新生涯启用工业。测试覆盖旧档样本、当前格式实际磁盘读回和运输账本序列化，没有逐一重启所有历史版本或所有故障工况。
- 仍需在同一玩家存档中实测改良货船与月面加工两种投资的回本时间，以及长局下警报频率、操作压力和可读性。
