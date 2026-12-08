# 06 · Resource System — 技术设计

> 状态：Skeleton  
> 关键代码：  
> `Plugins/CosmVessel/Source/CosmVessel/Private/CosmVesselActor.cpp`（燃料/质量流率）  
> `Plugins/CosmVessel/Source/CosmVessel/Public/CosmVesselTypes.h`（电源/RCS 字段）  
> `Plugins/CosmColony/Source/CosmColony/Private/CosmBuildManager.cpp`（殖民地流量）

## 1. 现状

### 1.1 飞船燃料

```text
Stats.StageFuelCapacityKg[stage]
StageFuelKg[stage]          // 剩余
FuelKg = sum(StageFuelKg[CurrentStage..])
```

引擎消耗（manual 积分）：

```text
ThrustN = MaxThrustN * Throttle
BurnKg  = ThrustN / (IspSec * 9.80665) * DeltaSeconds
StageFuelKg[CurrentStage] -= BurnKg
FuelKg = GetTotalActiveFuelKg()
UpdatePhysicsMass()
```

特性：

- 燃料质量计入总质量，质量随燃烧下降。
- 当前级耗尽 → 熄火，提示分级。
- 分级后只统计 `CurrentStage` 及以上。
- `bInfiniteFuel` 每 tick 补满（调试）。

### 1.2 电源/RCS

`UPartDefinition`：

```text
BatteryEC
SolarECPerSec
RcsThrustN
```

目录 seed 已赋值，但：

- 没有 `ElectricCharge` 容器。
- 没有太阳能充电/消耗。
- 没有 RCS 姿态推进/资源消耗。
- HUD 不显示 EC。

### 1.3 殖民地

`UBuildingDefinition`：

```text
BuildCost: TMap<FName, double>
ProductionPerSec: TMap<FName, double>
ConsumptionPerSec: TMap<FName, double>
```

`UCosmBuildManager::GetNetworkFlows` 遍历所有 `Active` 建筑并求和：

```text
OutProduction[resource] += building.ProductionPerSec[resource]
OutConsumption[resource] += building.ConsumptionPerSec[resource]
```

`GetNetworkFlows` 仍用于 HUD 汇总；P2 的区块库存、建造扣费、缺料停机与路线输送在 `UCosmColonySubsystem::SimulateEconomy` 中结算。

## 2. 目标模型

### 2.1 资源类型

```cpp
USTRUCT()
struct FCosmResourceType
{
    FName Id;              // "LFO", "ElectricCharge", "Water"
    FText DisplayName;
    FName Unit;            // "kg", "EC", "L"
    double DensityKgPerUnit;
    bool bVentable;
};
```

注册表：`UCosmResourceSubsystem`（World 或 GameInstance）。

### 2.2 容器

```cpp
USTRUCT()
struct FCosmResourceContainer
{
    FName ResourceId;
    double Amount;
    double Capacity;
    double MaxFlowPerSec;
    int32 Priority;
};
```

规则：

- `Amount ∈ [0, Capacity]`。
- 抽取按 `Priority` 升序；同优先级按稳定容器 ID。
- 传输受 `MaxFlowPerSec * dt` 限制。
- 容器属于 part 或 building；stage 通过所属零件继承。

### 2.3 飞船资源

```text
AVessel
  ├── Parts[] -> FCosmPartState -> Containers[]
  ├── StageResource[stage][resource]
  └── Aggregate HUD view
```

分离时：子图容器随子级走；母船重新聚合。

### 2.4 殖民地网络

```text
UCosmBuildManager
  ├── Buildings[] (definition + state)
  ├── Inventory: TMap<FName, double>
  ├── Network: 生产/消耗/存储
  └── Tick:
        1. 汇总生产
        2. 按优先级分配消耗
        3. 不足 -> 建筑降级/停机
        4. 建造队列扣费
```

殖民地 P2 已把全局池升级为区块库存 + 邻接/路线容量与延迟；逐建筑寻路、管道压力和统一飞船容器仍在后续。区块化地块、区块间链路与结算方式见 [殖民地区块架构](../../COLONY_ARCHITECTURE.md)。

## 3. 质量流率与 Δv

齐奥尔科夫斯基：

```text
Δv = Isp * g0 * ln(m0 / m1)
m_dot = Thrust / (Isp * g0)
```

当前引擎消耗与该公式一致；统计 `DeltaVMps` 使用同一 `Isp`。任何新资源（RCS/电力）必须使用同一单位体系。

## 4. 失败模式

| 失败 | 现象 | 当前处理 | 后续 |
|---|---|---|---|
| 燃料为负 | 质量/推力异常 | `max(...,0)` | 容器不变量 |
| 分级后燃料归属错误 | Δv 突变 | 当前只按 stage 数组 | 分离拓扑 + 容器继承 |
| 电力字段无消费者 | 太阳能/电池无效 | 仅存储 | RES-05 |
| 殖民地流量不扣库存 | 无限资源 | 仅 HUD | P2 已改为区块库存/扣费/停机 |
| 资源更新顺序不定 | 结果不确定 | 无 | 固定顺序/优先级 |
| 存档丢失容器 | 读档后燃料/EC 重置 | 无全局存档 | 容器序列化 |

## 5. 验证方式

自动化建议：

- `CosmFoundry.Resources.MassFlow`：推力/Isp/dt → 燃料消耗与 Δv。
- `CosmFoundry.Resources.StageIsolation`：分级后剩余燃料归属。
- `CosmFoundry.Resources.ContainerLimits`：不超容量/不负数。
- `CosmFoundry.Resources.ColonyFlow`：生产/消耗/不足停机。
- `CosmFoundry.Resources.SaveRoundTrip`：容器状态恢复。

手工：

- 发射→分级→检查每级燃料/HUD。
- 电池/太阳能/RC​S 放置后检查是否生效（当前应明确显示“未接入”）。
- 殖民地放置建筑，观察流量/库存/建造扣费。
