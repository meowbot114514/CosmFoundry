# 06 · Resource System — 测试用例

> 当前登记 26 项 `CosmFoundry.Colony.*`，玩法基线另计。Slice 4 已执行 `git diff --check`，宿主机编译和自动化待执行。燃料逻辑沿用飞行与手工验收。

## 1. 自动化

| ID | 测试 | 覆盖 | 状态 |
|---|---|---|---|
| RES-A01 | `CosmFoundry.Resources.MassFlow` | 推力/Isp/dt → 燃料消耗/Δv | TODO |
| RES-A02 | `CosmFoundry.Resources.StageIsolation` | 分级后燃料归属/总燃料 | TODO |
| RES-A03 | `CosmFoundry.Resources.ContainerLimits` | 容量/流率/负值 | TODO |
| RES-A04 | `CosmFoundry.Resources.ElectricCharge` | 电池/太阳能/消耗 | TODO（未实现） |
| RES-A05 | `CosmFoundry.Resources.ColonyFlow` | 生产/消耗/不足停机 | TODO |
| RES-A06 | `CosmFoundry.Resources.SaveRoundTrip` | 容器状态恢复 | TODO |
| RES-A07 | `CosmFoundry.Colony.TileAttributes.Deterministic` | 同种子/规则集逐字段一致；缓存与直算一致 | PASS（P0） |
| RES-A08 | `CosmFoundry.Colony.TileAttributes.Biome` | `BiomeId` 等于中心气候的 `SelectBiome` | PASS（P0） |
| RES-A09 | `CosmFoundry.Colony.TerrainReadOnly` | 属性求值前后地形高度采样 CRC 不变 | PASS（P0） |
| RES-A10 | `CosmFoundry.Colony.FoundAndClaim` | 建站、重复建站拒绝、相邻占领、非相邻拒绝 | PASS（P1） |
| RES-A11 | `CosmFoundry.Colony.Placement.Validation` | 建站建筑/普通建筑、占地上限、生物群系要求 | PASS（P1） |
| RES-A12 | `CosmFoundry.Colony.Route.Connectivity` | 非相邻拒绝、路线连通/跳数/去重/拆除 | PASS（P1） |
| RES-A13 | `CosmFoundry.Baseline.Schema5ColonyRoundTrip` | schema 5 存档恢复地块、殖民地与建筑 TileId | PASS（P1，玩法基线） |
| RES-A14 | `CosmFoundry.Baseline.ColonyScreen` | `Q` 独立殖民地界面打开/关闭 | PASS（P1，玩法基线） |
| RES-A15 | `CosmFoundry.Colony.PlanetVariants` | 按星球选择 frozen/volcanic 规则集，地热/可建造性差异 | PASS（P3） |
| RES-A16 | `CosmFoundry.Colony.RulesetRegistry` | Mod 规则集注册/替换、按星球 ID 解析、未知 ID 回退默认 | PASS（P3） |
| RES-A17 | `CosmFoundry.Colony.BackgroundSurvey` | 自动勘测相邻荒野、不改变归属、快照恢复勘测/模拟时间 | PASS（P3） |
| RES-A18 | `CosmFoundry.Colony.Economy.Production` | 生产/消耗、矿床、建造扣费、库存快照、注册顺序确定性 | PASS（P2） |
| RES-A19 | `CosmFoundry.Colony.Economy.Starvation` | 缺料停机、不产出、补料恢复 | PASS（P2） |
| RES-A20 | `CosmFoundry.Colony.Logistics.CapacityLatency` | 路线容量限流、在途延迟、到达入库、守恒 | PASS（P2） |
| RES-A21 | `CosmFoundry.Colony.ShowcaseStock` | 八种演示城建筑的 ID、资源功能及占地尺寸 | 待宿主机复跑 |
| RES-A22 | `CosmFoundry.Colony.Logistics.ReverseDelayedShipment` | 反向延迟运输使用实际起点和终点 | 待宿主机复跑（Slice 1） |
| RES-A23 | `CosmFoundry.Colony.Economy.FullStorageNoWaste` | 满仓阻塞时保留投入和矿床存量 | 待宿主机复跑（Slice 1） |
| RES-A24 | `CosmFoundry.Colony.Economy.FixedStepDeterminism` | 固定步长在不同时间切分下保持产耗、库存与余量一致，并检查单帧预算和积压补算 | 待宿主机复跑（Slice 1） |
| RES-A25 | `CosmFoundry.Colony.Ledger.ReservationsAndAtomicBuild` | 库存预留、释放、提交及建造的原子扣费 | 待宿主机复跑（Slice 1） |
| RES-A26 | `CosmFoundry.Colony.Governance.DesignationAndSpecialization` | 定位、专业化、委托建设选型及区块输送倍率 | 待宿主机复跑（Slice 2） |
| RES-A27 | `CosmFoundry.Colony.Governance.VerifiedDelegationUnlock` | 三个委托域分别验证和启停，凭证去重与作用域 | 待宿主机复跑（Slice 2） |
| RES-A28 | `CosmFoundry.Colony.Economy.WorkforceAndProductionMethods` | 住房、劳动力、岗位锁定、自动补岗及生产方式切换 | 待宿主机复跑（Slice 2） |
| RES-A29 | `CosmFoundry.Colony.Logistics.RemoteFreightDelegation` | 手动批次、满仓等待、卸货验证、自动冷却和保留量 | 待宿主机复跑（Slice 2） |
| RES-A30 | `CosmFoundry.Colony.HexGrid.Stability` | 网格构建、方向和单元索引稳定性 | 见行星地形模块 |
| RES-A31 | `CosmFoundry.Colony.HexGrid.Neighbors` | 邻接关系、邻居数量及双向连通 | 见行星地形模块 |
| RES-A32 | `CosmFoundry.Colony.HexGrid.Lookup` | 单元中心方向和空间查询的一致性 | 见行星地形模块 |
| RES-A33 | `CosmFoundry.Baseline.VabLaunchPartsReservation` | 发射部件倍率、短缺拒绝及成功发射时的扣费 | 待宿主机复跑（Slice 3） |
| RES-A34 | `CosmFoundry.Baseline.ColonyGovernanceSaveRoundTrip` | 恢复人口、治理、生产方式、岗位策略、预留与在途货物，核对仪表板 | 待宿主机复跑（Slice 3） |
| RES-A35 | `CosmFoundry.Baseline.ColonyEndToEndWiring` | 手动放置 Solar 解锁建设委托，后台建筑生成带相同 GUID 的地表 Actor，手动卸货解锁并触发自动货运 | 待宿主机运行（Slice 4） |
| RES-A36 | `CosmFoundry.Baseline.ColonyPlacement` | 建造管理器拒绝陡坡，通过放置后结算施工、产耗并跟随天体锚点 | 待宿主机复跑 |
| RES-A37 | `CosmFoundry.Colony.Economy.LegacyWorkforce` | 旧殖民地恢复产出，明确设定零人口后进入岗位规则 | 见本轮编辑器回归 |
| RES-A38 | `CosmFoundry.Colony.Governance.DelegateBuildStock` | 优先区块缺料时检查后续合法区块 | 见本轮编辑器回归 |

