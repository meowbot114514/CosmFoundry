# VAB P1 第一批：ART_DIRECTION、数值 Transform 与对称组联动验证（2026-12-24）

> 范围：按[ART_DIRECTION](../Design/ART_DIRECTION.md) 与 [VAB 建造与部件显示升级](../Refactor/VAB_BUILD_AND_VISUAL_UPGRADE.md) 落地美术 Token/EStyle 映射，并实现 P1 第一批建造交互：VAB Inspector 数值 Transform 面板、对称组联动变换/分级/删除与 LINK 开关。
> 结论：**通过**（Editor **225/225**、`CosmFoundry.Part.VisualComposer` PASS、`CosmFoundry.Vab.TransformPanel` PASS、`CosmFoundry.Vab.LargeCraftPreview` PASS、`CosmFoundry.Rendered.VabEditor` PASS、Baseline+Flight **74/74**、RenderedGame **4/4**、ManualScale **1/1**、Lab **核心77/77 + 渲染1/1**、smoke/Monitor **PASS**）。
> 边界：不修改 `UVesselDefinition` / `FCosmPartPhysicsSpec` / 存档主 schema / 三维物理与碰撞；`FCosmVabPart.SymmetryMode` 仅作为 craft JSON 可选字段 `sym_mode`，旧档缺省 `Radial`。

## 1. ART_DIRECTION 与 EStyle → Token 映射

### 1.1 文档

新增 [Docs/Design/ART_DIRECTION.md](../Design/ART_DIRECTION.md)：
- **Grounded Industrial Aerospace** 方向与形状/细节密度规则；
- 制造色板（`Hull.* / Metal.* / Shield.* / Foil.* / Solar.* / Accent.Amber / Status.Green / Signal.Cyan / Rubber.Dark / Glass.Window`）；
- 信号/交互色板（`Signal.Select/Hover/Symmetry/Node/GhostAttach/GhostFree/GhostInvalid/Danger/Warning`）；
- 自然/星球色板（`World.OceanDeep/OceanShelf/SandWet/SandDry/Rock/RockCliff/Snow/Ice/Regolith/CraterRim/Basalt/Ash`）；
- 材质族表（`M_Cosm_Painted/BareMetal/EngineAlloy/HeatShield/Foil/Glass/Solar/Accent/Emissive`，金属度/粗糙度范围与无资产回退模板）；
- VAB 摄影棚/星球光照、Content 资源命名、验收与 P0–P3 落地表。

### 1.2 代码映射（`CosmVesselVisuals.h/.cpp`）

- 新增 `FCosmStyleSpec GetStyleSpec(EStyle)`，映射 9 个旧 `EStyle`：

| EStyle | Token | MaterialId |
|---|---|---|
| `Painted` | `Cosm.Surface.Painted` | `M_Cosm_Painted` |
| `Metal` | `Cosm.Surface.BareMetal` | `M_Cosm_BareMetal` |
| `EngineMetal` | `Cosm.Surface.EngineAlloy` | `M_Cosm_EngineAlloy` |
| `HeatShield` | `Cosm.Surface.HeatShield` | `M_Cosm_HeatShield` |
| `Foil` | `Cosm.Surface.Foil` | `M_Cosm_Foil` |
| `Glass` | `Cosm.Surface.Glass` | `M_Cosm_Glass` |
| `Solar` | `Cosm.Surface.Solar` | `M_Cosm_Solar` |
| `Accent` | `Cosm.Surface.Accent` | `M_Cosm_Accent` |
| `Emissive` | `Cosm.Signal.Emissive` | `M_Cosm_Emissive` |

