# 存档与飞船配方格式

VAB 配方使用 schema 1。新世界存档使用 schema 5，可读取既有的 schema 1、2、3 和 4。已发布字段的语义通过升版本和兼容读取演进。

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
| `sym_mode` | int | 可选；0 = Radial，1 = MirrorX，2 = MirrorY；缺省 0 |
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
| `release_order` | int | 可选；分离器/整流罩/降落伞在释放序列中的顺序，-1 = 非释放事件 |
| `action_stage` | int | 可选；释放动作发生的级；-1 = 非释放事件 |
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

## 2. 全局存档

`UCosmSaveSubsystem` 将 `UCosmSaveGame` 写入 `Saved/SaveGames/<slot>.sav`。格式标识为 `cosmfoundry.save`。

| 记录 | Schema 5 的含义 |
| --- | --- |
| `Header` | 宇宙时刻、活动星系 ID、实际使用的内容包 ID 及版本。游戏和引擎版本用于诊断。 |
| `Bodies` | 稳定天体名及相对母体的轨道根数。 |
| `Vessels` | 飞船实例 GUID、控制归属、参考天体、历元、相对位置和速度，以及姿态、分级、燃料和零件状态。 |
| `Vessels[].Parts` | 部件定义 ID、分级和飞船局部变换。原版程序生成零件携带重建所需的数据，Mod 零件由内容目录解析。 |
| `Buildings` | 建筑实例 GUID、定义 ID、所在地块（`TileId`）、地表锚点、姿态和施工进度。 |
| `ColonyBodies` | 每个天体的已占领地块、殖民地、地块库存/矿床剩余、勘测标记、连接路线与在途货物。P2 保存路线容量/延迟、区块库存和物流时钟；P3 保存自动勘测进度和天体累计模拟时间。地块属性不存盘，读档后按星球种子与规则集重算。 |
| `Session` | 着陆地点、星光、跨世界飞行快照及交接飞船所需的零件。`Player.VabConfig` 保留旧版装配参数。 |
| `SurfaceRocket` | 独立地表火箭的实例 GUID、发射台切平面位置、飞行位置与速度、入场姿态、转向角、油门、分级与燃料、玩家是否操控，以及装配零件。 |

- Schema 1 读取 `Player` 的单船状态。Schema 2 使用 `Vessels` 重建多船，按旧 Actor 名匹配兼容实例。Schema 3 使用实例 GUID，重建后的内容仍由各定义 ID 标识。Schema 4 增加独立地表火箭数据，并沿用 schema 3 的太空世界数据。Schema 5 增加地块状态、殖民地和路线；地块 ID 带频率与格索引，读档按天体名和锚点校验。P3 的勘测进度/模拟时间字段与 P2 的路线容量/延迟、库存、在途货物和经济时钟都是 schema 5 的向后兼容新增：旧档缺失时按 0/默认值读取。
- 太空读档先检查格式、版本、星系、内容包和实体引用，再准备飞船和建筑。准备成功后恢复时钟、替换实体及控制权。
- Schema 4 及更早的存档没有地块状态：读档按建筑锚点方向查地块，并自动建立/并入殖民地，建筑随后获得 `TileId`。
- 独立地表读档先解析星系、着陆点和火箭零件，再进入存档中的地表世界。场景生成后按保存的宇宙时刻、切平面位姿和速度恢复火箭，并继续计算燃料与推力。火箭曾由玩家操控时，读档将控制权交回该火箭。
- 缺包或引用失效会报告具体 ID，保留原世界和磁盘存档。
- 保存将数据写入同目录的临时文件，序列化成功后替换目标槽。世界坐标和飞行状态使用双精度米、米每秒与宇宙秒。零件局部变换沿用 UE 的 `FTransform`。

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

## 4. 复验

旧格式、世界存档恢复和缺少内容包的用例见 [游戏行为基线](../Tests/Stage0Baseline.md)。
