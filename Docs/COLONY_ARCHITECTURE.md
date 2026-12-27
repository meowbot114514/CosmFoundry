# CosmFoundry 殖民地区块架构

> P0–P3 的区块基础设计保留于本文。2026-12-26 更新的 Q 管理入口见 §10.6，工业经济目标与验收见[殖民地工业经济](COLONY_PROGRESSION_PLAN.md)。
> 关联模块：`CosmColony`（状态、建筑、物流）、`CosmPlanetary`（网格、地形只读采样）、`CosmCore`（时间/坐标/事件）、游戏层（输入、HUD、地图、存档）
> 关联文档：[模块 06 资源系统](Modules/06_ResourceSystem/DESIGN.md)、[存档与配方格式](SAVE_AND_CRAFT_FORMATS.md)、[共享世界 EVA](EVA_Design.md)、[重构前后架构](TARGET_ARCHITECTURE.md)
> 决策记录：[ADR 0004 殖民地区块使用测地六边形网格](adr/0004-colony-hex-districts.md)

## 1. 目标

建立一套可跨星球复用的殖民地基础架构：

1. **区块化地表**：把每颗可殖民星球的地表划分为稳定的六边形区块，一块区块是一个殖民地分块（district）。
2. **只读地形**：区块、属性、建筑和物流都不改变地形高度函数、PQS 四叉树、碰撞或材质；地形生成结果在开启殖民地前后逐点一致。
3. **区块属性**：每块具备生态（生物群系、气候）、地形（高程/坡度/水陆）、资源（矿床、可再生潜力）、可建造性等属性，并由数据驱动规则生成。
4. **自由建造**：建筑在所属区块内自由放置，贴合地表；同一区块内的建筑共享该区块属性与资源规则，不要求吸附网格。
5. **区块间连接**：相邻区块用路线连接；连通性与跳数由并查集/图维护，P2 增加路线容量、延迟和在途货物，P4 再考虑实体道路/管线。
6. **跨星球复用**：同一套类型和流程适用于所有地表天体；星球差异只来自 `UPlanetDefinition`、配置和内容包，不写死星球名或半径。

## 2. 非目标

- 不做地形挖改、平整、道路贴花改高度或 PQS 顶点编辑（后续若做，另立设计并走存档迁移）。
- 不做真实流体/管道压力、温度、相变模拟。
- 不做逐建筑寻路车辆动画；P2 只做聚合容量/延迟/在途货物，不做逐车路径与交通拥堵。
- 不做真实管道压力、温度、相变或电网潮流；资源以稳定 ID 的聚合单位表示。
- 不做多人同步；不做殖民地战斗/任务系统。
- 不替换现有 `AVessel` 飞行、`UCosmBuildManager` 放置入口或 `.cosmplanet` 烘焙管线；只在其上增加区块层。
- 区块地面路线不跨天体。工业生涯的跨天体直达运输由 `UCosmInterbodySubsystem` 单独记录，见 §10.6。

## 3. 设计原则

| 原则 | 含义 |
|---|---|
| 分层解耦 | 网格（几何）→ 属性（只读派生）→ 区块状态（可变）→ 建筑（实例）→ 物流（网络）逐层依赖，下层不知道上层。 |
| 地形只读 | 只调用现有 `UCosmTerrainSampler::GetHeightMeters` 和 `UCosmPlanetGeography::EvalClimate`；不持有、不缓存、不回写地形网格。 |
| 确定性 | 区块 ID、属性、矿床、物流结算顺序都是种子与频率的纯函数；同输入跨进程一致。 |
| 数据驱动 | 星球、规则集、资源、建筑都是资产；代码不出现星球名、生物群系名或资源名常量。 |
| 增量成本 | 只为已查询/已占领的区块计算属性；全场模拟只遍历活动殖民地。 |
| 稳定 ID | 区块 ID 不随会话、场景、读档变化；存档同时记录中心方向用于校验与重映射。 |
| 单一归属 | 区块状态与物流只由 `UCosmColonySubsystem` 修改；建筑 Actor 是表现与放置交互，不持有权威经济状态。 |

## 4. 名词

| 名词 | 定义 |
|---|---|
| Tile / District | 球面测地六边形网格的一个对偶单元，是殖民地的最小地块单位。 |
| `FCosmTileId` | `(Frequency, CellIndex)`，加上生成器版本校验；见 §6.2。 |
| Tile Attributes | 由地形/气候/规则集派生的只读属性，可随时重算，不入档。 |
| Tile State | 可变状态：归属殖民地、勘测、库存、矿床剩余、建筑列表；入档。 |
| Colony | 以 `ColonyCore` 为锚、由已占领区块组成的连通集合。 |
| Route | 玩家设计的一条相邻区块路径，表示两端连通；v1 不含容量/延迟。 |
| Network | 由启用 Route 连通的一组区块；只回答连通性、跳数和成员列表。 |

## 5. 分层与归属

```text
L0 地形（只读）            CosmPlanetary: UPlanetDefinition / UCosmTerrainSampler / UCosmPlanetGeography
        │ 采样（高度、气候）
        ▼
L1 六边形网格（几何）       CosmPlanetary: UCosmHexGrid
        │ CellIndex / 中心方向 / 角点 / 邻接
        ▼
L2 区块属性（只读派生）     CosmColony: FCosmTileAttributes + UCosmTileRuleset
        │ 生态、资源、可建造性
        ▼
L3 区块状态（可变）         CosmColony: UCosmColonySubsystem / FCosmTileState / FCosmColony
        │ 归属、库存、矿床剩余
        ▼
L4 建筑与放置               CosmColony: ACosmConstructionSite + UBuildingDefinition；游戏层输入/HUD
        │ 端口、占地、施工
        ▼
L5 路线与网络（v1 只连不通）  CosmColony: FCosmRoute + 并查集
        │ 连通分量、跳数
        ▼
L6 表现与存档              游戏层: 六边形覆盖层、地图、存档 schema 5
```

```mermaid
flowchart TD
  Time[UCosmTimeSubsystem<br/>模拟步] --> Colony[UCosmColonySubsystem]
  Planet[UPlanetDefinition<br/>UCosmTerrainSampler<br/>UCosmPlanetGeography] --> Grid[UCosmHexGrid]
  Grid --> Attr[FCosmTileAttributes<br/>规则集求值]
  Colony --> Attr
  Attr --> State[FCosmTileState / FCosmColony]
  State --> Site[ACosmConstructionSite<br/>视图与交互]
  State --> Flow[路线与连通<br/>FCosmRoute]
  Flow --> State
  Colony --> Save[存档 schema 5]
```

| 层 | 权威所有者 | 关键类型 | 是否入档 |
|---|---|---|---|
| 网格 | `CosmPlanetary` | `UCosmHexGrid` | 否（频率入星球定义） |
| 属性 | `CosmColony` | `FCosmTileAttributes`、`UCosmTileRuleset` | 否 |
| 状态 | `CosmColony` | `UCosmColonySubsystem`、`FCosmTileState`、`FCosmColony` | 是 |
| 建筑 | `CosmColony` + 游戏层 | `UBuildingDefinition`、`ACosmConstructionSite` | 是（已有） |
| 物流 | `CosmColony` | `FCosmRoute`、网络并查集 | 是 |
| 表现 | 游戏层 | 覆盖层、地图、HUD | 否 |

**模块依赖变更**：`CosmColony` 新增对 `CosmPlanetary` 的公共依赖（当前只有 `CosmCore`）。理由：区块属性必须读取同一套地形高度与气候，游戏层转发会迫使属性生成散落在游戏模块。`CosmPlanetary` 不反向依赖 `CosmColony`，依赖图仍是 DAG。该变更需同步 [TARGET_ARCHITECTURE.md](TARGET_ARCHITECTURE.md) 的依赖图。

## 6. 六边形网格

### 6.1 几何来源

复用现有测地线对偶算法：正二十面体按 `Frequency` 细分 → 三角网格 → 每个顶点取相邻三角形外心，形成对偶六边形（12 个五边形）。当前实现位于 `CosmGlobalSurfaceMap.cpp` 的匿名命名空间 `BuildGeodesicDual`，只服务地图网格。本设计把它提升为 `CosmPlanetary` 的公共类型：

