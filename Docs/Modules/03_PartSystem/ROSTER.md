# 03 · Part System — 完整火箭零件清单（Roster v1）

> 状态：W1（21）、W2（8）、W3（2）全部实现，目录 79 件；§4.3 存量件调参待做
> 日期：2026-12-12（2026-12-14 更新 W1 落地状态）
> 关联：[需求](REQUIREMENTS.md) · [技术设计](DESIGN.md) · [开发任务](TASKS.md) · [当前进度](STATUS.md)
> 关键代码：`Plugins/CosmVessel/.../CosmVesselPartCatalog.cpp`、`CosmVesselTypes.h`、`Source/CosmFoundry/Private/CosmContentCatalog.cpp`、`CosmVabSubsystem.cpp`

## 1. 这份文档解决什么

现有目录是 48 个零件，能发射、能入轨、能分级、能对接、能打月面节点，但**不能算一套完整的火箭零件**：

- 3.75 m 没有发动机，重型级有油箱却飞不起来；
- 没有径向分离器，SRB 助推器装得上、分不掉；
- 1.25 m 三级刚好卡在入轨边缘，没有助推就没有余量；
- 2.5/3.75 之间没有适配器，3.75 没有整流罩、鼻锥、分离器、大降落伞、大着陆腿；
- 恢复链（伞、腿、隔热大底）在飞行逻辑里没有消费方，加了也是纯装饰。

本文给出一个**可落地、可验收、以现有 48 件为基础**的完整清单：新增 31 件，总数 79 件；同时把"零件存在"和"零件生效"分开管理，避免再出现"字段有、玩法无"的假完成。

> **2026-12-14 进度：W1（21）、W2（8）、W3（2）已全部进入 `CosmPartCatalog`（目录 48 → 79 件）。** W1 由 `CosmFoundry.Part.W1Catalog` 覆盖 ID、类别、能力与 3.75 m 参考箭统计；W2 由 `CosmFoundry.Part.W2Recovery` 覆盖伞面积/腿抗撞/隔热温度，并由 `Vessel.RecoveryMath`、`Vessel.RecoveryCache` 验证自动开伞、腿弹簧与隔热热流折减。W3 的 2 件电源仍待实现；§4.3 的存量件调参（现有伞面积 50→120/1 200/1 800 等）留到载人舱全程再入验收时一起做。

### 1.1 "完整可用"的判定

| 维度 | 判定 | 怎么验 |
|---|---|---|
| 可装配 | 每类零件都有直径匹配的上下级与转接 | VAB 里搭出参考箭，无悬空节点 |
| 可分级 | 每级都有分离手段（轴向 / 径向） | 发射后逐级抛离，子船/碎片正确 |
| 可飞行 | 每级有推力、Isp、油箱匹配 | 参考箭 Δv/TWR 与文档表一致 |
| 可返回 | 伞、腿、隔热大底齐全且生效 | 再入后落地不超温、不砸坏 |
| 可扩展 | 新零件不改 C++ | 数据包新增一件，VAB 可见 |

范围：**火箭**（垂直起降、多级、助推、载荷、返回）。不含太空飞机、漫游车、建筑，也不含科技树。

### 1.2 三条不变量

1. **PartId 稳定**：31 个新 ID 只增不改；现有 ID 不重命名，旧 craft 与存档继续可读。
2. **统计唯一真值**：Δv/TWR 只由 `CosmVesselStats` 出，VAB 和飞行共用。
3. **字段必须有消费方**：新增字段要么同一变更里带消费逻辑，要么明确标"仅数据"。

## 2. 现状盘点（48 件）

| 类别 | 数量 | 覆盖 | 主要缺口 |
|---|---|---|---|
| Command | 4 | 1.25 单人舱；2.5 双人舱/三人舱；探针核 | 0.625 探针；3.75 乘员舱 |
| FuelTank | 6 | 1.25 短/长；2.5 一种；3.75 两种；1.25 小服务箱 | 0.625；2.5 短/长；3.75 短 |
| Engine | 8 | 1.25 四款；2.5 两款；SRB 两档 | **3.75 无发动机**；2.5 无真空级 |
| Structure | 11 | 2 鼻锥、1 适配器、2 分离器、2 整流罩、3 尾翼、1 结构件 | **无径向分离器**；3.75 全套缺；0.625 缺 |
| Utility | 16 | 3 伞、电池/太阳能、RCS、腿、梯、5 天线、2 对接口 | 2.5/3.75 伞与腿；2.5 对接口；大 RCS |
| Science | 3 | 温度计、黏液、材料舱 | 无（科学系统本身未实现） |

