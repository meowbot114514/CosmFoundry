# 发动机六类原型与建模规范

> 状态：决策已落盘（2026-12-24），尚未改 C++ 目录 / 数值 / `Content/`  
> 机器可读数据：[`Data/PartSystem/engine_archetypes.json`](../../../Data/PartSystem/engine_archetypes.json)  
> 身份注册表：[`Data/PartSystem/part_identity_registry.json`](../../../Data/PartSystem/part_identity_registry.json)  
> 校验：
> `python Tools\PartSystem\validate_engine_archetypes.py`  
> 关联：[部件身份、命名与尺寸系列](../Modules/03_PartSystem/PART_IDENTITY_AND_NAMING.md)

## 1. 结论

发动机不再按“每件一个随意造型”设计，而是统一归入六类原型。每类有固定循环、结构语法、必做特征和禁止项；同一类在不同尺寸档上做缩放/变体，而不是重新发明外观语言。

现有 13 个动力件（11 个液体发动机 + 2 个固体助推器）全部可归入六类。缺项补 3 个新预留件：

| 新 part_id | designation | 原型类 | part_type | 系列 | 状态 |
|---|---|---|---|---|---:|---|
| `cfp-000039` | `MB-X3-ENG-ENGINE-KILN-A` | C3 高度集成甲烷发动机 | `ENG` | `X3` | reserved |
| `cfp-000040` | `MB-X4-ENG-ENGINE-AURORA-A` | C4 大型氢氧发动机 | `ENG` | `X4` | reserved |
| `cfp-000041` | `MB-X4-SRB-SRB-MONOLITH-A` | C6 固体火箭发动机（重型） | `SRB` | `X4` | reserved |

`Kiln`、`Aurora`、`Monolith` 是为补全六类原型而预留的库存件 ID；进入目录前仍需要补物理数值、碰撞体、模型和测试。预留件不导入 `/Game`，不改变现有默认载具。

## 2. 六类映射总表

| 类 | 原型 | 参考机 | 现有件 | 预留补齐件 | 首个建模优先件 |
|---|---|---|---|---|---|
| C1 | 紧凑型煤油发动机 | Merlin 1D | `engine_mite`、`engine_spark`、`engine_reliant` | — | `engine_reliant` |
| C2 | 复杂补燃发动机 | RD-180 / YF-100 | `engine_forge`、`engine_mainsail`、`engine_heavy` | — | **`engine_forge`（M1）** |
| C3 | 高度集成甲烷发动机 | Raptor 3 | — | `cfp-000039` Kiln（P0）、X5/X6 预留海平面机 | **`cfp-000039` Kiln** |
| C4 | 大型氢氧发动机 | RS-25 | `engine_aether`（深空氢氧变体） | `cfp-000040` Aurora（P0） | **`cfp-000040` Aurora** |
| C5 | 大膨胀比真空发动机 | RL10B-2 | `engine_terrier`、`engine_kestrel`、`engine_vac_m`、`engine_vac_xl` | X5/X6 预留真空机 | `engine_kestrel` / `engine_vac_m` |
| C6 | 固体火箭发动机 | P120C | `srb_hammer`、`srb_kickback` | `cfp-000041` Monolith（P0） | **`cfp-000041` Monolith** |

校验输出（当前）：

```text
PASS: 20 engine/SRB parts across six archetypes
  C1 KERO-COMPACT: active=3 reserved=0
  C2 STAGED-COMBUSTION: active=3 reserved=0
  C3 METHALOX-INTEGRATED: active=0 reserved=3
  C4 HYDROLOX: active=1 reserved=1
  C5 VACUUM-HIGH-EXPANSION: active=4 reserved=2
  C6 SRB-LARGE: active=2 reserved=1
```

说明：

- X5/X6 的预留海平面机暂按 C3、预留真空机暂按 C5 归类；激活时如果改设计类型，只改分类元数据，不改 `part_id`。
- 发动机 `part_id` 与 `designation` 不变；实际模型替换时再按规范提升 `revision`。当前注册表仍为 `A`。
- 循环、推进剂、比冲/推力是工程与分类信息；游戏当前仍用统一的级推进剂资源，等资源系统支持液氧/煤油/甲烷/液氢分计时再改数值。在 C3/C4 数值接入前，不把真实循环性能直接写进游戏平衡。