```cpp
// CosmHexGrid.h（新）
UCLASS(Transient)
class COSMPLANETARY_API UCosmHexGrid : public UObject
{
public:
    void Build(int32 InFrequency);                 // 幂等；同频率结果一致
    int32 GetFrequency() const;
    int32 Num() const;                             // 10*F^2 + 2
    const FVector& GetCenterDir(int32 CellIndex) const;
    const TArray<FVector>& GetCorners(int32 CellIndex) const;  // 5 或 6 个
    const TArray<int32>& GetNeighbors(int32 CellIndex) const;  // 5 或 6 个，已排序
    int32 FindCellAtDir(const FVector& PlanetLocalUnitDir) const; // 最近中心（Voronoi）
    double GetSpanM(double RadiusM) const;         // 对顶点跨度，近似 1.214*R/F
    double GetAreaM2(double RadiusM) const;        // 球面多边形面积
};
```

- 频率由星球定义决定，目标是对顶点跨度约 30–40 km（见 §6.5）。
- 单元数与跨度（球面近似）：

| 天体 | 半径 | Frequency | 单元数 | 跨度 |
|---|---|---|---|---|
| Foundry-1 | 2,000 km | 64 | 40,962 | ~38 km |
| Ceria | 1,300 km | 42 | 17,642 | ~37 km |
| Ember | 900 km | 29 | 8,412 | ~38 km |
| Dustmoon | 600 km | 19 | 3,612 | ~38 km |
| Vesper | 350 km | 11 | 1,212 | ~38 km |

- 5 边形（12 个）按普通单元处理；角点数量差异由数组长度表达，不设特例分支。
- 赤道/极区无奇异网格；不存在立方体面接缝，因此不需要跨面拼接规则。
- `UCosmGlobalSurfaceMap` 改为复用 `UCosmHexGrid`，不再保留第二份对偶生成代码；地图单元的 `Name`、`bWater`、`HeightM`、`Color` 保持现有行为。

### 6.2 稳定 ID

```cpp
USTRUCT(BlueprintType)
struct FCosmTileId
{
    GENERATED_BODY()

    UPROPERTY() int32 Frequency = 0;   // 生成频率
    UPROPERTY() int32 CellIndex = INDEX_NONE;

    bool IsValid() const { return Frequency > 0 && CellIndex >= 0; }
    bool operator==(const FCosmTileId& Other) const
    {
        return Frequency == Other.Frequency && CellIndex == Other.CellIndex;
    }
};

FORCEINLINE uint32 GetTypeHash(const FCosmTileId& Id)
{
    return HashCombine(::GetTypeHash(Id.Frequency), ::GetTypeHash(Id.CellIndex));
}
```

- 生成顺序固定（二十面体面顺序、行优先、顶点去重键固定），因此 `CellIndex` 对同一 `Frequency` 稳定。
- 频率来自星球定义，跨会话稳定；生成器版本是编译期常量（如 `CosmHexGridVersion`），版本变化时视为不兼容并在读档时用中心方向重映射。
- 存档同时写 `CenterDir`（星球本地单位向量，双精度）。读档校验 `FindCellAtDir(CenterDir) == CellIndex`；不一致时以 `CenterDir` 重新定位并记录警告，避免网格版本变化导致殖民地错位。
- 不使用 `Name` 字符串作为键；`Name` 仅用于 UI/日志（可派生 `H<CellIndex>` 或地名）。

### 6.3 邻接与层级

- 邻接来自三角网格共享边：每个单元 5–6 个邻居，双向对称，构建时缓存并排序。
- 预留层级扩展：`FCosmTileId` 只有频率与索引；未来若需要“区块内细分地块”，新增 `ParentTile` 或 `SubIndex` 字段并提升生成器版本，不改现有 API。
- v1 不引入子区块；区块内建筑位置用体相对坐标表达（§9），不依赖子网格。

### 6.4 地形只读契约

允许的调用：

```cpp
HeightM = PlanetActor->GetSampler()->GetHeightMeters(LocalUnitDir);
Geography->EvalClimate(LocalUnitDir, HeightM - SeaLevel, TempC, Moisture);
```

禁止：

- 修改 `UPlanetDefinition`、`UCosmNoiseStackDef`、采样器参数或 PQS 组件；
- 生成/替换地形网格、材质、碰撞或 `GridRes`；
- 以区块边界切分 PQS 块、调整 LOD 层级或邻居 fanning；
- 在覆盖层上启用碰撞或写深度。

验收方式见 §16 的 `TerrainReadOnly` 测试与代码审查清单。

### 6.5 频率选择与备选方案

`UPlanetDefinition` 新增：

```cpp
UPROPERTY(EditAnywhere, Category = "Colony")
double ColonyTileSpanM = 38000.0;      // 0 = 使用旧规则（FaceResolution>=256 ? 64 : 16）

UPROPERTY(EditAnywhere, Category = "Colony")
bool bColonizable = true;              // 无地表/气态天体设 false
```

频率推导：

```text
Frequency = clamp(round(1.214 * RadiusM / ColonyTileSpanM), 8, 96)
```

选择理由与备选：

| 方案 | 结果 |
|---|---|
| **测地线对偶六边形（采用）** | 球面均匀、无极点奇异、无接缝；复用现有算法；单元数可控。 |
| 立方体面网格 | 面边界与角点畸变，需要跨面拼接规则，且不是六边形。 |
| 经纬度网格 | 极点单元退化，跨度差异大，不适合作为殖民地单元。 |
| 外部 H3/S2 库 | 引入许可与二进制依赖，且与现有 `BuildGeodesicDual` 重复；不采用。 |
| 修改 PQS 顶点/贴图划地块 | 违反地形只读，成本高，存档随地形版本漂移。 |

## 7. 区块属性

### 7.1 结构

```cpp
UENUM(BlueprintType)
enum class ECosmTileTerrain : uint8 { Ocean, Coast, Land, Ice };

USTRUCT(BlueprintType)
struct FCosmResourceDeposit
{
    GENERATED_BODY()

    UPROPERTY() FName ResourceId;         // 稳定资源 ID，见 §10.1
    UPROPERTY() double ReserveUnits = 0.0; // 初始可采储量
    UPROPERTY() double Grade = 0.0;        // 0..1 品位，影响产出速率
    UPROPERTY() double Accessibility = 0.0;// 0..1 可采难度修正（坡度/水深/冰盖）
    UPROPERTY() bool bRenewable = false;
    UPROPERTY() double RenewalPerSec = 0.0;
};

USTRUCT(BlueprintType)
struct FCosmTileAttributes
{
    GENERATED_BODY()

    UPROPERTY() FCosmTileId Id;
    UPROPERTY() FVector CenterDir = FVector(0, 0, 1);   // 星球本地单位向量
    UPROPERTY() double SpanM = 0.0;
    UPROPERTY() double AreaM2 = 0.0;

    // 地形（7 采样点：中心 + 角点）
    UPROPERTY() double MeanHeightM = 0.0;
    UPROPERTY() double MinHeightM = 0.0;
    UPROPERTY() double MaxHeightM = 0.0;
    UPROPERTY() double ReliefM = 0.0;
    UPROPERTY() double MeanSlopeDeg = 0.0;
    UPROPERTY() ECosmTileTerrain Terrain = ECosmTileTerrain::Land;

    // 生态
    UPROPERTY() double TempC = 0.0;
    UPROPERTY() double Moisture = 0.0;
    UPROPERTY() FName BiomeId = NAME_None;
    UPROPERTY() double Habitability = 0.0;       // 0..1，供 UI 与建筑需求使用

    // 可建造性
    UPROPERTY() double BuildableFraction = 0.0; // 0..1，坡度/水域之外可放置的比例
    UPROPERTY() double ColonyScore = 0.0;       // 选址评分，数据驱动

    // 资源
    UPROPERTY() TArray<FCosmResourceDeposit> Deposits;
    UPROPERTY() TMap<FName, double> RenewablePerSec; // Solar/Wind/Water...
    UPROPERTY() int32 GeneratorVersion = 0;
};
```

属性是**只读派生数据**：不写回地形，不改变 `UPlanetDefinition`，区块之间不互相修改。

### 7.2 生成流水线

