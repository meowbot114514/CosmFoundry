# 06 · Resource System — 当前进度

> 更新：2026-12-14
> 成熟度：Skeleton  
> 完成度：88%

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

## 2. 进行中

- 统一资源容器/类型（RES-T07/T08）尚未开始；殖民地已用区块库存/流量/停机，但资源仍是分散的 `FName` 字段。
- 高倍速下每个天体每帧最多结算 64 个经济步，积压进入下一帧并随档保存。旧殖民地在首次设定人口或接纳居民前沿用原有产能规则。委托建设会继续检查后续可负担区块。
- 飞船电力和太阳能的运行时仍待实现。
- 殖民地已具备库存/建造扣费/缺料停机；统一容器与飞船燃料仍待合并。

## 3. 验证基线

| 项 | 结果 |
|---|---|
| 构建 | Slice 4 通过 `git diff --check`。`CosmFoundryEditor` 构建待在宿主机执行 |
| 本模块自动化 | 已登记 24 项 `CosmFoundry.Colony.*`，详见 [测试用例](TESTS.md)。Slice 4 集成后的运行结果待宿主机验证 |
| 全局自动化 | 已登记 `VabLaunchPartsReservation`、`ColonyGovernanceSaveRoundTrip`、`ColonyEndToEndWiring` 玩法基线。宿主机待跑全套自动化及 `CosmFoundry.Baseline` 玩法过滤器 |
| 手工 | 按 [Stage 0 玩法基线](../../../Tests/Stage0Baseline.md) 复查放置、殖民地视图、经济、演示城、VAB 发射和存档，并按 [测试用例](TESTS.md) 验证新增控件。Slice 4 手工结果待宿主机验证 |

## 4. 已知风险

1. **飞船资源种类**：主发动机与 RCS 共用分级推进剂池，EC 和太阳能仍待接入。
2. **资源逻辑散落**：`AVessel` 管理燃料，`UCosmColonySubsystem` 管理殖民地资源，统一容器待实现。
3. **分级/分离归属**：当前按 stage 数组，不是按零件图；径向分离会错。
4. **资源仍分散**：殖民地库存/扣费/停机已生效，但飞船燃料仍用裸 `StageFuelKg`，尚未统一到资源容器。
5. **资源容器未入档**：殖民地/飞船状态已有 schema 5，但统一资源容器还没落地，容器化后仍需扩展存档字段。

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