`CosmFoundry.Colony.*` 共 26 项，包括 A07–A12、A15–A32、A37–A38。其中 A30–A32 也收录于 [行星地形测试](../02_PlanetTerrain/TESTS.md)。A13、A14、A33–A36 使用玩法测试过滤器 `CosmFoundry.Baseline` 单独运行。

### RES-A01 期望

给定 `ThrustN=200 kN`、`Isp=300 s`、`dt=0.02 s`：

```text
m_dot = 200000 / (300 * 9.80665) ≈ 67.98 kg/s
Burn  ≈ 1.3596 kg
```

断言燃料减少量与公式一致（容差 1e-6）。

### RES-A02 期望

初始：

```text
Stage0 = 1000 kg
Stage1 = 500 kg
CurrentStage = 0
```

燃烧/分级后：

- `CurrentStage=1` 时总燃料只含 Stage1。
- Stage0 剩余不参与质量/推力。
- `GetCurrentStageFuelKg` 与数组一致。

## 2. 手工验收

| ID | 场景 | 步骤 | 期望 |
|---|---|---|---|
| RES-M01 | 发射燃烧 | 全油门直到熄火 | 燃料下降；质量下降；熄火提示 |
| RES-M02 | 分级 | 分离后继续燃烧 | 只用新级燃料；旧级不再提供推力 |
| RES-M03 | 无限燃料 | `-CosmInfiniteFuel` | 燃料保持满；质量不下降异常 |
| RES-M04 | 电池/太阳能 | 放置电池/太阳能板 | 当前不消耗 EC；记录为缺口 |
| RES-M05 | 殖民地流量 | 放置 Habitat | HUD 显示 Power/Air/Water 流量 |
| RES-M06 | 建造成本 | 资源不足时建造 | 已占领区块会被拒绝并提示缺少资源；孤立建站建筑免费 |
| RES-M07 | 内政协作 | 使用 `CosmColonyDemo 2` 或 `F7`，在有住房的殖民地用 `CosmColonyPop 4 4` 设定人口。手动放置 Solar 后启用 `AUTO BUILD`；选择有岗位的已建建筑所在区块，点击 `LOCK JOBS` 后启用 `AUTO JOBS` | 空殖民地获得最多 8 名起始可就业居民，已有居民保留。面板反映人口、岗位锁定及两个委托域的解锁状态。满足选型和库存条件时，委托建筑随场景同步出现在地表 |
| RES-M08 | 远程货运 | 建站并占领第二个区块，选择有至少 35 Metal 的源区块。连续点击两次 `NEW FREIGHT`，先试 `AUTO LANE`，再点 `SEND FREIGHT`。等待货物卸载后重新点 `AUTO LANE` | 只创建一条同资源、同方向的航线。自动开关在完成手动卸货前显示锁定原因。卸货后可开启，满足库存和冷却条件时自动发货。`CosmColonyFreight` 也可发送一批手动货物 |
| RES-M09 | 发射 Parts 开关 | 打开 VAB，点击 `PARTS OFF` 或执行 `CosmVabLaunchParts 1`，分别检查发射区块库存不足和充足时的读数，随后关闭开关 | 开启时显示可用量和需求量，足额为绿色，短缺为橙色。关闭后显示 `PARTS: FREE` |

## 3. 缺口

1. 燃料测试与 `AVessel`/World 耦合，尚未抽纯函数。
2. 电力和统一资源容器待实现。RCS 的喷口比冲、分级耗料与脉冲读档已由 `CosmFoundry.Vessel.RcsBalance`、`CosmFoundry.Flight.RcsTranslation` 实测。殖民地库存、扣费与停机另有自动化覆盖。
3. 殖民地生产/输送已覆盖守恒与顺序确定性；飞船/电力容器尚无。
4. 殖民地库存/在途货物随 schema 5 写入，尚无独立容器存档测试。