## 3. 各类建模规范

### C1 — 紧凑型煤油发动机（Merlin 1D 类）

- 设计重点：一级发动机集群；短小、高密度、可并联。
- 代表：`engine_reliant`（X2，550 kN，308 s）；`engine_mite`、`engine_spark` 为小尺寸/上面级紧凑变体。
- 必做：单轴涡轮泵（氧化剂泵 + 燃料泵）、燃气发生器及独立排气短管、主阀/点火器/启动气瓶、再生冷却推力室与带加强环的喷管、紧凑推力架与必要的 TVC 安装点。
- 禁止：用对称装饰性旁通管填满泵壳；做超大延伸喷管（属 C5）；四个作动筒堆在小型机上。

### C2 — 复杂补燃发动机（RD-180 / YF-100 类）

- 设计重点：高压补燃回路；涡轮泵与预燃室是视觉中心。
- 代表与差异：
  - `engine_forge`（X3，1.3 MN，322 s）：YF-100 式单室富氧补燃，单预燃室、单主涡轮泵、粗壮富氧热燃气导管回主燃烧室。
  - `engine_mainsail`（X3，2.4 MN，322 s）：RD-180 式双室补燃，单涡轮泵/预燃室供两个推力室，双喷管。
  - `engine_heavy`（X4，6.0 MN，326 s）：重型双室/多室补燃变体，沿用 C2 高压回路语法并放大。
- 必做：主涡轮泵、富氧预燃室/集气腔、高压热燃气导管（隔热包覆 + 法兰）、主阀/预燃室阀/热交换器、2 个 TVC 作动筒；严禁简化成 C1 的小型燃气发生器布局。

### C3 — 高度集成甲烷发动机（Raptor 3 类）

- 设计重点：现代一体化动力头，外露管路极少。
- 补齐件：`cfp-000039` **Kiln**（X3，2.5 m 档，预留；高度在建模规格中确定）。参考 Raptor 3 的集成度与布局语言，不照抄尺寸或制造工艺。
- 必做：LOX/甲烷两台涡轮泵紧邻推力室头部并融入一体化热气集气腔；全流量补燃两路都回主燃烧室，无独立燃气发生器排气管；少量大口径外露管路 + 集成阀块/传感器块；甲烷再生冷却推力室与喷管；现代一体化推力架、万向节与 2 个 TVC 作动筒。
- 禁止：照搬 C2 的密集外围高压管或双室布局；堆砌历史感小管、支架和传感器；保留独立燃气发生器排气管。

### C4 — 大型氢氧发动机（RS-25 类）

- 设计重点：低温大管径 + 复杂泵组 + 万向摆动结构。
- 代表与差异：
  - `cfp-000040` **Aurora**（X4，3.75 m 档，预留）：RS-25 类重型氢氧机；低压液氢/液氧增压泵 + 高压涡轮泵 + 预燃室/热气腔 + 主燃烧室，双 TVC 作动筒。
  - `engine_aether`（X3，2.5 m 档，320 kN，432 s）：深空/上面级氢氧变体；保留低温泵组、绝热大管径和相对大喷管，按上面级布局缩放。
- 必做：低压增压泵、高压 LH2/LOX 涡轮泵、预燃室/热气腔、粗大的低温管路与绝热包覆（带波纹管段、法兰、卡箍）、主燃烧室喷注器头部与再生冷却喷管、双 TVC 作动筒 + 万向轴承、推力架。
- 禁止：把液氢管路做成装饰细管；省略增压泵；把 Aether 做成带超长可展开喷管的 C5（其喷管和泵组属 C4 体系）。

### C5 — 大膨胀比真空发动机（RL10B-2 类）

- 设计重点：大膨胀比喷管主导轮廓；延伸段是可动件。
- 代表：`engine_terrier`（X2 小型）、`engine_kestrel`（X3 中型）、`engine_vac_m` Vesta（X3 大型）、`engine_vac_xl` Void（X4 超大型）。
- 必做：固定喷管段 + 可辨识延伸段分界法兰/卡箍；放射状/斜向喷管支撑杆与加强环；紧凑动力头；金属固定段与铌/碳-碳延伸段做材质区分；延伸段在 GLB 中有独立节点，供未来展开动画使用。
- 禁止：四个尺寸做成同一喷管长度；给真空喷管加 C1 式密集外露冷却管；把延伸段做成无缝一体筒。

