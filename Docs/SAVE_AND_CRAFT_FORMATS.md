# 存档与飞船配方格式

VAB 配方使用 schema 1。新世界存档使用 schema 7，可读取既有的 schema 1 至 6。已发布字段的语义通过升版本和兼容读取演进。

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
| `fairing` | object | 可选；仅整流罩接口环/筒段/头锥写入：`{ "version": 1, "petals": 2|3|4|6, "legacy_shroud": bool }`。缺省时旧文件按 `version=0` 迁移为旧整罩兼容模式（见 [FAIRING_KIT](Design/FAIRING_KIT.md)）；接口环的旧 `scale_m` 会收缩到新环尺寸且底面不变 |

### 内容包中的飞控硬件

内容包的零件定义可带以下属性。实例通过 `part_id` 引用这些属性，装配时的旋转和缩放决定安装后的端口位置与方向。

| 零件定义字段 | 单位与含义 |
|---|---|
| `rcs_thrust_n`、`rcs_isp_s` | 单喷口的最大推力（N）和比冲（s）。 |
| `rcs_jet_directions` | 各喷口在部件局部坐标系中的推力方向数组，每个非零三维向量在读取时归一化。 |
| `docking_size`、`docking_offset_m`、`docking_normal` | 配合规格名、端口相对部件原点的偏移（m）、朝外法线。两端使用同一规格名才能锁定。 |

可运行的侧向端口部件见[示例部件包](../Tests/Fixtures/Mods/example.flightpack/service_port.json)。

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

| 记录 | Schema 7 的含义 |
| --- | --- |
| `Header` | 宇宙时刻、活动星系 ID、实际使用的内容包 ID 及版本。游戏和引擎版本用于诊断。 |
| `Bodies` | 稳定天体名及相对母体的轨道根数。 |
| `Vessels` | 飞船实例 GUID、控制归属、参考天体、历元、相对位置和速度，以及姿态、分级、燃料和零件状态。 |
| `Vessels[].Systems` | 各船的电量（EC）、开伞状态、首次接地和结构失效状态。旧配方按在船电气部件初始化；旧档缺省为未开伞。 |
| `Vessels[].Systems.ThermalParts` | 可选。按装配实例 GUID 保存蒙皮温度（K）、内部温度 `CoreTemperatureK`（K）和已烧蚀质量（kg）。内部温度缺失或为 −1 时，有内部节点的部件从自身蒙皮温度开始。无热数组时以整船温度初始化，并按盾干重分摊旧的烧蚀损失。旧版重存会丢弃内部温度。 |
| `Vessels[].Systems.ThermalFailureDelaySec`、`bBurnedOut` | 可选。保存下次热断裂前的剩余宇宙秒数和烧毁标志。旧档分别默认为 0 和假。详见[热状态迁移](Design/VESSEL_HEAT.md)。 |
| `BaseVesselId`、`BaseStage`、`LaunchSiteDir` | 停放船 GUID、基地流程和行星局部单位方向。新存档在恢复天体后重建机库。 |
| `Career` | 任务阶段、船员归属、基地与勘测地块、科研回传进度、制造和运输凭据。只引用稳定 ID，库存和人口仍以殖民地记录为准。 |
| `SignalNetwork` | 可选（schema 7 向后兼容新增）。`bValid`、`bAutoGroundStations`、已注册地面站列表（站 ID、`BodyName` + 天体局部偏移或固定站宇宙位置、天线硬件、显式中继标志、`PowerDemandUnits`/`PowerPriority` 站点预算）、`BodyRainRates`（天体名 → 手动 mm/h）、`bAutoWeather` 和高保真模型选项 `Model`（半双工中继/重传/协议开销）。读档在建筑/殖民地/生涯恢复之后应用；站点供电是派生状态，由殖民地电网刷新重算，不入档。旧档 `bValid=false` 时沿用生涯 `Home_Base` 或自动 DSN。 |
| `Vessels[].Parts` | 部件定义 ID、分级和飞船局部变换，以及可选整流罩配置 `Fairing`（`Version`/`Petals`/`bLegacyShroud`）。原版程序生成零件携带重建所需的数据，Mod 零件由内容目录解析。 |
| `FlightPrograms` | 按飞船 GUID 记录节点队列、点火进度、发动机速度增量基准、转移路线和飞行操纵。脚本保存源码、步骤和宇宙时截止值。RCS 保存船体局部指令、平衡开关、剩余脉冲秒数和总开关（旧档缺省开启）。每条记录以内嵌天体名称表绑定参考系。 |
| `FlightLogs` | 按飞船 GUID 保存滚动记录、最老样本的索引和录制开关。每个样本带飞船状态历元、参考天体名及天体惯性系下的位置和速度。 |
| `DockingJoints` | 保存两艘船的 GUID、各自端口在装配中的索引和从船相对主船的刚性位姿（平移为米）。读档在改变世界之前验证双方船体、端口规格、所处参考系和闭合几何。旧档缺省为空。 |
| `Buildings` | 建筑实例 GUID、定义 ID、所在地块（`TileId`）、地表锚点、姿态和施工进度。 |
| `Transport` | 唯一一份跨天体账本，包含实飞载荷、单向验证方案、班次、在途余量、乘员、卸货与载具周转记录。加载时按飞船 GUID 恢复实体有效载荷质量。 |
| `ColonyBodies` | 每个天体的已占领地块、殖民地、地块库存/矿床剩余、勘测标记、连接路线与在途货物。P2 保存路线容量/延迟、区块库存和物流时钟；P3 保存自动勘测进度和天体累计模拟时间。地块属性不存盘，读档后按星球种子与规则集重算。 |
| `Session` | 着陆地点、星光、跨世界飞行快照及交接飞船所需的零件。`Player.VabConfig` 保留旧版装配参数。 |
| `SurfaceRocket` | 旧版独立地表存档的导入字段。新存档统一写入 `Vessels`。 |
| `SurveyFlight` | 测绘飞机在着陆点东、北、天坐标中的位置与姿态、实际航迹、地速、手飞速度和巡航目标。原飞船仍保存在舰队中。 |

