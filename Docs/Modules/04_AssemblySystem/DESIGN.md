# 04 · Assembly System — 技术设计

> 状态：Beta  
> 关键代码：  
> `Source/CosmFoundry/Private/CosmVabSubsystem.cpp`  
> `Source/CosmFoundry/Public/CosmVabTypes.h`  
> `Plugins/CosmVessel/Source/CosmVessel/Private/CosmVesselAssembler.cpp`

## 1. 编辑图

目录和拖放交互见[机库模型目录与移动](../../Design/VAB_CATALOG_AND_MOVEMENT.md)。目录使用单独的预览场景，缩略图不参与机库内射线拾取。拖动操作到松手时才写入撤销记录。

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
- `CosmVabGraph` 在显式父链之外检查相邻空间格中的接触件。格宽由装配中最大的部件尺寸与接触容差决定，覆盖旋转后的节点和径向接触。`PartsTouch` 统一计算几何接触，旧配方有多个候选父件时按原数组顺序遍历。
- 一次编辑完成时，`RefreshCraft` 计算主连通组件。预览按实际网格与颜色分组，通过命中的组件与实例序号找到部件索引。拖动中的子树直接更新实例变换，松开后重算连接与统计。
- 拖动部件和 `FIT` 只检查相邻格中的吸附目标，排除当前子树。目录拖放优先使用射线实际命中的部件。空白处的回退搜索按屏幕格查询可用挂点，在相机、视口、机库变换或装配变化后重新投影。

## 2. 编辑操作

| 操作 | 入口 | 说明 |
|---|---|---|
| 放置 | `AttachPending` / `AttachToPart` | 按当前选中件和挂点生成变换 |
| 删除 | `DeleteSelected` | 遍历显式子树，删除后重排剩余父索引 |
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
- `part_id` 无法解析、父索引越界或形成环时，拒绝整份配方。父链校验复用已验证的链段。
- 新增可选字段不升 schema；删除/改语义必须升 schema。

详见 `Docs/SAVE_AND_CRAFT_FORMATS.md`。

## 6. 发射

`StartLaunch` 校验当前装配。`FinishLaunch` 将通过校验的 `UVesselDefinition` 交给延迟生成的 `AVessel`。新船在 `BeginPlay` 根据该定义建立满燃料的第 0 级装配。定义按原部件顺序保留主连通组件，为重复的原版部件复用目录定义。

发射时写入：

- 轨道/地面初始状态。
- `CurrentStage` / 各级燃料。
- 站点方向/姿态。
- 会话 handoff（地表 ↔ 太空）。

## 7. 分离与分级

`AVessel::InputStage` 在当前级还有后续级时执行分离。

- 当前级有分离器时，该级所有部件组成一艘子船。子船从第 0 级开始，继承该级剩余燃料、姿态、角速度、速度参考天体和状态时刻。分离冲量以船体局部 m/s 表示，旋转到当前坐标轴后加到母船的体相对速度上。
- 当前级没有分离器时，每个释放的可视组件生成一个残骸。残骸以宇宙坐标和绝对速度推进。基准速度由母船体相对速度与参考天体在分离时刻的速度合成。
- 飞船定义达到 256 件时，飞行网格按级别、网格和颜色组成最多 128 个实例的批次。批次作为整体响应视觉弯曲或残骸运动，每个实例保留分离时的相对位姿。部件统计、模块和燃料仍按各自的部件或级别更新。
- 子船或本级全部残骸创建成功后，母船推进一级，移除本级可视批次和模块，保留其余模块的运行时状态并重算质量。最后一级保持在母船上。
- 径向分离器各自生成独立子船、对接及逐接头约束求解仍待实现。机库节点、批次和拾取索引均在运行时重建，沿用 craft schema 1。
- 世界存档中的 `DecouplerLinks` 为每个分离器保存各自的子件索引。同一级装入大量分离器时，这份列表会重复，占用的存档空间随分离器数量和本级部件数的乘积增长。

## 8. 失败模式

| 失败 | 现象 | 当前处理 | 后续 |
|---|---|---|---|
| 非法父节点 | 预览悬空/统计错误 | 验证错误 | 编辑时阻止 |
| 挂点重复 | 零件重叠 | `IsNodeOccupied` | 明确提示 |
| craft schema 过新 | 加载失败 | 拒绝并提示 | 迁移框架 |
| 发射时无地面高度 | 穿地/悬空 | PQS 高度 + 站点变换 | 统一 PQS 着陆 |
| 分离产生重叠 | debris 穿插 | 简化 | 分离冲量/父子轨道 |

