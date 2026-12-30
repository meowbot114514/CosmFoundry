# 部件身份、命名与尺寸系列规范

> 状态：规范已落盘（2026-12-24）；2026-12-25 起 6 个 CF25R 部件（`cfp-000002`/`000004`/`000005`/`000006`/`000048`/`000049`）已按不透明 ID 进入目录与 `/Game/CF25`，其余仍为预留  
> 规范数据：[`Data/PartSystem/part_identity_registry.json`](../../../Data/PartSystem/part_identity_registry.json)  
> 校验脚本：[`Tools/PartSystem/validate_part_identity_registry.py`](../../../Tools/PartSystem/validate_part_identity_registry.py)  
> 关联：[Part System 设计](DESIGN.md)、[ROSTER](ROSTER.md)、[存档与配方格式](../../SAVE_AND_CRAFT_FORMATS.md)

## 1. 目标与结论

把“部件是什么（身份）”和“部件怎么展示（名称）”分开，并保证尺寸、文案、型号、版本的后续修改不破坏存档。

| 原则 | 规定 |
|---|---|
| `part_id` 永久唯一 | 存档、配方、蓝图只引用 `part_id`；一旦分配，永不复用、永不因改名或改尺寸而更换 |
| 新 `part_id` 不携带语义 | 新库存件统一用不透明顺序 ID：`cfp-000001`、`cfp-000002`……；不含直径、厂牌、类别、型号、版本 |
| 旧 ID 冻结 | 当前目录的 82 个 `PartId` 原样保留为永久 `part_id`；不迁移成新格式，后续换模型/调尺寸也不改 ID |
| `display_name` 可改、可本地化 | 面向玩家的名称，不参与唯一键；改名只影响显示 |
| 工程命名独立派生 | `designation = 制造商-系列-功能类别-部件名称-型号-版本`，由身份字段计算，不作为存档主键 |
| 尺寸不进 ID | 物理尺寸只存在于目录/物理配置和模型元数据；系列代号只表示命名档位，调公称直径不需要换 `part_id` |
| 新旧共存必须分 ID | 如果同一部件的旧版和新版需要同时出现在目录里，给新版分配新 `part_id`；如果只是替换旧版，可沿用旧 `part_id` 并提升 `revision` |

当前成果：

- 尺寸阶梯：`X0` 通用 + `X1 0.675 m` → `X2 1.25 m` → `X3 2.50 m` → `X4 3.75 m` → `X5 5.00 m（预留）` → `X6 6.00 m（预留）`
- `82` 个现有目录部件全部建立完整身份，保留原 `part_id`
- 新库存部件 `cfp-` ID 共 `43` 个：其中 6 个已激活进入目录（`cfp-000002` PAF、`cfp-000004` 级间适配器、`cfp-000005` 尾段过渡罩、`cfp-000006` 栅格舵、`cfp-000048` ATL-1 着陆腿、`cfp-000049` 四喷口 RCS 喷口组），其余 37 个仍为 `reserved`（`X3` 5 个、`X4` 2 个、`X5` 14 个、`X6` 14 个、`X0`/`X3` 其它预留件 2 个）；统一为 `cfp-000001`…`cfp-000041` 以及 `cfp-000048`、`cfp-000049`（`cfp-000042…47` 为整流罩套件筒段/头锥，见 `feat/fairing-kit-1225` 分支）
- 总计 `125` 条身份记录：`82 active legacy + 6 active opaque + 37 reserved`（目录直接可用 88 件）
- 已落实决策：`pod_mk2` 保留 `part_id`，改为锥形乘员舱 `Mk2 Crew Capsule`（`MB-X3-CMD-CAPSULE-MK2-A`）；`decoupler_m` 安装包络 2.5×0.45 m（2026-12-25 收矮，原 0.8 m）；发动机按六类原型设计，缺项新增 `Kiln`、`Aurora`、`Monolith` 三个预留件，见 [ENGINE_ARCHETYPES.md](../../Design/ENGINE_ARCHETYPES.md)

## 2. 身份字段