- 新增 `GetArtColorToken(FName Token, Fallback=mid-gray)`，内置 ART_DIRECTION 全部制造/信号/自然色板（sRGB 转线性以 `FLinearColor::FromSRGBColor` 注册；未知 Token 返回 Fallback）。
- `ResolveBaseColor` 不再硬编码颜色，按角色读 Token：SRB `Hull.CeramicWhite`、发动机 `Metal.Gunmetal/ScorchedBronze/DarkAlloy`、防热盾 `Shield.Carbon`、指令舱 `Hull.CeramicWhite/Silver`、贮箱 `Hull.Silver/SteelBlue/CeramicWhite`、太阳翼/分离器/结构 `Hull.SteelBlue`、整流罩 `Hull.CeramicWhite`、降落伞 `Accent.Amber`、翼面 `Hull.Silver`、电池/公用/科学走对应 Token；显式非默认 `Visual.Tint` 仍优先。
- 细节常量改读 Token：`Metal.DarkAlloy`、`Metal.Gunmetal`、`Accent.Amber`、`Glass.Window`、`Solar.DeepBlue`、`Status.Green`、`Solar.Frame`。
- VAB 高亮/节点/Ghost 颜色改为 `Signal.Select/Hover/Symmetry/Node/GhostAttach/GhostFree/GhostInvalid`（`CosmVabSubsystem.cpp`）；Ghost 状态比较测试仍通过（linear R/G 关系保持）。
- ISM 无资产回退规则保留：单组件用 Emissive 模板，ISM 批次用 lit `BasicShapeMaterial`，不产生 missing usage 警告。

## 2. VAB 数值 Transform 面板与对称组联动

### 2.1 数据/API

- `FCosmVabPart` 新增 `ECosmVabSymmetryMode SymmetryMode = Radial`；`AddSymmetricParts` 写入当前 `SymmetryMode`；`SaveCraft` 写 `sym_mode`，`LoadCraftFile` 读取（缺失按 Radial，越界钳制 0–2）；旧 schema 1 文件仍可读。
- `CosmVabTypes.h` 新增 `ECosmVabTransformField { LocationX, LocationY, LocationZ, Pitch, Yaw, Roll }`。
- `UCosmVabSubsystem` 新 API：
  - `double GetSelectedTransformField(Field) const`
  - `FString GetTransformFieldText(Field) const`（无选中返回 `-`；位置 `%.2f`，角度 `%.1f`）
  - `bool SetSelectedTransformField(Field, Value)`：位置范围 ±50000 cm、角度 ±3600°、非有限值拒绝并 `Notify`；精确写入为单事务 Undo；位置字段计算 delta 后调用 `ApplySelectedTransformDelta`，角度字段按当前归一化 Euler 分量求 delta 后以旋转增量应用。
  - `bool ApplySelectedTransformDelta(DeltaLocCm, DeltaRotDeg)` / `Scoped Undo` / `RefreshCraft`。
  - `ToggleSymmetryLink()` / `IsSymmetryLinkEnabled()` / `GetTransformLinkSummary()`，默认 LINK ON。
- 对称联动核心：
  - `CollectEditSubtree` 收集选中件子树 +（LINK ON 时）同 `SymmetryGroup` 所有其它成员及其子树（去重）。
  - `MapSymmetryDeltaLocation`：父件局部空间下 Radial 以 `2π*(PeerIndex-PrimaryIndex)/Count` 绕 Z 旋转平移增量，MirrorX/Y 翻转 X/Y；Parent 旋转负责 craft/parent 空间变换。
  - `MapSymmetryDeltaRotation`：父件局部下 `S * R * S` 共轭（Radial `S=RotZ(angle)`，Mirror `S=diag(-1/+1,1/-1,1)`）。
  - `ApplyEditTransforms`：以每个对称成员起始中心为 pivot，将各自平移/旋转增量应用到其整棵子树（位置 = pivot + Δp + ΔR·(startPos-pivot)，旋转 = ΔR·startRot），保留 scale。
- 所有入口接入：
  - 数值 Transform 位置/角度；
  - `RotateSelected`（Yaw +90°/Pitch +180°）；
  - Gizmo 平移/Yaw：`TryBeginGizmoDrag` 用 `CollectEditSubtree` 收集完整联动编辑集，`ApplyGizmoTranslation/Yaw` 从 start transforms 重新计算并在 snap 时组合 `Delta+Adjustment` 重算；`EndGizmoDrag` 的 RefreshCraft 清理；
  - `MoveSelectedStage`（LINK ON 时同组全部成员同步加 Delta 并钳制 0–7）；
  - `DeleteSelected`（LINK ON 时删除选中及同组所有成员子树，Undo 可恢复）；
  - LINK OFF 时上述操作只作用于选中件子树。
