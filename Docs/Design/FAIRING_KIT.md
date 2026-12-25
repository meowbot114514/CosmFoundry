# 游戏内定制的可搭建整流罩（Fairing Kit）

> 状态：已实现，已合并入 main（2026-12-26）  
> 日期：2026-12-25  
> 范围：`Plugins/CosmCore` 与 `Plugins/CosmSignal` 不改；改动集中在 `Plugins/CosmVessel`（数据、目录、抛罩、视觉、运行时网格）和 `Source/CosmFoundry`（VAB 弹窗/交互/存档）及文档

## 1. 目标与非目标

**目标**

- 旧目录 ID `fairing_s` / `fairing_m` / `fairing_xl` 沿用为**整流罩接口环**（Interface Ring），不再代表整只静态整流罩。
- 玩家在 VAB 中先放接口环，再沿高度轴（+Z）在其顶部挂点堆叠**整流罩筒段**（Barrel）与**头锥段**（Nose Cone），像普通部件一样搭建高度与头锥。
- 在 VAB 中**点击任意整流罩部件**弹出「FAIRING DESIGNER」窗口，选择 **2 / 3 / 4 / 6 瓣**；同一整流罩堆叠内的接口环、所有筒段和头锥段自动同步为该瓣数，预览、质量和抛罩碎片数即时更新。
- 抛罩时每个筒段/头锥按当前瓣数分解为 N 片独立碎片，**接口环保留在飞行器上**。
- 旧 craft / 旧存档没有新配置时自动得到原来的默认整流罩（2 瓣、2.5 × 3.4 m 等旧尺寸），不会退化成只有一个环。

**非目标**

- 不制作玩家逐块摆放小蒙皮板的自由曲面搭建；段与段之间只通过顶/底堆叠节点连接。
- 不制作开罩动画、铰链旋转动画或抛罩时序；抛罩仍是一次性事件（F9 / `JettisonFairings()`）。
- 不修改物理碰撞代理、气动求解和分级堆叠语义：每个筒段/头锥仍是独立的方块代理部件，接口环是释放序列触发件。
- 不引入新的运行时资产包；瓣形网格在运行时由引擎 `MeshDescription` 生成并缓存，不入库 `.uasset`。

## 2. 部件与永久 ID

旧 `part_id` 保持冻结，仅更改目录显示名、质量、尺寸与用途：

| part_id | 显示名 | 角色 | 包络 (m) | 干质量 | 成本 | 旧长度兼容值 |
|---|---|---|---|---|---|---|
| `fairing_s` | 1.25 m Fairing Interface Ring | InterfaceRing | 1.25 × 0.16 | 40 kg | 160 | 2.2 m / 120 kg |
| `fairing_m` | 2.5 m Fairing Interface Ring | InterfaceRing | 2.5 × 0.20 | 110 kg | 340 | 3.4 m / 320 kg |
| `fairing_xl` | 3.75 m Fairing Interface Ring | InterfaceRing | 3.75 × 0.26 | 220 kg | 720 | 5.0 m / 800 kg |

新增 6 个**不透明永久 ID**（符合 `design/part-identity-1224` 的 `cfp-` 方案，接续其 `cfp-000001…000041` 预留段；已在 `part_identity_registry.json` 登记为 active，当前 131 identities = 82 active legacy + 12 active opaque catalog parts + 37 reserved opaque parts）：

| part_id | 工程代号 | 显示名 | 角色 | 包络 (m) | 干质量 | 成本 |
|---|---|---|---|---|---|---|
| `cfp-000042` | `MB-X2-FAI-BARREL-F12-A` | 1.25 m Fairing Barrel | Barrel | 1.25 × 0.95 | 45 kg | 170 |
| `cfp-000043` | `MB-X3-FAI-BARREL-F25-A` | 2.5 m Fairing Barrel | Barrel | 2.5 × 1.15 | 115 kg | 300 |
| `cfp-000044` | `MB-X4-FAI-BARREL-F37-A` | 3.75 m Fairing Barrel | Barrel | 3.75 × 1.70 | 300 kg | 900 |
| `cfp-000045` | `MB-X2-FAI-NOSE-F12-A` | 1.25 m Fairing Nose Cone | Nose | 1.25 × 1.09 | 35 kg | 170 |
| `cfp-000046` | `MB-X3-FAI-NOSE-F25-A` | 2.5 m Fairing Nose Cone | Nose | 2.5 × 2.05 | 95 kg | 260 |
| `cfp-000047` | `MB-X4-FAI-NOSE-F37-A` | 3.75 m Fairing Nose Cone | Nose | 3.75 × 3.04 | 280 kg | 780 |

