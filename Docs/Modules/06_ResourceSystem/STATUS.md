# 06 · Resource System — 当前进度

> [阶段核对 · 2027-01-01](../../PROGRESS.md)　推进剂、电量、RCS 消耗、对接调拨、殖民地生产与工业生涯已接入。 [详细依据](../../Career.md)
>
> **下一步**　地月工业全流程需贯通存读档、本地制造、再次发射和成品验收。

下方保留各轮开发记录，日期和估算仅适用于对应阶段。

> 更新于 2026-12-26。工业生涯已接入运行时，地月全流程和成品验收单列。

## 1. 已完成

- 分级推进剂 `StageFuelKg` / `FuelKg`。
- 通用资源基础层（S7a）：`FCosmResourceType` 注册表（LFO/MONO/EC）、`FCosmResourceContainer` 容量/守恒/转移、`AVessel::GetResourceContainers` 快照；对接燃料与电量调拨统一走 `CosmResources::TransferAmount`，与旧公式逐例一致。
- RCS 喷口从所属级的推进剂池扣除实际喷射所需质量，空箱停止供料。无主发动机探测器在脉冲途中存读档后继续消耗剩余脉冲的推进剂。
- 引擎质量流率 `Thrust / (Isp * g0) * dt`。
- 燃料质量计入总质量、燃烧后质量下降。
- 当前级耗尽熄火提示。
- 无限燃料 cheat。
- 殖民地建筑 `BuildCost` / `ProductionPerSec` / `ConsumptionPerSec` 字段。
- 殖民地流量全局求和 HUD。
- **殖民地区块 P0**：`FCosmTileId` / `FCosmTileAttributes`、`UCosmTileRuleset`（矿床/可再生/可建造性）、`UCosmColonySubsystem`（属性缓存与方向查询）。P2 使用派生的矿床属性初始化区块的可开采储量。
- **殖民地区块 P1**：地块状态/殖民地、第一栋建筑建站与相邻扩张、自由放置校验（归属/坡地/足迹/占地/生物群系）、`FCosmRoute` 连通与跳数、存档 schema 5（含 schema 4 迁移）、`CosmColonyInfo`/`CosmColonyClaim` 控制台。
- **殖民地界面 P1/P3**：`Q` 可在飞行、轨道、地表、VAB 或系统地图中打开独立 3D 星球地块视图（地图/VAB 先退出当前模式）；相机围绕球心、默认显示完整星球并自由 yaw/pitch，滚轮缩放；基础灵敏度为 vessel 的 45%，并随相机距离在 0.12–2.5 倍之间缩放；按住当前 look 键观察，轻点左键选地块。左侧 `PLANETS` 列表列出所有可殖民天体，点击切换视角；选中已归属地块后右侧出现 `AIM AT COLONY`，把相机方向对准该殖民地中心。整星球六边形网格改为单个 ProceduralMesh（约 122k 线带四边形，不逐帧重建），claimed/surveyed/route 由独立状态网格按需更新。面板显示地块属性、库存、殖民地统计、路线，并提供占领与路线设计按钮。
- **演示城**：`F7` / `CosmColonyShowcase` 在当前火箭/EVA 位置或 VAB 发射场生成 1 个混合功能区块，3×3 紧凑摆放 8 座建筑：指挥中心、雷达站、矿机、运输仓发射器、生产区、机库、研究所、发射场；建筑直接落在地表，不切换视角，按 `Q` 可进入殖民地视图查看建筑标记与库存。
- **P3 规则集变体**：default/earthlike、airless、frozen、volcanic；按 `UPlanetDefinition::ColonyRulesetId` 选择，太阳能/风/水/地热与矿床规则随星球变化。
- **P3 内容化**：
  - `UCosmTileRulesetRegistry` 扫描/注册 `UCosmTileRuleset` 资产；`UCosmColonySubsystem::RegisterRuleset` 支持 Mod 运行时注册/替换，未知 ID 回退默认。
  - `Config/CosmSystem.json` 每个 `planet` 声明 `colonyRuleset` / `colonyTileSpan` / `colonizable`；Foundry-1=earthlike、Ember=volcanic、Dustmoon=airless、Ceria/Vesper=frozen。
  - 后台模拟：宇宙时间驱动殖民地自动勘测相邻荒野（不改变归属，不影响 P1 占领规则）；`FCosmColonySummary` 聚合殖民地/地块/建筑/路线/勘测数。
  - 系统地图 `M`：殖民地占领环、`COLONY nD / nC` 标签、焦点摘要、天体菜单 `OPEN COLONY VIEW`。
  - 跨场景快照：`FCosmColonySnapshot` + `CaptureSnapshot` / `RestoreSnapshot`，供太空 ↔ 地表场景交接。
