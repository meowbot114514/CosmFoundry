# 06 · Resource System — 测试用例

> 当前：15 项 `CosmFoundry.Colony.*` + 1 项殖民地界面基线通过；燃料逻辑靠飞行/手动验收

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

`CosmFoundry.Colony.*` 共 15 项 = 本表 A07–A12、A15–A20（12 项）+ [02_PlanetTerrain/TESTS](../02_PlanetTerrain/TESTS.md) 的 HexGrid 3 项；A13/A14 为玩法基线，单独统计。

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

## 3. 缺口

1. 燃料测试与 `AVessel`/World 耦合，尚未抽纯函数。
2. 电力/RCS/统一资源容器未实现；殖民地库存/扣费/停机已有自动化覆盖。
3. 殖民地生产/输送已覆盖守恒与顺序确定性；飞船/电力容器尚无。
4. 殖民地库存/在途货物随 schema 5 写入，尚无独立容器存档测试。