## 10. 视觉组合与预览反馈（P0，2026-12-24）

- **纯视觉组合层**：`Plugins/CosmVessel/Source/CosmVessel/Public/CosmVesselVisuals.h` 定义 `EStyle`/`FLayer` 与 `ComposePartLayers`；基础层始终是自定义 `Visual.Mesh` 或目录原语，细节层仅在原语回退时按类别/能力生成（贮箱箍、发动机喷管/安装环、指令舱窗/舱门、分离器环、整流罩缝、伞包、太阳翼、电池条、翼条等）。
- **颜色与材质**：显式非默认 `Visual.Tint` 优先，否则按 `PartId` 稳定散列选角色色板；`Painted/Metal/EngineMetal/HeatShield/Foil/Accent` 使用 `BasicShapeMaterial`，单组件 `Glass/Solar/Emissive` 使用 `EmissiveMeshMaterial`；ISM 批次自动使用 lit 模板规避引擎 Emissive 材质缺少 `InstancedStaticMeshes` 使用标记的问题。
- **飞行侧**：`CosmVesselAssembler::BuildPartVisuals` 小/中型（<256 件）为每件创建基础主组件 + 挂接细节子组件（随主组件移动/销毁；`DestroyPartVisualTree` 负责清理），批量大型（≥256 件）保持基础 ISM 批处理与每部件一条 `OutMeshes` 记录，保证 10k 分离/残骸/柔性逻辑不变。
- **VAB 预览**：`PreviewBatches` 继续按 `(Mesh, Style, Color)` 合批并复用组件（拾取 `GetHitPartIndex` 偏移不变）；额外 `DetailMeshComponents` 绘制已连接件细节层；选中/悬停/对称组高亮与空闲节点标记使用独立 Emissive 组件池，选择/悬停不重建基础或细节批；Ghost 使用 Emissive 加色材质并输出 `attach/free/invalid` 三态与颜色；`ACosmVabHangar` 的红色障碍灯移到屋顶上方避免给停放飞船染色。
- **测试**：`CosmFoundry.Part.VisualComposer` 覆盖组合/色板/pivot/材质；`CosmFoundry.Vab.LargeCraftPreview` 覆盖 10k 基础+d细节批与高亮/节点标记；`CosmFoundry.Rendered.VabEditor` 覆盖 Ghost 三态、选中高亮与截图。设计/验收见 [VAB 建造与部件显示升级](../../Refactor/VAB_BUILD_AND_VISUAL_UPGRADE.md)。

## 10.1 数值 Transform 与对称联动（P1 第一批，2026-12-24）

- Inspector 的 `TRANSFORM (craft local cm / deg)` 通过 `ECosmVabTransformField` 暴露 `LocationX/Y/Z` 与 `Pitch/Yaw/Roll`；`GetSelectedTransformField` 读取当前值（Euler 分量归一化显示），`SetSelectedTransformField` 接受精确有限值并转成 `ApplySelectedTransformDelta`，限制位置 ±500 m / 角度 ±3600°，拒绝 NaN 且不改状态；一次提交调用一次 `PushUndo`，修改后 `RefreshCraft`。
- 变换存储在 `FCosmVabPart.Transform`（craft-local），`ApplyEditTransforms` 以每个对称成员自身中心为 pivot 移动/旋转其整棵子树；`CollectEditSubtree` 在 `bLinkSymmetryEdits=true` 时收集选中件子树 + 同 `SymmetryGroup` 其它成员子树。
- 对称映射：`FCosmVabPart.SymmetryMode`（`Radial/MirrorX/MirrorY`，craft JSON 可选 `sym_mode`，旧档缺省 Radial）；父件坐标系下 `MapSymmetryDeltaLocation` 对 Radial 用 `RotZ(2π*(PeerIdx-PrimaryIdx)/Count)` 旋转平移、对 MirrorX/Y 翻转 X/Y；`MapSymmetryDeltaRotation` 用 `S * R * S` 共轭旋转再转回 craft 空间。数值 Transform、`RotateSelected`、Gizmo 平移/Yaw、`MoveSelectedStage`、`DeleteSelected` 共用该机制；LINK OFF 仅操作选中件子树。
- `CosmVesselVisuals` 的 `EStyle` 继续保留旧枚举值，通过 `GetStyleSpec` 映射到 ART_DIRECTION 的 `Token/MaterialId`，色板统一由 `GetArtColorToken` 提供；后续替换为 Content 中 Master Material 时只改 `GetStyleTemplate/CreateStyleMaterial` 底层。

