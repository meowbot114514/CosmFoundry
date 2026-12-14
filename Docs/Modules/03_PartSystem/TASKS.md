# 03 · Part System — 开发任务

> 状态：TODO / DOING / DONE / BLOCKED

## 1. 已完成

| ID | 任务 | 优先级 | 状态 | 证据 |
|---|---|---|---|---|
| PART-T01 | `UPartDefinition` 数据模型 | P0 | DONE | `CosmVesselTypes.h` |
| PART-T02 | 挂点 `FCosmAttachNode` | P0 | DONE | 同文件 |
| PART-T03 | 引擎/油箱/气动/实用字段 | P0 | DONE | 同文件 |
| PART-T04 | 代码目录 seed + `CreatePart` | P0 | DONE | `CosmVesselPartCatalog.cpp` |
| PART-T05 | 统计聚合 | P0 | DONE | `ComputeStats` |
| PART-T06 | VAB craft 序列化 | P0 | DONE | `CosmVabSubsystem::SaveCraft` |
| PART-T07 | 零件实例 stage/transform | P0 | DONE | `FCosmVesselPartInstance` |
| PART-T15 | PartModule 骨架 + 状态容器 | P0 | DONE | `UCosmPartModule`、`FCosmPartState`、`CosmPartModules::BuildStates` |
| PART-T16 | 目录/统计/未知 ID/存档测试 | P0 | DONE | `Part.Catalog`、`Part.ModuleStats`、`Part.UnknownId`、`Core.SaveRoundTrip` |
| PART-T17 | 完整零件清单设计（79 件） | P0 | DONE | [ROSTER.md](ROSTER.md) |

## 2. 进行中 / 下一步

| ID | 任务 | 优先级 | 状态 | 依赖 | 验收 |
|---|---|---|---|---|---|
| PART-T08 | 定义 `UCosmPartModule` 接口 | P1 | DOING | 无 | 模块已挂载/OnStage；`OnStart/OnTick` 待接 AVessel tick |
| PART-T09 | 零件状态容器 | P1 | DONE | PART-T08 | `FCosmPartState` 已入存档；资源/损伤字段待 M6 |
| PART-T10 | 目录迁移到 DataAsset | P1 | TODO | 无 | 新增零件不改代码；`CosmPartCatalog` 仅 fallback |
| PART-T11 | 零件 schema/迁移 | P1 | TODO | PART-T10 | 旧 craft 可加载；未知新版本拒绝 |
| PART-T12 | 电池/太阳能消费者（RCS 已由 `CosmRcs` 接入） | P1 | DONE | 06 资源系统 | EC 消耗/充电生效（S6b：W3 两件进目录，`Part.W3Power` 验证总线容量/发电/回充） |
| PART-T13 | 零件目录 UI 增强 | P2 | TODO | 无 | 类别/搜索/详细参数 |
| PART-T14 | 零件测试集 | P0 | DONE | 无 | 3 项 Part 测试 + SaveRoundTrip；总计 17 项通过 |
| PART-T18 | 内容 schema v2（分类/尺寸/旗帜全字段） | P0 | TODO | PART-T17 | 数据包可新增任意零件；不改 C++ |
| PART-T19 | W1 结构闭环 21 件 | P0 | DOING | PART-T18 | 69 件已进目录；`Part.W1Catalog` 覆盖能力，`Vab.ReferenceRockets` 覆盖 2/3 级、3 级+4 助推与 0.625 m 探针四套装配与统计；实飞验收待补 |
| PART-T20 | 径向分离方向 | P0 | DONE | PART-T19 | 径向分离冲量沿径向（2026-12-13：按挂点偏移求向外方向，>1 cm 视为径向；见 S4a 验证记录） |
| PART-T21 | W2 回收链 8 件 + 伞/腿/隔热消费方 | P1 | DOING | PART-T19 | 8 件已进目录；伞阻力/自动开伞、腿弹簧与抗撞、隔热热流折减已接入（S6a）；乘员舱再入→开伞→落地全程验收待补 |

## 3. PartModule 拆分

### 最小接口

```cpp
UCLASS(Abstract)
class UCosmPartModule : public UObject
{
    GENERATED_BODY()
public:
    virtual void OnStart(AVessel& Vessel, int32 PartIndex) {}
    virtual void OnTick(AVessel& Vessel, int32 PartIndex, double Dt) {}
    virtual void OnStage(AVessel& Vessel, int32 PartIndex) {}
    virtual void OnSave(FCosmPartState& Out) const {}
    virtual void OnLoad(const FCosmPartState& In) {}
};
```

### 迁移顺序

1. 把 `FCosmEngineSpec` 的推力/Isp 消费搬到 `UEnginePartModule`。
2. 把 `FCosmTankSpec` 的容量/剩余量搬到 `UTankPartModule`。
3. 把电池/太阳能/RCS 搬到 `UPowerPartModule` / `URcsPartModule`。
4. `AVessel` 只保留聚合与调度，不直接读每个字段。

## 4. 风险

- PartModule 会改变存档结构；必须先定 `FCosmPartState` schema。
- 目录迁移到 DataAsset 后，旧 `PartId` 必须保留别名。
- 电池/太阳能/RCS 字段目前是“看起来有、实际未生效”，需要在 UI/文档中明确，避免误判完成度。