上升、降落和交会的执行阶段存入 `FlightPrograms`。地表目标保存为参考天体单位方向。飞船目标保存为 GUID，恢复全部船体后才重新绑定。已完成的对接按 `DockingJoints` 恢复，读档不会再次执行捕获或分离冲量。

- `SignalNetwork` 是 Schema 7 的可选向后兼容新增字段，不提升 `CurrentSchema`。旧档缺少该块或 `bValid=false` 时不会报错，按原路径重建生涯 `Home_Base` 或沙盒自动 DSN；旧档中已注册的 `RADAR_*` 站不会自动重建。新档在信号子系统中完整恢复地面站（含中继站）的天线、天体锚点、自动 DSN 模式、手动雨率、自动天气开关、站点用电预算和高保真模型选项。站点供电不保存，读档后由 `UCosmSignalPowerSubsystem` 按殖民地地块可用 `Power` 库存与站点预算重新计算。
- Schema 7 新开生涯设置 `Career.bIndustrial`。旧档缺失标志默认关闭，不补发商品、不改变发射收费。项目记录包含设计键、VAB 配方 JSON、发射区、目标量。唯一地块的 `ProjectStock` 与 `ProjectDemand` 按商品相加必须等于目标量，取消归还原地，生成失败回到备料状态。月球来源数字是库存的子集，不能再加进可用量。订阅 `IndustrialNoticeMask` 默认 7，低三位对应施工、到货和窗口，维生告警常显。
- `ColonyBodies` 记录工业政策、规模与剩余工期、人口资格及成长、矿藏、在途和结算时刻。读回工业实体建筑按定义恢复工业造价和工期，不改全局模板。活动跨星任务必须能关联原船与相同人数的名册，历史航线凭据允许保留已回收的飞船 ID。等待操作只在当前会话有效。
- Schema 6 允许一艘主船使用不同端口连接多艘从船。读档拒绝端口复用、循环和多重上级。旧版无法表达这些关系及任务进度，故提升世界格式版本。格式 1–5 沿用沙盒模式，飞船配方仍为格式 1。
- 任务档写入和读回前核对基地、当次飞行、登船名单及发射场方向。已交回的科研数据允许指向历史飞行。沙盒和生涯均使用同一行星世界。

