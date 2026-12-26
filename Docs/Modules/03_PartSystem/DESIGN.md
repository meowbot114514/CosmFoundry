# 03 · Part System — 技术设计

> 状态：Alpha  
> 关键代码：  
> `Plugins/CosmVessel/Source/CosmVessel/Public/CosmVesselTypes.h`  
> `Plugins/CosmVessel/Source/CosmVessel/Private/CosmVesselPartCatalog.cpp`  
> `Plugins/CosmVessel/Source/CosmVessel/Public/CosmVesselAero.h`

## 1. 数据模型

```text
UPartDefinition (UPrimaryDataAsset)
  ├── Identity: PartId, DisplayName, Category
  ├── Visual: Mesh, Material, Shape, MeshScaleM, PivotOffsetM, Tint
  │           （只影响渲染，换模型不改飞行或接触）
  ├── Physics: DryMassKg, SizeM, CenterOfMassM, InertiaDiagKgM2,
  │            CollisionProxy, CollisionProxyExtentM, AeroShape,
  │            DragCoefficient, WingAreaM2, LiftCoefficient
  │           （质量、质心、惯量、碰撞代理与气动，决定飞行）
  ├── Attach: AttachNodes[]  （部件局部坐标，与外观无关）
  ├── Engine: MaxThrustN, IspSec, Propellant
  ├── Tank: CapacityKg, Propellant
  ├── Utility: CrewCapacity, CrashToleranceMps, MaxTemperatureK
  ├── Power: BatteryEC, SolarECPerSec, RcsThrustN
  ├── Flags: bIsCommand, bParachute, bDecoupler, bStrut,
  │          bLandingLeg, bSolar
  └── Economy/Science: Cost, ScienceValue
```

实例：

```text
FCosmVesselPartInstance
  ├── Part (UPartDefinition*)
  ├── RelTransform (craft-local)
  └── Stage
```

VAB 编辑图：

```text
FCosmVabPart
  ├── PartId / Part
  ├── Transform (craft-local, cm)
  ├── Stage
  ├── Parent / ParentAttach
  └── SymmetryGroup / SymmetryIndex / SymmetryCount
```

## 2. 目录

`CosmPartCatalog` 是代码 seed：

```cpp
UPartDefinition* Part = CosmPartCatalog::CreatePart(Outer, TEXT("tank_m"));
```

- `GetPartIds()` 返回所有 ID。
- `CreatePart` 对未知 ID 返回 null。
- seed 包含质量、尺寸、发动机、油箱、机翼、电池、太阳能、RCS、分离器等。

未来：把 seed 迁移为 DataAsset 集合，代码目录只做 fallback/兼容。

## 3. 统计聚合

`CosmVesselAssembler::ComputeStats` 按 stage 聚合：

- 干质量、燃料容量。
- 每级推力、Isp（推力加权）。
- 湿质量、TWR、Δv。
- 机翼面积/升力系数。
- 零件数/级数。

统计是 VAB 与飞行的共同真值；VAB UI 不应自己算一套。

## 4. 气动读取

`FCosmAeroPart` 是零件在飞行器局部空间的气动盒：

```text
DefinitionIndex / RelPosM / Orientation / DimsM / DryMassKg / WingAreaM2 / LiftCoeff / Stage
AxialAreaM2 / SideAreaXM2 / SideAreaYM2 / AxialCd / ReverseCd / SideCd
Positive / Negative / ParachuteAreaM2
JointStrengthN
```

`CosmVesselAero::BuildParts` 读取 `Physics` 和安装变换，按六个方向缓存可见比例。`DragCoefficient` 相对目录默认 0.30 调节形状阻力，翼面面积和升力系数取自 `WingAreaM2` 与 `LiftCoefficient`。`SolveParts` 输出逐件合力、整船力矩和遥测，详见[气动设计](../../Design/VESSEL_AERO.md)。

## 5. 生命周期缺口

当前没有 `UPartModule`。零件行为分散在：

- `AVessel` 的引擎/燃料/分级逻辑。
- `CosmVesselAero` 的气动。
- `UCosmVabSubsystem` 的挂点/阶段验证。
- `AVessel` 的近地飞行与 `ACosmSurfaceFlyer` 的测绘装配。

目标接口：

```cpp
class UCosmPartModule : public UObject
{
    virtual void OnStart(AVessel& Vessel, int32 PartIndex);
    virtual void OnTick(AVessel& Vessel, int32 PartIndex, double DeltaSeconds);
    virtual void OnStage(AVessel& Vessel, int32 PartIndex);
    virtual void OnSave(FCosmPartState& Out) const;
    virtual void OnLoad(const FCosmPartState& In);
};
```

零件定义增加 `TArray<TSubclassOf<UCosmPartModule>> Modules`。

## 6. 失败模式

| 失败 | 现象 | 当前处理 | 后续 |
|---|---|---|---|
| `PartId` 重命名 | 旧 craft 解析失败 | 跳过无法解析的 part；全部无效则拒绝 | 稳定 ID 迁移表 |
| 未知 PartId | VAB 显示空/统计缺失 | `CreatePart` 返回 null；加载跳过 | 明确错误提示 |
| 统计与飞行不一致 | Δv/TWR 偏差 | 统计与飞行共用 `FCosmVesselStats` | 加统计回归测试 |
| 电池/太阳能字段无消费者 | 资源系统不生效 | 字段仅存储 | 06 模块接入 |
| 挂点缺失 | 无法连接 | VAB 只允许已有节点 | 目录校验 |

## 7. 验证方式

- 构建：`Scripts/Build/Build.ps1`
- 自动化建议：
  - `CosmFoundry.Parts.CatalogLookup`
  - `CosmFoundry.Parts.StatsAggregation`
  - `CosmFoundry.Parts.UnknownIdRejected`
  - `CosmFoundry.Parts.CraftRoundTrip`
- 手工：VAB 放置每个类别零件；检查质量/推力/Δv；发射后分级。