已经能用的：质量/燃料/推力/Isp、分级与分离、**RCS 平移（消耗当前级燃料）**、气动与机翼、对接捕获、天线信号、结构统计。

已经"有字段但没消费方"的：`BatteryEC`、`SolarECPerSec`、`ParachuteDragAreaM2`、`bLandingLeg`、`bStrut`（自由装配下）、`MaxTemperatureK`、`CrashToleranceMps`、`CrewCapacity`、`ScienceValue`、`Cost`。逐条证据见 §7。

> 另注：SAS 直接把姿态插值到目标（35°/s），不消耗 RCS 也不消耗电力。所以**不要设计反作用轮**——加了没有力矩模型可接。

## 3. 设计约束

### 3.1 世界参数决定 Δv 预算

母星 Foundry-1：半径 2.0 Mm、表面重力 9.81、大气顶 100 km、标高 9 km、自转周期 86 400 s。`GM = g·R² = 3.924e13`。

| 项目 | 数值 | 说明 |
|---|---|---|
| 表面圆轨道速度 | 4 429 m/s | |
| 110 km 圆轨道 | 4 312 m/s | 自转加成 145 m/s |
| 入轨总 Δv | **5 400–5 700 m/s** | 圆轨速度 + 800–1 400 损失 |
| 地月转移（TLI） | 1 113 m/s | Hohmann 到 8.0 Mm |
| 月球捕获（120 km） | 594 m/s | v∞ 784 m/s |
| 月面下降 | 1 268 m/s | 1.25×轨道速度 + 150 |
| 月面上升 | 1 084 m/s | |
| 返回地球捕获 | 700 m/s | 气动减速则为 0 |
| 月面往返（节点 + 气动返回） | **8 000 m/s** | 现有任务流程的形态 |
| 月面往返（物理着陆 + 捕获） | 11 400 m/s | 需要 LKO 加注或双发 |

结论：单发入轨级要 5.4–5.7 km/s；月面往返级要 8.0+ km/s；**11.4 km/s 不做单发目标**，交给轨道加注（06 资源系统 / 殖民地补给）。

### 3.2 装配约束（来自 VAB 实现）

- 挂点只有 **Top、Bottom 和 4 个径向方向**（0/90/180/270°），**一个节点只允许一个子件**。
- 因此**不做发动机盘/多联座**：一级一台大推力发动机，靠"每个直径一台大发动机"解决重型级。
- stage 取值 0–7，最多 8 级。
- 挂点在 VAB 里由包围盒推算，`UPartDefinition::AttachNodes` 目前不参与放置；新零件只要 `MeshScaleM` 对，就能自动获得上下与径向口。
- 径向子件通过"径向父节点"连接；分离冲量目前固定沿 stack 轴，径向分离需要改（§7 第 1 条）。

### 3.3 目录约束（来自内容系统）

- 目录仍是 C++ seed（`FPartSeed`），字段固定、新增必须改代码。
- JSON 内容包（`Mods/<包>/manifest.json`）已能注册零件，但只解析 6 个字段：`dry_mass_kg`、`max_thrust_n`、`isp_s`、`fuel_capacity_kg`、`rcs_*`、`docking_*`；**分类、尺寸、形状、颜色、旗帜都不支持**。
- 所以 31 件新零件要么扩 seed（快，但继续违反 PART-T10），要么先做 **schema v2**（推荐，见 §8）。

### 3.4 平衡规则（从现有 48 件反推）

| 规则 | 现有数据 | 新零件取值 |
|---|---|---|
| 油箱燃料/干重比 | 12–15（`tank_s_short` 12、`tank_jumbo` 15） | 12.5–14.5 |
| 油箱容量/米（按直径） | 1.25：1 050 kg/m；2.5：1 830；3.75：3 600–4 000 | 同左，线性外推 |
| 发动机推重比 | 15–45（`kestrel` 15、`terrier` 45） | 25–45 |
| Isp 阶梯 | 220 SRB / 285 海平面 / 300–330 真空 / 340 上面级 | 220/300/315/345/350 |
| 单级 Δv | 1.5–4 km/s | 不超过 4 km/s |
| 起飞 TWR | 2.0–3.5（`mainsail` 方案 2.6） | 1.9–3.4 |