## 10.2 远端进机库、刚体残骸与稳定性修复（2026-12-24）

- **光照/曝光去抖**：`ACosmPlayerController::UpdateAtmosphereForAltitude` 仅当星球切换、是否有大气变化或 `|H - LastAtmosphereH| ≥ 0.02` 时重写 `SkyAtmosphere`/`SkyLight`；PostProcess 的 bias/bloom/saturation 目标与现值相同时跳过；`ACosmosLightingRig` 强度写入去重（`GetSkyIntensitySetCount()`）。`CosmSpaceSky.cpp`/`CosmosLightingSubsystem.cpp` 不保留临时诊断日志。
- **残骸刚体与碰撞**：`CosmRigidBodyCollision.h/.cpp` 提供双精度胶囊–胶囊窄相；`ACosmDebris` 保存 `UniAttitude`、转动惯量、胶囊尺寸、`ApplyCollisionImpulse`/`TranslateUniverse`/`CollisionCount`；`UCosmRigidBodyCollisionSubsystem` 在 `OnWorldPostActorTick` 对同 SOI、非 rails、非隐藏、非 docked 的船–船、船–残骸、残骸–残骸做冲量/摩擦/位置分离，0.25 s 出生宽限，碰撞唤醒 landed-sleep 船体；`AVessel` 仅新增 public 辅助 API（胶囊近似、相对点冲量、相对平移、唤醒）。
- **VAB 站点锚定与远端入口**：`UCosmVabSubsystem` 用 `VabPinBody/VabSiteBodyFixedM/VabSiteBodyFixedRot/bVabBodyFramePinned` 将 VAB 基地固定在选中站点的 body-fixed 坐标；`ACosmPlanetActor::SetVisualRotationFrozen` 冻结 VAB 内星球视觉自转；`UCosmOriginSubsystem::RebaseWorldToUniverseOrigin` 通过引擎 `SetNewWorldOrigin` 整体平移并刷新 SkyLight/SkyAtmosphere 代理；`ResolveVabPadAtEpoch` 在 LAUNCH 时按当前真实 `BodyNow` 计算发射台位置/朝向；`ExitVab` 恢复真实自转、重新定位保留机库并按真实时刻 `SetBodyAnchor`，`SyncNow(false)` 避免把自转速度提前灌入同帧新船（保持 `CareerFirstFlight` 的 `CanRecover` 与基线零体相对速度）。
- **F2 调试绑定冲突**：`ACosmPlayerController::InitInputSystem` 移除 `PlayerInput->DebugExecBindings` 中与玩法键冲突的 F2/F3/F4/F9 且命令含 `viewmode`/`shot` 的条目，阻止 `BaseInput.ini` 的 `F2 → viewmode unlit` 在 `-game` 中触发。
- **验收**：`CosmFoundry.Flight.LightingNoPeriodicReset`、`Vessel.DebrisCollisionCapsule`、`Flight.DetachedPartRigidBody`、`Flight.VabSitePinAndLaunch`、`Flight.VabFarEntryAndLaunch`、`Flight.Landing.TouchdownTakeoff`、`Flight.Landing.GuidedTouchdownTakeoff`、`Flight.VisualizationWindows`（F2）与全量回归，见 [稳定性修复验证](../../Verification/STABILITY_VAB_RIGID_DEBRIS_2026-12-24.md)。

## 9. 验证方式

- 构建：`Scripts/Build/Build.ps1`
- 手工：VAB 放置/对称/分级/保存/加载/发射。
- 自动化建议：
  - `CosmFoundry.Assembly.AttachGraph`
  - `CosmFoundry.Assembly.Symmetry`
  - `CosmFoundry.Assembly.AutoStage`
  - `CosmFoundry.Assembly.CraftSchema`
  - `CosmFoundry.Assembly.StatsMatchFlight`