| 字段 | 必填 | 可变性 | 说明 |
|---|---|---|---|
| `part_id` | 是 | **不可变** | 永久唯一主键。旧库存件为历史 ID（如 `tank_m`）；新库存件为 `cfp-NNNNNN` 小写形式 |
| `id_scheme` | 是 | 不可变 | `legacy`（现有目录冻结 ID）或 `opaque`（新顺序 ID） |
| `display_name` | 是 | 可改 | 本地化对象，当前含 `en`、`zh-Hans`；玩家可见。建议运行时映射到本地化 key：`part.<part_id>.name` |
| `manufacturer` | 是 | 可改（`part_id` 不变） | 制造商代码；当前库存件统一为 `MB` |
| `series` | 是 | 可改（`part_id` 不变） | 系列/档位代码：`X0` 通用，`X1`…`X6` 尺寸档；不是物理尺寸来源 |
| `part_type` | 是 | 可改（`part_id` 不变） | 功能类别代码，见 §3.2；与 VAB 现有 `EPartCategory` 解耦 |
| `part_name` | 是 | 可改（`part_id` 不变） | 通用功能名词代码，如 `CLAMPBAND`、`TANK`、`ENGINE`；不复用具体型号 |
| `variant` | 是 | 可改（`part_id` 不变） | 具体型号代码，如 `M6`、`TD25`、`CORE5`、`SL5` |
| `revision` | 是 | 可递增 | 设计版本：`A`…`Z`，可带一位数字（`A1`、`B2`）；不是 `part_id` 的一部分 |
| `designation` | 是 | 派生 | 由上述字段按固定语法拼出的工程代号；校验脚本强制与字段一致 |
| `status` | 是 | 可流转 | `active`（目录可用）、`reserved`（已占 ID、未入目录）、`retired`（已退役、ID 永久保留） |
| `legacy_category` | 仅旧 ID | 只读 | 现有 `EPartCategory` 值，用于迁移期对照；新 ID 不带此字段 |

### 2.1 已确认的设计决策

- **`pod_mk2`**：`part_id` 保持 `pod_mk2` 不变；显示名改为 `Mk2 Crew Capsule / Mk2 乘员舱`，`part_name = CAPSULE`、`variant = MK2`，工程代号 `MB-X3-CMD-CAPSULE-MK2-A`。模型改为三座锥形乘员舱；着陆舱角色由原 `lander_can` 承担。
- **`decoupler_m`**：安装包络 **2.5 × 0.45 m**（2026-12-25 第 2 版由 0.8 m 收矮；用户反馈分离环高度偏高）；真实 Marman 夹紧分离机构仍居中布置在 z≈0 的窄工作带，上下为低矮法兰/接口环。`part_id` 不变。
- **发动机六类原型**：全部 `ENG`/`SRB` 部件归入 [发动机六类原型](../../Design/ENGINE_ARCHETYPES.md)；现有 13 个动力件（11 个液发 + 2 个固推）全部可归类，缺项新增 3 个预留件：`Kiln`（一体化甲烷）、`Aurora`（重型氢氧）、`Monolith`（P120C 级重型固推）。
- **范围**：覆盖目录全部 82 个部件及新增分离/整流罩/级间/气动机构；实际建模从 M1 的 2.5 m 旗舰批次开始。

### 2.2 什么变化会影响什么

| 变化 | `part_id` | `designation` | 存档兼容 |
|---|---|---|---|
| 改 `display_name` / 增加语言 | 不变 | 不变 | 完全兼容 |
| 修正 `manufacturer` / `series` / `part_type` / `part_name` / `variant` | 不变 | 重新派生 | 完全兼容 |
| 调物理尺寸、质量、推力、模型网格 | 不变 | 不变 | 只引用 `part_id` 的存档仍能解析；几何 / 数值迁移另行处理 |
| 同一部件原位升级设计 | 不变 | `revision` 递增 | 兼容；必要时提供迁移说明 |
| 新旧两版同时上架 | **新版分配新 `part_id`** | 版本 / 型号区分 | 两版互不覆盖 |
| 退役 | 不变 | 不变 | 保留解析或给出明确退役提示；ID 永不复用 |

## 3. 工程命名方案

### 3.1 语法

```text
designation = {manufacturer}-{series}-{part_type}-{part_name}-{variant}-{revision}
```

校验正则：

