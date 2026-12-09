# 04 · Assembly System — 测试用例

> 当前：4 项 `CosmFoundry.Part.*` + 2 项 `CosmFoundry.Vab.*` 自动化；VAB 拖放仍靠手工

## 1. 自动化

| ID | 测试 | 覆盖 | 状态 |
|---|---|---|---|
| ASM-A01 | `CosmFoundry.Part.DecouplerAttach` | 父子/挂点/重复占用/非法父节点 | PASS |
| ASM-A02 | `CosmFoundry.Part.DecouplerSymmetry` | 对称副本/组关系 | PASS |
| ASM-A03 | `CosmFoundry.Part.DecouplerAutoStage` | 分离器/引擎/油箱 → stage | PASS |
| ASM-A04 | `CosmFoundry.Part.Decoupler*` / SaveRoundTrip | 保存/加载/版本拒绝/未知 PartId | PASS |
| ASM-A05 | `CosmFoundry.Vab.GraphConnectivity` | 挂点接触、主组件选择、未连接件排除、parent 推断 | PASS |
| ASM-A06 | `CosmFoundry.Vab.ReleaseOrder` | 释放序列、分离器重排、整组换级、整流罩/伞 ActionStage | PASS |
| ASM-A07 | `CosmFoundry.Assembly.StatsMatchFlight` | VAB 统计 vs 飞行器初始化 | TODO |
| ASM-A08 | `CosmFoundry.Assembly.Separation` | 分离后质量/推力/燃料归属 | TODO（拓扑未实现） |

### ASM-A04 细节

- 生成一个含根件/油箱/引擎/分离器的 craft。
- `SaveCraft` → 修改内存 → `LoadCraft`。
- 断言零件数、PartId、transform、stage、parent、symmetry 一致。
- 把 `schema` 改为 2，断言加载被拒绝。
- 把 `format` 改为未知值，断言拒绝。
- 删除一个 `part_id`，断言该件被跳过；全部未知时拒绝。

### ASM-A05 细节

- 油箱 + 倒置引擎（180°）在节点处接触，第三个部件放在 20 m 外。
- `PartsTouch` 对前两者为真、对远处部件为假。
- `ComputeConnectedParts` 返回 2 个连接件 + 1 个未连接件，并选出主组件根。
- `InferParentLinks` 把引擎挂到油箱，未连接件保持 `parent = -1`。

### ASM-A06 细节

- 两级油箱 + 两个分离器 + 顶部降落伞。
- 默认释放序列：下分离器 stage 0、上分离器 stage 1、伞 stage 2 / action 2。
- 把上分离器拖到第一位后：上分离器 stage 0、下分离器 stage 1；上方油箱组 stage 0、下方油箱组 stage 1；伞仍在最终级。
- `BuildReleaseEvents` 顺序与 UI 行一致。

## 2. 手工验收

| ID | 场景 | 步骤 | 期望 |
|---|---|---|---|
| ASM-M01 | 基础搭建 | 指令舱 + 油箱 + 引擎 + 分离器 | 统计合理；可发射 |
| ASM-M02 | 对称放置 | `MODE=RADIAL`，1/2/4 份；`MIRROR X/Y` | 副本位置正确；同组同 stage |
| ASM-M03 | 撤销/重做 | 连续放置/删除后撤销 | 图/预览/统计一致 |
| ASM-M04 | 验证阻止发射 | 删除指令舱 | 发射被拒绝并提示 |
| ASM-M05 | 保存/加载 | 保存 craft，退出 VAB，再加载 | 零件/级数/统计一致 |
| ASM-M06 | 发射 | 从站点发射 | 起点在地面；stage/燃料正确 |
| ASM-M07 | 分级 | 依次分离 | 分离器生效；debris 生成；母船质量下降 |
| ASM-M08 | 过载 | 大气内高动压急转 | 接头警告/失效可观测 |
| ASM-M09 | 目录拖放 | 按住目录部件拖到船体节点；再拖到空处 | ghost 跟随鼠标；命中部件时按接触点吸附到最近空闲节点；空处为未连接件；越界取消 |
| ASM-M10 | 直接拖动部件 | 选中已放置部件，按住拖动（不点 gizmo 轴）；靠近节点松开 | 部件及子树跟随鼠标；靠近节点实时吸附；松开后连接或变 red DETACHED |
| ASM-M11 | 释放顺序拖拽 | 把上分离器芯片拖到下分离器前 | 阶段卡/统计级分配随之改变 |
| ASM-M12 | 接地与灯光 | 进入机库、LAUNCH | 基座/apron 与地表贴合；平台下降时火箭随平台下降；顶灯和灯带可见 |

## 3. 缺口

1. VAB UI 拖放（Slate 命中、drop zone）没有自动化；需要编辑器截图或输入回放。
2. 没有 craft 版本迁移测试。
3. 没有分离拓扑测试（径向/对接未实现）。
4. 没有统计与飞行一致性回归。
5. 整流罩/降落伞的飞行释放还未接入 `ActionStage`。