- Schema 1 读取 `Player` 的单船状态。Schema 2 使用 `Vessels` 重建多船，按旧 Actor 名匹配兼容实例。Schema 3 使用实例 GUID，重建后的内容仍由各定义 ID 标识。Schema 4 增加独立地表火箭数据，并沿用 schema 3 的太空世界数据。Schema 5 增加地块状态、殖民地和路线；地块 ID 带频率与格索引，读档按天体名和锚点校验。P3 的勘测进度/模拟时间字段与 P2 的路线容量/延迟、库存、在途货物和经济时钟都是 schema 5 的向后兼容新增：旧档缺失时按 0/默认值读取。
- 太空读档先检查格式、版本、星系、内容包和实体引用，再准备飞船和建筑。准备成功后恢复时钟、替换实体及控制权。
- 三项飞控字段均为可选新增字段。旧档以空任务、空飞行记录和原有地表控制方式启动。玩家勾选的仪表保存在本机游戏设置中，在各存档之间通用。
- 旧殖民地缺少岗位规则标记和人口时，读档后继续沿用原有生产速率。首次明确设置人口或接纳居民时启用用工规则，并保存在后续世界存档中。经济步数超过单帧预算时，未结算的宇宙时长也保存在存档内。
- Schema 4 及更早的存档没有地块状态：读档按建筑锚点方向查地块，并自动建立/并入殖民地，建筑随后获得 `TileId`。
- 旧地表存档按原天体及地块切平面还原位置和速度，转换成天体相对状态后走舰队恢复流程。停泊飞船依照当前位置的 PQS 高度和船体离地间隙重新接地。旧地块独有的侵蚀、植被和水面不再生成，迁移后的地貌和离地高度可能不同。原存档在主动保存前保持不变。
- 整流罩配置为 schema 6 的向后兼容可选字段，不提升 `CurrentSchema`。旧档或旧 craft 中缺少 `Fairing`/`fairing` 的 `fairing_s/m/xl` 会迁移为接口环 + 2 瓣隐式默认罩（外形和总质量沿用旧整罩），并保持原底面位置；旧档内嵌的全高整流罩零件定义由当前目录的接口环定义替换。抛罩后接口环保留在船上，筒段/头锥按瓣数分解为碎片。含新增筒段/头锥 ID（`cfp-000042…47`）的新档不能被旧构建加载（旧构建按未知部件拒绝）。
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

### 零件定义快照

`Vessels[].Parts[].StockGeneratedDefinition` 保存程序生成零件的 JSON 快照（`FJsonObjectConverter`，写入时跳过 `transient` 字段）。

- 当前快照写 `Visual`、`Physics` 与 `bConfigMigrated`；飞行数据只从 `Physics` 读取，外观只从 `Visual` 读取。
- schema ≤ 6 的快照只有 flat 字段 `dryMassKg`、`meshScaleM`、`shape`、`tint`、`wingAreaM2`、`liftCoefficient`。读档以不跳过 transient 的方式导入这些兼容字段，再调用 `MigrateLegacyConfig()` 写入 `Visual`/`Physics`。
- 已迁移的快照（`bConfigMigrated = true`）不会二次迁移；字段缺失即视为旧快照。读档若发现旧快照是旧版全高整流罩（`bFairing=true` 且无 `FairingRole`），改用当前目录接口环定义，并按 `MigrateLegacyRing()` 保留旧底面、记录隐式默认罩。
- VAB craft JSON 仍以目录/基础零件解析数值，但新增了整流罩可选的 `fairing` 配置对象（见 §1）；`loc_m`/`rot_deg`/`scale_m` 与分级字段不变。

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