```text
PlanetSeed + TileSpan + GeneratorVersion + RulesetId
  → 网格单元格（§6）
  → 7 点高度采样（中心 + 角点）
      Mean/Min/Max/Relief、坡度（相邻采样点差分）、水陆/海岸/冰盖
  → EvalClimate(中心方向, MeanHeight - SeaLevel) → TempC / Moisture
  → PlanetDefinition::SelectBiome(TempC, Moisture, MeanHeight - SeaLevel) → BiomeId
  → 规则集：
      BuildableFraction = 基础值 − 陡坡惩罚 − 水域惩罚 − 冰盖惩罚
      Habitability      = f(TempC, Moisture, 海拔, 生物群系)
      ColonyScore       = 可建造性 + 水/资源加权
  → 资源矿床：
      for 每个 ResourceRule：
        hash(PlanetSeed, CellIndex, RuleSalt) → 0..1
        若 > Threshold：Reserve = Lerp(Min,Max) × BiomeAbundance[Id] × Accessibility
  → 可再生潜力：Solar(纬度/大气) / Wind(气候) / Water(水体/海岸) / Geothermal(构造)
```

- 全部使用 `FRandomStream` 或整数哈希（`HashCombine`），禁止 `FMath::Rand` 与时间相关输入。
- `UBiomeDefinition::ResourceAbundance` 现有字段直接作为矿床/可再生乘数，避免再造一套“群落资源表”。
- 海洋单元不是资源荒地：允许海底/沿岸矿床与潮汐/风力，但 `BuildableFraction=0`，需填海/平台建筑（后续）。

### 7.3 规则集资产

```cpp
UCLASS(BlueprintType)
class COSMCOLONY_API UCosmTileRuleset : public UPrimaryDataAsset
{
    GENERATED_BODY()
public:
    UPROPERTY(EditAnywhere) FName RulesetId;
    UPROPERTY(EditAnywhere) double BuildableBase = 0.92;
    UPROPERTY(EditAnywhere) double BuildableSlopePenaltyPerDeg = 0.02;
    UPROPERTY(EditAnywhere) double IdealTempC = 18.0;
    UPROPERTY(EditAnywhere) double TempComfortRangeC = 45.0;
    UPROPERTY(EditAnywhere) double MoistureWeight = 0.25;
    UPROPERTY(EditAnywhere) bool bAutoSurveyAdjacent = true;
    UPROPERTY(EditAnywhere) double SurveyIntervalSec = 90.0;   // 自动勘测一块相邻荒野
    UPROPERTY(EditAnywhere) TArray<TObjectPtr<UCosmTileRule>> Rules;   // 可扩展求值器
};

UCLASS(Abstract, EditInlineNew)
class COSMCOLONY_API UCosmTileRule : public UObject
{
    GENERATED_BODY()
public:
    virtual void Evaluate(const FCosmTileContext& Context, FCosmTileAttributes& InOut) const {}
};

/** 求值输入：只含只读指针与已采样的地形/气候值，规则不得写回星球。 */
USTRUCT()
struct FCosmTileContext
{
    GENERATED_BODY()

    // 对象引用用裸 const 指针：规则契约上只读，且该上下文不参与序列化。
    const UPlanetDefinition* Planet = nullptr;
    const UCosmTileRuleset* Ruleset = nullptr;
    UPROPERTY() FCosmTileId Id;
    UPROPERTY() FVector CenterDir = FVector(0, 0, 1);
    UPROPERTY() double MeanHeightM = 0.0;
    UPROPERTY() double SeaLevelM = 0.0;
    UPROPERTY() double TempC = 0.0;
    UPROPERTY() double Moisture = 0.0;
    UPROPERTY() double MeanSlopeDeg = 0.0;
    UPROPERTY() bool bWater = false;
    UPROPERTY() int32 PlanetSeed = 0;
};
```

- 默认规则链：地形 → 气候 → 生物群系 → 可建造性 → 矿床 → 可再生 → 评分。
- Mod/内容包通过新增 `UCosmTileRule` 子类或数据资产参数扩展，不修改核心代码。
- 规则集注册与解析：
  - `UCosmTileRulesetRegistry` 在 `UCosmColonySubsystem` 初始化时扫描 Asset Registry 中所有 `UCosmTileRuleset` 资产，按 `RulesetId` 注册；内容包/Mod 也可在运行时调用 `UCosmColonySubsystem::RegisterRuleset` 注册或替换。
  - 内置 stock 变体（default/earthlike/airless/frozen/volcanic）只作为缺失资产时的回退，不占用资产路径；新建星球只需在 `UPlanetDefinition::ColonyRulesetId` 写内容 ID。
  - 同一 ID 默认保留首次注册（内容包可覆盖 stock）；`bReplaceExisting=true` 时才替换，并清空属性缓存。
  - 未注册的 ID 回退默认规则集并记录诊断，不阻断读档/进入星球。
- 星球定义软引用规则集：`FName ColonyRulesetId`；为空时使用内置默认规则集。`bColonizable=false` 的天体不建立区块网格。
- 规则集 ID + 版本入档；缺失时回退默认并记录诊断，不阻断读档。
- 每个星球在 `Config/CosmSystem.json` 的 `planet` 段声明 `colonyRuleset` / `colonyTileSpan` / `colonizable`；Foundry-1=earthlike、Ember=volcanic、Dustmoon=airless、Ceria/Vesper=frozen。

### 7.4 缓存与烘焙

- **惰性计算**：查询某区块属性时才计算，结果缓存（LRU，默认 8,192 条，约数 MB）。
- **预热**：占领区块、打开地图、放置建筑时提前计算相邻 1 环，避免 UI 卡顿。
- **可选烘焙**：地图 UI 需要的全星球属性摘要可写入 `.cosmplanet`（`TileAttributeDigest`：生物群系、可建造性、矿床 ID），随现有缓存资产一起生成；未烘焙时按需生成。
- **不缓存到 Actor**：属性缓存属于星球/子系统，不随场景卸载丢失；场景切换后用相同种子重建。
- 并行：属性求值是纯函数，可按 `ParallelFor` 批量预热；单次求值内不得访问 UObject 可变状态。

### 7.5 “共享区块属性”的落地

同一区块内的所有建筑通过 `ACosmConstructionSite::GetTileId()` 取属性，用于：

- 太阳能/风力产出 × 区块可再生潜力；
- 抽水/农业/采矿受生物群系与矿床约束；
- 居住/宜居度需求按 `Habitability` 打折或加价；
- 建造速度受地形（坡度/海拔）修正。

建筑定义只写“需求”和“系数”，不写具体地貌；地块属性变了（例如 Mod 改规则集），建筑行为自动跟随，无需改建筑资产。

P2 落地范围：矿床 `DepositRemaining` 已直接约束开采产出；太阳能/风/水潜力对建筑速率的自动乘算尚未接线，当前由内容在 `ProductionPerSec` 中写定，规则集字段保留给后续内容层使用。

## 8. 区块状态与殖民地

### 8.1 状态结构

```cpp
USTRUCT()
struct FCosmTileState
{
    GENERATED_BODY()

    UPROPERTY() FCosmTileId Id;
    UPROPERTY() FName ColonyId;                 // 空 = 未占领
    UPROPERTY() bool bSurveyed = false;
    UPROPERTY() TMap<FName, double> Inventory;  // 本地库存
    UPROPERTY() TMap<FName, double> DepositRemaining;
    UPROPERTY() TArray<FGuid> Buildings;        // 实例 GUID，顺序即放置顺序
    UPROPERTY() double ClaimedAtUniverseSec = 0.0;
};

USTRUCT()
struct FCosmColony
{
    GENERATED_BODY()

    UPROPERTY() FName ColonyId;
    UPROPERTY() FText DisplayName;
    UPROPERTY() FName BodyName;                 // 稳定天体名，不用 Handle
    UPROPERTY() FGuid CoreBuildingId;
    UPROPERTY() TSet<FCosmTileId> Tiles;
    UPROPERTY() double FoundedAtUniverseSec = 0.0;
};
```

- 每个天体一份 `FCosmBodyColonyState { TMap<FCosmTileId, FCosmTileState> Tiles; TArray<FCosmColony> Colonies; TArray<FCosmRoute> Routes; }`。
- 键用 `FCosmTileId`，不用字符串；UI 名称派生。
- 只有被勘测/占领/有建筑的区块需要状态；其余不物化。

### 8.2 建立与扩张