几何关系：每个尺寸的 `接口环 + 1 × 筒段 + 1 × 头锥` 高度等于旧整罩长度（S 2.20 m、M 3.40 m、XL 5.00 m），质量与成本之和也等于旧整罩数值（120/320/800 kg；500/900/2400）。因此旧 craft 的默认外形和数值连续。

身份与字段：

- `UPartDefinition::FairingRole`：`None / InterfaceRing / Barrel / Nose`。`bFairing` 只在接口环上为 `true`，继续作为 VAB 释放序列事件与抛罩触发件；筒段/头锥的 `bFairing=false`，但 `CosmFairing::IsFairingPart()` 为 `true`。
- `FairingLegacyHeightM` / `FairingLegacyMassKg` 仅接口环使用，记录旧整罩长度和质量，用于默认罩与旧档质量连续。
- `FCosmFairingConfig { Version, Petals, bLegacyShroud }` 同时挂在 VAB 部件实例与飞行 `FCosmVesselPartInstance` 上。
- `Version == 0` 表示旧档/旧 craft 里没有配置；读档/加载时迁移为 `Version = 1`。
- `bLegacyShroud == true` 仅表示「接口环在没有任何真实筒段/头锥时显示隐式旧整罩」。一旦挂上真实筒段/头锥，归一化清除该标记；抛掉隐式罩后也清除，接口环变成光环保留。

## 3. 玩家流程

1. 目录 → `STR` 或 `ALL` 中选择并放置 `2.5 m Fairing Interface Ring`（沿用 `fairing_m`）。
2. 目录中选择 `2.5 m Fairing Barrel` / `2.5 m Fairing Nose Cone`，挂到接口环或上一段的 **TOP** 节点；部件沿 +Z 无缝相接，可堆叠任意段数。新段自动继承所在堆叠的瓣数。
3. 在 3D 视图中**单击**任意接口环/筒段/头锥（不是拖动）→ 弹出 **FAIRING DESIGNER** 窗口；也可以在 Inspector 里按 `FAIRING DESIGN  /  PETALS`。单击释放序列里的整流罩后按该按钮同样可打开。
4. 窗口显示当前堆叠摘要（段数、高度、质量、抛罩碎片数），并列出 `2 / 3 / 4 / 6 PETALS` 按钮。点击任一按钮：
   - `SetFairingDesignerPetals()` 收集整条整流罩堆叠（通过父子链接连接的所有 fairing 部件），一次 `PushUndo()` 后把 `Petals` 同步到全部部件并 `RefreshCraft()`；
   - VAB 预览、外形、Inspector 文本、Vessel 定义快照立即更新；
   - 弹窗保持打开，可连续改瓣数；点 `DONE` 或点击暗色遮罩关闭。
5. 发射后 F9 / 抛罩按钮：每个筒段/头锥按自身瓣数生成 N 片独立 `ACosmDebris`（白色涂装），沿各自扇形中线法向弹开并带少量切向速度与自旋；所有筒段/头锥从飞船定义删除，**接口环保留**，质量仅扣除筒段/头锥。
6. 旧 craft 没有显式段时：接口环显示隐式旧罩（1 筒段 + 1 头锥，按直径取默认高度）；改瓣数会直接改该隐式罩的分瓣；F9 抛掉隐式罩（`2 × N` 片碎片），接口环变光环保留；添加任意真实筒段/头锥后隐式罩自动消失。

## 4. 规则与数据流

### 4.1 瓣数

- `CosmFairing::NormalizePetals()`：`<=2 → 2`，`3 → 3`，`4/5 → 4`，`>=6 → 6`。只有 2/3/4/6 是有效值。
- `NormalizeFairingAssemblies()`（VAB）：每次 `RefreshCraft()` 之前按整流罩堆叠归一化：
  - 堆叠以接口环的瓣数为准；没有环的堆叠以第一个部件为准；
  - 所有环/筒段/头锥的 `Version = 1`、`Petals` 同步；
  - 堆叠含任意筒段/头锥时清除所有 `bLegacyShroud`；
  - 仅有 `Version == 0` 的接口环且无任何真实段时，转为 `bLegacyShroud = true`。