15:1 的燃料/干重比说明这个项目是**偏"太空歌剧"的宽容平衡**，新零件沿用即可，不要按真实火箭 8:1 去收紧。

## 4. 完整清单（79 件 = 48 + 31）

### 4.1 尺寸等级

| 代号 | 直径 | 角色 | 新件 |
|---|---|---|---|
| S | 0.625 m | 探针、卫星、探空 | 7 |
| M | 1.25 m | 轻型、上面级、载荷 | 0 |
| L | 2.5 m | 主力入轨、空间站 | 11 |
| XL | 3.75 m | 重型、月面、货运 | 11 |
| — | 径向件 | 助推、尾翼、腿、RCS | 2 |

M 级不加新件是刻意的：22 个现有件已经覆盖指令舱、两档油箱、四款发动机、分离/整流/伞/电源/RCS/对接口，缺的只有"助推分级"，而那是 `radial_decoupler` 一件的事（§6.2）。

命名：`<功能>_<尺寸>`，如 `tank_m_long`、`engine_vac_xl`；径向件不带尺寸后缀。

### 4.2 新增零件（31 件）

**Command（2）**

| ID | 名称 | 直径 | 干重 | 关键参数 | 波次 |
|---|---|---|---|---|---|
| `probe_mini` | Micro Probe Core | 0.625 | 80 kg | 0 乘员，EC 60 | W1 |
| `pod_mk3` | Mk3 Command Pod | 3.75 | 5 200 kg | 4 乘员，EC 300 | W1 |

**FuelTank（4）**

| ID | 名称 | 尺寸 (m) | 干重 | 燃料 | 比 | 波次 |
|---|---|---|---|---|---|---|
| `tank_tiny` | FL-T100 Tank | 0.625×0.625×1.2 | 30 | 380 | 12.7 | W1 |
| `tank_m_short` | M-3 Tank | 2.5×2.5×3.0 | 430 | 5 500 | 12.8 | W1 |
| `tank_m_long` | M-9 Tank | 2.5×2.5×9.0 | 1 200 | 16 500 | 13.8 | W1 |
| `tank_l_short` | L-4 Tank | 3.75×3.75×4.5 | 1 100 | 16 000 | 14.5 | W1 |

**Engine（4）**

| ID | 名称 | 尺寸 (m) | 干重 | 推力 | Isp | 推重比 | 波次 |
|---|---|---|---|---|---|---|---|
| `engine_mite` | Mite Engine | 0.625×0.6 | 40 | 12 kN | 300 | 30.6 | W1 |
| `engine_vac_m` | Vesta Vacuum Engine | 2.5×3.0 | 1 800 | 800 kN | 345 | 45.3 | W1 |
| `engine_heavy` | Anvil Engine | 3.75×4.0 | 9 000 | 3 000 kN | 315 | 34.0 | W1 |
| `engine_vac_xl` | Void Vacuum Engine | 3.75×3.6 | 4 200 | 1 800 kN | 350 | 43.7 | W1 |

**Structure（12）**

| ID | 名称 | 尺寸 (m) | 干重 | 说明 | 波次 |
|---|---|---|---|---|---|
| `nose_cone_s` | Small Nose Cone | 0.625×1.6 | 40 | 0.625 级气动头 | W1 |
| `nose_cone_xl` | Extra-Large Nose Cone | 3.75×6.0 | 700 | 3.75 级气动头 | W1 |
| `adapter_s` | 0.625→1.25 Adapter | 1.25×1.4 | 60 | 探针上 1.25 载荷 | W1 |
| `adapter_l` | 3.75→2.5 Adapter | 3.75×1.6 | 450 | 重型芯级接中型上面级 | W1 |
| `decoupler_tiny` | TD-06 Decoupler | 0.625×0.4 | 30 | 0.625 级分离 | W1 |
| `decoupler_xl` | TD-37 Decoupler | 3.75×1.0 | 450 | 3.75 级分离 | W1 |
| `fairing_xl` | 3.75 m Payload Fairing | 3.75×5.0 | 800 | 重型载荷整流罩 | W1 |
| `radial_decoupler` | Radial Decoupler | 0.4×0.4×1.2 | 60 | **助推器分级的关键件** | W1 |
| `fin_large` | Heavy Fin | 0.25×3.2×4.0 | 200 | 面积 8 m²、Cl 0.25 | W1 |
| `heat_shield_s` | 1.25 m Heat Shield | 1.25×0.4 | 280 | MaxT 2 200 K | W2 |
| `heat_shield_m` | 2.5 m Heat Shield | 2.5×0.5 | 1 000 | MaxT 2 200 K | W2 |
| `heat_shield_xl` | 3.75 m Heat Shield | 3.75×0.6 | 2 200 | MaxT 2 200 K | W2 |