- 未纳入本批：直接鼠标拖动 `PartDrag` 对称联动、多选/框选、子树/整级选择、Alt 单件隔离、运行时改对称数量。

### 2.2 Slate Inspector

- `SCosmVabScreen::BuildInspectorPanel` 新增 `TRANSFORM (craft local cm / deg)` 区：
  - 两行三列：`X/Y/Z` 与 `P/Y/R`，均为 `SEditableTextBox`，`Text_Lambda` 绑定 `GetTransformFieldText`，`OnTextCommitted` 解析有限数字后调用 `SetSelectedTransformField`（非法文本 `Notify` 提示）；
  - `LINK` 按钮调用 `ToggleSymmetryLink`，旁边动态显示 `GetTransformLinkSummary()`；
  - 保留现有 `PLACEMENT/SYMMETRY/GIZMO` 与 `TOP/BOTTOM/RADIAL/ROT/DUP/DEL/S-/S+/AUTO-STAGE/FIT/SNAP` 操作。
- `SCosmVabScreen.h` 增加 `MakeTransformField` 声明并包含 `CosmVabTypes.h`。

## 3. 自动化与实测

### 3.1 `CosmFoundry.Part.VisualComposer`（扩展，PASS）

日志：`Saved\Logs\Tests-20261224-113304.log`（Editor 225 项全量内）/专项 `Tests-20261224-113021.log`。
新增验证：
- `Painted→Cosm.Surface.Painted/M_Cosm_Painted`、`Emissive→Cosm.Signal.Emissive`、`EngineMetal→M_Cosm_EngineAlloy`；
- 9 个 `EStyle` 枚举值全部映射到预期 `Cosm.Surface.*`/`Cosm.Signal.Emissive` 且 MaterialId 以 `M_Cosm_` 开头；
- `Hull.CeramicWhite` 查询等于 `FLinearColor::FromSRGBColor(FColor(0xD8,0xD5,0xCA))`；Signal 与 Hull Token 不混淆；未知 Token 返回 Fallback；
- 原有全目录细节层数/色板/pivot/自定义 Mesh/材质模板断言保持通过。

### 3.2 `CosmFoundry.Vab.TransformPanel`（新增，PASS）

日志：`Saved\Logs\Tests-20261224-113021.log`（专项 7 项）/`Tests-20261224-113304.log`（Editor 225 项全量）。手动 9 件样本（根贮箱、MirrorX 翼 A/B 及各自子件、Radial 4 翼）：
- `GetTransformFieldText(LocationX)` 初始 `0.00`；`SetSelectedTransformField(LocationX, 20)` 移动根及其全部子树（FinA/子件/FinB/子件/Radial0 全部 +20 X），Undo 恢复；
- FinA X=130：FinA→(130,0,180)、子件→(170,0,220)，MirrorX peer FinB→(-130,0,180)、子件→(-170,0,220)，根不动；
- FinA Yaw=30：`GetTransformFieldText` 为 `30.0`，FinA yaw=30°，peer FinB yaw=-30°，两侧中心保持不变；
- Radial 组首件 X=120（Δ+20）：四件分别到 (120,0,180)/(0,120,180)/(-120,0,180)/(0,-120,180)；
- `MoveSelectedStage(1)` 使 FinA/FinB 同到 stage 1，Radial 组保持 stage 0；
- LINK OFF 后 FinA X=140 仅 FinA/子件移动，peer 静止；LINK 重新开启；
- LINK ON `DeleteSelected` 删除 group 两个子树（4 件），Undo 恢复全部 9 件；
- Yaw=NaN 与 X=60000 均返回 false 且原变换不变。
测试期间无 missing material usage/ensure 失败。

### 3.3 `CosmFoundry.Rendered.VabEditor`（扩展，PASS）

- 日志：`Saved\Logs\RenderedGameplayTests-20261224-113103.log`，1/1 PASS。
- 新 Inspector 面板在真实游戏视口成功创建与渲染，Ghost 三态（`attach/free/invalid`）与颜色关系仍通过；批色日志反映 Token 线性色：
  `RBTest:Vab:Visual connected=7 detailBatches=2 detailInstances=9 batches=[n=2 rgb=0.10,0.13,0.16 style=0] [n=5 rgb=0.39,0.43,0.47 style=0]`
