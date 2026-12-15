# 04 · Assembly System — 开发任务

> 状态：TODO / DOING / DONE / BLOCKED

## 1. 已完成

| ID | 任务 | 优先级 | 状态 | 证据 |
|---|---|---|---|---|
| ASM-T01 | VAB 编辑图与挂点 | P0 | DONE | `FCosmVabPart`、`AttachToPart` |
| ASM-T02 | 对称放置 1–8 | P0 | DONE | `SetSymmetry`、`AddPart` |
| ASM-T03 | Undo/Redo | P0 | DONE | `UndoStack` / `RedoStack` |
| ASM-T04 | 自动分级/手动调级 | P0 | DONE | `AutoStage`、`MoveSelectedStage` |
| ASM-T05 | 统计/验证/阶段条 | P0 | DONE | `RecomputeStats`、`GetValidation` |
| ASM-T06 | craft JSON schema 1 | P0 | DONE | `SaveCraft` / `LoadCraft` |
| ASM-T07 | 结构化配方 `FCosmVabConfig` | P1 | DONE | `CreateConfiguredRocket` |
| ASM-T08 | 发射到地面/轨道 | P0 | DONE | `StartLaunch` / `FinishLaunch` |
| ASM-T09 | 分级丢弃与 debris | P1 | DONE | `AVessel::InputStage`、`ACosmDebris` |
| ASM-T17 | `FCosmDecouplerLink` + 分离冲量 | P0 | DONE | `BuildDecouplerLinks`、`AVessel::GetDecouplerLinks`、debris 分离冲量 |
| ASM-T18 | Attach/Symmetry/AutoStage/Schema 测试 | P0 | DONE | `Part.Decoupler*` 3 项 + SaveRoundTrip schema；全局 20/20 |

## 2. 进行中 / 下一步

| ID | 任务 | 优先级 | 状态 | 依赖 | 验收 |
|---|---|---|---|---|---|
| ASM-T10 | 显式分离拓扑 | P1 | DOING | 03 PartModule | stage 子图/独立子级 AVessel/冲量已完成；径向挂点图与对接待做 |
| ASM-T11 | 物理接头/结构失效 | P1 | DOING | 05 物理 | 过载/侧向载荷触发失效；有日志/HUD（连接图、子树切离、轴向/剪切/弯矩动载已完成；HUD 未接） |
| ASM-T12 | 子装配/蓝图 | P2 | TODO | ASM-T10 | 可保存/复用一组零件 |
| ASM-T13 | craft schema 迁移框架 | P1 | TODO | ASM-T06 | 旧 schema 可迁移；未知新版本拒绝 |
| ASM-T14 | 对称组编辑 | P1 | TODO | 无 | 选择/删除/移动对称组整体或单件 |
| ASM-T15 | VAB 自动化测试 | P0 | DONE | 无 | Attach/Symmetry/AutoStage + SaveRoundTrip schema 覆盖 |
| ASM-T16 | 统计与飞行一致性 | P0 | TODO | 无 | VAB Δv/TWR 与飞行 HUD 一致 |

## 3. 分离拓扑设计草案

```text
FCosmDecouplerLink
  ├── ParentPartIndex
  ├── ChildPartIndex
  ├── ImpulseN
  └── bRadial
```

分离时：

1. 找到该分离器连接的子图。
2. 从 `UVesselDefinition` 拆出子图，生成新的 `AVessel` 或 `ACosmDebris`。
3. 继承母船相对位置/速度 + 分离冲量。
4. 母船移除子图质量/推力/燃料。
5. 记录 stage/子级关系，支持后续对接。

## 4. 风险

- 当前按 stage 整体丢弃，无法表达“同一级径向分离”。
- 物理接头未与真实约束求解绑定；过载失效是近似。
- craft schema 还没有迁移函数；先锁 schema 1，避免发布后被迫兼容错误结构。
- VAB 发射依赖 local tile/PQS 状态；PQS-only 后需要回归地面起点高度。
