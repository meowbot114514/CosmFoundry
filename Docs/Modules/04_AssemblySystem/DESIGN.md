# 04 · Assembly System — 技术设计

> 状态：Beta  
> 关键代码：  
> `Source/CosmFoundry/Private/CosmVabSubsystem.cpp`  
> `Source/CosmFoundry/Public/CosmVabTypes.h`  
> `Plugins/CosmVessel/Source/CosmVessel/Private/CosmVesselAssembler.cpp`

## 1. 编辑图

```text
FCosmVabPart
  ├── PartId / Part
  ├── Transform (craft-local, cm)
  ├── Stage
  ├── Parent (index) / ParentAttach (Root/Top/Bottom/Radial)
  └── SymmetryGroup / SymmetryIndex / SymmetryCount
```

- 根件 `Parent = INDEX_NONE`。
- 挂点占用由 `IsNodeOccupied(ParentIndex, Side)` 检查。
- 对称副本共享 `SymmetryGroup`，但有独立索引。
- 选中/悬停/拖拽只影响 UI 状态，提交时才改图。

## 2. 编辑操作

| 操作 | 入口 | 说明 |
|---|---|---|
| 放置 | `AttachPending` / `AttachToPart` | 按当前选中件和挂点生成变换 |
| 删除 | `DeleteSelected` | 删除子树或单件（当前按实现） |
| 复制 | `DuplicateSelected` | 复制变换/父子/对称 |
| 旋转 | `RotateSelected` | Yaw/朝向切换 |
| 对称 | `SetSymmetry(1..8)` | 新放置件按均布角生成副本 |
| 分级 | `AutoStage` / `MoveSelectedStage` | 按分离器/引擎/油箱 |
| 撤销 | `Undo` / `Redo` | 整个 `Parts` 数组快照 |

## 3. 统计

`BuildDefinition` → `UVesselDefinition` → `CosmVesselAssembler::ComputeStats`：

```text
StageFuelCapacityKg[stage]
StageDryMassKg[stage]
StageThrustN[stage]
StageIspSec[stage]
WetMassKg / MaxThrustN / IspSec / LaunchTWR / DeltaVMps
WingAreaM2 / LiftCoefficient
```

统计只在图变更后重算，VAB 与飞行共享同一结构。

## 4. 验证

`RecomputeStats` 末尾填充：

- 错误：空 craft、无效父节点、无指令舱、无引擎、级数/零件数超限。
- 警告：多级无分离器、单级无分离、无降落伞等。

`StartLaunch` 在 `ValidationErrors` 非空时拒绝。

## 5. craft JSON

文件：

```text
Saved/Crafts/<name>.json  （路径由 CraftFilePath 决定）
```

结构（示意）：

```json
{
  "format": "cosmfoundry.vab.craft",
  "schema": 1,
  "game_version": "0.1.0",
  "name": "Foundry Launch Vehicle",
  "parts": [
    {
      "part_id": "pod_mk1",
      "transform": { "location": [0,0,0], "rotation": [0,0,0,1], "scale": [1,1,1] },
      "stage": 0,
      "parent": -1,
      "parent_attach": "Root",
      "symmetry_group": -1,
      "symmetry_index": 0,
      "symmetry_count": 1
    }
  ]
}
```

加载：

- `schema > 1`：拒绝并提示版本过新。
- `format` 不匹配：拒绝。
- 旧文件缺少 `format`/`schema`：按 schema 1 兼容。
- `part_id` 无法解析：跳过；全部无效则拒绝。
- 新增可选字段不升 schema；删除/改语义必须升 schema。

详见 `Docs/SAVE_AND_CRAFT_FORMATS.md`。

## 6. 发射

`StartLaunch` 有两种路径：

1. **结构化配方**：`FCosmVabConfig` → `CreateConfiguredRocket` / `CreateCatalogRocket`。
2. **可编辑图**：`BuildDefinition` → `AVessel::ApplyCraftDefinition`。

发射时写入：

- 轨道/地面初始状态。
- `CurrentStage` / 各级燃料。
- 站点方向/姿态。
- 会话 handoff（地表 ↔ 太空）。

## 7. 分离与分级

`AVessel::InputStage`：

- 递增 `CurrentStage`。
- 丢弃低于当前 stage 的零件网格/推力/质量。
- 根据分离器生成 `ACosmDebris`（简化刚体/轨道）。

当前缺口：

- 分离拓扑不是显式图；按 stage 整体丢弃。
- 没有径向分离器/子级独立飞行器。
- 物理接头强度只在气动载荷中近似，不是约束求解。

## 8. 失败模式

| 失败 | 现象 | 当前处理 | 后续 |
|---|---|---|---|
| 非法父节点 | 预览悬空/统计错误 | 验证错误 | 编辑时阻止 |
| 挂点重复 | 零件重叠 | `IsNodeOccupied` | 明确提示 |
| craft schema 过新 | 加载失败 | 拒绝并提示 | 迁移框架 |
| 发射时无地面高度 | 穿地/悬空 | PQS 高度 + 站点变换 | 统一 PQS 着陆 |
| 分离产生重叠 | debris 穿插 | 简化 | 分离冲量/父子轨道 |

## 9. 验证方式

- 构建：`Scripts/Build/Build.ps1`
- 手工：VAB 放置/对称/分级/保存/加载/发射。
- 自动化建议：
  - `CosmFoundry.Assembly.AttachGraph`
  - `CosmFoundry.Assembly.Symmetry`
  - `CosmFoundry.Assembly.AutoStage`
  - `CosmFoundry.Assembly.CraftSchema`
  - `CosmFoundry.Assembly.StatsMatchFlight`
