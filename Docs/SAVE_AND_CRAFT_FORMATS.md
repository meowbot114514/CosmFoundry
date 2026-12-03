# 存档与飞船配方格式

> 状态：VAB craft 格式已实现；全局存档 schema 2（多飞行器）已实现。
> 原则：格式一旦发布只增不改；删除/重命名字段必须走 schema 版本升级和迁移。

## 1. VAB craft JSON（已实现）

位置：

```text
Saved/Crafts/<sanitized-craft-name>.json
```

当前 schema：**1**  
`format`：`cosmfoundry.vab.craft`

### 顶层字段

| 字段 | 类型 | 说明 |
|---|---|---|
| `format` | string | 固定 `cosmfoundry.vab.craft`；缺失视为旧文件 |
| `schema` | int | 格式版本；当前 1；大于当前版本拒绝加载 |
| `game_version` | string | 写入时的项目版本，仅诊断用，不参与兼容判断 |
| `name` | string | 飞船名 |
| `parts` | array | 部件实例数组 |

### 部件字段

| 字段 | 类型 | 单位/说明 |
|---|---|---|
| `part_id` | string | `UPartDefinition::PartId`，通过目录解析 |
| `stage` | int | 分级编号，0 = 最先分离 |
| `parent` | int | 父部件索引，-1 = 根 |
| `attach` | int | `ECosmVabAttach`：Root/Top/Bottom/Radial |
| `sym_group` | int | 对称组，-1 = 无 |
| `sym_index` | int | 对称组内序号 |
| `sym_count` | int | 对称数量，>=1 |
| `loc_m` | [x,y,z] | 飞船局部坐标，**米** |
| `rot_deg` | [pitch,yaw,roll] | 角度 |
| `scale_m` | [x,y,z] | 网格缩放 |

### 加载规则

1. JSON 解析失败：拒绝。
2. `schema > 1`：拒绝并提示“新于当前构建”。
3. `format` 存在且不匹配：拒绝。
4. `parts` 缺失/为空：拒绝。
5. `part_id` 无法解析或挂载链无效：报告原因，保留当前配方。
6. 缺省字段使用默认值；新增可选字段必须可缺省。
7. `stage` 当前 clamp 到 0..7；扩展前先升 schema。

### 兼容策略

- **新增可选字段**：不升 schema，旧文件仍可加载。
- **修改语义/删除字段/重命名**：升 schema，并提供迁移函数。
- **未知 schema**：拒绝加载，不猜测。
- 不把运行时缓存、部件指针或 UObject 路径写入文件，只存稳定 ID。

## 2. 全局存档（已实现 schema 2）

`UCosmSessionSubsystem` 仍是**内存跨世界数据桥**；持久化由
`UCosmSaveSubsystem` + `UCosmSaveGame` 负责。

当前已实现 schema 2：

```text
Saved/SaveGames/<slot>.sav
  UCosmSaveGame:
    header:
      format: "cosmfoundry.save"
      schema: 2
      game_version
      engine_version
      created_at_utc
      universe_time_sec
    bodies[]:
      Name
      Elements (parent-relative)
    player:                 # schema 1 兼容字段；受控船镜像
      bValid / VesselName
      UniPosM / UniVelMps / Rotation
      bOnRails / bLandedSleep / CurrentStage / StageFuelKg
      PartStates / DecouplerLinks
      bHasVabConfig / VabConfig
    vessels[]:              # schema 2：所有独立 AVessel
      VesselName / bControlled
      UniPosM / UniVelMps / Rotation
      bOnRails / bLandedSleep / CurrentStage / StageFuelKg
      PartStates / DecouplerLinks
      parts[]:
        PartId / Stage / RelTransform
    session:
      bSurfaceMode / SpaceTimeSec / StarLight*
      Landing (FCosmLandingSite)
      Handoff* (launch/entry records)
```

加载规则：

- `vessels[]` 非空时以它为准：按 `VesselName` 复用现有船，缺失的用 `parts[]` 通过部件目录重建并 spawn。
- 读档后删除不在存档中的多余 `AVessel`，使读档结果确定。
- `player.VabConfig` 仍恢复到 Session，供 VAB 预览；船体本身由 `vessels[].parts[]` 精确重建。
- `vessels[]` 为空时回退到 schema 1 的 `player` 单船路径。

控制台 / Exec：

```text
CosmQuickSave
CosmQuickLoad
CosmSaveSlot <name>
CosmLoadSlot <name>
CosmSaveList
```

启动读档 / QA 自动保存：

```text
-CosmLoadSlot=<name>
-CosmSaveAfter=<seconds>
```

规则：

- 稳定 ID 优先：天体名/稳定 body ID、飞船 GUID、建筑 GUID。
- 不存 actor 指针、UObject 路径、临时缓存。
- 时间/坐标使用双精度米/秒。
- 版本升级采用显式 `MigrateV1ToV2` 链；无法迁移时拒绝加载并保留原文件。
- 写入采用临时文件 + 原子替换，避免半写存档。
- 自动存档与手动存档使用同一 schema；自动存档可额外带 `reason`。

## 3. 生成缓存不是存档

以下文件可由 seed/参数重建，不属于用户存档：

```text
Content/CosmPlanetAssets/*.cosmplanet
Content/CosmPlanetAssets/**/*.cosmhydro
```

它们默认被 `.gitignore` 忽略，也不应打进普通存档。需要复现画面时，用 Git LFS 或独立缓存包，并记录：

- 星球名、seed、半径、板块数、大陆比例、海平面
- hex 频率
- 生成器版本/缓存 schema

## 4. 版本兼容检查清单

- [ ] 读取旧版本文件测试
- [ ] 未知 schema 拒绝测试
- [ ] 缺省可选字段测试
- [ ] 损坏/截断文件不崩溃
- [ ] 写入中断不破坏旧文件
- [ ] 迁移函数有单元测试或最小样例
- [ ] 文档更新 `Docs/SAVE_AND_CRAFT_FORMATS.md`