**Utility（9）**

| ID | 名称 | 尺寸 (m) | 干重 | 参数 | 波次 |
|---|---|---|---|---|---|
| `parachute_s` | Mk10 Parachute | 0.625×0.6 | 60 | 阻力面积 250 m² | W2 |
| `parachute_l` | Mk25-XL Chute | 2.5×1.6 | 300 | 3 500 m² | W2 |
| `parachute_xl` | Mk40 Heavy Chute | 3.75×2.0 | 600 | 6 000 m² | W2 |
| `landing_leg_m` | LT-2 Landing Leg | 0.4×0.4×2.0 | 250 | 抗撞 18 m/s | W2 |
| `landing_leg_xl` | LT-3 Heavy Leg | 0.5×0.5×2.8 | 500 | 抗撞 22 m/s | W2 |
| `docking_l` | Clamp-O-Tron Sr. | 2.5×0.5 | 150 | `docking_size = l` | W1 |
| `rcs_thruster_l` | RCS Block XL | 0.4×0.4×0.4 | 40 | 2 000 N | W1 |
| `battery_l` | Z-2000 Battery | 0.8×0.8×0.5 | 40 | 2 000 EC | W3 |
| `solar_l` | OX-4 Solar Array | 1.2×1.2×0.1 | 120 | 6 EC/s | W3 |

> 伞的阻力面积按"海平面、Cd 1.0、终端速度 7 m/s"标定：`A = 2mg / (ρ v²)`。3.5 t 舱约 1 200 m²，20 t 舱约 6 000 m²。数值在消费方接入时可以整体缩放，但不要沿用现在的 50 m²。

### 4.3 现有零件的调整（不改 ID）

| ID | 调整 | 原因 |
|---|---|---|
| `nose_cone` | 1.5 m → 1.25 m 直径，干重 120 → 100 | 现在比 1.25 油箱还粗 |
| `tank_mono` | 显示名改 "Service Tank"，定位 RCS 服务箱 | 单组元推进剂不存在，RCS 烧的是级燃料 |
| `fin_basic` / `fin_avionics` / `winglet` | 类别 Structure → Wing | VAB 才有 "Aerodynamic" 页；不影响存档 |
| `parachute*` | 阻力面积按尺寸 120 / 1 200 / 1 800 m²（现统一写死 50） | 50 m² 对 3.5 t 舱的终端速度约 25 m/s，等于砸地；按 ~7 m/s 标定 |
| 全部油箱 | 补 `Cost`（现在多为 0） | 经济系统接入后才有意义，先备字段 |
| `lander_can` | 抗撞 8 → 12 | 和 `pod_mk2` 区分定位 |
| 全部液体发动机 | 补 `GimbalRangeDeg` 3–5°、`GimbalRateDegPerSec` 20 | 力矩模型需要摆角，见 [整箭力矩操控](../05_PhysicsSimulation/ATTITUDE_CONTROL.md) |
| 全部指挥舱/探针 | 补 `ControlTorqueNm` 2–120 kN·m | 滑行段唯一的零燃料力矩源 |

### 4.4 为什么是 31 件，而不是 120 件

三条裁剪规则：

1. **每个零件至少服务一个任务**（§5 矩阵）；用到未生效字段的，必须和消费方同波次交付，不能只进目录。
2. **同一口径不重复角色**：每个直径最多一台海平面发动机 + 一台真空发动机 + 一款主油箱（长短按需），不做"同推力换皮"。
3. **能复用就复用**：RCS 烧级燃料，所以不需要单组元箱；电力和科学先留现有件，等消费方；0.625 级只有 7 件，够探针/探空即可。

反过来，31 件里没有一件是"凑数"：每一件都对应 §2 的一条缺口或 §5 的一个格子。

## 5. 任务覆盖矩阵

`●` 必需　`○` 可选　`—` 不需要

