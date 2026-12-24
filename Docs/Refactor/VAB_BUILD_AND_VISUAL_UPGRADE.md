# VAB 机库建造与部件显示升级设计（2026-12-24）

> 状态：P0 已实现并验证（2026-12-24）；P1 第一批（数值 Transform + 对称组联动 + ART_DIRECTION Token 映射）已实现并验证（2026-12-24）；P1 其余/P2 待实施。
> 关联：[VAB_Design](../VAB_Design.md)、[ART_DIRECTION](../Design/ART_DIRECTION.md)、[04 Assembly System](../Modules/04_AssemblySystem/DESIGN.md)、[部件物理/视觉解耦](ROCKET_PART_PHYSICS_PLAN.md)、[04 进度](../Modules/04_AssemblySystem/STATUS.md)、[P0 验证](../Verification/VAB_P0_VISUAL_FEEDBACK_2026-12-24.md)、[P1 验证](../Verification/VAB_P1_TRANSFORM_ART_2026-12-24.md)
> 基线：`47aeffe`（T4 完成）；不改动 `UVesselDefinition` 物理字段、存档 schema 与默认飞行行为。

## 1. 背景与现状

机库已具备节点编辑图、目录拖放/直接拖动、对称放置、3D gizmo/吸附、分级与释放顺序、撤销重做、craft JSON、发射与批量预览。但当前显示和交互存在以下限制：

1. **部件显示同质化**：`UCosmVabSubsystem::RebuildPreview` 与 `CosmVesselAssembler::BuildPartVisuals` 都只按 `(UStaticMesh*, Tint)` 分批，目录部件的 `Visual.Mesh` 为空时全部退化为基础几何体（圆柱/圆锥/方块/球）+ `BasicShapeMaterial` 纯色；发动机、贮箱、指令舱、分离器、太阳翼缺乏可辨识细节。
2. **状态反馈弱**：预览不区分选中、悬停、对称组；`DrawGizmo` 只有调试线；断开件变红但没有额外强调；3D 可连接节点只存在于屏幕/命中逻辑，视口内没有节点标记。
3. **Ghost 预览简陋**：`BeginCatalogDrag`/`UpdateGhostPreview` 使用不透明 `BasicShapeMaterial`，只区分绿色（节点吸附）与橙色（自由放置），没有发光/半透明感，也不显示吸附节点位置。
4. **对称/多选**：对称只在放置时生成副本，后续编辑不联动；无多选/框选、无数值 Transform 面板（属 P1）。
5. **目录表现**：文本列表，无缩略图/视觉原型预览（属 P1）。

## 2. 设计原则

1. **视觉与物理严格解耦**：只改 `FCosmPartVisualSpec` / 渲染组合层，不触碰 `Physics.SizeM`、`CenterOfMassM`、惯量、碰撞代理、质量/推力/气动/存档 schema。
2. **VAB 与飞行共用组合逻辑**：新增 `CosmVesselVisuals` 纯视觉组合模块，输出“基础层 + 细节层”描述；VAB 与 `CosmVesselAssembler::BuildPartVisuals` 共同消费，避免两套显示漂移。
3. **保持批处理**：基础层与细节层均按 `(Mesh, Style, Color)` 合批到 `UInstancedStaticMeshComponent`；10k 部件 `CosmFoundry.Vab.LargeCraftPreview` 不因新显示退化为逐件组件爆炸。
4. **状态显示不重建主预览**：选中/悬停/对称组高亮使用独立轻量叠加组件/ISM（`EmissiveMeshMaterial` 加色发光），不触发 `RebuildPreview()` 全量重建。
5. **兼容优先**：`FCosmPartVisualSpec` 现有字段语义不变；程序化细节仅在 `Visual.Mesh` 未指定时生成，自定义 Mesh 仍以其为唯一天体外观；`Visual.Tint` 非默认时继续优先使用用户指定颜色。

## 3. 部件显示设计（P0）

### 3.1 共享组合模块 `CosmVesselVisuals`

文件：`Plugins/CosmVessel/Source/CosmVessel/Public/CosmVesselVisuals.h`、`Private/CosmVesselVisuals.cpp`。

```cpp
namespace CosmVesselVisuals
{
    enum class EStyle : uint8
    {
        Painted, Metal, EngineMetal, HeatShield, Foil,
        Glass, Solar, Accent, Emissive
    };

    struct FLayer
    {
        UStaticMesh* Mesh = nullptr;
        FTransform Transform = FTransform::Identity; // craft/part local, cm
        FLinearColor Color = FLinearColor::White;
        EStyle Style = EStyle::Painted;
        bool bBase = false;
    };

    COSMVESSEL_API UStaticMesh* LoadShapeMesh(ECosmPartShape Shape);
    COSMVESSEL_API FTransform GetBaseTransform(
        const UPartDefinition& Part, const FTransform& InstanceTransform);
    COSMVESSEL_API void ComposePartLayers(
        const UPartDefinition& Part,
        const FTransform& InstanceTransform,
        TArray<FLayer>& OutLayers);
    COSMVESSEL_API UMaterialInterface* GetStyleTemplate(EStyle Style);
    COSMVESSEL_API UMaterialInstanceDynamic* CreateStyleMaterial(
        UObject* Outer, EStyle Style, const FLinearColor& Color);
}
```

