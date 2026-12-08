# 06 · Resource System — 当前进度

> 更新：2026-12-07
> 成熟度：Skeleton  
> 完成度：80%

## 1. 已完成

- 分级推进剂 `StageFuelKg` / `FuelKg`。
- 引擎质量流率 `Thrust / (Isp * g0) * dt`。
- 燃料质量计入总质量、燃烧后质量下降。
- 当前级耗尽熄火提示。
- 无限燃料 cheat。
- 殖民地建筑 `BuildCost` / `ProductionPerSec` / `ConsumptionPerSec` 字段。
- 殖民地流量全局求和 HUD。
- **殖民地区块 P0**：`FCosmTileId` / `FCosmTileAttributes`、`UCosmTileRuleset`（矿床/可再生/可建造性）、`UCosmColonySubsystem`（属性缓存与方向查询）；矿床只读派生，尚未接入库存与输送。
- **殖民地区块 P1**：地块状态/殖民地、第一栋建筑建站与相邻扩张、自由放置校验（归属/坡地/足迹/占地/生物群系）、`FCosmRoute` 连通与跳数、存档 schema 5（含 schema 4 迁移）、`CosmColonyInfo`/`CosmColonyClaim` 控制台。仍不做库存与输送。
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

## 2. 进行中

- 统一资源容器/类型（RES-T07/T08）尚未开始；殖民地已用区块库存/流量/停机，但资源仍是分散的 `FName` 字段。
- 电力/太阳能/RCS 只有零件字段，没有运行时。
- 殖民地已具备库存/建造扣费/缺料停机；统一容器与飞船燃料仍待合并。

## 3. 验证基线

| 项 | 结果 |
|---|---|
| 构建 | 通过（2026-12-07，CosmFoundryEditor Development） |
| 本模块自动化 | 15 项 `CosmFoundry.Colony.*` 全部通过 |
| 全局自动化 | 47 项编辑器测试 + 17 项玩法基线通过 |
| 手工 | 发射/分级/熄火可用；HUD 燃料正确；殖民地建站/扩张/放置/存读档已由玩法基线覆盖；P3 地图标记/后台勘测/跨场景快照由 `ColonyContentP3` 手工基线与自动化覆盖；P2 库存/缺料/路线延迟已列入 `ColonyEconomy` 手工基线，自动化由 `CosmFoundry.Colony.Economy.*` / `Logistics.*` 覆盖 |

## 4. 已知风险

1. **只有 LFO 真生效**：EC/太阳能/RCS 是“空字段”，容易误判。
2. **资源逻辑散落**：燃料在 `AVessel`，殖民地在 `CosmBuildManager`，没有统一容器。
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