1. **建立**：飞船着陆后，在目标区块放置 `bFoundsColony=true` 的建筑（起始 Habitat 或专用 `ColonyCore`）。若该区块与已有殖民地相邻，则并入并扩张；否则创建新的 `FCosmColony`、占领区块、初始化库存与矿床剩余。
2. **扩张**：对与已占领区块相邻、且可通过路线回到核心的区块执行 `Claim`；消耗资源并按 `ClaimTimeSec` 推进。无路线或超过 `MaxSupplyHops` 时只能建立“前哨”（`bOutpost=true`，不共享库存）。
3. **自动勘测**：每个殖民地按 `UCosmTileRuleset::SurveyIntervalSec` 自动勘测一块相邻荒野区块（`bSurveyed=true`，不改变归属）。勘测由宇宙时间驱动，在飞行、地图或殖民地视图中都继续推进；它只揭示属性/矿床，不代替 `Claim`。
4. **撤销**：失去核心或最后一个连通区块时殖民地解散；区块变回未占领，库存按规则丢弃/返还（写入事件日志）。
5. **限制**：水域、冰盖、坡度超限的区块可占领但 `BuildableFraction=0`；是否允许占领由规则集 `bAllowClaim` 决定。

### 8.3 模拟归属

- 权威状态在 `UCosmColonySubsystem`（`UTickableWorldSubsystem`）：所有天体、所有殖民地共用一份时钟。
- 每帧从 `UCosmTimeSubsystem` 取宇宙时间差，调用 `AdvanceBackgroundSimulation`：推进每个殖民地的勘测进度；即使玩家在太空、地图或殖民地视图之外，勘测也持续进行。
- 同一 tick 调用 `SimulateEconomy`：按宇宙时间推进建筑生产/消耗、矿床扣减、区块库存和路线输送。工地未完工时不产出；缺料建筑标记 `bStarved` 并跳过生产，补料后自动恢复。
- 经济使用独立单调时钟 `FCosmBodyColonyState::EconomyTimeSec`，使读档、跨场景交接和自动化固定步长都能复现在途货物到达时间。
- 单次 tick 每个殖民地最多勘测 8 块，避免高 warp 下长时间暂停后一次性刷满；未消耗的进度保留到下一 tick。
- 没有加载星球 Actor 的天体只累计模拟时间，不生成区块状态；读档/跨场景恢复后从当前宇宙时间重新计时，避免离线快进。
- 游戏层的地表场景（独立地表兼容路径）通过会话快照携带 `FCosmBodyColonyState`；`CaptureSnapshot` / `RestoreSnapshot` 提供显式的跨场景交接载荷，进入时只读投影，返回时合并，避免两个世界同时写状态。`RestoreSnapshot` 会替换区块状态并清空建筑运行时镜像，场景层需要在投影后重新调用 `RegisterBuilding`。
- 建筑 Actor 只在当前场景生成；离开场景后状态仍在子系统/存档。
- 时间来源：`UCosmTimeSubsystem` 的模拟步（§12），不用帧时间累积，保证 warp 与后台殖民地一致。

## 9. 建筑放置

### 9.1 自由放置流程

```text
玩家瞄准
  → 射线命中（现有 UpdateGhostPlacement）
  → FCosmSurfaceSample（Body + BodyRelative + 地形法线）
  → ColonySubsystem::FindTile(BodyName, Dir)         // O(1) 桶索引
  → 校验链：
      1. 天体可殖民 / 区块存在
      2. 区块已占领且属于当前殖民地（或正在放置 ColonyCore）
      3. 地形类：陆地/海岸；坡度 ≤ Def.MaxSlopeDeg
      4. 占地：建筑足迹全部落在同一区块内（v1）
      5. 占用：区块剩余可建造面积 ≥ FootprintM 面积
      6. 需求：Def.TileRequirements（生物群系标签、温度区间、水/矿/电力）
      7. 间距：与同区块建筑 ≥ Def.MinSpacingM
      8. 成本：库存足够（P2 起）
  → 通过则显示幽灵体与落位预览；失败返回失败码列表给 HUD
```

- 放置点不吸附六边形中心或子网格：位置由玩家射线决定，区块只负责归属、属性和边界。
- 建筑朝向自由（绕地表法线旋转），默认对齐“上=径向”。

### 9.2 贴合地表

- 基座高程：采样足迹四角 + 中心的地形高度，取 `Min` 作为基底，建筑底面下沉 `FoundationDepthM`（默认 0.5 m）。
- 姿态：`Up` 取区块中心径向与命中法线的球面插值；倾斜上限 `Def.MaxSlopeDeg`，超过则拒绝。
- 坡地视觉：可选 `Foundation` 网格（裙边）填缝，纯表现、无碰撞、不改地形。
- 锚点存档：`BodyRelativeM`（双精度米）+ 体相对旋转 + `FCosmTileId`；不使用世界坐标或 Actor 变换作为权威值。
- 浮动原点/场景切换：每帧由游戏层用 body-relative 锚点重建 Actor 变换；`UCosmOriginSubsystem` 更新后同步，和现有建筑/飞船一致。

### 9.3 占地与容量

- `UBuildingDefinition` 新增：

```cpp
UPROPERTY(EditAnywhere) double AreaM2 = 64.0;          // 占地，默认取 FootprintM.XY
UPROPERTY(EditAnywhere) bool bFoundsColony = false;
UPROPERTY(EditAnywhere) bool bRequiresLand = true;
UPROPERTY(EditAnywhere) bool bRequiresCoast = false;
UPROPERTY(EditAnywhere) FName RequiredBiome = "None";
/** P2 port model: output/input rates per resource id. */
UPROPERTY(EditAnywhere) TMap<FName, double> ProductionPerSec;
UPROPERTY(EditAnywhere) TMap<FName, double> ConsumptionPerSec;
/** Storage added to the district for the matching resource ("*" = any). */
UPROPERTY(EditAnywhere) TMap<FName, double> StorageCapacity;
UPROPERTY(EditAnywhere) TMap<FName, double> BuildCost;
```

- 生产/消耗映射就是 P2 的资源端口：正数产出、正数消耗，资源 ID 为稳定内容键；显式的方向/流速 `FCosmResourcePort` 数组留到需要多端口 UI 时再加。
- `BuildCost` 在放置确认时从目标区块库存扣除；首个建站建筑作为殖民地种子不收费。
- 区块占地上限 = `AreaM2 × BuildableFraction × OccupancyRatio`（默认 0.6），防止铺满。
- v1 建筑不得跨区块；跨区块建筑（机场、大坝）后续版本要求所有覆盖区块已占领且属性兼容，单独设计。
- 允许一区块多建筑；不引入“建筑槽位”，避免和自由放置冲突。

### 9.4 连接路线

- 路线在殖民地面板铺设：选中起点区块，依次点选相邻区块，确认后生成 `FCosmRoute`（见 §10）。
- 路线不占建筑占地，**不需要通电、管线或任何前置建筑**；v1 只用它表达“两个区块连通”。
- 相邻区块被占领后自动并入网络；跨越多块的长距离连接才需要玩家手动设计路线。
- 道路/管线/铁路等实体基础设施留到 P4，在同一 `FCosmRoute` 上扩展容量/外观，不新增第二套连接数据。

### 9.5 建筑状态归属与迁移

`ACosmConstructionSite` 是场景中的建筑实例与施工推进者；殖民地子系统持有一份**运行时镜像**用于经济结算：

```cpp
struct FCosmBuildingRuntime
{
    FGuid InstanceId;
    FName DefinitionId;       // 内容目录稳定 ID
    FName BodyName;
    FCosmTileId TileId;
    EConstructionState State = EConstructionState::Ghost;
    double ProgressSec = 0.0;
    bool bStarved = false;    // 上一 tick 缺料，仅运行时
};
```

- 放置确认和读档恢复时调用 `RegisterBuilding`；建造管理器每 tick 把 Actor 的 state/progress 同步进镜像，经济只读取已完工的镜像记录。
- 施工推进仍由 Actor/建造管理器按实时时间负责；镜像不重复推进，避免双倍施工。
- `EConstructionState` 已从 `CosmConstructionSite.h` 移到 `CosmColonyTypes.h`，镜像与规则不依赖 Actor 头文件。
- 后续若要把建筑锚点/进度改为子系统权威，再扩展为持久化 `FCosmBuildingState`；当前存档仍以建筑 Actor 记录为准，读档后重建镜像。

## 10. 区块间连接路线

> 同一星球不要求通电，物资不要求管道/电网前置；玩家只需把区块用路线连起来，系统维护连通并自动输送。
> P2 在同一 `FCosmRoute` 上加入容量、延迟和在途货物；P4 再考虑实体道路/管线外观与逐车模拟。

### 10.1 路线