| 任务 | 指令 | 油箱 | 发动机 | 助推/径向 | 分离 | 整流 | 气动 | 回收 | 电源 | 通信 | 对接 |
|---|---|---|---|---|---|---|---|---|---|---|---|
| M0 探空首飞 | ● | ● | ● | — | — | — | ● | ○ | ○ | ○ | — |
| M1 亚轨道载人 | ● | ● | ● | — | — | — | ● | ● | ○ | ○ | — |
| M2 轻型入轨 | ● | ● | ● | ● | ● | ○ | ● | — | ○ | ○ | — |
| M3 载人 LEO/空间站 | ● | ● | ● | ○ | ● | ● | ● | ○ | ● | ● | ● |
| M4 月面节点飞行 | ● | ● | ● | ● | ● | ● | ● | ● | ● | ● | ● |
| M5 月面着陆/起飞 | ● | ● | ● | — | ● | — | — | ● | ● | ● | ○ |
| M6 再入回收 | — | — | — | — | — | — | ● | ● | — | — | — |
| M7 重型货运/补给 | ● | ● | ● | ● | ● | ● | ● | ○ | ○ | ○ | ● |
| M8 卫星/深空信号 | ● | ○ | ● | — | ○ | ○ | — | — | ● | ● | — |

覆盖结论：M0–M8 全部能用 §4 的清单搭出来；M4 的"物理着陆"版本还需要 LKO 加注（§3.1）。

## 6. 参考飞行器验证

用清单里的零件拼四台参考箭，按"上面级先算、逐级向下"的齐奥尔科夫斯基模型（助推按并联、推力加权 Isp）。模型不含气动阻力与重力转弯损失，下表余量就是给它们的。

| 参考箭 | 起飞质量 | 总 Δv | 起飞 TWR | 用途 | 余量 |
|---|---|---|---|---|---|
| R0 探空（0.625） | 630 kg | 2 719 m/s | 1.94 | M0/M1 | 100 km 级 |
| R1 轻型入轨（1.25 + 2×Hammer） | 20.4 t | 6 352 m/s | 3.40 | M2 | 对 5.4 km/s +18% |
| R2 中型载人（2.5 + 2×Kickback） | 88.0 t | 6 369 m/s | 3.36 | M3 | 对 5.4 km/s +18% |
| R3 重型（3.75 + 2×Jumbo + 4×Kickback） | 270.9 t | 8 835 m/s | 2.18 | M4/M7 | 对 8.0 km/s +10% |

### 6.1 分级明细

| 参考箭 | S0 | S1 | S2 | S3 |
|---|---|---|---|---|
| R0 | `tank_tiny`+`engine_mite`：2 719 | — | — | — |
| R1 | `tank_s_long`+`reliant`+2×`srb_hammer`：1 700 | `tank_s_long`+`terrier`：2 274 | `tank_s_short`+`terrier`+`pod_mk1`：2 378 | — |
| R2 | `tank_m_long`+`tank_m`+`mainsail`+2×`srb_kickback`：2 309 | `tank_m`+`engine_vac_m`：1 903 | `tank_m_short`+`engine_vac_m`+`pod_mk2`：2 156 | — |
| R3 | `tank_jumbo`×2+`engine_heavy`+4×`srb_kickback`：2 757 | `tank_l`+`tank_l_short`+`engine_vac_xl`：2 877 | `tank_m`+`engine_vac_m`：1 633 | `tank_m_short`+`engine_vac_m`+`pod_mk3`：1 568 |

### 6.2 结论

- **R1 证明了径向分离器的价值**：只用 1.25 级零件、不加新油箱，三级只有 5 694 m/s（卡在入轨线）；加两个 Hammer 助推后到 6 352 m/s。所以 `radial_decoupler` 是解锁 1.25 入轨的那一件，优先级高于任何新油箱。
- **R3 只做节点式月面往返**：8 835 m/s 对 8 000 m/s 有 10% 余量；物理下降/上升的 11 400 m/s 需要 LKO 加注，这是 06 资源系统与殖民地的目标，不是零件清单的目标。
- R3 起飞 271 t、约 66 m 高，是 VAB 能处理的上限；再重的方案应该走轨道组装。

## 7. 消费方缺口（"零件存在"≠"零件生效"）