- **P2 输送与资源流**：
  - 区块库存 + 建筑 `ProductionPerSec` / `ConsumptionPerSec` / `StorageCapacity`；未完工不产出。
  - 矿床 `DepositRemaining` 在生产对应资源时扣减，耗尽后停止产出。
  - 缺料建筑标记 starved，跳过生产；补料后自动恢复。
  - 相邻已占领区块自动低速输送；玩家路线带 `CapacityPerSec` / `LatencySec`，货物先在途、到达后入库。
  - 施工成本 `BuildCost` 从目标区块库存扣除；建站建筑免首次成本。
  - HUD 显示库存/缺料/在途；殖民地面板显示选中区块库存与容量、网络总库存、路线容量/延迟。
  - 库存建筑：Habitat、Solar、WaterExtractor、MetalMine、ConcretePlant（`CosmPlaceBuilding` 可直接放置）。
- **内政 Slice 1**：经济按 1 个宇宙秒固定步长结算，保留不足一步的余量。区块账本支持库存预留、提交与释放，建造在一次提交中完成放置与扣费。产出容量限制参与投入结算，双向延迟运输保留实际起讫点。
- **内政 Slice 2**：支持殖民地定位、区块专业化、住房与劳动力、岗位优先级与锁定、生产方式及区块储备下限。治理委托分为建设、岗位和货运三个域，以手动操作凭证解锁。远程货运有批量、延迟、冷却、源区保留量及目的区满仓等待。Schema 5 以可选字段保存内政、预留、在途货运及委托建筑定义；旧档加载时使用对应字段的默认值。
- **内政 Slice 3**：殖民地界面按状态修订更新仪表板，显示库存、产耗、阻塞、人口、岗位、货运及委托状态。VAB 可选用发射区块的可用 `Parts`，按已连接零件数计费。成功生成飞船后结算预留，失败时释放预留。默认免费发射。
- **内政 Slice 4**：实地手动放置非建站建筑验证建设委托，在面板锁定岗位验证岗位委托，手动货运完全卸货后验证货运委托和该航线。`NEW FREIGHT`、`SEND FREIGHT`、`AUTO LANE` 提供创建、手动发送与自动开关。星球场景按修订投影委托建筑，根据区块内建筑顺序计算体相对位置并采样地形，以持久 GUID 复用已存在的实体。VAB 工具栏显示发射区块的可用 `Parts`、所需 `Parts` 和开关。`CosmColonyDemo` 与 `CosmColonyShowcase` 为有住房且无居民的殖民地安排最多 8 名可就业居民，另提供 `CosmColonyPop`、`CosmColonyFreight`、`CosmVabLaunchParts` 控制台入口。

### 工业生涯

