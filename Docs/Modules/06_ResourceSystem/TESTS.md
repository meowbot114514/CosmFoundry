# 06 · Resource System — 测试用例

> 2026-12-26。编辑器按 CosmFoundry.Colony 和 CosmFoundry.Career 过滤器核对当前清单。玩法基线单独运行。自动化结果和实飞记录分开留证。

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
| RES-A39 | `CosmFoundry.Colony.Industry.GovernanceAndFreight` | 开局配给幂等、科技共享且不扣科研点、岗位预览、单人轮岗、同星线路身份与冷却、到货前禁止加工、在建存读档 | 2026-12-26 编辑器通过 |
| RES-A40 | `CosmFoundry.Colony.Industry.WarpAndDemography` | 高倍速与常速加存读档对照、入职年龄、培训不增员、缺粮后恢复 | 2026-12-26 编辑器通过 |
| RES-A41 | `CosmFoundry.Colony.Industry.LunarMining` | 无大气环境，缺矿拒绝；1 到 3 人小队按 1 水、4 食品、2 空气起步，轮岗及 200000 秒仓容上限和矿物守恒 | 2026-12-26 编辑器通过 |
| RES-A42 | `CosmFoundry.Colony.InterbodyLedger` | 实飞载荷、满仓余货、单向凭据、客运留守与住房、停发不撤回在途、存档重试 | 2026-12-26 编辑器通过 |
| RES-A43 | `CosmFoundry.Colony.ManagementReadout` | Q 供需、库存续航和项目差额读数 | 2026-12-26 编辑器通过 |
| RES-A44 | `CosmFoundry.Career.InterbodyPayload`、`CosmFoundry.Career.InterbodyWindow` | 船舶载荷及直达窗口 | 2026-12-26 编辑器通过 |
| RES-A45 | `CosmFoundry.Baseline.IndustrialRollout` | 生涯阶段与库存夹具，真实 VAB 归集、设计调整、撤销、回滚与发射 | 2026-12-26 独立游戏通过 |
| RES-A46 | `CosmFoundry.Baseline.InterbodyRoundTrip` | 夹具控制飞船位置，真实交接、部署、月面开采、返航验证和后台通航，先保水再送食品 | 2026-12-26 独立游戏通过 |
| RES-A47 | `CosmFoundry.Baseline.ColonyManagementFlow` | Q 管理界面和行业操作流程 | 2026-12-26 独立游戏通过 |

A30–A32 也收录于[行星地形测试](../02_PlanetTerrain/TESTS.md)。A13、A14、A33–A36、A45–A47 使用玩法测试过滤器 `CosmFoundry.Baseline` 单独运行。按[构建与测试说明](../../BUILD_AND_TEST.md)执行。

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
| RES-M10 | 最小前哨 | 从新生涯母基地实飞到同星矿区，部署单人前哨。在 Q 关闭货运站岗位，试发后重新开岗。手动交付完成后启用自动货运并关闭 Q | 关岗禁止发运。轮岗只占一个人，交货前母基地没有该批金属产出的部件。后续自动到货在关闭界面后持续 |
| RES-M11 | 行业操作 | 选中多区同类设施，检查方式预览和扩建报价。分别在技术人员不足、电力不足、矿床枯竭和满仓情况下操作 | 能看到限制，未批准的生产方式保持不变。存读档后施工剩余时间连续，暂停时不施工。确认没有重复扣费 |
| RES-M12 | 地月客货运 | 首航实飞到有稀有矿的 Dustmoon 地块，完成交付并独立验证返程。在 Q 查看仓容和航线，关闭自动发运后存读档，再恢复供货 | 单向凭据不解锁反向，停发不抹掉余货和旅客。用同一艘装配的备料差额核对月面产出、到货、精密件加工和发射领料 |

## 3. 缺口

1. 燃料测试与 `AVessel`/World 耦合，尚未抽纯函数。
2. 电力和统一资源容器待实现。RCS 的喷口比冲、分级耗料与脉冲读档已由 `CosmFoundry.Vessel.RcsBalance`、`CosmFoundry.Flight.RcsTranslation` 实测。殖民地库存、扣费与停机另有自动化覆盖。
3. 殖民地生产/输送已覆盖守恒与顺序确定性；飞船/电力容器尚无。
4. schema 5 引入区块库存和在途货物，schema 7 新增工业与跨星账本。统一船舶容器仍缺少存档测试。

游戏自动化中的断航对照从同一临时磁盘存档恢复，两组各推进 60 秒，一组缺 1 个精密部件，另一组卸下 2 箱月矿后加工补齐并起飞。该测试从交接接口注入返运清单。全程手飞仍需按[工业经济验收](../../COLONY_PROGRESSION_PLAN.md#acceptance)单独记录。记录绝对宇宙时刻、班次与项目身份、库存和人口差额、最大积压和停止加速原因。