### 4.2 搭建

- 段与环都使用现有 Top/Bottom 挂点；`MakeAttachTransform()` / `AddSymmetricParts()` 未改数学。
- `AddPart()` 为新部件调用 `DefaultConfigForPart()`：接口环默认 `Version=1, Petals=2, bLegacyShroud=false`；筒段/头锥沿父链向上找到最近整流罩部件，继承其瓣数。
- 拖动、重新吸附、`FIT`、Undo/Redo 全部沿用现有路径；`RefreshCraft()` 的归一化会重新同步被拖到另一堆叠的段。
- `DuplicateSelected()` 复制实例时保留 `Fairing` 配置。

### 4.3 视觉

- `CosmVesselFairingMesh.cpp` 用 `FMeshDescription` + `FStaticMeshAttributes` 在运行时构造规范化（直径 100 cm、高 100 cm）网格，`UStaticMesh::BuildFromMeshDescriptions()`（fast build + 盒碰撞）创建 transient 静态网格并 `AddToRoot()` 缓存：
  - 接口环 1 个：空心机加环 + 12 个凸起螺栓座，范围 z ∈ [−50, +50] cm；
  - 筒段/头锥 × 2/3/4/6 瓣的整段网格各 1 个（Base 层，供 VAB 预览、飞行、残骸通用）；
  - 单瓣网格各 1 个（仅抛罩碎片使用）。
- 瓣缝：每瓣角度 `[δ/2 + k·2π/N, (k+1)·2π/N − δ/2]`，`δ = 0.012 rad`；两瓣时为 180° 蚌壳式分瓣。筒段为带壁厚的圆柱壳弧；头锥为截断卵形（顶部保留约 8 cm 钝头平面）。
- 法线/切线/UV 显式写入；顺时针绕序（UE 正面），外侧、内侧、上下端面、分缝侧面均为封闭实体。
- `ComposeFairingLayers()`：
  - 筒段/头锥 Base 层 = 当前瓣数的整段网格，颜色 `Hull.CeramicWhite`、`Painted`；无额外细节层。
  - 接口环 Base 层 = 环网格，颜色 `Hull.Silver`、`Metal`；始终附加 1 层琥珀色识别环带；若 `bLegacyShroud` 为真，再附 2 层（筒段 + 头锥整段网格，按默认高度叠在环上方）。
- VAB `RebuildPreview()` / `RebuildDetailPreview()` / `UpdateVisualHighlights()` / Ghost 预览与飞行 `BuildPartVisuals()` 都使用 `CosmVesselVisuals::GetPartBaseMesh()` / `ComposePartLayers(..., &Instance.Fairing)`，所以预览与飞行一致。大于 256 件的批处理路径同样取 `GetPartBaseMesh()`；隐式旧罩在批处理路径只显示接口环（极端大船旧档的已知取舍）。
- 预览/飞出后运行时网格由进程内缓存共享，不写入存档。

### 4.4 抛罩

`AVessel::HasFairing()`：当前级以上存在任意筒段/头锥，或存在 `IsLegacyShroudActive()` 的接口环时为真。

`AVessel::JettisonFairings()`：

1. 收集 `Stage >= CurrentStage` 的筒段/头锥；收集隐式旧罩仍激活、且其整流罩堆叠中没有任何真实段的接口环（通过 `Links.ParentId` 向上追溯）。
2. `CosmFairing::AppendJettisonPetals()`：
   - 真实段：`Petals = NormalizePetals(Instance.Fairing.Petals)`，生成 N 个 `FPetalPlacement`；每片质量 = 段干质量 / N；位置为段中心，朝向叠加 `k·2π/N` 的局部 Z 旋转；径向取扇形中线方向。
   - 隐式旧罩：按环直径取默认筒段/头锥高度；质量 = `LegacyShroudMassKg − 环干质量`，其中 42% 给筒段、58% 给头锥，再除以 N；生成 `2 × N` 个碎片。