- 新生涯由 `UCosmColonySubsystem::EnableIndustrialEconomy` 逐地启用。旧生涯和沙盒保留原始人口与供货规则。母基地保留 16 人，其中 2 人具备技术资格，起始没有金属。开局一次配给 400 食品、40 空气、150 推进剂和 30 精密部件。同星建站包有 80 食品和 40 空气。跨星首航以实装维生物资替换预制物资，包含 1 水、4 食品、2 空气，另加选定货物。自动班次先补 5 吨水的安全储备，再满足一般进口。再次启用不会重复配给。具备独立空气循环站的外站居住舱默认节水，每秒满负荷产 0.5 电，耗水 0.00001 单位，空气由循环站供给。
- `Commodities()` 定义十二种商品。电力、科研点不参与货运。推进剂每库存单位对应 1,000 kg，金属 100 kg，稀有矿物 50 kg。库存和飞船油箱独立核算。旧地块的 `RareMetal` 矿床余量恢复为 `RareMinerals`。稀有矿按品位和开采条件限产。带稀有矿机的预制包会在建站前校验当地矿床，缺矿时保留飞船、货物和乘员。
- 农场、稀有矿场、精密工厂、推进剂厂、消费品厂和空气循环站可接入区块。建筑按规模增加生产、岗位、仓容、住房和占地。技术岗包含在总岗位中。专业人员可填普通岗。锁岗、岗位上限和指定生产方式可手调，基础教育不要求已有技术人员。全体工业殖民地累计生产 60 科研点后解锁高耗电采矿和自动化产线。此门槛读取保存的累计产量，不扣除生涯任务需要的科研点。居民每日每人消耗食品 1.5 kg、水 3 kg，缺少可呼吸大气时另需空气 1 kg。
- 同星首批 20 单位金属，运输用时 10 宇宙秒，每 20 秒允许再发一班。完整手动收货后可开启该线自动货运。不同货物按 kg 共用班次载荷，已在途、项目需求、储备和商品政策参与分配。单人前哨发运时借调一名矿工，暂停采矿一秒。缺岗、断电、禁运、目的仓满时可从详情或批次追查。
- Q 的 Overview、Economy、Colony、Transport 分别查看全局与等待目标、选定商品和行业、人口政策与委托、地区货运与跨星班次。Nature、District、Ore、Flow、Links 共用六边形地图。详细的首航、返程和装配验收见[工业经济方案](../../COLONY_PROGRESSION_PLAN.md#acceptance)。
- B 的重点项目使用独立存放的 `ProjectStock` 和待调入的 `ProjectDemand`。已归集材料从普通库存移出。取消项目退回原区，临时超过仓容时暂停继续入库。从 Dustmoon 实际卸货的稀有矿量、精密加工产出和进入重点项目的份额单独记账。跨星直达运输由 `UCosmInterbodySubsystem` 统一持有实飞凭据、班次和余货，单向交付不验证反向能力。
- 世界存档 schema 7 保存工业政策、人员资格和成长进度、在建等级、重点项目与跨星班次。时间使用宇宙秒。工业账本每 10 秒检查地区调拨、每 60 秒结算教育和人口，遇到运输交接、施工完工、库存或矿床边界时截断稳定产率累计。跨星交接等待各天体账本共同抵达事件时刻。分支及迁移约束见 [ADR 0008](../../adr/0008-colony-industrial-economy.md)。

## 2. 进行中

- 殖民地按资源 ID 和商品表计量，飞船继续使用各级推进剂池。两者尚未共享同一份容器状态。
- 高倍速下每帧每颗天体最多处理 64 个结算区间。跨越频繁到货、供需切换或大量区块时仍可能积压，积压随档保存。需要在实际地月存档中测量最大积压和响应时间。
- 飞船电力和太阳能的运行时仍待实现。
- 殖民地已具备库存/建造扣费/缺料停机；统一容器与飞船燃料仍待合并。

## 3. 验证基线

| 项 | 结果 |
|---|---|
| 构建 | 2026-12-26 已通过 CosmFoundryEditor 编译 |
| 本模块自动化 | 2026-12-26 编辑器已通过 31 项 CosmFoundry.Colony 测试，含[工业、岗位、航线与管理界面断言](TESTS.md) |
| 全局自动化 | 2026-12-26 独立游戏的 `IndustrialRollout`、`InterbodyRoundTrip` 单项通过。两者分别设置生涯前提和飞船运动状态，不覆盖完整实飞 |
| 手工 | 按 [Stage 0 玩法基线](../../../Tests/Stage0Baseline.md) 复查放置、殖民地视图、经济、演示城、VAB 发射和存档，并按 [测试用例](TESTS.md) 验证新增控件。Slice 4 手工结果待宿主机验证 |

## 4. 已知风险

1. **飞船资源种类**：主发动机与 RCS 共用分级推进剂池，EC 和太阳能仍待接入。
2. **资源逻辑散落**：`AVessel` 管理燃料，`UCosmColonySubsystem` 管理殖民地资源，统一容器待实现。
3. **分级/分离归属**：当前按 stage 数组，不是按零件图；径向分离会错。
4. **资源仍分散**：殖民地库存/扣费/停机已生效，但飞船燃料仍用裸 `StageFuelKg`，尚未统一到资源容器。
5. **资源容器未入档**：schema 7 支持区块库存和飞船存档，尚未统一为船舶资源容器。

## 5. 下一里程碑

**M6：统一容器 + 电力**

1. `FCosmResourceType` 注册表。
2. `FCosmResourceContainer` + 飞船容器化（燃料先迁移）。
3. 电力容器/太阳能/消耗 + HUD。
4. 把殖民地库存/扣费接入统一容器，并打通 VAB/火箭加注扣料。
5. P4 实体道路/管线容量升级（P2 聚合容量/延迟已完成）。
6. 4 项自动化测试（质量流率/分级/容量/殖民地）。

验收：

```text
- 燃料/EC 都由容器驱动
- 分级/分离后资源归属正确
- 殖民地资源不足会停机/拒绝建造
```

## 6. 相关文档

- [需求](REQUIREMENTS.md)
- [技术设计](DESIGN.md)
- [开发任务](TASKS.md)
- [测试用例](TESTS.md)
- [模块索引](../README.md)