- `GetBaseTransform` 保持现有 pivot 修正语义：`InstanceTransform` 平移增加 `Rotation.RotateVector(Part.GetVisualPivotCm())`。
- `ComposePartLayers` 第 0 层为 `bBase=true` 基础层；后续为细节层。没有 `Visual.Mesh` 时根据类别生成程序化细节；有自定义 `Mesh` 时仅输出基础层。
- 颜色优先级：显式非默认 `Visual.Tint` > 类别/部件角色默认色板（按 `PartId` 稳定散列选色）；保证同一部件每次加载颜色确定。
- 细节层规则（基础几何体回退时）：
  - 贮箱：上/下金属加强箍（Cylinder 略大于直径）；
  - 发动机/固体助推器：底部喷管裙/深色热防护 + 顶部安装环；SRB 带环；
  - 指令舱：观察窗暗色玻璃环 + 侧舱门/底部金属环；
  - 分离器：琥珀色/深色识别环；
  - 整流罩：底部接缝环；
  - 降落伞：顶部伞包色环；
  - 太阳翼：顶部深蓝太阳能板面；
  - 着陆腿：底部脚垫；
  - 电池（非指令舱）：顶部状态发光条；
  - 机翼：翼尖/前缘条带；
  - 防热盾：底部深色烧蚀层。
- 材质风格（P0 先用引擎内置材质参数实现，后续替换为项目 PBR 材质不影响接口）：
  - `Painted/Metal/EngineMetal/HeatShield/Foil/Accent` 使用 `BasicShapeMaterial`，按风格调整色调并保留 `Color` 参数；
  - `Solar/Glass/Emissive` 在单个 `UStaticMeshComponent` 上使用 `EmissiveMeshMaterial` 的自发光 `Color`；
  - 引擎 `EmissiveMeshMaterial` 未声明 `InstancedStaticMeshes` 使用标记，因此 ISM 批次（VAB 基础/细节批、大型飞行批次）自动回退到带颜色的 `BasicShapeMaterial`，避免运行期 missing usage 警告/默认材质替换；选中/悬停/节点高亮、Ghost 与中小型飞行细节子组件保留自发光效果；
  - `CreateStyleMaterial(..., bForInstancing)` 返回 MID，调用方只负责设置到组件。

### 3.2 飞行侧接入

- `CosmVesselAssembler::BuildPartVisuals` 使用 `ComposePartLayers` 生成基础层（保持 `OutMeshes/Stages` 每部件一条主组件，因此 10k 分批、分离残骸、柔性视觉偏移与现有测试继续有效）。
- 非批量（<256 件）飞行器在主组件上附加细节子组件（命名 `PartDetail_*`），随主组件一起移动/销毁；批量大型飞船保留基础层 ISM 以确保性能。
- 组件清理：`RemoveReleasedVisuals` 与 `AVessel::BuildModularAssembly` 重建前递归销毁主组件的细节子组件，避免残留。

### 3.3 VAB 预览与状态反馈

`UCosmVabSubsystem` 改动：

- **基础层**：`PreviewBatches` 仍按“网格 + 风格 + 颜色”合批，复用与 `GetHitPartIndex` 逻辑不变；批结构增加 `Style` 字段，变换使用 `ComposePartLayers` 的基础层变换（让 VAB 也正确显示 pivot 修正）。
- **细节层**：新增 `DetailMeshComponents` 批处理 ISM（不参与可见性拾取），在 `RebuildPreview` 后重建；不镜像 `PreviewBatches`，保持旧 10k 测试的“单基础批”语义。
- **高亮叠加**：
  - `SelectionHighlightMesh`：选中件，加色亮黄，略放大；
  - `HoverHighlightMesh`：悬停件（非选中），青白；
  - `SymmetryHighlightMesh`：选中件所属对称组其它成员，青绿；
  - 所有高亮使用 `EmissiveMeshMaterial`、无碰撞、不投影阴影；在 `SetSelectedIndex`、`UpdateHover`、`RefreshCraft`、`ClearPreview` 时增量更新，不重建主批。
