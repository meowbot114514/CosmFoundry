# VAB 部件显示与建造反馈 P0 验证（2026-12-24）

> 范围：按[VAB 建造与部件显示升级设计](../Refactor/VAB_BUILD_AND_VISUAL_UPGRADE.md) P0 实现共享部件视觉组合层（`CosmVesselVisuals`）、VAB 基础/细节批预览、选中/悬停/对称组高亮、3D 空闲节点标记、Ghost 三态发光反馈、飞行中小型细节子组件与机库障碍灯位置修复。
> 结论：**通过**（Editor **224/224**、`CosmFoundry.Part.VisualComposer` PASS、`CosmFoundry.Vab.LargeCraftPreview` PASS、`CosmFoundry.Rendered.VabEditor` PASS、Baseline+Flight **74/74**、RenderedGame **4/4**、ManualScale **1/1**、Lab **核心77/77 + 渲染1/1**、smoke/Monitor **PASS**）。
> 约束确认：未修改 `FCosmPartPhysicsSpec`、`UVesselDefinition`、craft/存档 schema、物理/气动/分级/残骸逻辑或 `AVessel` 公共 API 签名；所有视觉增强仅作用于渲染组合与测试。

## 1. 实现摘要

### 1.1 共享视觉组合层（`Plugins/CosmVessel/.../CosmVesselVisuals.h/.cpp`）

- 新增 `CosmVesselVisuals::EStyle`（`Painted / Metal / EngineMetal / HeatShield / Foil / Glass / Solar / Accent / Emissive`）与 `FLayer`（Mesh、craft-local `FTransform`、Color、Style、bBase）。
- `ComposePartLayers(Part, InstanceTransform, OutLayers)`：
  - 第 0 层为基础层（`Visual.Mesh` 优先，否则原语回退），使用 `GetBaseTransform` 应用既有 `Visual.PivotOffsetM` 修正；
  - 仅在原语回退时生成程序化细节层：贮箱 2 道金属箍（3 层）、发动机喷管裙+安装环（3 层，SRB 为 2 箍+喷口）、指令舱观察窗+侧舱门+底环（4 层）、分离器识别环+暗条（3 层）、整流罩底缝环（2 层）、降落伞包带（2 层）、太阳翼板+脊条（3 层）、电池状态条（2 层）、机翼条带（2 层）、隔热盾/着陆腿/对接口等附加细节；
  - 角色色板：显式非默认 `Visual.Tint` 优先，否则按 `PartId` 稳定散列按发动机/贮箱/指令舱/结构/机翼/公用/科学等角色选色（含 SRB、太阳翼、分离器、整流罩、降落伞、电池、隔热盾特例）。
- 材质：`Painted/Metal/EngineMetal/HeatShield/Foil/Accent` 用 `BasicShapeMaterial` MID；单组件 `Glass/Solar/Emissive` 用 `EmissiveMeshMaterial` MID；由于引擎 `EmissiveMeshMaterial` 缺少 `InstancedStaticMeshes` 使用标记，`CreateStyleMaterial(..., bForInstancing=true)` 供 ISM 批次回退 `BasicShapeMaterial`（带色），消除 `LogMaterial` missing usage 警告和运行期默认材质覆盖。
- `ComposePartLayers` 会按 `ECosmPartShape` 缓存引擎原语网格（`LoadShapeMesh`），降低 10k 预览的重复加载开销。

### 1.2 飞行侧接入（`CosmVesselAssembler.cpp` / `CosmVesselActor.cpp`）

- `BuildPartVisuals` 使用共享组合层生成基础视觉：
  - `<256` 件：每个部件保留一条基础 `UStaticMeshComponent`（写入 `OutMeshes/OutStages`，所以 `AVessel::PartMeshes` 数量、柔性偏移、残骸批次数、分级逻辑与既有测试语义不变），细节层作为带 `PartDetail` 生命周期的子 `UStaticMeshComponent` 挂在基础组件下，随基础组件移动；基座使用 `Visual.Material` 覆盖（若设置），细节使用组合层风格材质。
  - `>=256` 件（如 10k/300 批处理）：保持按 `(Stage, Mesh, Style, Tint, Material)` 合批的基础 ISM 路径，不额外创建细节批，确保大型飞船与残骸性能边界不扩大。
- 新增 `DestroyPartVisualTree`：`RemoveReleasedVisuals` 与 `AVessel::BuildModularAssembly` 重建前递归销毁基础组件的细节子组件，避免残骸/分级后残留。
- 修复编辑过程中漏把批量 ISM 追加到 `OutMeshes/OutStages` 的回归（曾使 10000/300 件批处理的 `meshes=0`，导致 `LargeVesselRelease`、`SurfaceRocketBatchStage` 失败；修复后两测试和全量 Editor 通过）。

