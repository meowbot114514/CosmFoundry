# 04 · Assembly System — 测试用例

> 当前：0 项专属自动化（VAB 主要靠手工）

## 1. 自动化

| ID | 测试 | 覆盖 | 状态 |
|---|---|---|---|
| ASM-A01 | `CosmFoundry.Assembly.AttachGraph` | 父子/挂点/重复占用/非法父节点 | TODO |
| ASM-A02 | `CosmFoundry.Assembly.Symmetry` | 1–8 对称副本位置/组关系 | TODO |
| ASM-A03 | `CosmFoundry.Assembly.AutoStage` | 分离器/引擎/油箱 → stage | TODO |
| ASM-A04 | `CosmFoundry.Assembly.CraftSchema` | 保存/加载/版本拒绝/未知 PartId | TODO |
| ASM-A05 | `CosmFoundry.Assembly.StatsMatchFlight` | VAB 统计 vs 飞行器初始化 | TODO |
| ASM-A06 | `CosmFoundry.Assembly.Separation` | 分离后质量/推力/燃料归属 | TODO（拓扑未实现） |

### ASM-A04 细节

- 生成一个含根件/油箱/引擎/分离器的 craft。
- `SaveCraft` → 修改内存 → `LoadCraft`。
- 断言零件数、PartId、transform、stage、parent、symmetry 一致。
- 把 `schema` 改为 2，断言加载被拒绝。
- 把 `format` 改为未知值，断言拒绝。
- 删除一个 `part_id`，断言该件被跳过；全部未知时拒绝。

## 2. 手工验收

| ID | 场景 | 步骤 | 期望 |
|---|---|---|---|
| ASM-M01 | 基础搭建 | 指令舱 + 油箱 + 引擎 + 分离器 | 统计合理；可发射 |
| ASM-M02 | 对称助推器 | 径向对称 2/4 个助推器 | 位置均布；分级正确 |
| ASM-M03 | 撤销/重做 | 连续放置/删除后撤销 | 图/预览/统计一致 |
| ASM-M04 | 验证阻止发射 | 删除指令舱 | 发射被拒绝并提示 |
| ASM-M05 | 保存/加载 | 保存 craft，退出 VAB，再加载 | 零件/级数/统计一致 |
| ASM-M06 | 发射 | 从站点发射 | 起点在地面；stage/燃料正确 |
| ASM-M07 | 分级 | 依次分离 | 分离器生效；debris 生成；母船质量下降 |
| ASM-M08 | 过载 | 大气内高动压急转 | 接头警告/失效可观测 |

## 3. 缺口

1. 没有 VAB 图操作的纯函数测试；当前逻辑与 Slate/World 耦合。
2. 没有 craft 版本迁移测试。
3. 没有分离拓扑测试（功能未实现）。
4. 没有统计与飞行一致性回归。