```regex
^[A-Z]{2,4}-X[0-9]+-[A-Z]{3,4}-[A-Z0-9]{2,16}-[A-Z0-9]{1,8}-[A-Z][0-9]?$
```

说明：

- 需求里的“制造商/系列-功能类别-部件名称-型号-版本”中，`/` 只表示字段分组，实际代号全部用 `-` 连接。
- 所有字母大写，不用空格、下划线和中文。
- 每段含义单一；`variant` 在 `manufacturer + series + part_type + part_name` 范围内唯一，`designation` 全局唯一（大小写不敏感）。
- 推荐示例：`MB-X1-SEP-CLAMPBAND-M1-A` = 制造商 `MB` / 第一档 `X1` / 分离系统 `SEP` / 夹紧带 `CLAMPBAND` / 型号 `M1` / 版本 `A`。

### 3.2 功能类别 `part_type`

| 代码 | 英文 | 中文 | 典型部件 |
|---|---|---|---|
| `CMD` | Command & Crew | 指令与乘员舱 | 指令舱、着陆舱、探针核心 |
| `TNK` | Propellant Tankage | 推进剂贮箱 | 主贮箱、服务贮箱 |
| `ENG` | Liquid Propulsion | 液体动力 | 液体火箭发动机 |
| `SRB` | Solid Rocket Motors | 固体火箭发动机 | 固体助推器 |
| `SEP` | Separation Systems | 分离系统 | 分离器、夹紧带环、易断环、径向分离器 |
| `PAY` | Payload Interfaces | 有效载荷接口 | PAF、六点式接口、多星适配器 |
| `STR` | Primary Structure & Adapters | 主结构与转接 | 转接器、级间段、尾段过渡罩、支撑杆 |
| `AER` | Aerodynamics & Control Surfaces | 气动与操纵面 | 头锥、尾翼、栅格舵、边条翼 |
| `FAI` | Payload Fairings | 有效载荷整流罩 | 各尺寸整流罩 |
| `THR` | Thermal Protection | 热防护 | 防热盾、尾部防热罩 |
| `REC` | Recovery Systems | 回收系统 | 降落伞、着陆腿 |
| `PWR` | Electrical Power | 电源 | 电池、太阳翼 |
| `RCS` | Reaction Control | 反作用控制 | RCS 推力器组 |
| `DOCK` | Docking Systems | 对接系统 | 对接端口 |
| `COM` | Communications & Antennas | 通信与天线 | 各型天线 |
| `SCI` | Science Instruments | 科学仪器 | 温度计、实验舱、科学载荷 |
| `CREW` | Crew Accommodation | 乘员设施 | 梯子等 |
| `AVN` | Avionics & Equipment Mounts | 航电与设备安装 | 设备接口环、航电安装座 |
| `GND` | Ground Interface | 地面接口 | 发射台夹持器、脐带板 |

`part_type` 是身份/命名分类，不替代现有 VAB 的 `EPartCategory`（`Command / FuelTank / Engine / Structure / Wing / Utility / Science`）。

### 3.3 段位规则

- `manufacturer`：2–4 位大写字母；当前只用 `MB`。全称与本地化名可后补，代码稳定即可。
- `series`：`X` + 数字。`X0` 专用于跨直径通用件（翼面、电源、RCS、着陆腿、天线、科学件等），不表示尺寸；`X1` 起为尺寸档。
- `part_type`：3–4 位，取自 §3.2。
- `part_name`：2–16 位大写字母/数字，表示“这是什么功能件”，如 `CLAMPBAND`、`FRANGIBLE`、`DECOUPLER`、`NOSECONE`；整流罩统一用短代码 `FAIRING`，避免超长。
- `variant`：1–8 位大写字母/数字，表示具体型号，如 `M6`、`M9`、`MK2`、`TD25`、`CORE5`、`SL6`、`PAF25`。不要用 `A/B/C` 当型号，版本放 `revision`。
- `revision`：单个大写字母，可带 1 位数字。初始库存件统一为 `A`。修改设计（例如把 `decoupler_m` 从装饰环升级为真实 Marman 机构）时升为 `B`；`part_id` 仍为 `decoupler_m`。

## 4. 尺寸系列阶梯