3. 每个碎片：`GetFairingPetalMesh(Role, Petals)` 单瓣网格，`CreateStyleMaterial(Painted, 白色)`，向径向外侧 3.6 m/s + 切向 1.2 m/s + 飞船角速度叉乘 + 参考系/船体速度，附带自旋；用现有 `ACosmDebris::InitDebris()` 生成，质量下限仍是 1 kg（`InitDebris` 原有行为）。
4. 任意碎片生成失败则销毁已生成碎片并返回 `false`，飞船定义保持不变，可重试。
5. 成功后从 `Survivor` 删除所有真实段；隐式旧环清除 `bLegacyShroud` 并保持 `Version=1`；接口环不删除；调用 `PruneLinks()` 与 `BuildModularAssembly()`。
6. 没有筒段/头锥且没有隐式旧环时返回 `false`（第二次抛罩 no-op）。

### 4.5 数值

- 筒段/头锥是普通 `UPartDefinition`，`ComputeStats()`、气动/压心、惯量、接地代理、零件数统计都自动计入；VAB 干质量与 `ComputeStats()` 一致。
- 接口环干质量只代表环本身；不再把整罩质量塞进环。旧档迁移时以旧整罩质量作为隐式罩总质量基准。

## 5. 存档与兼容性

- **世界存档**：`UCosmSaveGame::CurrentSchema` 仍为 6。`FCosmVesselPartSave` 新增可选 `FCosmFairingConfig Fairing`；旧档缺失为 `Version=0`，由 `CosmFairing::MigrateLegacyRing()` 迁移。`CaptureParts()` / `RestoreParts()` 负责复制并迁移。
- **旧世界存档迁移**：若旧档内嵌的 `StockGeneratedDefinition` 是旧全高 `fairing_s/m/xl`（`bFairing=true` 且 `FairingRole=None`），`RestoreParts()` 改用当前目录的接口环定义；实例变换按「旧底面不动」收缩到新环高度（例如旧 2.5 × 3.4 m 模型中心在 craft z=3.0 m → 新环中心 z=1.40 m、scale.z=0.20），并设置 `Version=1, Petals=2, bLegacyShroud=true`。旧档在该船未抛罩前显示 2 瓣隐式旧罩，抛罩后生成 4 片（2 瓣 × 筒段/头锥）碎片、接口环保留。
- **VAB craft JSON**：schema 仍为 1，可选新增每部件字段：
  ```json
  "fairing": { "version": 1, "petals": 4, "legacy_shroud": false }
  ```
  仅整流罩部件写入。加载旧 craft（无 `fairing` 字段）时接口环同样迁移变换并得到 2 瓣隐式旧罩；新 craft 读回保留瓣数与堆叠配置。
- **旧版本向后不兼容**：旧构建无 `cfp-000042…47` 目录项，无法加载含新增筒段/头锥的新 craft/存档，会按既有规则报告未知部件并保留当前状态；世界格式版本没有升高，因此这是已知的前向兼容边界。回滚到旧构建时应仅使用不含新段的存档/配方。
- 新部件的定义快照字段（`FairingRole` 等）随 `StockGeneratedDefinition` 写入；旧快照缺失时为 `None`/`0`。

## 6. 主要代码位置

| 位置 | 内容 |
|---|---|
| `Plugins/CosmVessel/.../Public/CosmVesselTypes.h` | `ECosmFairingPartRole`、`FCosmFairingConfig`、`UPartDefinition` 新字段、实例 `Fairing` |
| `Plugins/CosmVessel/.../Public/CosmFairing.h`、`Private/CosmFairing.cpp` | 瓣数规则、旧罩尺寸/质量、旧档迁移、抛罩分解 |
| `Plugins/CosmVessel/.../Private/CosmVesselFairingMesh.cpp` | 运行时环/整段/单瓣网格生成、缓存、图层组合 |
| `Plugins/CosmVessel/.../Private/CosmVesselPartCatalog.cpp` | 环目录改写、6 个筒段/头锥 seed、`ConfigureFairingPart()` |
| `Plugins/CosmVessel/.../Private/CosmVesselDamage.cpp` | `HasFairing()`、`JettisonFairings()` 多瓣抛罩 |
| `Plugins/CosmVessel/.../Private/CosmVesselAssembler.cpp`、`CosmVesselVisuals.*` | 飞行/预览图层与基网格选择 |
| `Source/CosmFoundry/.../Private/CosmVabSubsystem.cpp`、`Public/CosmVabSubsystem.h` | 堆叠归一化、弹出/关闭、瓣数设置、摘要、craft JSON |
| `Source/CosmFoundry/.../Private/CosmVabScreen.cpp`、`Public/CosmVabScreen.h` | FAIRING DESIGNER 模态窗、Inspector 按钮 |
| `Source/CosmFoundry/.../Private/CosmSaveSubsystem.cpp`、`Public/CosmSaveGame.h` | 世界存档字段捕获/恢复与旧档迁移 |