| # | 能力 | 现状 | 证据 | 需改动 | 优先级 |
|---|---|---|---|---|---|
| 1 | 径向分离方向 | 冲量固定沿 stack 轴 `(0,0,-1.5)` | `FCosmDecouplerLink::SeparationImpulseMps` | 按分离器父挂点径向求方向 | **P0** |
| 2 | 整流罩飞行释放 | 只进 VAB 释放序列 | `CosmVabGraph::IsReleaseEvent`；`AVessel` 无 `bFairing` | 按 release order 抛壳 | P1 |
| 3 | 降落伞 | 字段仅存储 | 全仓库无 `ParachuteDragAreaM2` 读取 | 开伞状态 + 阻力面积 + 半开 | P1 |
| 4 | 隔热大底 | 全船单一 `HeatTempK`，>1500 K 结构破坏 | `CosmVesselActor.cpp` 1711–1725；`MaxTemperatureK` 无读取 | 逐件耐温/遮挡/烧蚀 | P1 |
| 5 | 着陆腿 | 仅标记 | `bLandingLeg` 无读取 | 接地高度、缓冲、抗撞 | P1 |
| 6 | 电力 | 字段仅存储 | [06 进度](../06_ResourceSystem/STATUS.md) | EC 容器 + 太阳能 + 消耗 | P1 |
| 7 | 结构件 | 自由装配下 `bStrutsEnabled` 恒 false | `AVessel::ApplyCraftDefinition` | 按 `bStrut` 计接头强度 | P2 |
| 8 | 科学/成本/乘员/耐撞 | 仅存储 | 全仓库无消费 | 玩法系统 | P2 |
| 9 | 推进剂分层 | 全部 LFO；RCS 烧级燃料 | `CosmRcs::Allocate(..., StageFuelKg, ...)` | 资源容器 + RCS 专用推进剂 | P2 |

**这张表就是"完整可用"的真实边界**：W1 的 21 件只依赖已工作的字段，可以现在上线；W2 的 8 件需要 P1 的 2–5 项；W3 的 2 件等 06 模块。

## 8. 实施路线

### 8.1 内容 schema v2（推荐）

把零件 JSON 扩到覆盖 `UPartDefinition` 的全字段，新增键一律可选、缺省继承 `base_part`：

```json
{
  "base_part": "cosmfoundry.base:tank_m",
  "display_name": "M-9 Tank",
  "category": "FuelTank",
  "shape": "Cylinder",
  "mesh_scale_m": [2.5, 2.5, 9.0],
  "tint": [0.65, 0.66, 0.68],
  "dry_mass_kg": 1200,
  "fuel_capacity_kg": 16500,
  "cost": 5600
}
```

需要补的键：`category`、`shape`、`mesh_scale_m`、`tint`、`drag_coefficient`、`wing_area_m2`、`lift_coefficient`、`is_command`、`crew_capacity`、`crash_tolerance_mps`、`max_temperature_k`、`battery_ec`、`solar_ec_per_s`、`is_parachute`、`parachute_drag_area_m2`、`is_decoupler`、`is_fairing`、`is_strut`、`is_landing_leg`、`is_solar`、`science_value`、`cost`、`propellant`。

两个**新**字段（不要提前加，和消费方一起上）：

| 字段 | 类型 | 用途 | 消费者 |
|---|---|---|---|
| `is_heat_shield` / `ablator_kg` | bool / double | 再入遮挡与烧蚀 | §7-4 |
| `decoupler_axis` | enum `stack`/`radial` | 径向分离方向 | §7-1 |

### 8.2 数据包布局

```text
Mods/cosmfoundry.parts/
├── manifest.json          # schema 1, package_id = cosmfoundry.parts
├── command.json
├── tanks.json
├── engines.json
├── structure.json
└── utility.json
```

`UCosmContentCatalog` 启动时按目录扫描，`base_part` 指向 `cosmfoundry.base:<同类基件>`，只需覆盖差异字段。这样 31 件新零件**不改 C++、不进 seed、Mod 可覆盖**，同时满足 PART-T10 的方向。

### 8.3 波次

| 波次 | 内容 | 累计件数 | 交付判据 |
|---|---|---|---|
| W1 | 21 件结构闭环（发动机、油箱、适配器、径向分离器、对接口、大 RCS、3.75 舱） | 69 | 四台参考箭在 VAB 可搭、可发射、可入轨 |
| W2 | 8 件回收链（伞、腿、隔热）+ §7-2..5 消费方 | 77 | 乘员舱再入→开伞→落地全程无超温、无砸坏 |
| W3 | 2 件电源 + 06 模块接入 | 79 | 24 h 电力收支平衡，HUD 显示 EC |

