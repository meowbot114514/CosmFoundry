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

## 2. 进行中 / 下一步

| ID | 任务 | 优先级 | 状态 | 依赖 | 验收 |
|---|---|---|---|---|---|
| PART-T08 | 定义 `UCosmPartModule` 接口 | P1 | TODO | 无 | 模块可挂载；`OnStart/OnTick/OnStage` 被调用 |
| PART-T09 | 零件状态容器 | P1 | TODO | PART-T08 | 每个 part 有可序列化状态（资源、损伤、开关） |
| PART-T10 | 目录迁移到 DataAsset | P1 | TODO | 无 | 新增零件不改代码；`CosmPartCatalog` 仅 fallback |
| PART-T11 | 零件 schema/迁移 | P1 | TODO | PART-T10 | 旧 craft 可加载；未知新版本拒绝 |
| PART-T12 | 电池/太阳能/RCS 消费者 | P1 | TODO | 06 资源系统 | EC 消耗/充电/RCS 推力生效 |
| PART-T13 | 零件目录 UI 增强 | P2 | TODO | 无 | 类别/搜索/详细参数 |
| PART-T14 | 零件测试集 | P0 | TODO | 无 | 4 项自动化测试通过 |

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