```cpp
USTRUCT()
struct FCosmRoute
{
    GENERATED_BODY()

    UPROPERTY() FGuid PersistentId;
    UPROPERTY() FCosmTileId From;
    UPROPERTY() FCosmTileId To;
    /** 玩家设计的中间区块（含端点），按行进顺序排列。 */
    UPROPERTY() TArray<FCosmTileId> Path;
    UPROPERTY() bool bEnabled = true;
    /** P2: total cargo units per second shared by all resources. */
    UPROPERTY() double CapacityPerSec = 20.0;
    /** P2: travel time from Path[0] to Path.Last(). */
    UPROPERTY() double LatencySec = 4.0;
};
```

- 路线只能沿相邻区块铺设：`Path[i]` 与 `Path[i+1]` 必须共享一条边，否则拒绝。
- 玩家选中起点区块，依次点选相邻区块到终点；确认后一次性生成 `FCosmRoute`。
- 路线不要求通电，不区分资源类别；P2 增加容量/延迟字段，路线仍是同一套连接数据。
- 路线输送按总容量（单位/秒）和延迟工作：出发时从源区块扣货，到达后进入目标区块库存；目标满仓时货物保持在途，不凭空消失。相邻已占领区块有隐式低速连接，长距离/跨荒野才需要玩家设计路线。
- 重复路线只做去重/合并，不产生平行边。
- 拆除路线或失去中间区块时，路线失效并重算连通分量。

### 10.2 自动连接

- 路线创建后立即把沿途区块并入同一网络；连通查询与 P2 输送结算解耦，网络本身不限制流量。
- 新占领区块若与已有网络邻接，**自动并入最近网络**，不需要再画路线。
- 只有跨未占领区块、或绕过不可占领地形（海洋/冰盖）的长距离连接才需要玩家手动设计路线。
- 网络只回答“是否连通”“到核心的跳数”“连通区块列表”，供 UI、扩张与前哨判定使用。

### 10.3 连通性 API

```cpp
bool AreConnected(FCosmTileId A, FCosmTileId B) const;
int32 GetHopCount(FCosmTileId From, FCosmTileId To) const;
TArray<FCosmTileId> GetNetworkTiles(FCosmTileId Any) const;
```

- 连通性按模拟步增量维护（并查集 + 脏标记），查询不做全图 BFS。
- 合并顺序按 `TileId` 升序，结果确定。
- 跳数以路线边数为准；同一网络内的最短跳数用于 UI 和“补给范围”判定（P1 只显示，不限制生产）。

### 10.4 输送模型（P2）

已实现：

- `FCosmRoute::CapacityPerSec`（总容量，单位/秒）与 `LatencySec`（端点间在途时间）；默认值来自规则集，可随内容调参。
- 相邻已占领区块自动形成隐式连接（`AdjacentTransferPerSec`），玩家路线用于跨荒野/长距离连接；两者都在同一张物流图上。
- 每 tick 先处理在途货物到达，再结算建筑生产/消耗，最后按路线容量把盈余从高库存区块运往低库存区块。
- 源区块保留 `TransportReserveFraction` 的本地库存，避免被完全抽干；目标区块容量满时货物保持在途并在后续 tick 重试。
- 资源类别只做 ID 区分（Power/Water/Air/Metal/...）；目前不引入管道压力、温度或液体相变。
- 实体道路/管线/铁路仍作为 `FCosmRoute` 的容量升级项，不新增第二套连接类型。
- 电力当前作为普通可库存资源参与输送，不额外要求“通电范围”。

### 10.5 事件与可观测性

- 事件：`Cosm.Colony.RouteBuilt`、`Cosm.Colony.RouteRemoved`、`Cosm.Colony.NetworkChanged`。
- 控制台（P1）：`CosmColonyInfo`（指向地块的属性与归属）、`CosmColonyClaim`（把指向地块并入相邻殖民地）；`Q` 打开独立殖民地界面。
- 路线/网络控制台与地图叠加留到后续；当前路线连通由 API、界面与自动化测试覆盖。
- 打开殖民地视图及切换天体都走 `CreateColonyView`。它把浮动原点焦点交给新相机，恢复 rebase，同步建筑并允许目标天体加载 PQS。近景以当前区块内同天体的建筑为中心，没有实体时使用地块中心。相机保存天体本地方向，每帧转为世界坐标，用地表法线确定画面上方。地块点选和放置先将点选方向从世界系转回天体本地，提交的建筑锚点以天体本地米为单位。
- 地块层改为**整星球一次构建的 ProceduralMesh**（约 122k 个贴地线带四边形、单 draw call）；相机旋转/缩放不再重建整张网格，只在缩放档位跨越时更新线宽，claimed/surveyed/route 状态另用小型状态网格按需重建。相比逐帧 debug 线，消除了拖影、覆盖完整球面，并显著降低每帧开销。
- 系统地图叠加（P3）：`M` 打开 3D 系统地图后，有殖民地的天体绘制绿色占领环与 `COLONY nD / nC` 标签，并显示勘测数/路线数；焦点信息面板增加殖民地摘要。地图 HUD 还按实际地表方向绘制功能建筑图标（随星球缩放、背面遮挡隐藏），点击图标直接打开对应区块近景；地图层同时绘制信号链路。点击天体菜单可显示殖民地统计并直接 `OPEN COLONY VIEW`（先关闭地图，再进入该天体的独立殖民地视图）。

### 10.6 Q 管理操作与验证

从飞行、地表、系统地图或机库按 `Q` 打开管理视图。地图和机库会先退出当前模式。已有基地默认进入约 1.6 km 的近景。按住左侧选定的 `LOOK LMB` 或 `LOOK RMB` 旋转，滚轮缩放。近景按 `Q` 或点 `BACK TO TILES` 返回整星球，再按 `Q` 关闭。地块单击只改变选择，点 `AIM AT COLONY` 才进入所选区块近景。左侧 `PLANETS` 切换天体。

| 右侧页签 | 操作和读数 |
|---|---|
| `Overview` 文明总览 | 工业生涯默认页。查看常住与在途人口、任务、重点项目专仓和各区块告警。点区块名切换到当地详情。点 `Trace` 追踪项目缺料，`Open VAB` 返回机库。取消项目需要再点一次确认。 |
| `Economy` 经济 | 选择商品，查看库存、可用、预留、地表与跨星在途、项目专仓、每秒需求和实耗。点 `Trace sources` 展开本地生产者、消费者和投入项，再点原料追到其他区块。只有实耗高于实际产出时显示按当前可用库存估算的续航。 |
| `Colony` 殖民地 | 沙盒默认页。查看地形、勘测结果和建筑。工业生涯可调定位、增长、迁入、储备、教育和四类委托。岗位可逐栋锁定或用 `Cap −`、`Cap +` 调整上限，`Manage` 进入对应产业。近景在 `BUILD · DISTRICT` 选建筑，移动预览，左键确认，`Esc` 优先取消预览。原有 11 种建筑保留，工业基地另有住宅、农业、空气循环、稀有矿、精密工厂、推进剂和消费品。 |
| `Transport` 运输 | 选择实物商品，按殖民地设单品策略、按区块设储备底线。地表 `Route mode` 从已归属区块起步，逐格选择相邻地块后点 `Confirm route`。区域班次和跨星实飞验证分别见下文。 |

**图层**　近景点图层按钮会退出近景。五种图层复用同一六边形网格，选中区块有橙色描边。`Nature` 看自然地表，`District` 用绿色和青色区分归属与已勘测荒野，`Ore` 只在允许查看矿藏的地块绘制紫色稀有矿、铜色金属或蓝色水源，多矿共存时以区块详情为准。`Flow` 与经济页共用所选单品，红色表示未满足需求或项目缺口，琥珀色表示净消耗，绿色表示有可用库存。`Links` 显示青色地表路线、紫色货运端点及红色受阻区域发运点。

**批量操作**　在 `Economy` 选择行业，核对新建报价和工期。点 `Build in H…` 提交区块建设，或按天体、区块和建筑短编号勾选现有设施。可一次调整优先级、扩建一级或批准同一生产方式。列表会列出各地的扩建预检、岗位、技术岗、用电差额和当前限制。需要自动化科技时显示全文明累计科研产出和缺口。满员配方仅表示理论速率。每栋独立提交并返回结果，前一栋成功后可能耗用下一栋需要的材料。手动地表放置与工业建设都按 `IndustryCost` 报价，预制套件保留原部署路径。

**区域运输**　选择来源区块及货物，点 `New lane` 旁标明的目的地。首批金属按任务相同参数建线，每批 20、航程 10 秒、发运间隔 20 秒、线路额外保留量 0。点 `Send batch` 手动发运，完成卸货后才能启用 `Enable automatic`。单人前哨的预排岗位可在发运时借调操作员 1 秒，暂停其原工作。检查线路和当地货运委托两个开关，关委托不会召回已发出的货物。

