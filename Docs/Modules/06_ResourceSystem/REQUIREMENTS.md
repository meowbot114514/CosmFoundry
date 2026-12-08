# 06 · Resource System — 需求

> 模块：Resource System  
> 文档版本：2026-12-01  
> 状态：Skeleton  
> 关联：`AVessel` 燃料、`UPartDefinition` 电源字段、`CosmColony` 资源流量

## 1. 目标

为飞船、零件和殖民地提供统一的资源模型：

- 资源类型：推进剂、氧化剂、电力、RCS 推进剂、水、氧、食物、矿石等。
- 资源容器：容量、当前量、最大流率、优先级。
- 资源流：生产、消耗、传输、加注、排放。
- 分级燃料：按 stage 隔离，分离时随子级带走。
- 殖民地网络：建筑生产/消耗/建造成本。
- 可存档、可确定性推进、可观测。

## 2. 非目标

- 本阶段不做真实流体/管道压力模拟。
- 不做资源品质/温度/相变。
- 不做多人同步。
- 不做完整生命维持/乘员生存（后续）。

## 3. 功能需求

| ID | 需求 | 优先级 | 验收标准 |
|---|---|---|---|
| RES-01 | 资源类型注册表（稳定 ID/单位/密度） | P0 | `LFO`、`ElectricCharge`、`Water` 等有统一 ID/单位 |
| RES-02 | 资源容器（容量/当前量/流率） | P0 | 加注/消耗不超容量/不负数 |
| RES-03 | 分级推进剂 | P0 | 每 stage 独立剩余量；分离带走子级燃料 |
| RES-04 | 引擎质量流率 | P0 | `BurnKg = Thrust / (Isp * g0) * dt`；与 Δv 一致 |
| RES-05 | 电力容器/太阳能/RCS | P1 | 电池充放电；太阳能随日照；RCS 消耗 |
| RES-06 | 资源流/优先级 | P1 | 多容器串联/并联有明确抽取顺序 |
| RES-07 | 殖民地生产/消耗 | P1 | 建筑流量按网络聚合；不足时降级/停机 |
| RES-08 | 建造成本 | P1 | 资源不足不能建造；扣除成本 |
| RES-09 | 存档/读档 | P1 | 容器状态、stage、殖民地库存可恢复 |
| RES-10 | 资源 UI/HUD | P1 | 当前/容量/流率/告警可见 |
| RES-11 | ISRU/转换 | P2 | 矿石→推进剂/水→氧等转换有速率/效率 |
| RES-12 | 资源传输 | P2 | 飞船↔殖民地、飞船↔飞船可传输/对接 |

## 4. 非功能需求

- **确定性**：固定 dt/顺序得到一致结果；资源更新顺序有定义。
- **守恒**：生产/消耗/传输不凭空产生/消失（除明确排放）。
- **性能**：每帧只更新活动容器；不扫描所有零件。
- **兼容性**：资源 ID/存档 schema 稳定；新增可选资源不破坏旧档。

## 5. 依赖与边界

- 上游：`CosmCore`。
- 下游：`CosmVessel`（引擎/油箱/RCS）、`CosmColony`（建筑/库存）、Game 层 UI。
- 禁止：资源逻辑散落在 `AVessel`/`ACosmPlayerController` 的临时字段中。

## 6. 当前实现范围

- `AVessel::StageFuelKg`：每级推进剂剩余量。
- `AVessel::FuelKg`：当前活动总燃料。
- 引擎消耗：`Thrust / (Isp * 9.80665) * dt`。
- `CosmCheats::bInfiniteFuel`：每 tick 补满。
- `UPartDefinition::BatteryEC` / `SolarECPerSec` / `RcsThrustN`：字段存在，未消费。
- `UBuildingDefinition::BuildCost` / `ProductionPerSec` / `ConsumptionPerSec`：字段存在。
- `UCosmBuildManager::GetNetworkFlows`：聚合流量供 HUD；P2 已由区块库存/扣费/停机与路线输送接替实际结算。

## 7. 变更记录

| 日期 | 变更 |
|---|---|
| 2026-12-01 | 建立模块文档；确认只有 LFO 真实生效，EC/网络仍是骨架 |
