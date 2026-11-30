# 04 · Assembly System — 当前进度

> 更新：2026-12-01  
> 成熟度：Beta  
> 完成度：60%

## 1. 已完成

- 运行时 VAB 编辑图：父子/挂点/变换/stage/对称组。
- 操作：放置、删除、复制、旋转、对称 1–8、自动分级、手动调级、撤销/重做。
- 目录、预览、统计、验证、阶段条。
- 结构化配方 `FCosmVabConfig`（stage/booster/tank/engine/payload/strut）。
- craft JSON `format = cosmfoundry.vab.craft`、`schema = 1`，加载校验/未知 PartId 跳过。
- 发射到地面/轨道，继承定义/stage/燃料。
- 分级丢弃与简化 debris。

## 2. 进行中

- 显式分离拓扑（ASM-T10）：未实现，当前按 stage 整体丢弃。
- 物理接头/结构失效（ASM-T11）：气动载荷近似，不是约束求解。
- 子装配/蓝图（ASM-T12）：未实现。
- craft schema 迁移（ASM-T13）：还没有迁移函数。

## 3. 验证基线

| 项 | 结果 |
|---|---|
| 构建 | 通过 |
| 本模块自动化 | 0 项 |
| 手工 | 搭建/对称/分级/保存/发射可用 |

## 4. 已知风险

1. **分离拓扑缺失**：无法表达径向分离、子级独立飞行、对接。
2. **物理接头近似**：过载失效可能与视觉/气动不一致。
3. **VAB 与 World/UI 耦合**：图操作难以纯函数测试。
4. **craft schema 无迁移**：发布后兼容成本高。
5. **PQS-only 发射回归**：地面起点高度/朝向需要在实际 PQS 上复测。

## 5. 下一里程碑

**M4：可分离的飞行器**

1. `FCosmDecouplerLink` + 子图拆分。
2. 分离后子级继承相对状态 + 冲量，生成独立 `AVessel`/debris。
3. 母船质量/推力/燃料更新。
4. 4 项自动化测试（Attach/Symmetry/AutoStage/Schema）。
5. VAB 统计与飞行一致性回归。

验收：

```text
- 径向/轴向分离都正确
- 分离后两级都能继续飞行/记录轨道
- craft 保存/加载/迁移可复现
```

## 6. 相关文档

- [需求](REQUIREMENTS.md)
- [技术设计](DESIGN.md)
- [开发任务](TASKS.md)
- [测试用例](TESTS.md)
- [模块索引](../README.md)
- [存档与飞船配方格式](../../SAVE_AND_CRAFT_FORMATS.md)
