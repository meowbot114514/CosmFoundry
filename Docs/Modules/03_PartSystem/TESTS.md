# 03 · Part System — 测试用例

> 当前：0 项专属自动化（统计/目录逻辑尚未单独测试）

## 1. 自动化

| ID | 测试 | 覆盖 | 状态 |
|---|---|---|---|
| PART-A01 | `CosmFoundry.Parts.CatalogLookup` | 已知/未知 PartId | TODO |
| PART-A02 | `CosmFoundry.Parts.StatsAggregation` | 干质量、燃料、推力、Isp、Δv、TWR | TODO |
| PART-A03 | `CosmFoundry.Parts.UnknownIdRejected` | 加载未知 part 时跳过/拒绝 | TODO |
| PART-A04 | `CosmFoundry.Parts.CraftRoundTrip` | `FCosmVabPart` ↔ JSON ↔ 定义 | TODO |
| PART-A05 | `CosmFoundry.Parts.ModuleLifecycle` | PartModule 启动/ticks/stage/save | TODO（接口未实现） |

### PART-A02 期望

对固定 `FCosmVabConfig`：

- 总干质量 = 所有零件 `DryMassKg` 之和。
- 总燃料容量 = 所有油箱 `CapacityKg` 之和。
- 每级推力 = 该级引擎 `MaxThrustN` 之和。
- 每级 Isp = 推力加权平均。
- Δv 使用齐奥尔科夫斯基公式；容差 1%。

## 2. 手工验收

| ID | 场景 | 步骤 | 期望 |
|---|---|---|---|
| PART-M01 | 目录完整 | VAB 浏览全部类别 | 每个类别至少一个可用零件 |
| PART-M02 | 参数一致 | 同一零件在目录/统计/飞行 HUD 的质量/推力 | 数值一致 |
| PART-M03 | 挂点 | 顶/底/径向连接 | 连接稳定；不允许占用节点重复连接 |
| PART-M04 | 分离器 | 放置分离器并分级 | 正确分离/产生 debris |
| PART-M05 | 机翼 | 放置机翼并进入大气 | 有升力；攻角变化合理 |
| PART-M06 | 电池/太阳能 | 放置电池/太阳能板 | 当前不消耗 EC；记录为缺口 |

## 3. 缺口

1. 目录是代码 seed，测试需要构造 `UPartDefinition`，没有资产驱动测试。
2. 没有 PartModule，生命周期无从测试。
3. 电池/太阳能/RCS 只有字段，没有行为断言。
4. 统计测试应覆盖多级/助推器/捆绑，不只单级。