- **3D 节点标记**：在选中/悬停件的空闲 Top/Bottom 节点处绘制绿色发光球（掉落目标附着点更大绿色提示）；使用单组件池而非 Emissive ISM，避免材质 usage 回退。
- **Ghost**：
  - 基础网格取 `ComposePartLayers` 基础层，材质改为 `EmissiveMeshMaterial` 加色发光（近似半透明全息效果），绿色 = 节点吸附，黄色 = 自由放置，红色 = 无效/越界（无合法变换时隐藏）；
  - `UpdateGhostPreview` 按对称数量显示对应 Ghost 并读取基础层变换，同时驱动节点标记；
  - 保留 `CosmVabDrag` 现有日志字段并新增 `GhostState`/`LastGhostColor` getter 便于回归。
- **机库红色障碍灯与建造台补光**：`BaseBeacon` 与其红色点光原先位于 `z=52/53 m` 的机库室内正上方，直接给停放飞船染红；P0 将其移到屋顶上方 `z=201.2/201.6 m`（半径 60 m）并在建造台附近增加 3 盏中性主/补光（150k/120k/100k lumens，28–30 m）保证部件本色可读。

## 4. 建造交互设计（P1）

### 4.0 P1 第一批实现（2026-12-24）

- **ART_DIRECTION + EStyle 映射**：新增 [ART_DIRECTION.md](../Design/ART_DIRECTION.md)，`CosmVesselVisuals::GetStyleSpec(EStyle)` 返回 `Token / MaterialId`（`Cosm.Surface.*`/`Cosm.Signal.Emissive`、`M_Cosm_*`）；`GetArtColorToken` 提供制造/信号/自然色板查询，`ResolveBaseColor` 与 VAB 高亮/Ghost 改读 Token，旧 `EStyle` 枚举值保留。
- **数值 Transform 面板**：Inspector 新增 `TRANSFORM (craft local cm / deg)`：X/Y/Z 在整船局部 cm、Pitch/Yaw/Roll 度；回车提交，精确值（不强制吸附），位置限制 ±500 m、角度限制 ±3600°，拒绝 NaN/非法输入；每次提交单事务 `Undo`；`LINK` 按钮切换对称组联动并显示状态；`GetTransformFieldText` 给 Slate 属性绑定显示（无选中显示 `-`）。
- **对称组联动**：`FCosmVabPart` 记录 `SymmetryMode`（`Radial/MirrorX/MirrorY`，craft JSON 以可选 `sym_mode` 保存，旧档缺省 Radial）。新增 `MapSymmetryDeltaLocation/Rotation`：Radial 按 `2π*(idxPeer-idxPrimary)/Count` 旋转平移增量并共轭旋转增量，MirrorX/Y 翻转局部 X/Y 平移、矩阵共轭旋转；`ApplyEditTransforms` 对选中件和每个对称成员的整棵子树应用各自映射。数值 Transform、`RotateSelected`、Gizmo 平移/Yaw（`GizmoSubtree` 扩为联动编辑集）、分级、删除均按 LINK 状态联动；直接鼠标拖动 `PartDrag` 的联动与多选框选列入后续批次。
- **UI 状态**：Inspector 的 LINK 摘要显示当前对称组联动状态；验证/错误提示仍通过 `Notify`。
- **未纳入本批**：多选/框选、子树/整级选择、分级卡 3D 聚焦与释放构型预览、目录缩略图/Δ 统计、VAB 固定棚曝光完整三灯/PBR 资产。

### 4.0.1 稳定性修复与远端进机库（2026-12-24）

- **F2 与引擎调试绑定冲突**：`BaseInput.ini` 在 `-game` 下仍执行 `F2 → viewmode unlit`（另 F3 lit、F4 lit_detaillighting、F9 shot showui），导致打开可视化 Hub 的同时场景切到无光照纯底色。`ACosmPlayerController::InitInputSystem` 移除这些与玩法键冲突的 `DebugExecBindings`（保留 F1/F5/F11）；`VisualizationWindows` 增加模拟 F2 与 `ViewModeIndex` 回归。
- **VAB 远端进机库 / 发射台锚定**：新增 `ACosmPlanetActor::SetVisualRotationFrozen`、`UCosmOriginSubsystem::RebaseWorldToUniverseOrigin`、`UCosmVabSubsystem::ResolveVabPadAtEpoch` 与 `VabPinBody/VabSiteBodyFixedM/Rot`。远端进入时机库不再回退到飞船轨道姿态；VAB 内星球视觉自转冻结、世界原点整体 rebase 到站址；LAUNCH 用真实当前 `BodyNow` 的 body-fixed 发射台位置/朝向生成新船，不再埋入地下；`ExitVab` 恢复真实自转并 `SyncNow(false)` 保留发射同帧基线状态。`VabSitePinAndLaunch` 与 `VabFarEntryAndLaunch` 覆盖 30 分钟/840 秒停留与远侧轨道入口。
- **灯光/大气去抖与刚体残骸**：`UpdateAtmosphereForAltitude` 增加档位阈值与 PostProcess 目标判等、`ACosmosLightingRig` 强度去重；`ACosmDebris` 刚体化并新增 `UCosmRigidBodyCollisionSubsystem` 与 `CosmRigidBodyCollision` 胶囊窄相；`CosmFoundry.Flight.LightingNoPeriodicReset`、`Vessel.DebrisCollisionCapsule`、`Flight.DetachedPartRigidBody`、`Flight.Landing.TouchdownTakeoff`、`Flight.Landing.GuidedTouchdownTakeoff` 覆盖；详见 [稳定性修复验证](../Verification/STABILITY_VAB_RIGID_DEBRIS_2026-12-24.md)。