### C6 — 固体火箭发动机（P120C 类）

- 设计重点：大型圆柱壳体 + 前后裙 + 尾部柔性喷管。
- 代表与差异：
  - `srb_hammer`（X2，480 kN，250 s）、`srb_kickback`（X3，1.6 MN，252 s）：同语法缩放，分段圆柱壳体 + 柔性喷管。
  - `cfp-000041` **Monolith**（X4，P120C 级重型固推，预留，目标约 3.75 m 直径、11–12 m 长、4.5 MN 级；数值以目录激活时为准）。
- 必做：大型圆柱分段壳体（可表现缠绕/分段接缝）、前后封头、前连接裙与后裙、点火器凸台/顶盖、吊点与搭接片、尾部柔性喷管（收敛段、喉衬、扩张锥、柔性密封与支撑结构）、2 个 TVC 作动筒及尾部支耳。
- 禁止：画成带泵和燃气发生器的液体发动机；只做一根光筒；喷管与壳体同直径直筒。

## 4. 参考资料矩阵

本轮会话的网络检索/抓取不可用，以下按你提供的优先资料建立测量与建模核对清单；正式建模前逐项补图号/页码/尺寸摘录。PDF 与厂商图纸只作为工程参考，不直接复制进仓库，不作为可制造文件。

| 优先级 | 资料 | 用于核对什么 | 主要服务类别 |
|---|---|---|---|
| P0 | **NASA RS-25 发动机部件分解图** | 部件清单、拆装层级、泵/预燃室/喷注器/喷管的相对位置；Aurora 的组件划分与爆炸图 | C4 |
| P0 | **NASA SLS 发动机安装及整箭布局** | RS-25 在芯级推力结构内的安装、TVC 作动筒位置、发动机段间隙、与箭体接口 | C4，同时约束 X4 级间/尾段 |
| P0 | **RS-25 推进系统结构与循环示意** | 补燃循环拓扑、低温管路走向、哪些外部管路必须画、哪些应隐藏在包覆内 | C4/C2 |
| P0 | **MIT Rocket Engine 循环分类资料** | 燃气发生器、分级燃烧、全流量分级燃烧、膨胀/抽气循环的区别；防止把 C3 画成 C2 或反之 | 全部液体类 |
| P1 | Merlin 1D 公开结构资料 | 紧凑单轴泵、燃气发生器排气管、喷管加强环、集群安装 | C1 |
| P1 | RD-180 / YF-100 公开结构资料 | 单室 vs 双室补燃、富氧高压管道路径、热交换器与阀门 | C2 |
| P1 | Raptor 3 公开外观资料 | 一体化动力头、外露管路最少化、传感器/阀块集成度 | C3 |
| P1 | RL10B-2 公开结构资料 | 延伸喷管展开机构、支撑杆、碳-碳延伸段 | C5 |
| P1 | P120C 公开资料 | 壳体分段与裙、点火器、柔性喷管、TVC 作动筒 | C6 |

## 5. 建模顺序

1. **M1 先做 `engine_forge`（C2）**：保留 `part_id` 与现有 2.5 m 档；按 YF-100 类单室富氧补燃重做，替换 CF25 中“四个作动筒 + 装饰性冷却管”的版本；替换时 `revision` A → B。
2. **补齐其余五类各一个代表**：`engine_reliant`（C1）、`Kiln`（C3）、`Aurora`（C4）、`engine_kestrel`/`engine_vac_m`（C5）、`Monolith`（C6）。先建立六套视觉语言，再扩展同类的其他尺寸变体。
3. **其余现有件按类改型**：`engine_mainsail`、`engine_heavy`、`engine_terrier`、`engine_vac_xl`、`engine_aether`、`engine_mite`、`engine_spark`、`srb_hammer`、`srb_kickback`。
4. **数值与资源接入**：C3 甲烷、C4 氢氧需要推进剂分计后才能采用真实密度/比冲；在那之前模型只作为工程造型与尺寸依据，不改战斗/飞行数值。
