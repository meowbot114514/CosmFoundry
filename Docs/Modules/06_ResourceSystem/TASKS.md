# 06 · Resource System — 开发任务

> 状态：TODO / DOING / DONE / BLOCKED

## 1. 已完成

| ID | 任务 | 优先级 | 状态 | 证据 |
|---|---|---|---|---|
| RES-T01 | 分级推进剂 `StageFuelKg` | P0 | DONE | `AVessel` |
| RES-T02 | 引擎质量流率/熄火 | P0 | DONE | `IntegrateManualFlight` |
| RES-T03 | 燃料质量计入总质量 | P0 | DONE | `UpdatePhysicsMass` |
| RES-T04 | 无限燃料 cheat | P2 | DONE | `CosmCheats::bInfiniteFuel` |
| RES-T05 | 殖民地生产/消耗字段 | P1 | DONE | `UBuildingDefinition` |
| RES-T06 | 殖民地流量 HUD | P1 | DONE | `GetNetworkFlows` + 库存/缺料 HUD |
| RES-T12 | 殖民地库存/建造扣费/停机 | P1 | DONE | `FCosmTileState.Inventory`、`SimulateEconomy`、`CanAffordBuilding` |
| RES-T17 | 路线容量/延迟/在途货物 | P2 | DONE | `FCosmRoute.CapacityPerSec`、`Shipments`、`CosmFoundry.Colony.Logistics.*` |

## 2. 进行中 / 下一步

| ID | 任务 | 优先级 | 状态 | 依赖 | 验收 |
|---|---|---|---|---|---|
| RES-T07 | `FCosmResourceType` + 注册表 | P0 | DONE | 无 | 资源 ID/单位/密度统一（S7a：`CosmResources`，内置 LFO/MONO/EC） |
| RES-T08 | `FCosmResourceContainer` | P0 | DOING | RES-T07 | 容量与守恒不变量已测（S7a）；流率/优先级待补 |
| RES-T09 | 飞船容器化（替代裸 `StageFuelKg`） | P0 | DOING | RES-T08 | 统一快照、调拨与分离/读档/时间加速守恒已测（S7b）；存储仍以 `StageFuelKg` 为准 |
| RES-T10 | 电力容器/太阳能/消耗 | P1 | DOING | RES-T08 | EC 已进容器快照与 HUD；充放电仍走电总线 |
| RES-T11 | RCS 资源/姿态 | P1 | TODO | RES-T10 | RCS 推力/消耗 |
| RES-T13 | 资源存档 | P1 | TODO | 01 存档 | 容器状态恢复（殖民地库存现已入 schema 5） |
| RES-T14 | 资源 UI | P1 | DOING | RES-T10 | 殖民地库存已显示；飞船 RESOURCES 行已接入（S7b），专用面板待做 |
| RES-T15 | ISRU/转换 | P2 | TODO | RES-T12 | 转换速率/效率 |
| RES-T16 | 飞船↔殖民地传输 | P2 | TODO | RES-T12 | 对接/传输受流率限制 |

## 3. 迁移策略

1. **先加容器，不删旧字段**：`StageFuelKg` 继续作为投影/缓存，容器成为真值。
2. **引擎模块**：把质量流率移到 `UEnginePartModule`（与 03 联动）。
3. **电力/RCS**：先在 HUD 显示“未接入”，接入后替换。
4. **殖民地**：库存/建造扣费/停机/路线输送已落地；下一步接入统一资源容器与飞船↔殖民地传输。
5. **存档**：容器 schema 与全局存档一起设计，避免二次迁移。

## 4. 风险

- 资源容器化会影响 craft 存档、飞行质量、分离拓扑和自动转移 Δv；必须分阶段。
- 电力/RCS 字段当前“看起来有”，接入前不要在 UI 中暗示已生效。
- 殖民地全局池与 proximity graph 是两种模型；先锁 v1 语义，避免存档结构反复。