### 4.1 后续 P1 设计

1. 对称组联动编辑：`SymmetryGroup` 成员同步移动/旋转/删除/分级，提供整组删除选项与 `Alt` 单件隔离，支持运行时改对称数。
2. 多选与框选：`Shift+点击` 多选、空白拖拽框选、子树/整级选择；数值 Transform 面板（X/Y/Z cm、Pitch/Yaw/Roll、径向角）与成组撤销。
3. 分级/释放顺序：分级卡悬停 3D 高亮当前级并淡化其它级；拖拽改级即时 Δv/TWR；释放顺序拖拽构型预览；校验错误点击定位；`ActionStage` 接入飞行 `InputStage`（整流罩/降落伞按动作级执行）。
4. 目录体验：视觉原型缩略图/缓存 SceneCapture、直径/推进剂/可径向筛选与排序、悬停显示加入当前船的 Δ 质量/Δv/TWR/成本、最近使用/收藏。
5. 机库陈列：少量 PBR 风格材质（漆面/金属/高温合金/金箔/玻璃/太阳能）、主光+轮廓光+地台补光、地台 1 m 网格/中心线/高度标尺、门框净空与 CoM/CoT/CoP 可视化、相机预设。

## 5. P0 自动化与验收（已实现）

新增/扩展测试：

1. `CosmFoundry.Part.VisualComposer`（插件 Editor 测试）：
   - 遍历目录全部部件，`ComposePartLayers` 至少 1 层、网格非空、全部变换无 NaN、尺度正有限；
   - 默认色板与 `Visual.Tint` 覆盖优先级；
   - 重点部件（贮箱/发动机/指令舱/分离器/太阳翼/电池/机翼）有细节层且层数稳定；
   - `PivotOffsetM` 通过 `GetBaseTransform` 生效；
   - 自定义 `Visual.Mesh` 只输出基础层；材质风格解析返回非空，`Solar/Glass` 单组件使用自发光模板、ISM 回退到 lit shape 模板。
2. `CosmFoundry.Vab.LargeCraftPreview`（扩展）：
   - 10k 贮箱仍只 1 个基础 `PreviewBatch` 且实例复用/命中/Undo 不变；
   - 新增细节批存在且实例数正确（10k × 贮箱 2 条细节带），脱离件不绘制细节层；
   - `SetSelectedIndex` 后选中高亮可见、节点标记可见、悬停高亮隐藏，选择不重建细节批；
   - 日志继续输出 10k 推理/构建耗时。
3. `CosmFoundry.Rendered.VabEditor`（扩展）：
   - 验证目录拖拽 Ghost 的 attach/free/invalid 状态与颜色、节点标记；
   - 验证选中高亮在真实场景可见；
   - 记录截图 `Saved/Screenshots/VabEditor_P0_20261224.png`（相机近景等待 6 帧消除 TAA 重影，建造台中性主/补光下选中高亮、油箱细节带与翼面可辨；文档副本 `Docs/Verification/VAB_P0_VabEditor_20261224.png`；仅作状态/构图目视记录，不作像素断言）。
4. 全量回归：Editor 224/224、Baseline+Flight、RenderedGame 4 项、`Rendered.VabEditor`、ManualScale、Lab 脚本、smoke/Monitor；日志见 [P0 验证](../Verification/VAB_P0_VISUAL_FEEDBACK_2026-12-24.md)。

## 6. 风险与边界

- 细节层只影响显示，不改变质量/推力/气动/碰撞/存档；`UVesselDefinition` 与 craft JSON 字段不变。
- 自定义 Mesh 的部件不叠加程序化细节，避免与外部模型冲突；后续可在 `FCosmPartVisualSpec` 增加显式细节层列表（P2）。
- 批量大型飞行器只显示基础层，避免大量细节 ISM 影响性能；VAB 预览和中小型飞行器显示细节。
- 修正机库红色障碍灯误放在室内上方的问题（移到屋顶 201.6 m）；P0 不改变物理/存档/分子系统默认行为。
- 所有新组件在 `ClearPreview`/`ExitVab`/重建路径需要销毁或隐藏，避免残留；`LargeCraftPreview` 的既有复用测试保持通过。
