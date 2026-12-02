# 04 · Assembly System — 当前进度

> 更新：2026-12-02
> 成熟度：Beta  
> 完成度：78%

## 1. 已完成

- 运行时 VAB 编辑图：父子/挂点/变换/stage/对称组。
- 操作：放置、删除、复制、旋转、对称 1–8、自动分级、手动调级、撤销/重做。
- 目录、预览、统计、验证、阶段条。
- 结构化配方 `FCosmVabConfig`（stage/booster/tank/engine/payload/strut）。
- craft JSON `format = cosmfoundry.vab.craft`、`schema = 1`，加载校验/未知 PartId 跳过。
- 发射到地面/轨道，继承定义/stage/燃料。
- 3D 变换 gizmo：X/Y/Z 平移轴 + 偏航环，拖动选中部件及子树；`SNAP` 节点/中心线/10 cm 网格吸附。
- `LAUNCH` 改为在选定发射场**新建** `AVessel`（满燃料、stage 0）；原飞船保留原轨道/位置。
- 分级丢弃与简化 debris。
- `FCosmDecouplerLink`：分离器 stage/父 stage/子零件索引/局部冲量；按 stage 排序。
- `AVessel::GetDecouplerLinks`；`InputStage` 使用链接冲量分离 debris。
- 分离时从 `ChildPartIndices` 克隆子 `UVesselDefinition`（stage 重基到 0），生成独立 `AVessel`，继承母船宇宙位置/速度 + 冲量、姿态和分级燃料。
- 子船继承母船状态 universe time；rails 根数按状态时间打 epoch，分离/切手动不再产生一帧相对跳变。
- 4 项测试覆盖：DecouplerAttach / DecouplerSymmetry / DecouplerAutoStage / SaveRoundTrip schema。
- **初始 demo**：`-CosmDemoBase` 放主基地；`SetupDemoBase` 把源船停在发射台旁 300 m 并朝向机库中心；按 B 进 VAB，LAUNCH 新船，Y 切回基地视角。
- **动态赤道日面基地**：`PlaceSunlitEquatorBase()` 把恒星方向投影到赤道面得到 subsolar 经度，再向两侧搜索最近陆地；排除海洋、高峰和陡坡。选中的 custom lat/lon 在 VAB 进入/退出后复用，不会退回 0,0 海面。实测 `lat=-2.000 lon=178.023 height=1340 m sun zenith=2.8°`（低地优先）。
- **基地 body-relative 锚定**：`ACosmVabHangar::SetBodyAnchor()` 每 tick 用 SOI 位置重算 world 变换；行星 rails 运动时基地不会被留在宇宙空间；LAUNCH 后保留的机库在 `ExitVab()` 重新锚定。
- **基地夜间灯光**：4 根 26 m 泛光灯杆、发射台高位补光、机库正面/apron 洗墙灯、左右停机坪灯、屋顶红色信标；非 VAB 状态且玩家在基地 20 km 内时继续更新 star lighting / auto exposure。
- **Y 语义**：只切换视角；发射船若在飞行则 `ForceRailsState()` 后继续 rails，若仍停在地面则保持 landed；不传送、不再入、不删除飞行器。
- `CosmDemoOverview` QA 镜头：从 aprons 看机库正面，验证夜间灯光。

## 2. 进行中

- 显式分离拓扑（ASM-T10）：stage 子图、独立子级 AVessel、冲量已完成；径向/挂点图与对接仍待实现。
- 物理接头/结构失效（ASM-T11）：气动载荷近似，不是约束求解。
- 子装配/蓝图（ASM-T12）：未实现。
- craft schema 迁移（ASM-T13）：还没有迁移函数。

## 3. 验证基线

| 项 | 结果 |
|---|---|
| 构建 | 通过 |
| 本模块自动化 | 3 项专属 + SaveRoundTrip schema；全局 28/28 |
| 手工 | 搭建/对称/分级/保存/发射可用；`BASE → VAB → LAUNCH → Y VIEW` 通过 |
| 夜间基地 | `CosmDemoOverview` 下机库正面、发射台和停机坪灯光可读 |

## 4. 已知风险

1. **分离拓扑缺失**：无法表达径向分离、子级独立飞行、对接。
2. **物理接头近似**：过载失效可能与视觉/气动不一致。
3. **VAB 与 World/UI 耦合**：图操作难以纯函数测试。
4. **craft schema 无迁移**：发布后兼容成本高。
5. **PQS-only 发射回归**：地面起点高度/朝向需要在实际 PQS 上复测。

## 5. 下一里程碑

**M4：可分离的飞行器**

1. [x] `FCosmDecouplerLink` + 按 stage 子图索引。
2. [x] 子级克隆为独立 `AVessel`，继承位置/速度 + 冲量；径向挂点图待做。
3. [x] 母船质量/推力/燃料随 stage 更新。
4. [x] 4 项自动化测试（Attach/Symmetry/AutoStage/Schema）。
5. [ ] VAB 统计与飞行一致性回归。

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
