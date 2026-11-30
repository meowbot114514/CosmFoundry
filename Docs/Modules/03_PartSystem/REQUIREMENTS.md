# 03 · Part System — 需求

> 模块：Part System  
> 文档版本：2026-12-01  
> 状态：Alpha  
> 关联：`Plugins/CosmVessel`（`UPartDefinition`、`CosmPartCatalog`）

## 1. 目标

提供数据驱动的零件模型，使飞船、VAB、气动、资源和未来 Mod 都围绕同一份零件定义工作：

- 零件是资产/数据，不是硬编码类。
- 零件拥有稳定 ID、类别、质量、外形、挂点。
- 零件可以携带引擎、燃料箱、气动、电池、太阳能、RCS、降落伞、分离器等能力。
- 零件可以被 VAB 放置、被飞行器实例化、被统计/验证。
- 零件行为可扩展（PartModule），不需要改飞船主类。

## 2. 非目标

- 本阶段不做完整 PartModule 生命周期/事件系统。
- 不做零件损伤/爆炸的精细体素级模拟。
- 不做程序化零件网格生成；视觉仍用 `UStaticMesh` 或占位几何。
- 不做多人同步的零件状态。

## 3. 功能需求

| ID | 需求 | 优先级 | 验收标准 |
|---|---|---|---|
| PART-01 | 零件定义包含稳定 `PartId`、显示名、类别、干质量 | P0 | 同一 `PartId` 在 VAB/飞行/存档中解析到同一资产 |
| PART-02 | 零件支持挂点 `FCosmAttachNode` | P0 | VAB 可沿 Top/Bottom/Radial 连接；父子关系稳定 |
| PART-03 | 引擎参数：最大推力、Isp、推进剂 | P0 | 统计/飞行使用同一组参数；分级推力聚合正确 |
| PART-04 | 燃料箱参数：容量、推进剂 | P0 | 分级容量/剩余量按 stage 聚合 |
| PART-05 | 气动参数：阻力系数、机翼面积、升力系数、降落伞 | P1 | 气动求解读取零件参数；机翼产生升力 |
| PART-06 | 实用参数：电池、太阳能、RCS、乘员、耐撞、耐温 | P1 | 字段可编辑；资源系统接入后生效 |
| PART-07 | 零件目录可按 ID 创建实例 | P0 | `CosmPartCatalog::CreatePart` 对未知 ID 返回 null；已知 ID 返回完整定义 |
| PART-08 | 零件实例保存变换与 stage | P0 | `FCosmVesselPartInstance` 可序列化到 craft JSON |
| PART-09 | PartModule 生命周期 | P1 | 零件可挂模块；模块有 `OnStart/OnTick/OnStage/OnSave/OnLoad` |
| PART-10 | 零件数据 schema/版本 | P1 | 新增可选字段不升 schema；删除/改语义升 schema 并提供迁移 |
| PART-11 | 零件目录可视化/筛选 | P2 | VAB 可按类别/文本筛选；显示质量/推力/Isp/容量 |
| PART-12 | 零件资产落盘 | P1 | 目录不再只靠代码 seed；可用 DataAsset 扩展 |

## 4. 非功能需求

- **确定性**：同一定义 + 同一 stage 得到同一统计。
- **可扩展**：新增零件优先新增 DataAsset/目录 seed，不改飞行代码。
- **性能**：零件统计在 VAB 编辑时计算，不在每帧重算。
- **兼容性**：`PartId` 是存档稳定键，不允许重命名后不迁移。

## 5. 依赖与边界

- 上游：`CosmCore`。
- 下游：`CosmVessel`（装配/飞行）、`CosmColony`（建筑资源，未来）、Game 层 VAB。
- 禁止：零件定义依赖 `ACosmPlayerController` 或具体 UI。

## 6. 当前实现范围

已实现字段：

```text
PartId / DisplayName / Category / DryMassKg / DragCoefficient
Mesh / MeshScaleM / Shape / Tint
WingAreaM2 / LiftCoefficient
Engine { MaxThrustN, IspSec, Propellant }
Tank { CapacityKg, Propellant }
bIsCommand / CrewCapacity / CrashToleranceMps / MaxTemperatureK
BatteryEC / SolarECPerSec / RcsThrustN
bParachute / ParachuteDragAreaM2
bDecoupler / bStrut / bLandingLeg / bSolar
ScienceValue / Cost / AttachNodes
```

当前目录是代码 seed（`CosmVesselPartCatalog.cpp`），不是独立 DataAsset 集合。

## 7. 变更记录

| 日期 | 变更 |
|---|---|
| 2026-12-01 | 建立模块文档；确认字段范围与 PartModule 缺口 |