### 1.3 VAB 预览、反馈与 Ghost（`CosmVabSubsystem.*` / `CosmVabHangar.cpp`）

- `PreviewBatches` 按 `(Mesh, Style, Color)` 合批并继续复用旧组件；基础层使用组合层角色色板与 pivot 修正，未连接件仍为红色 `Painted`；旧的拾取索引/实例复用机制不变。
- 新增 `DetailMeshComponents` 细节批（仅已连接件，`NoCollision`、不参与拾取），通过 `RebuildDetailPreview` 重建并统计 `DetailPreviewInstanceCount`；10k 油箱产生 1 个细节批、20,000 个实例，主批仍为 1 个。
- 新增状态反馈（独立 Emissive 单组件池，不重建主批）：
  - 选中件高亮 `SelectionHighlightMesh`（亮黄加色、1.035 倍）；
  - 悬停件高亮 `HoverHighlightMesh`（青白加色、1.025 倍，选中件不重复显示）；
  - 对称组其它成员高亮池 `SymmetryHighlightMeshes`（青绿加色、1.02 倍）；
  - 空闲节点标记池 `NodeMarkerMeshes`（绿色发光球，选中/悬停件的空闲 Top/Bottom 节点，掉落目标附着点 0.20m 提示）；
  - `SetSelectedIndex`/`UpdateHover`（仅在悬停变化时）/`RefreshCraft`/`CancelCatalogDrag` 增量刷新；`ClearPreview`/`ExitVab` 销毁所有高亮与节点组件池。
- Ghost：`BeginCatalogDrag` 使用基础视觉网格 + `EmissiveMeshMaterial` 发光材质；`UpdateGhostPreview` 按对称数量显示 Ghost、使用 `GetBaseTransform` 修正 pivot，并明确输出状态/颜色：
  - `attach` 绿色 `(0.12,0.95,0.52)`；
  - `free` 琥珀色 `(1.0,0.62,0.10)`；
  - `invalid` 红色 `(1.0,0.14,0.10)` 且隐藏预览。
  - 新增 `GetGhostStateText()`、`GetLastGhostColor()`、`IsGhostPreviewVisible()`、`GetDetailPreviewBatchCount()`、`GetDetailPreviewInstanceCount()`、`IsSelectionHighlightVisible()`、`IsHoverHighlightVisible()`、`GetNodeMarkerCount()` 测试/QA getter。
- 机库修复：`ACosmVabHangar` 的 `BaseBeacon` 及红色点光从室内 `(0,0,52/53 m)` 移到屋顶上方 `(0,0,201.2/201.6 m)`、半径 60 m，避免给停放飞船染色；仍保留原灯光数量/索引与夜晚基地照明逻辑；另在中央建造台附近新增 3 盏中性主/补光（`(9,-8,9)` 150k/28m、`(-8,7,7)` 120k/28m、`(0,0,12)` 100k/30m），让部件本色与细节带在任意恒星角度下可读。

## 2. 测试与实测

### 2.1 `CosmFoundry.Part.VisualComposer`（新增）

- 日志：`Saved\Logs\Tests-20261224-101314.log`（Editor 224 项全量内），PASS。
- 覆盖：全部目录部件至少 1 层、网格非空、位置/四元数/尺度有限且正；重点部件细节层数（`tank_l` 3、`engine_mainsail` 3、`pod_mk1` 4、`decoupler_s` 3、`fairing_s` 2、`parachute` 2、`solar_s` 3、`battery_s` 2、`fin_basic` 2）；默认色板非默认灰、显式 `Visual.Tint` 覆盖；`PivotOffsetM` 经 `GetBaseTransform`/基础层生效；自定义 `Visual.Mesh` 只输出 1 个基础层；Emissive/Painted 模板差异、ISM 回退、9 种风格均能创建 MID。

### 2.2 `CosmFoundry.Vab.LargeCraftPreview`（扩展）

- 日志同上，PASS。10k 相同油箱（Fixture 标注 `FuelTank`/`Tank.CapacityKg`）：
  - 基础预览仍为 **1** 批、10000 实例，删除子树/撤销后组件复用；
  - 细节预览 **1** 批、**20000** 实例（每油箱 2 个箍），删除 100 件后细节实例 19800，Undo 恢复；
  - 脱离 1 件后基础批 2 个（红/本色），细节实例 `(10000-1)*2 = 19998`；
  - `SetSelectedIndex(0)` 后选中高亮可见、空闲节点标记 `>=1`、悬停高亮隐藏，且细节实例数保持 20000（选择不重建细节批）。
  - 日志：`10,000 parts: legacy contact inference 8.32 ms, initial selectable preview and stats 79.03 ms`（10k 细节批 20,000 实例仍一次完成，无逐件组件爆炸）。

### 2.3 `CosmFoundry.Rendered.VabEditor`（扩展）

