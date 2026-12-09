# 03 · Part System — 当前进度

> 更新：2026-12-08
> 成熟度：Alpha  
> 完成度：60%

## 1. 已完成

- `UPartDefinition` 覆盖身份、质量、视觉、挂点、引擎、油箱、气动、实用、电源、科学、成本。
- `FCosmAttachNode` 顶/底/径向挂点数据。
- `CosmVesselPartCatalog` 代码目录，48 个零件 ID，含油箱/引擎/指令舱/机翼/分离器/整流罩/降落伞/电池/太阳能/RCS/天线等。
- `FCosmAntennaSpec` 天线频段/功率/增益/带宽/中继/距离；4 种信号部件。
- `bFairing` 独立标记；整流罩与降落伞作为释放事件进入 VAB 释放序列。
- `FCosmVesselPartInstance` 零件实例（定义 + 变换 + stage）。
- `ComputeStats` 聚合干质量、燃料、推力、Isp、TWR、Δv、机翼。
- VAB craft JSON 保存/加载，含 `format`/`schema` 校验。
- `UCosmPartModule` / `FCosmPartState` / `UCosmEngineModule` / `UCosmTankModule`。
- `AVessel::PartModules` 随 stage 重建；`CosmPartModules::BuildStates` 是唯一聚合路径。
- 零件状态已进入 schema 1 存档（`Player.PartStates`）。
- `AVessel` 从各级剩余燃料重建在船部件的湿质量，并用装配位置计算湿质心。
- 3 项 Part 自动化：目录、模块统计、未知 ID；SaveRoundTrip 也覆盖 PartStates。

## 2. 进行中

- `OnStart/OnTick` 尚未接入 AVessel tick；模块目前主要是状态/聚合。
- 电池/太阳能/RCS 字段已存在，但飞行/资源系统没有消费者。
- 目录仍是代码 seed，不是 DataAsset 集合。

## 3. 验证基线

| 项 | 结果 |
|---|---|
| 构建 | 通过 |
| 本模块自动化 | 8 项 `Part.*` + SaveRoundTrip；全局编辑器 62/62、玩法基线 17/17 |
| 手工 | VAB 放置/发射/分级可用；气动/机翼可用 |

## 4. 已知风险

1. **字段“存在但未生效”**：`BatteryEC`、`SolarECPerSec`、`RcsThrustN` 只在目录里赋值，没有运行逻辑；容易被误认为已完成。
2. **PartId 稳定性**：重命名没有迁移表，旧 craft 会丢零件。
3. **目录不可扩展**：新增零件必须改 C++ seed。
4. **无零件状态**：损伤、资源、开关等 per-part 状态没有容器。
5. **统计/飞行重复风险**：新增逻辑若绕过 `FCosmVesselStats`，会造成 VAB 与飞行数值分叉。

## 5. 下一里程碑

**M3：PartModule 最小闭环**

1. [x] `UCosmPartModule` 接口 + `FCosmPartState`。
2. [x] 基础引擎/油箱模块类；AVessel 聚合 `PartModules`。
3. [ ] `OnStart/OnTick` 接入资源系统（与 06 模块联动）。
4. [x] 4 项测试覆盖（目录/统计/未知 ID/存档往返）。

验收：

```text
- 新增一种零件不需要改 AVessel
- VAB 统计与飞行 HUD 数值一致
- craft 保存/加载后 stage/transform/PartId 不变
```

## 6. 相关文档

- [需求](REQUIREMENTS.md)
- [技术设计](DESIGN.md)
- [开发任务](TASKS.md)
- [测试用例](TESTS.md)
- [模块索引](../README.md)