**地月供货核对**　从 `B` 指定的装配开始，在 `Overview` 点缺料的 `Trace PrecisionParts`，展开投入项后点 `Trace RareMinerals`。比较各区块的可用量、可出口量和货站岗位。点 Dustmoon 的区块，再进 `View transport`。在 `NEXT PHYSICAL FLIGHT` 选择实飞装货量并点 `Request`，机库中检查航向和实际载荷。实飞交付验证单程能力，反向需要另飞。已有验证方案可点 `Dispatch` 手动派出，或点 `Use design` 选用该方案，并在出发地开启相应货运、迁移委托。改选方案只影响后续班次。核对班次编号、在途乘客、剩余货物、卸货记录与发射区项目专仓。母星经济页选择稀有矿物或精密部件，可以区分月球原料余量、已加工部件和项目内使用月球原料的精密部件，随后回机库发射。

**等待与兼容**　`Overview` 的 `WATCH` 按施工、到货和窗口三类分别列出最近事件，其余数量合并。点时间按钮请求等待，或在详情和运输页选择具体工程、批次或窗口。备料与研究按生涯阶段提供独立等待。若原船已有选中的未来机动节点，可点总览中的返回飞行按钮，恢复原船控制后由飞控检查并发起机动等待。等待由游戏层通过宇宙时钟提交，受飞行安全限制。关掉普通提醒不影响维生告警、实际生产和已提交班次。`FCosmCareerState.IndustrialNoticeMask` 低三位依次对应三类提醒，旧存档缺字段时默认全部开启。页签、图层和批选列表只在本次界面有效。

[管理界面](../Source/CosmFoundry/Private/CosmColonyManagement.cpp) 从经济和运输子系统读取快照，提交操作后重新查询。关闭 Q 后由原子系统继续结算。[ManagementReadout](../Source/CosmFoundry/Private/Tests/CosmColonyManagementTests.cpp) 覆盖实耗与需求、续航、项目缺口和订阅存取。[ColonyManagementFlow](../Source/CosmFoundry/Private/Tests/CosmColonyManagementFlowTest.cpp) 通过 Slate 控件验证从机库设项目到 Q 追溯、切换天体及返回机库。此测试使用本地供货后的阶段夹具，手工检查仍需按上面地月路径核对实际库存及到达时间，另按[玩法基线](../Tests/Stage0Baseline.md)检查沙盒视图、地表放置与路线。

## 11. 跨星球复用

| 差异点 | 承载位置 | 代码是否分支 |
|---|---|---|
| 半径/频率/跨度 | `UPlanetDefinition::ColonyTileSpanM` | 否 |
| 海洋/大气/冰盖 | `UPlanetDefinition`（`bHasOcean`、`SurfaceProfile`、气候） | 否 |
| 生物群系 | `UPlanetDefinition::Biomes` + `UBiomeDefinition` | 否 |
| 资源丰度 | `UBiomeDefinition::ResourceAbundance` + 规则集 | 否 |
| 可殖民性 | `UPlanetDefinition::bColonizable` | 否 |
| 殖民地规则 | `UCosmTileRuleset` 资产 | 否 |
| 星系/天体配置 | `Config/CosmSystem.json` + 内容包 | 否 |

- 新增星球 = 新 `UPlanetDefinition` + 生物群系资产 + 规则集（可复用默认）；不改 `CosmColony` 代码。
- 多天体同时存在：按 `BodyName` 分区状态；地图/HUD 通过 `FCosmBodyHandle` 查询，不假设“当前星球”。
- 无地表天体（气态巨行星/恒星）：`bColonizable=false`，子系统跳过网格与属性生成。

### 玩法闭环：发射、星际航行与殖民地

三条系统共用同一套坐标、区块 ID 与内容目录，避免做成互不相干的子系统：

1. **轨道侦察 → 选址**：`M` 地图/轨道视角叠加区块属性（生物群系、可建造性、矿床），玩家据此选着陆区；`FCosmSurfaceLandmark` 把着陆点映射到 `FCosmTileId`。
2. **着陆 → 建站**：飞船着陆在区块内，放置 `ColonyCore` 即建立殖民地；发射台/机库作为建筑放在同一区块，复用飞船现有的 body-relative 锚点与存档。
3. **殖民地 → 支撑发射**：矿场/精炼/推进剂生产进入区块库存；VAB 建造成本与火箭加注从殖民地库存扣除（P2）。没有本地燃料就只能携带回程燃料，形成“先建站、再远航”的约束。
4. **星际航行 → 前哨**：跨 SOI 转移要求目标天体有前哨或足够的生命维持/燃料；前哨用 `FCosmRoute` 连回着陆场，跳数决定补给效率（P2）。
5. **回流**：飞船带回的样本可解锁新区块勘测或规则集（P3 内容扩展），让探索反哺殖民地。

P0 只实现第 1 步所需的“任意方向 → 区块属性”；着陆点注册、建造与补给在 P1/P2 接线。

## 12. 运行时数据流

### 12.1 每帧（游戏层）

```text
PlayerController 瞄准 → BuildManager.UpdateGhostPlacement
  → ColonySubsystem.FindTile / ValidatePlacement（纯查询，O(1)）
  → 幽灵体变换（body-relative 锚点 → 世界变换）
OriginSubsystem 更新 → 游戏层同步殖民地 Actor / 覆盖层
```

### 12.2 每模拟步（`UCosmTimeSubsystem` 发布）

```text
UCosmTimeSubsystem 宇宙时间差
  → ColonySubsystem.AdvanceBackgroundSimulation(Delta)
      → 自动勘测相邻荒野
  → ColonySubsystem.SimulateEconomy(Delta)
      → 在途货物到达 → 建筑生产/消耗/矿床扣减 → 相邻/路线输送
  → 存档子系统按需采集快照
```

- 关闭/后台：只推进已占领区块的聚合模拟；不生成 Actor、不计算属性缓存。
- warp：以宇宙时间步长结算，生产/输送按 `dt` 累计；与飞船 rails 一致。
- 经济结算按 GUID / 区块 ID / 资源 ID 排序，保证同一输入下顺序确定。

### 12.3 场景交接

- 太空世界 ↔ 独立地表场景：会话快照新增 `FCosmBodyColonyState`（§13），进入场景后按快照只读投影；返回时以太空世界为准合并。
- EVA/着陆：不改变区块归属；`FCosmSurfaceSample` 已带 `Body` 与体相对坐标，直接用于查块。
- 读档：先建网格与规则集，再恢复区块状态；建筑按 `TileId` + 锚点重建。

## 13. 存档（schema 5）

### 13.1 新增结构

```cpp
USTRUCT()
struct FCosmTileSave
{
    GENERATED_BODY()

    UPROPERTY() FCosmTileId Id;
    UPROPERTY() FVector CenterDir = FVector(0, 0, 1);  // 校验/重映射
    UPROPERTY() FName ColonyId;
    UPROPERTY() bool bSurveyed = false;
    UPROPERTY() bool bDepositsInitialized = false;
    UPROPERTY() TMap<FName, double> Inventory;
    UPROPERTY() TMap<FName, double> DepositRemaining;
    UPROPERTY() double ClaimedAtUniverseSec = 0.0;
};

USTRUCT()
struct FCosmColonySave
{
    GENERATED_BODY()

    UPROPERTY() FName BodyName;
    UPROPERTY() int32 PlanetSeed = 0;
    UPROPERTY() int32 TileGeneratorVersion = 0;
    UPROPERTY() FName RulesetId;
    UPROPERTY() TArray<FCosmTileSave> Tiles;
    UPROPERTY() TArray<FCosmRoute> Routes;       // + CapacityPerSec / LatencySec
    UPROPERTY() TArray<FCosmShipment> Shipments; // 在途货物，防止读档复制
    /** P3: universe-time-driven auto survey progress and elapsed simulation. */
    UPROPERTY() double SimulatedUniverseSec = 0.0;
    /** P2: monotonic logistics clock used for shipment arrivals. */
    UPROPERTY() double EconomyTimeSec = 0.0;
};
```

- `FCosmBuildingSave` 增加 `FCosmTileId TileId`（旧档按锚点方向补齐）。
- 世界存档 `Header.SchemaVersion = 5`；读取兼容 1–4。
- 不存区块属性（可重算）；只存生成参数与可变状态。
- 写档顺序：先序列化到同目录临时文件，成功后替换目标槽（沿用现有机制）。