- 截图：`Saved\Screenshots\VabEditor_P0_20261224.png`，文档副本 [VAB_P1_VabEditor_20261224.png](VAB_P1_VabEditor_20261224.png)（选中高亮/油箱带/翼面可辨；UI 不在截图中，仅状态与构图证据）。
- 既有 `CosmFoundry.Vab.LargeCraftPreview` 10k 基础批/20k 细节实例/高亮/节点标记断言仍 PASS。

## 4. 最终全量回归

| 检查 | 结果 | 日志/报告 |
|---|---|---|
| Editor 构建 | **BUILD SUCCEEDED** | `Saved\Logs\Build-CosmFoundryEditor-Development-20261224-113011.log` |
| 编辑器全量 `CosmFoundry` | **225/225 PASS**（新增 `Vab.TransformPanel`） | `Saved\Logs\Tests-20261224-113304.log` |
| 玩法 `CosmFoundry.Baseline+CosmFoundry.Flight` | **74/74 PASS** | `Saved\Logs\GameplayTests-20261224-113346.log` |
| RenderedGame 4 项 | **4/4 PASS** | `Saved\Logs\RenderedGameplayTests-20261224-114218.log` |
| `CosmFoundry.Rendered.VabEditor` | **1/1 PASS** | `Saved\Logs\RenderedGameplayTests-20261224-113103.log` |
| `CosmFoundry.Performance.ManualScale` | **1/1 PASS** | `Saved\Logs\GameplayTests-20261224-114306.log`；报告 `PERF-004-20261224-034322-001`（count=126544，mean=0.007919，median=0.008497，p95=0.011802，p99=0.027303，max=1.359701 ms） |
| Lab 脚本 `RunRigidBodyLab.ps1 -Station all` | **核心 77/77 + 渲染 1/1 PASS + 9 张截图** | `Saved\Logs\RigidBodyLab-20261224-114337.log`；核心 `Saved\Logs\Tests-20261224-114337.log`；渲染 `Saved\Logs\RenderedGameplayTests-20261224-114405.log` |
| 自动转移 smoke | **PASS** | `Saved\Logs\AutoTransferSmoke-20261224-114445.log` |
| 桌面监测 `Tools\FlightMonitor\Test.ps1` | **PASS** | `Saved\Tools\Test-00373481506449d781505769779bd1d1` |

## 5. 已知边界与后续

1. 本批数值字段为 craft-local 绝对坐标/角度（直接键入目标值即可做精确设置；位置每次提交以当前值求 delta）；尚无单独的“相对/增量”模式切换、滑条/步进按钮或框选多件统一赋值，后续 P1 加入。
2. 对称组联动已覆盖数值 Transform、Gizmo 平移/Yaw、`RotateSelected`、Stage 与 Delete；直接鼠标拖动 `PartDrag` 仍只移动选中子树、运行时改 SymmetryCount、Alt 单件隔离与撤销分组选择尚未实现，列入 P1 后续。
3. 旧 craft JSON 无 `sym_mode` 时按 `Radial` 处理；Mirror 模式旧档若被重新保存将写为 Radial，这是首版兼容策略（不升 schema）；如后续需要严格恢复旧 Mirror 组，可从几何/父件关系推断或加载 UI 提示。
4. `ART_DIRECTION` 的 `M_Cosm_*` 目前只是规范 MaterialId + 当前 `BasicShapeMaterial/EmissiveMeshMaterial` MID 回退实现；Content 中正式 PBR Master/MaterialInstance、trim/decal 与 LOD 属于 P2。UI 面板颜色本身尚未全面 Token 化。
5. 星球 `World.*` Token、`M_Cosm_Terrain_Blend/Ocean/Atmosphere` 与固定太阳 LookDev 属于 P3；CPU 权重/颜色回退保持现状，不在本批改动地形/碰撞/缓存版本。
6. 本批未改动物理、气动、分级、残骸、存档主 schema 或 `AVessel` 公共 API；新增 `FCosmVabPart.SymmetryMode` 仅影响 VAB 对称组编辑与可选存读。