- 日志：`Saved\Logs\RenderedGameplayTests-20261224-101223.log`，PASS。
- 新增验证：
  - 目录拖拽 `BeginCatalogDrag` 后自由目标 `GhostState=free`、琥珀色可见、节点标记存在；节点吸附目标 `GhostState=attach`、绿色；无效目标 `GhostState=invalid`、红色、Ghost 隐藏；`CancelCatalogDrag` 后恢复；
  - 截图前选中油箱高亮可见；`RBTest:Vab:Visual connected=7 detailBatches=2 detailInstances=9 batches=[n=2 rgb=0.62,0.68,0.75 style=0] [n=5 rgb=0.58,0.61,0.65 style=0]`；
  - 相机移动到近景后等待 6 帧消除 TAA 重影，再请求截图并等待 5 帧校验文件；截图写盘 `Saved\Screenshots\VabEditor_P0_20261224.png`，文档副本 [VAB_P0_VabEditor_20261224.png](VAB_P0_VabEditor_20261224.png)（`RBTest:Vab:Visual screenshot=...`）。
- 画面核验：选中油箱显示亮色高亮与黄色 gizmo，上下油箱/细节带与左右翼面可辨；截图仅作状态/构图目视记录，不作像素断言，正式 PBR 材质与完整主/轮廓/地台布光留在 P1。

## 3. 最终全量回归

| 检查 | 结果 | 日志/报告 |
|---|---|---|
| Editor 构建 | **BUILD SUCCEEDED** | `Saved\Logs\Build-CosmFoundryEditor-Development-20261224-101212.log` |
| 编辑器全量 `CosmFoundry` | **224/224 PASS**（新增 1 项 VisualComposer） | `Saved\Logs\Tests-20261224-101314.log` |
| 玩法 `CosmFoundry.Baseline+CosmFoundry.Flight` | **74/74 PASS** | `Saved\Logs\GameplayTests-20261224-101358.log` |
| RenderedGame 4 项（VisualizationWindows+TransferPlannerWindow+PorkchopPlot+RigidBodyLab） | **4/4 PASS** | `Saved\Logs\RenderedGameplayTests-20261224-102327.log` |
| `CosmFoundry.Rendered.VabEditor` | **1/1 PASS** | `Saved\Logs\RenderedGameplayTests-20261224-101223.log` |
| `CosmFoundry.Performance.ManualScale` | **1/1 PASS** | `Saved\Logs\GameplayTests-20261224-102415.log`；报告 `PERF-004-20261224-022433-001`（count=116160，mean=0.008768，median=0.009198，p95=0.013400，p99=0.028800，max=1.359798 ms；p95 略高于 T4 的 0.011299 ms，仍在既有 S24–S27 波动带内且 ManualScale 通过） |
| Lab 脚本 `RunRigidBodyLab.ps1 -Station all`（最终代码） | **核心 77/77 + 渲染 1/1 PASS + 9 张截图** | `Saved\Logs\RigidBodyLab-20261224-102452.log`；核心 `Saved\Logs\Tests-20261224-102452.log`；渲染 `Saved\Logs\RenderedGameplayTests-20261224-102523.log` |
| 自动转移 smoke | **PASS** | `Saved\Logs\AutoTransferSmoke-20261224-102605.log` |
| 桌面监测 `Tools\FlightMonitor\Test.ps1` | **PASS** | `Saved\Tools\Test-ad3279cc1328439d9319f50a223e0a0d` |

## 4. 已知边界与后续

1. 本轮只完成 P0；对称组联动编辑、多选/框选、数值 Transform、分级卡 3D 聚焦、释放构型预览、目录缩略图/Δ 统计、完整 PBR 材质与主/轮廓/地台布光属于 P1/P2（本轮仅在建造台附近新增 3 盏中性主/补光与修正障碍灯位置）。
2. 自定义 `Visual.Mesh` 部件不叠加程序化细节（保持外部模型纯净）；后续可通过 `FCosmPartVisualSpec` 显式细节层列表扩展。
3. 大型飞行器（`>=256` 件）只显示基础层 ISM，不生成细节子组件/细节批；VAB 预览与中小型飞行器显示完整细节。
4. 引擎 `EmissiveMeshMaterial` 未开启 ISM 使用标记，因此 ISM 上的 `Glass/Solar/Emissive` 风格自动回退为 lit `BasicShapeMaterial`（保留颜色但无自发光）；单组件高亮/Ghost/飞行细节仍为自发光。
5. `Rendered.VabEditor` 离屏截图在建造台中性主/补光下已有可读的选中高亮、部件色与细节带，但地台/环境仍受 Entry 世界暖色光影响，不是最终 PBR 美术截图；不加入像素断言（符合固定测试设计原则）。
6. 既有 VAB 对称组/分离/发射逻辑未改；本轮只调整视觉呈现、反馈、障碍灯位置与局部补光，并新增/扩展测试与 getter。