未修改：`Plugins/CosmCore`、`Plugins/CosmSignal`、`Plugins/CosmPlanetary`、`Plugins/CosmOrbital`、`Plugins/CosmColony`、`Content/`。

## 7. 验证

```powershell
.\Scripts\Build\Build.cmd
.\Scripts\Test\RunTests.cmd -TestFilter "CosmFoundry.Part.Fairing"
.\Scripts\Test\RunTests.cmd -TestFilter "CosmFoundry.Part.LegacyFairingDefault"
.\Scripts\Test\RunTests.cmd -TestFilter "CosmFoundry.Vab.FairingDesigner"
.\Scripts\Test\RunTests.cmd -TestFilter "CosmFoundry.Part."
.\Scripts\Test\RunTests.cmd -TestFilter "CosmFoundry.Vab."
```

- `CosmFoundry.Part.FairingJettison`：2.5 m 环 + 1 筒段 + 1 头锥、3 瓣；抛罩生成 6 片碎片、质量守恒 210 kg、环保留、二次调用 no-op。
- `CosmFoundry.Part.FairingPetalCounts`：2/3/4/6 瓣下碎片数为 `2 × N`，环保留，质量扣除段质量。
- `CosmFoundry.Part.LegacyFairingDefault`：无配置的旧环触发隐式罩 4 片碎片、质量 = 旧整罩 320 kg − 环 110 kg、环保留；旧全高变换迁移到底面不变、高度 0.20 m。
- `CosmFoundry.Part.FairingMeshGeneration`：运行时环/筒段/头锥/单瓣静态网格成功生成、包围盒符合 1 m 规范、不同瓣数缓存键不同。
- `CosmFoundry.Vab.FairingDesigner`：瓣数归一化；目录角色；沿 +Z 无缝堆叠；点击部件打开弹窗；从任意段设置瓣数后全堆叠同步并写入 Vessel 定义；干质量 3520 kg；Inspector 文本；craft JSON 往返；旧 craft 定义迁移、隐式罩、改瓣数、加真实段替换隐式罩。
- 手工验收：VAB 放置环 + 筒段 + 头锥；点击环/段弹出窗口；切换 2/3/4/6 瓣观察预览分瓣与碎片数摘要；`DONE` 关闭；发射后 F9 抛罩观察 N 片/段碎片与接口环保留。渲染截图与实机手测需在带 RHI 的编辑器中补做（本轮自动化无渲染通过）。

## 8. 已知边界

- 运行时生成的静态网格在非编辑器构建依赖 `bFastBuild=true` 路径；仅生成碰撞盒（`bBuildSimpleCollision`），VAB 拾取依赖盒代理，不提供逐瓣凸包碰撞。飞行碰撞仍使用部件物理代理，不使用渲染网格。
- 动态网格缓存永不释放（每会话 1 + 2×4×2 = 17 个单位网格，体量很小）；PIE/多世界共享。
- 重命名/显示名切换不会影响 `part_id`；新 ID 的注册表登记需随身份分支合并补做（见 §2）。
- 旧档内嵌快照若是 Mod 自定义整流罩（`bFairing=true` 但不在目录中的 `fairing_*`），仍按旧式单件环处理（隐式罩按目录直径默认值生成），不会替换为目录定义。
- 旧档的隐式罩碎片质量按「旧整罩质量 − 新环质量」计算；若 Mod 修改过旧整罩质量，质量守恒可能与新目录略有差异。
- `GetPartBaseMesh(Part, nullptr)`（例如 `GetPartMesh()` / 断裂碎片掉落的通用路径）对筒段/头锥按 2 瓣生成；真实抛罩与飞行/预览总传入实例配置。