不推荐先做 W1 的 seed 扩容版本再迁移：31 条 seed 会把 `FPartSeed` 撑到 15 个可选参数，且新零件无法被内容包覆盖。

## 9. 验收

### 9.1 自动化

| 测试 | 断言 |
|---|---|
| `Part.RosterIntegrity` | 79 个 ID 唯一；类别/尺寸/质量比在 §3.4 规则内；成本非负 |
| `Part.RosterCoverage` | M0–M8 每个任务的关键 ID 都存在 |
| `Part.ReferenceVehicles` | R0–R3 的 Δv/TWR 与 §6 表差 ≤3% |
| `Part.RadialSeparation` | 径向分离后子船速度沿径向，母船无侧向突变 |
| `Part.ChuteDrag` | 开伞后终端速度 < 8 m/s（1.25 级） |
| `Part.HeatShield` | 同一再入弹道，带隔热大底 `HeatTempK` < 1500 K |
| `Part.PowerBudget` | 满电 + 日照 24 h 收支为正；阴影 30 min 不掉电 |
| `Part.PackageRoundTrip` | 数据包新增一件，VAB 可见、可存档、可读档 |

### 9.2 手工

1. VAB 搭 R1、R2、R3，检查统计面板与 §6 表一致。
2. R2 发射→分级→入轨→对接→返回，全程无零件悬空。
3. R3 打月面节点（TLI→捕获→返回），燃料余量与预算一致。
4. 乘员舱再入，检查热、伞、腿、落地。
5. 改动后重跑 `Tests/Stage0Baseline.md` 的装配/飞行场景。

## 10. 明确不做

| 不做 | 原因 |
|---|---|
| 发动机盘/多联座 | VAB 一个节点只挂一个子件 |
| 反作用轮/CMG | 当前 SAS 直接插值，加了没有力矩模型可接；若采用 [整箭力矩操控](../05_PhysicsSimulation/ATTITUDE_CONTROL.md)，它是滑行段唯一的零燃料力矩源，改为指挥舱内置 `ControlTorqueNm`，零件数不变 |
| 燃料管线/交叉供给 | 无跨件资源图 |
| 太空飞机、漫游车、起落架 | 不是火箭清单；`CosmSurfaceFlyer` 是独立 Actor |
| 船载 ISRU/钻机 | 殖民地建筑负责产耗 |
| 部件损伤/爆炸体素 | 现有只有全船结构破坏 |
| 科技树 | 用任务进度代替；`Cost` 先留字段 |

## 11. 风险

1. **一次加 31 件**：VAB 列表变长、平衡需要回归；用 §6 四台参考箭当护栏。
2. **改现有件尺寸/类别**：不破坏存档解析，但旧 craft 的外观与统计会变（`nose_cone` 最明显）。
3. **schema v2 是前置条件**：不做的话 31 件只能写死进 seed，后续 Mod 兼容要重做。
4. **W2 会碰存档**：开伞/开腿/烧蚀是逐件状态，要先定 `FCosmPartState` schema。
5. **R3 尺寸**：271 t / 约 66 m 接近 VAB 相机与建造区上限，再重应走轨道组装。

## 12. 附录：79 个 ID

```text
Command(6)   pod_mk1 pod_mk2 pod_mk3 lander_can probe_octo probe_mini
FuelTank(10) tank_tiny tank_s_short tank_s_long tank_mono tank_m_short tank_m
             tank_m_long tank_l_short tank_l tank_jumbo
Engine(12)   engine_mite engine_spark engine_terrier engine_reliant engine_kestrel
             engine_forge engine_mainsail engine_vac_m engine_heavy engine_vac_xl
             srb_hammer srb_kickback
Structure(23) nose_cone_s nose_cone nose_cone_l nose_cone_xl adapter_s adapter
             adapter_l decoupler_tiny decoupler_s decoupler_m decoupler_xl
             radial_decoupler fairing_s fairing_m fairing_xl fin_basic fin_avionics
             fin_large winglet strut heat_shield_s heat_shield_m heat_shield_xl
Utility(25)  parachute_s parachute parachute_drogue parachute_mk25 parachute_l
             parachute_xl battery_s battery_l solar_s solar_l rcs_tank rcs_thruster
             rcs_thruster_l landing_leg landing_leg_m landing_leg_xl ladder
             antenna antenna_omni antenna_dish antenna_relay antenna_optical
             docking_s docking_m docking_l
Science(3)   thermo goo materials
```