### 13.2 校验与迁移

1. 读档 → 解析 `BodyName` → 找到 `UPlanetDefinition`。
2. 比对 `PlanetSeed`、`TileGeneratorVersion`、`RulesetId`：
   - 完全一致：直接用 `TileId`。
   - 频率/版本不一致：用 `CenterDir` 调 `FindCellAtDir` 重映射；失败则丢弃该区块并记录诊断（保留其余殖民地）。
   - 规则集缺失：回退默认规则集并记录诊断。
3. schema 4 建筑：无 `TileId` 时用建筑锚点方向查块；查不到则保留建筑但不参与殖民地经济，标记 `bLegacyOrphan`。
4. 区块属性不被存档覆盖；读档后属性可能因规则集变化而不同，需在 UI 提示“地块数据已更新”。

### 13.3 与现有存档的边界

- VAB 配方（schema 1）不受影响。
- 飞船/建筑锚点、内容包版本校验沿用现有流程。
- 新增 `RequiredPackages` 收集：规则集所属包、资源定义所属包、建筑包。

## 14. 性能预算

| 项 | 预算 | 说明 |
|---|---|---|
| 单天体网格构建（F=64） | ≤ 100 ms | 现有 `BuildHex` 同量级；结果可烘焙复用。 |
| 区块属性单次求值 | ≤ 20 µs | 7 次高度采样 + 1 次气候 + 规则链。 |
| 区块查询 | ≤ 1 µs | 方向桶索引（见下），非 O(N) 扫描。 |
| 每模拟步殖民地结算 | ≤ 0.3 ms / 2k 区块 | 只遍历活动区块与路线。 |
| 覆盖层 | ≤ 2k 六边形实例 | 只画焦点附近；远处用地图/球壳。 |
| 存档增量 | ≤ 50 KB / 100 区块 | 只有状态，无属性。 |

方向桶索引：把单位球按立方体面 + 32×32 网格分桶，桶内保存候选 `CellIndex`；`FindCellAtDir` 先取桶再取最近中心，避免现有 `FindHexCellIndexAtDir` 的 O(N) 全表扫描。网格构建时一次性建立，内存 `O(N)` 整数。

## 15. 边界条件与失败模式

| 场景 | 处理 |
|---|---|
| 海洋/冰盖区块 | 可存在属性与矿床，`BuildableFraction=0`；建筑拒绝并给出失败码。 |
| 5 边形单元 | 角点数组长度 5；面积/邻接按实际多边形计算，无特例逻辑。 |
| 区块边界上的建筑 | 足迹任一角点落在相邻区块 → 拒绝（v1）；提示“跨越区块”。 |
| 极区/高纬 | 气候与太阳能按纬度衰减；无网格奇异。 |
| 星球种子/规则集变更 | 用 `CenterDir` 重映射；无法映射的区块丢弃并诊断，不崩档。 |
| Mod 缺失 | 资源/建筑/规则集缺失 → 保留引用占位或丢弃对应实体，读档不失败。 |
| 时间加速 | 固定模拟步 + dt 上限（如 1 s），生产/消耗按宇宙时间累计，不按帧。 |
| 场景切换/读档 | 以 `BodyName + TileId + CenterDir` 重建；Actor 变换由锚点派生。 |
| 浮动原点 rebase | 所有殖民地位姿用体相对双精度；Actor 每帧重建，禁止缓存世界坐标。 |
| 无地表天体 | `bColonizable=false`，不建网格，不参与存档。 |
| 未占领区块被建筑引用 | 读档时标记 orphan；建筑保留但不产耗。 |
| 拆除核心 | 殖民地解散规则见 §8.2；事件通知 UI。 |
| 数值溢出/负库存 | 每步 clamp + 守恒断言；失败写日志并跳过该资源。 |

## 16. 验证方式

### 16.1 自动化

| 测试 | 断言 |
|---|---|
| `CosmFoundry.Colony.HexGrid.Stability` | 同 `Frequency` 两次构建：单元数、中心、角点、邻接完全一致。 |
| `CosmFoundry.Colony.HexGrid.Neighbors` | 邻接对称；12 个五边形；邻接数与角点数一致。 |
| `CosmFoundry.Colony.HexGrid.Lookup` | 随机方向查块，`FindCellAtDir(center)==index`；角点方向查回自身或相邻。 |
| `CosmFoundry.Colony.TileAttributes.Deterministic` | 同种子/规则集两次求值逐字段相等。 |
| `CosmFoundry.Colony.TileAttributes.Biome` | 区块 `BiomeId` 等于 `SelectBiome` 在中心气候下的结果。 |
| `CosmFoundry.Colony.TerrainReadOnly` | 殖民地初始化前后对 1,000 个方向采样高度，哈希一致。 |
| `CosmFoundry.Colony.Placement.Containment` | 足迹跨区块被拒绝；区块内任意点可放置。 |
| `CosmFoundry.Colony.Placement.Slope` | 超过 `MaxSlopeDeg` 拒绝；边界值稳定。 |
| `CosmFoundry.Colony.Route.Adjacency` | 非相邻路径被拒绝；合法路径生成路线。 |
| `CosmFoundry.Colony.Route.Connectivity` | 自动并入最近网络；跳数正确；合并顺序不影响结果。 |
| `CosmFoundry.Colony.Route.Determinism` | 打乱路线创建顺序，网络成员与跳数一致。 |
| `CosmFoundry.Colony.RulesetRegistry` | Mod 规则集注册/替换、按 ID 解析、未知 ID 回退默认。 |
| `CosmFoundry.Colony.BackgroundSurvey` | 自动勘测相邻荒野、不改变归属、快照恢复勘测与模拟时间。 |
| `CosmFoundry.Colony.Economy.Production` | 生产/消耗/矿床、建造扣费、库存快照、注册顺序确定性。 |
| `CosmFoundry.Colony.Economy.Starvation` | 缺料停机、补料恢复、缺料时不产出。 |
| `CosmFoundry.Colony.Logistics.CapacityLatency` | 路线容量限流、在途延迟、到达后入库、守恒。 |
| `CosmFoundry.Colony.Save.Schema5RoundTrip` | 区块、路线、库存、TileId 完整恢复。 |
| `CosmFoundry.Colony.Save.Schema4Migration` | 旧档建筑按锚点补 TileId；无区块状态时不报错。 |

### 16.2 手工验收

1. 以 `-CosmStartBody=Foundry-1 -CosmStartAlt=120` 启动，着陆。
2. 按 `Q` 进入独立 3D 殖民地视图：相机围绕真实星球运行，地块/路线绘制在该视图内，不叠加到飞行画面；确认属性面板、殖民地和路线显示。
3. `CosmColonyInfo`：核对生物群系、温度、可建造性、矿床与界面面板一致。
4. 放置 `ColonyCore` → 占领区块；向相邻区块扩张；确认未占领区块不可放置。
5. 放置 Habitat + Solar + Water Extractor：确认消耗/产出/库存变化，矿床在开采时扣减；缺料时 HUD/面板显示 starved。
6. 在界面中选择地块 `CLAIM TILE`，再用 `ROUTE MODE` 设计一条跨荒野路线。
7. 存档 → 重启 → 读档：区块归属、库存、建筑、路线恢复。
8. 飞到 Dustmoon 重复 4–7：同一套流程无需改代码。
9. 回归：不启动殖民地时，PQS/飞行/存档基线场景逐项通过。

## 17. 实施阶段

### P0 · 网格与属性（可独立验证）

- `CosmPlanetary`：新增 `CosmHexGrid.h/.cpp`，把 `BuildGeodesicDual` 提升为公共实现；`UCosmGlobalSurfaceMap` 改为复用。
- `CosmPlanetary`：新增 `FCosmTileTerrainSample` 与 `SampleTileTerrain`（高度/坡度/水陆/气候/生物群系）。
- `CosmColony`：新增 `CosmTileTypes.h`（`FCosmTileId`、`FCosmTileAttributes`、`FCosmResourceDeposit`）、`UCosmTileRuleset`、默认规则集；新增 `UCosmColonySubsystem` 的网格/属性缓存与 `FindTile`。
- 测试：HexGrid 3 项、Attributes 2 项、TerrainReadOnly。
- 退出条件：任意星球可查询任意区块属性；地形采样哈希不变。

### P1 · 状态、放置与存档

