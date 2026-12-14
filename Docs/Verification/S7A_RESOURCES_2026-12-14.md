# S7a 通用资源容器（基础层）· 2026-12-14

本文件记录 S7 的第一部分：资源类型注册表、容器与统一转移数学，以及飞船资源快照。存储仍是现有 `StageFuelKg` 与电总线，迁移到“全容器”留在 S7b。S6b 记录见 [电源与开伞状态](S6B_POWER_CHUTE_STATE_2026-12-14.md)。

## 1. 实现

`Plugins/CosmVessel/.../Public/CosmResources.h` + `Private/CosmResources.cpp`：

| 类型 | 内容 |
|---|---|
| `ECosmResourceUnit` | `Kilogram` / `ElectricCharge` / `Unit` |
| `FCosmResourceType` | `Id`、`DisplayName`、`Unit`、`DensityKgPerUnit` |
| `FCosmResourceContainer` | `TypeId`、`Amount`、`Capacity`；`Add`/`Remove`/`TransferTo`、`GetFree`/`GetFraction` |
| `CosmResources` | 内置 `LFO`/`MONO`/`EC`、`FindType`/`RegisterType`、`TransferAmount`、`MakeContainer` |

转移规则：目标剩余空间与来源存量同时约束、类型必须一致、自身转移与非法数值移动 0；移动前后总量守恒。

## 2. 接入

- `CosmVesselSystems::Transfer`（对接燃料/电量调拨的公共路径）改为调用 `CosmResources::TransferAmount`，保留原有输入门槛（自身、负值、满载拒绝）；行为与旧公式逐例一致。
- `AVessel::GetResourceContainers` 生成当前级燃料 + 电总线的统一快照，供 HUD/诊断与后续容器迁移使用：每个在船级一个 `LFO` 容器（`StageFuelKg` / `StageFuelCapacityKg`），电总线一个 `EC` 容器（`ChargeEC` / `CapacityEC`）。
- 存储本身未迁移：`StageFuelKg`、`ElectricalBus` 仍是权威数据，旧存档与飞行逻辑不受影响。

## 3. 验证证据

构建：`CosmFoundryEditor Win64 Development`（`Saved/Logs/Build-CosmFoundryEditor-Development-20261214-191453.log`）。

| 检查 | 结果 | 日志 |
|---|---|---|
| `Vessel.ResourceContainer` + `Vessel.ResourceSnapshot` | 2/2 | `Saved/Logs/Tests-20261214-191504.log` |
| 编辑器全量 `CosmFoundry` | 140/140 | `Saved/Logs/Tests-20261214-191532.log` |
| Baseline + Flight（`-Game`） | 50/50 | `Saved/Logs/GameplayTests-20261214-191603.log` |
| 星历/太阳复测 | 4/4 | `Saved/Logs/GameplayTests-20261214-192055.log` |
| 地表保存 / 恢复 | 1/1、1/1 | `GameplayTests-20261214-192113.log`、`-192132.log` |
| 渲染复测 4 场景 | 4/4 | `Saved/Logs/RenderedGameplayTests-20261214-192149.log` |
| Mod 保存 / 恢复 / 缺包拒绝 | 1/1 ×3 | `Saved/Logs/GameplayTests-20261214-192233.log`、`-192254.log`、`-192313.log` |

夹具数值：

```text
Tank starts at 25.0 / 100.0
Transfer moved 50.0, donor 370.0, receiver 300.0   (接收方容量封顶，总量守恒)
Snapshot: 3 containers, EC 450.0 / 450.0           (两级燃料 + 电总线)
```

转移公式与旧实现的 9 组对照用例（含满载、空罐、负值、非有限、大质量比）逐项一致。

## 4. 边界与下一步（S7b）

- **未做容器化存储**：`StageFuelKg` 与 EC 仍是权威字段；分离/分级/读档路径没有改成容器数组。
- 未做流率/优先级（`FCosmResourceContainer` 只有量与容量），也没有 RCS 专用推进剂（`MONO` 只注册未消费）。
- 没有资源 UI/HUD 面板，只有 `GetResourceContainers` 快照接口。
- 下一步 S7b：
  1. 用容器数组替换 `StageFuelKg`（保留存档 schema 迁移与旧字段读取）；
  2. 燃料、EC、MONO 统一到容器，分级隔离与调拨走同一 API；
  3. 存档写入容器数组（带版本），读档迁移旧字段；
  4. HUD 资源面板与守恒断言（分离/调拨/读档/时间加速）。