系列代码是命名档位；**物理尺寸以各部件的 `DimsM` / 模型数据为准**。系列表里的公称直径只用于规划与命名，不进入 `part_id`。

| 系列 | 公称直径 | 状态 | 说明 |
|---|---:|---|---|
| `X0` | — | active | 通用/跨直径件，不属于任何直径档 |
| `X1` | 0.675 m | active | 第一尺寸档（按需求指定 0.675 m）。旧目录 0.625 m 部件保留原物理尺寸并归入 `X1`，`legacy_reference_m = 0.625` |
| `X2` | 1.25 m | active | 与现有第二档一致 |
| `X3` | 2.50 m | active | 与现有第三档一致；CF25 四件在此档 |
| `X4` | 3.75 m | active | 与现有第四档一致 |
| `X5` | 5.00 m | reserved | 仅预留系列与 ID，不进入目录 |
| `X6` | 6.00 m | reserved | 当前阶梯上限，约 6 m；仅预留系列与 ID |

规则：

1. 新档位只追加（下一个为 `X7`），不重排、不复用旧档号。
2. 如果以后要修正 `X1` 的公称值（例如改回 0.625 m），只改系列表；所有部件的 `part_id` 不变，`designation` 中的 `X1` 也可保持不变。
3. 现有目录的 0.625 / 1.25 / 2.5 / 3.75 m 主档部件归入 `X1 / X2 / X3 / X4`，径向件、电源、科学件、翼面等跨直径件归入 `X0`；过渡件按主要适配级归类（例如 `engine_spark` 物理直径 0.60 m，但定位为 `X2` 的 1.25 m 上面级发动机）。因为 `part_id` 不含档位，将来重新分档不会破坏存档。
4. `X5`、`X6` 在对应模型、数值、测试完成前保持 `reserved`。

## 5. `part_id` 规则

### 5.1 旧目录冻结

- 当前 82 个目录 ID（`pod_mk1`、`tank_m`、`decoupler_m`、`engine_forge` 等）全部永久保留为 `part_id`，`id_scheme = legacy`。
- 旧 ID 中带有 `_s`、`_m`、`_l`、`_xl`、`_tiny` 等历史尺寸后缀，属于既成兼容负担；**不得**为了统一风格改写它们。新 ID 不再重复这个问题。
- 给旧部件换真实模型（如 CF25 的升级）仍使用旧 `part_id`，不新开 ID；只有“新旧同时上架”才给新版分配新 ID。

### 5.2 新库存 ID

- 格式：`cfp-` + 6 位十进制序号，全小写，从 `cfp-000001` 起单调分配。
- 语义为零：不包含尺寸、制造商、类别、名称、型号、版本或档位；正则 `^cfp-[0-9]{6}$` 是校验脚本的硬约束。
- 分配即占用；即使部件后来改名、换类别、调尺寸或取消，也不能把该 ID 再给别的部件。
- 退役状态为 `retired`；槽位永久空置。
- 模组部件不得占用 `cfp-` 前缀，应使用自身内容包命名空间（后续在模组 schema 中定义）。

### 5.3 子组件与机构

不属于 VAB 独立部件、但需要独立建模的机构组件使用组件键，而不是 `part_id`：

```text
<part_id>/<component_name>
例：decoupler_m/upper_interface_ring
    decoupler_m/clamp_band
    decoupler_m/cbod
    decoupler_m/separation_spring.01
```

- 这些键写入部件级 `mechanisms.json`，用于拆分网格、枢轴、行程、分离面和状态切换。
- 只有当一个组件要单独放入 VAB、单独存档时，才为它分配新的 `cfp-` `part_id`。
- 机构组件名可以随模型细化调整，不承担存档主键职责。

## 6. 当前预留 ID

完整清单以注册表 JSON 为准；分配顺序如下：

- `cfp-000001` … `cfp-000010`：`X3` 新机构/结构件
  - 易断式分离环、PAF、六点式载荷分离接口、级间适配器、尾段过渡罩、栅格舵、边条翼、发射台夹持器、脐带板、设备接口环
- `cfp-000011` … `cfp-000024`：`X5` 5.0 m 档基础件（14 个）
  - 芯级贮箱、加长贮箱、海平面发动机、真空发动机、夹带式分离环、易断式分离环、整流罩、头锥、栅格舵、级间适配器、尾段过渡罩、PAF、防热盾、重型降落伞