- `CosmColony`：`FCosmTileState`/`FCosmColony`、占领/扩张、`ColonyCore`、放置校验链、占用预算、`FCosmRoute` 与并查集。
- 游戏层：覆盖层、HUD、控制台、`UCosmBuildManager` 接入；存档 schema 5 + schema 4 迁移。
- 测试：Placement 2 项、Route 3 项、Save 2 项。
- 退出条件：单星球完整“着陆→建核心→扩张→放置→存读档”闭环。

### P2 · 输送与资源流

- `CosmColony`：区块库存、建筑生产/消耗/存储、矿床扣减、路线容量/延迟/在途货物、施工成本、HUD 库存与缺料状态。
- 测试：生产/消耗/确定性、缺料恢复、路线容量/延迟/守恒。
- 退出条件：两区块间资源可输送，缺料可观察，守恒与确定性通过。

**当前落地（2026-12-07）**：

- 建筑运行时镜像 `FCosmBuildingRuntime` 由建造管理器和读档注册；未完工建筑不产出，完工后自动接入。
- 库存内容：Habitat、Solar、WaterExtractor、MetalMine、ConcretePlant、CommandCenter、Mine、ResearchLab、ProductionZone、TransportLauncher、LaunchPad、Hangar、RadarStation；可通过控制台 `CosmPlaceBuilding <Id>` 放置。
 - 演示城：`CosmColonyShowcase`（或 `F7`）在当前火箭/EVA 位置或 VAB 当前发射场生成**一个混合功能区块**，把指挥中心、雷达站、矿机、运输仓发射器、生产区、机库、研究所、发射场共 8 座建筑以 3×3 紧凑布局直接摆在地表；同一区块内可放多座建筑，受区块可建面积限制。命令不切换视角，按 `Q` 才进入殖民地视图；因此在发射/EVA 时能直接看到建筑实体和位置。
- `SimulateEconomy` 按宇宙时间结算：在途到达 → 生产/消耗 → 矿床扣减 → 邻接/路线输送；缺料建筑标记 starved。
- `FCosmRoute` 增加 `CapacityPerSec` / `LatencySec`，在途货物保存在 `FCosmBodyColonyState::Shipments`。
- 区块库存、在途货物、经济时钟随 schema 5 保存；`UCosmSaveGame` 无需升版本（新增字段向后兼容）。
- 独立殖民地面板显示选中区块库存/容量、网络总库存、缺料数、在途量、路线容量/延迟。

### P3 · 内容化与跨星球

- 规则集资产（Foundry-1/Ceria/Dustmoon/Ember/Vesper）、Mod 注册入口、地图叠加、后台模拟、跨场景快照。
- 手工基线加入 `Tests/Stage0Baseline.md`；文档与模块 STATUS 更新。
- 退出条件：两颗星球复用同一流程；不启动殖民地时基线无回归。

**当前落地（2026-12-07）**：

- `UCosmTileRulesetRegistry` + Asset Registry 扫描 + 运行时 `RegisterRuleset`；JSON 每星球规则集/跨度/可殖民性。
- 后台模拟：宇宙时间驱动的相邻区块自动勘测；`FCosmColonySummary` 供地图/面板读取。
- 系统地图：殖民地环/标签、焦点面板摘要、天体菜单 `OPEN COLONY VIEW`。
- 跨场景交接：`FCosmColonySnapshot` + `CaptureSnapshot` / `RestoreSnapshot`。
- 规则集资产路径与 stock 回退见 §7.3；实际资产由内容包提供，仓库不包含二进制 `.uasset`。

## 18. 待确认决策

| 议题 | 建议 | 备选 |
|---|---|---|
| 区块跨度 | 默认 38 km（约 40k 块/2000 km 星球） | 8–15 km 更细，但单元数升至 25–90 万，属性烘焙成本显著上升。 |
| 区块属性是否烘焙 | 惰性 + 可选烘焙 | 全量烘焙会拖慢启动。 |
| 占领后路线 | 相邻已占领区块自动并入网络；长距离路线手动设计；无通电要求 | 全部手动铺路，前期节奏更慢。 |
| 建筑跨区块 | v1 禁止 | 允许跨块会引入多归属与存档复杂度。 |
| 规则集位置 | 每星球软引用 + 默认回退 | 全局单规则集，难以做星球差异。 |
| 存档版本 | 直接升 schema 5 | 延后合并会让迁移更复杂。 |

## 19. 变更记录

| 日期 | 变更 |
|---|---|
| 2026-12-07 | 建立殖民地区块架构设计：测地六边形网格、属性派生、自由放置、区块物流、schema 5。 |
| 2026-12-07 | 简化区间连接：同星球无通电要求，路线只维护连通与跳数，输送模拟推迟到 P2；补充发射/航行/殖民地玩法闭环。 |
| 2026-12-07 | P3 内容化：`UCosmTileRulesetRegistry`（Asset Registry + Mod 运行时注册）、每星球规则集/跨度/可殖民性、系统地图殖民地标记与摘要、宇宙时间驱动的后台勘测、`FCosmColonySnapshot` 跨场景快照。 |
| 2026-12-07 | P2 输送与资源流：建筑生产/消耗/存储、区块库存、矿床扣减、施工成本、相邻自动输送、路线容量/延迟/在途货物、缺料停机与 HUD/面板。 |
| 2026-12-07 | 殖民地视图重构：整星球 ProceduralMesh 网格（覆盖全球、单 draw call、无拖影）、球心轨道相机（自由 yaw/pitch、完整星球默认视角）、移除聚焦殖民地、灵敏度 45% 且随缩放 0.12–2.5 倍、飞行/机库/殖民地三处 LMB/RMB look 选项、单区块 8 建筑混合功能演示城与 F7、选中区块 `AIM AT COLONY` 对准建筑中心。 |

## 20. 实施状态（P0/P1，2026-12-07）

| 项 | 状态 |
|---|---|
| `UCosmHexGrid`（对偶生成、邻接、方向查询、面积/跨度） | 完成 |
| `UCosmGlobalSurfaceMap` 复用同一网格 | 完成 |
| 网格频率由 `UPlanetDefinition::ColonyTileSpanM` 推导 | 完成 |
| `FCosmTileTerrainSample` / `CosmSampleTileTerrain`（只读采样） | 完成 |
| `FCosmTileId` / `FCosmTileAttributes` / `UCosmTileRuleset` | 完成 |
| `UCosmColonySubsystem`（网格缓存、属性缓存、方向查块） | 完成 |
| 地块状态、殖民地、建造登记（P1） | 完成 |
| 自由放置校验：区块归属/坡地/足迹/占地/生物群系（P1） | 完成 |
| 相邻扩张与 `FCosmRoute` 连通、跳数（P1） | 完成 |
| 存档 schema 5 + schema 4 迁移（P1） | 完成 |
| 独立殖民地界面（Q，3D 星球 + 世界空间地块/属性/占领/路线） | 完成 |
| 地块表现升级：整星球 ProceduralMesh 线带 + 状态网格 + 球心轨道相机 | 完成 |
| P3 规则集变体（default/earthlike/airless/frozen/volcanic）与按星球选择 | 完成 |
| P3 Mod 规则集注册（Asset Registry + 运行时注册/替换） | 完成 |
| P3 每星球 `colonyRuleset` / `colonyTileSpan` / `colonizable` 内容声明 | 完成 |
| P3 系统地图殖民地标记、摘要与打开殖民地视图 | 完成 |
| P3 后台模拟（宇宙时间驱动自动勘测） | 完成 |
| P3 跨场景殖民地快照（`FCosmColonySnapshot`） | 完成 |
| `CosmColonyInfo` / `CosmColonyClaim` 控制台（P1） | 完成 |
| P2 区块库存、建筑生产/消耗/存储与矿床扣减 | 完成 |
| P2 路线容量/延迟、在途货物、相邻自动输送与守恒 | 完成 |
| P2 施工成本、缺料停机/恢复、HUD 与殖民地面板库存 | 完成 |
| 覆盖层 / 地图叠加 UI | 完成（系统地图 + 独立殖民地视图） |

测试：`CosmFoundry.Colony.*` 15 项、完整玩法基线 17 项（含独立殖民地界面、schema 5 殖民地往返、星球规则集变体、Mod 规则集注册、后台勘测/快照、P2 生产/缺料/物流），全部通过（2026-12-07）。

注意：地图频率现在由 `ColonyTileSpanM` 推导（Foundry-1 仍为 64），旧的 `*_hex16.cosmplanet` 缓存不再命中，首次启动会按新频率重建；这是地图与殖民地共用单元 ID 的前提。