# 04 · Assembly System — 需求

> 模块：Assembly System  
> 文档版本：2026-12-01  
> 状态：Beta  
> 关联：`UCosmVabSubsystem`、`CosmVesselAssembler`、`ACosmVabHangar`、`SCosmVabScreen`

## 1. 目标

让玩家在 VAB 中用零件搭出可飞行、可验证、可保存的飞行器：

- 零件图（父子/挂点）编辑。
- 对称放置、旋转、删除、复制、撤销/重做。
- 自动/手动分级。
- 质量/推力/Δv/TWR 统计。
- 结构/指令舱/引擎/分离器验证。
- craft JSON 保存/加载与 schema 校验。
- 发射到 PQS/轨道，保留设计。

## 2. 非目标

- 本阶段不做自由曲面/焊接网格。
- 不做多人协同编辑。
- 不做零件内部燃料/电力流动（交给 06）。
- 不做真实柔性结构有限元；当前是近似焊接强度/视觉弯曲。

## 3. 功能需求

| ID | 需求 | 优先级 | 验收标准 |
|---|---|---|---|
| ASM-01 | 零件沿 Top/Bottom/Radial 挂点连接 | P0 | 非法挂点/重复占用被拒绝 |
| ASM-02 | 对称放置 1–8 份 | P0 | 对称副本围绕父件均布；可单独删除 |
| ASM-03 | 选择/悬停/旋转/删除/复制 | P0 | 操作可撤销；选中状态与预览一致 |
| ASM-04 | Undo/Redo | P0 | 连续编辑可回退/重做；栈有上限 |
| ASM-05 | 自动分级 | P0 | 按分离器/引擎/油箱拓扑生成 stage；可手动调整 |
| ASM-06 | 统计：干质量、湿质量、燃料、推力、Isp、TWR、Δv | P0 | VAB 与飞行共用 `FCosmVesselStats` |
| ASM-07 | 验证：空 craft、无指令舱、无引擎、无分离器、悬挂父节点 | P0 | 错误阻止发射；警告可发射 |
| ASM-08 | craft JSON 保存/加载 | P0 | `format = cosmfoundry.vab.craft`、`schema = 1`；新版本拒绝 |
| ASM-09 | 结构化配方 `FCosmVabConfig` | P1 | StageCount/Boosters/TankScale/CoreEngineCount/Payload/Struts 可生成定义 |
| ASM-10 | 发射：从站点生成飞行器 | P0 | 继承 craft 定义、stage、燃料；地面/轨道起点正确 |
| ASM-11 | 分离/分级拓扑 | P1 | 分离器产生 debris；子级不再提供推力/质量 |
| ASM-12 | 子装配/蓝图 | P2 | 可保存/复用一组零件 |
| ASM-13 | 物理接头/结构失效 | P1 | 过载/侧向载荷导致接头失效；与气动/推力一致 |

## 4. 非功能需求

- **可复现**：同一 craft 文件加载出同一零件图/统计。
- **可诊断**：验证错误有明确文本；日志包含 craft 名/零件数/级数。
- **性能**：编辑时统计只在变更后重算；预览网格复用。
- **兼容性**：craft schema 只增不改；删除字段/改语义必须升版本并提供迁移。

## 5. 依赖与边界

- 上游：`CosmCore`、`CosmVessel`（零件/统计/飞行器）。
- 下游：Game 层 VAB UI/输入/发射。
- 禁止：VAB 直接写飞行器内部状态；通过 `UVesselDefinition` / `AVessel::ApplyCraftDefinition`。

## 6. 当前实现范围

- 运行时 VAB：编辑图 `FCosmVabPart`，变换为 craft-local 厘米。
- 目录：`UCosmVabSubsystem::LoadCatalog` 从 `CosmPartCatalog` 创建。
- 预览：`RebuildPreview` + `ACosmVabPawn` 相机 + `ACosmVabHangar`。
- UI：`SCosmVabScreen`（Slate）。
- 保存：`CraftFilePath()`，JSON `format`/`schema`。
- 发射：`StartLaunch` / `FinishLaunch`，写入 `UCosmSessionSubsystem::VabConfig` 或直接应用。
- 统计/验证/阶段条：`RecomputeStats`、`GetValidation`、`GetStageSummary`。

## 7. 变更记录

| 日期 | 变更 |
|---|---|
| 2026-12-01 | 建立模块文档；确认分离拓扑/子装配/物理接头缺口 |