- `cfp-000025` … `cfp-000038`：`X6` 6.0 m 档基础件（14 个，同上配套）
- `cfp-000039`：`X3` 缺失发动机 `Kiln`（`MB-X3-ENG-ENGINE-KILN-A`，一体化甲烷，C3）
- `cfp-000040`：`X4` 缺失发动机 `Aurora`（`MB-X4-ENG-ENGINE-AURORA-A`，重型氢氧，C4）
- `cfp-000041`：`X4` 缺失固体助推器 `Monolith`（`MB-X4-SRB-SRB-MONOLITH-A`，P120C 级，C6）
- `cfp-000048`：`X0` 新机构 ATL-1 可调斜向伸缩着陆腿（`MB-X0-REC-LEG-ATL1-A`，两级伸缩 + 9°…44° 可调斜向）
- `cfp-000049`：`X0` 新机构四喷口 RCS 喷口组（`MB-X0-RCS-RCSBLOCK-QUAD4-A`，4×220 N 外倾 35° 单组元推进）

`cfp-000002`/`000004`/`000005`/`000006`/`000048`/`000049` 已于 2026-12-25 转为 `active`：在 `CosmVesselPartCatalog` 中建立定义并绑定 `/Game/CF25/SM_cfp-*` 模型（物理数值为首版接入值；`cfp-000049` 为四向 ±Z/±Y 外倾 35° 喷口，模型铭牌 4×220 N，游戏目录 `RcsThrustN` 于 2026-12-26 调为 3000 N/喷口以让 38 t 着陆级 RCS 平移可用）。其余预留件保持 `status = reserved`，`display_name` 为暂定名，**不应**导入 VAB 或 `/Game`；进入实际建模阶段时再决定哪些升级为 active 并补数值。发动机分类与建模要点见 [ENGINE_ARCHETYPES.md](../../Design/ENGINE_ARCHETYPES.md)。

## 7. 注册表结构

路径：`Data/PartSystem/part_identity_registry.json`，`schema = "cosmfoundry.part_identity_registry"`，`schema_version = 1`。

```json
{
  "part_id": "cfp-000001",
  "id_scheme": "opaque",
  "designation": "MB-X3-SEP-FRANGIBLE-FR25-A",
  "display_name": {
    "en": "2.5 m Frangible Joint Separation Ring",
    "zh-Hans": "2.5 m 易断式分离环"
  },
  "manufacturer": "MB",
  "series": "X3",
  "part_type": "SEP",
  "part_name": "FRANGIBLE",
  "variant": "FR25",
  "revision": "A",
  "status": "reserved"
}
```

旧部件示例：

```json
{
  "part_id": "decoupler_m",
  "id_scheme": "legacy",
  "designation": "MB-X3-SEP-DECOUPLER-TD25-A",
  "display_name": {
    "en": "TD-25 Decoupler",
    "zh-Hans": "TD-25 分离器"
  },
  "manufacturer": "MB",
  "series": "X3",
  "part_type": "SEP",
  "part_name": "DECOUPLER",
  "variant": "TD25",
  "revision": "A",
  "status": "active",
  "legacy_category": "Structure"
}
```

当前分布：

| 系列 | 部件数 | 其中 active | 其中 reserved |
|---|---:|---:|---:|
| `X0` | 28 | 28 | 0 |
| `X1` | 9 | 9 | 0 |
| `X2` | 17 | 17 | 0 |
| `X3` | 29 | 22 | 7 |
| `X4` | 14 | 12 | 2 |
| `X5` | 14 | 0 | 14 |
| `X6` | 14 | 0 | 14 |
| **合计** | **125** | **88** | **37** |

## 8. 与现有代码和未来接入的关系

2026-12-25 起 `CosmVesselPartCatalog.cpp` 的 seed 表可直接包含 opaque `cfp-` ID（当前 6 个，显示名取英文暂定名或英文名；中文 `display_name` 仍只在注册表/文档中，尚未进入 `FText` 本地化表）。`UPartDefinition` 尚未加入 `Manufacturer`/`Series` 等身份字段，存档仍以 `part_id` 为主键。

后续接入时：

- `UPartDefinition::PartId`（`FName`）继续作为运行期主键。`FName` 大小写不敏感，所以新 ID 规定小写且只用 ASCII。
- 新增身份字段（`Manufacturer`、`Series`、`PartType`、`PartName`、`Variant`、`Revision`、`Status`）进入零件 schema v2 / DataAsset；`Designation` 可通过 getter 派生，不必持久化。
- `DisplayName` 已经是 `FText`；存档只写 `part_id`，读档后按当前本地化表解析显示名。
- `legacy_category` 只服务迁移；未来 VAB 分类与 `part_type` 的映射可另立 UI 表，不反向污染身份字段。
- 拆分模型的 `mechanisms.json` 以 `<part_id>/<component>` 引用组件；与 CF25 的 `parts.json` 通过 `part_id` 对接。

## 9. 校验

```powershell
python Tools\PartSystem\validate_part_identity_registry.py
```

当前输出：

```text
PASS: 125 identities = 82 active legacy + 6 active opaque catalog parts + 37 reserved opaque parts (125 unique IDs)
series: X0=None, X1=0.675, X2=1.25, X3=2.5, X4=3.75, X5=5.0, X6=6.0
parts per series: {'X2': 17, 'X3': 29, 'X1': 9, 'X4': 14, 'X0': 28, 'X5': 14, 'X6': 14}
reserved X5/X6: {'X5': 14, 'X6': 14}
```

校验覆盖：

- `part_id` 与 `designation` 在大小写不敏感前提下唯一；
- 新 ID 必须是 `cfp-NNNNNN`，且不含任何尺寸/名称语义；
- 所有现有目录 ID 必须在注册表中以 `legacy` 或 `active` opaque 出现，`legacy_category` 与 C++ 目录一致；目录中不允许出现 `reserved` ID，active opaque 必须出现在目录中；
- `designation` 必须与六个身份字段实际拼接一致；
- 系列阶梯严格递增、覆盖到 6.0 m、`X5/X6` 保持 reserved 且各有完整预留件；
- `display_name` 至少含 `en`、`zh-Hans` 非空文本。

## 10. 变更记录

| 日期 | 变更 |
|---|---|
| 2026-12-24 | 建立身份规范；82 个现有目录部件补齐字段；扩展 `X5 5.0 m`、`X6 6.0 m` 预留档并分配 38 个预留 ID；新增注册表与校验脚本 |
| 2026-12-24 | 落实四项决策：`pod_mk2` 改为锥形乘员舱（ID 不变）、`decoupler_m` 保留 0.8 m 包络；按发动机六类新增 `Kiln`/`Aurora`/`Monolith` 三个预留 ID（`cfp-000039..41`） |
| 2026-12-25 | `decoupler_m` 高度由 0.80 m 收矮为 0.45 m（直径 2.5 m 不变）；`tank_m` 改为直筒柱体 + 浅封头外观；`part_id` / 工程代号不变 |
| 2026-12-25 | 新增预留 ID `cfp-000048`（`MB-X0-REC-LEG-ATL1-A`，ATL-1 可调斜向伸缩着陆腿，X0/REC）；注册表 124 条 = 82 active + 42 reserved |
| 2026-12-25 | 新增预留 ID `cfp-000049`（`MB-X0-RCS-RCSBLOCK-QUAD4-A`，四喷口 RCS 喷口组，X0/RCS）；注册表 125 条 = 82 active + 43 reserved |
| 2026-12-25 | 接入 CF25R 建模：`cfp-000002`/`000004`/`000005`/`000006`/`000048`/`000049` 转为 active 并进入目录/`/Game/CF25`；注册表 125 条 = 82 active legacy + 6 active opaque + 37 reserved；校验脚本支持 active opaque 目录件 |
| 2026-12-29 | 新增单件飞行器 `f35a`（`MB-X0-AER-F35A-A-A`，X0/AER，legacy 方案、`legacy_category = Command`，active）；目录 95 件，注册表 132 条 = 83 active legacy + 12 active opaque + 37 reserved；`validate_part_identity_registry.py` PASS。该 ID 为既有用户资产名（`Art/CF25R/f35a`），未另分配 opaque 编号 |
