# 部件数值体系与上升制导重设计：真实尺度 → 亚轨道 → 入轨 → 单行星卫星 → 深空

日期：2026-12-22（设计）/ 2026-12-23（实现与验证）
状态：**已实施**（部件目录、VAB 统一构建器、新部件、MechJeb 风格上升制导、预算测试）
范围：`CosmVesselPartCatalog` 数值、`CosmVesselAssembler` VAB/演示构建器、`CosmAscentGuidance` 上升规划器、参考飞行器与流程预算。

---

## 1. 已确认的设计决策

| # | 决策 | 说明 |
|---|---|---|
| 1 | **按设计新增部件，原部件重调数值与真实尺度** | 保留所有现有 PartId 与直径（0.625/1.25/2.5/3.75 m）；储箱按真实容积装药，发动机按真实推重比/推力重定，SRB 轻量化；新增 3 个部件（见 §3.3）。 |
| 2 | **比冲取折中方案** | 起飞级 308–326 s、真空上面级 368–384 s、深空 Aether 432 s（比纯 KSP 化学略高、远低于游戏化 450–800 s），保留重型运载与轨道加注作为深空门槛。 |
| 3 | **上升制导参照 MechJeb 重新设计规划器** | 垂直起飞 → 俯仰程序/重力转弯（按高度，含 MaxQ/过载节流）→ 远地点目标 → 滑行至远地点 → 圆化入轨；对外 `ECosmAscentPhase` 保持不变，内部子状态持久化。 |
| 4 | **暂不加科技/解锁门槛** | 所有部件直接可用；用参考飞行器与预算测试约束“低一级不能可靠完成高一级任务”。 |

---

## 2. 系统尺度与任务 Δv 预算

### 2.1 当前系统尺度（`Config/CosmSystem.json`）

| 天体 | 半径 | 表面重力 | GM (m³/s²) | 大气顶 | 轨道半径 | 轨道速度 | 备注 |
|---|---:|---:|---:|---:|---:|---:|---|
| Foundry-1 | 2000 km | 9.81 | 3.924e13 | 100 km | 6.1925e9 m | 2461 m/s | 自转 86400 s，赤道自转 145 m/s |
| Dustmoon | 600 km | 1.6 | 5.76e11 | 0 | 8000 km | 2215 m/s | SOI ≈1478 km，绕 Foundry-1，i=5° |
| Ceria | 1300 km | 6.0 | 1.014e13 | 60 km | 11.147e9 m | 1834 m/s | 周期 442 d |
| Ember | 900 km | 7.5 | 6.075e12 | 0 | 3.468e9 m | 3289 m/s | 无大气，周期 76.7 d |
| Vesper | 350 km | 1.1 | 1.348e11 | 0 | 3600 km（绕 Ceria） | 1678 m/s | 周期 3.74 h |

Foundry-1 关键速度：表面圆速度 4429 m/s；150 km 停车轨道（r=2150 km）圆速度 **4272 m/s**；150 km 逃逸 1770 m/s。
其入轨速度约为 KSP（Kerbin 2.24 km/s）的 1.9 倍，这是本轮重定推力/质量/推进剂与上升制导的根本原因。

### 2.2 任务 Δv 预算（patched-conic / Hohmann + 实测上升损耗）

| 阶段 | 任务 | 物理最小值 | 设计预算（含余量） | 关键约束 |
|---|---|---:|---:|---|
| T0 大气内 | 10–60 km 探空/科研/返回 | 0.5–1.2 km/s | **0.8–1.5 km/s** | 起飞 TWR ≥1.3；伞降回收 |
| T1 亚轨道 | 越过 100 km 大气顶并返回（载人/载荷） | ~1.4–1.8 km/s | **1.9–2.3 km/s** | 热盾、伞降；上升损耗 0.3–0.5 km/s |
| T2 入轨 | 地面 → 150 km 圆轨道 | 4.27 km/s（−0.11 自转） | **设计 6.6–6.8 km/s** | 一级 TWR 1.4–2.2；上面级点火 TWR ≥1.3；总 Δv ≥6.8 km/s |
| T3 单行星卫星 | LEO → Dustmoon 80 km 轨道 | 1.69 km/s（TLI 1.09 + 捕获 0.59） | **1.9–2.0 km/s** | 窗口差异 + 平面修正 + 中段 |
| T3 | Dustmoon 80 km 轨道 ↔ 表面（下降 / 上升） | 各 ~0.92 km/s | 各 **1.05–1.15 km/s** | 着陆 TWR 1.5–3.5（g=1.6） |
| T3 | Dustmoon 轨道 → Foundry-1 返回 | 逃逸 0.59 km/s（气动捕获≈0；纯推进捕获 +1.87） | **0.7–0.8 km/s（气动捕获）** | 热盾/再入是回程分水岭 |
| T3 总结 | LEO→Dustmoon 表面→LEO | ~4.4 km/s | **5.0–5.5 km/s（气动捕获返回）** | 载人登月级任务 |
| T4 深空 | LEO → Ceria 150 km 轨道 | 2.89 km/s（出发 1.78 + 捕获 1.11） | **3.2–3.4 km/s** | 长窗口；捕获在 Ceria 低轨 |
| T4 | Ceria 轨道 → Foundry-1 返回 | 逃逸 1.11 km/s + 气动捕获≈0（纯推进 +1.78） | **1.25–1.4 km/s（气动捕获）** | 深空返回带热盾 |
| T4 | Ceria 轨道 ↔ Vesper 80 km 轨道 | 0.84 km/s | **1.0 km/s** | Vesper 表面 v=0.62 km/s |
| T4 | Vesper 下降 / 上升 | ~0.56 km/s | 各 **0.65–0.8 km/s** | 小型 Spark 着陆器即可 |
| T4 总结 | LEO→Ceria→Vesper 着陆→返回 Foundry-1 | ~7.1 km/s | **8.0–9.0 km/s（LEO 出发）** | 重型运载或轨道组装/加注 |
| T4 | LEO → Ember 100 km 轨道 | 2.83 km/s | **3.2 km/s** | 无大气，捕获全推进 |
| T4 硬骨头 | Ember 轨道 ↔ 表面 | 2.47 km/s | 各 **2.6–2.8 km/s** | 专用重型着陆器，后期目标 |
| T4 后期 | Cinder（e=0.68，i=24°） | 高能捕获 | 留待后续 | 小行星/彗星终局 |

---

## 3. 部件数值（`CosmVesselPartCatalog.cpp`）

### 3.1 储箱：真实容积装药

统一公式：`燃料 kg = π (D/2)² · L · 0.93 · 930`（0.93 装填率 × 930 kg/m³ 煤油/液氧体密度）；干重 ≈ 8% 燃料质量（略高的 3.75 m 结构系数）。

| PartId | 名称 | 直径×长 (m) | 几何容积 (m³) | 旧燃料/干重 (kg) | **新燃料/干重 (kg)** | 干/燃 |
|---|---|---:|---:|---:|---:|---:|
| tank_tiny | FL-T100 | 0.625×1.2 | 0.37 | 380 / 30 | **342 / 34** | 9.9% |
| tank_s_short | FL-T200 | 1.25×1.8 | 2.21 | 1800 / 150 | **2054 / 170** | 8.3% |
| tank_s_long | FL-T800 | 1.25×3.6 | 4.42 | 4000 / 300 | **4109 / 330** | 8.0% |
| tank_m_short | M-3 | 2.5×3.0 | 14.73 | 5500 / 430 | **13695 / 1100** | 8.0% |
| tank_m | M-6 | 2.5×6.0 | 29.45 | 11000 / 900 | **27390 / 2250** | 8.2% |
| tank_m_long | M-9 | 2.5×9.0 | 44.18 | 16500 / 1200 | **41086 / 3400** | 8.3% |
| tank_l_short | L-4 | 3.75×4.5 | 49.70 | 16000 / 1100 | **46221 / 3800** | 8.2% |
| tank_l | L-9 | 3.75×9.0 | 99.39 | 32000 / 2200 | **92535 / 7600** | 8.2% |
| tank_jumbo | Jumbo-15 | 3.75×15.0 | 165.65 | 60000 / 4000 | **154101 / 12400** | 8.0% |
| tank_mono | Service Tank | 1.25×1.8 | — | 500 / 100 | 500 / 100（不变） | — |

> 2.5 m 与 3.75 m 储箱容量提升后，原先“M-6 只有 11 t 燃料却配 2.5 m 上面级”的失衡被消除：一个满装 M-6 的重量与现实中 2.5 m 级上面级一致。成本数值保持原值（未改动经济）。

### 3.2 发动机 / SRB：真实推重比 + 折中比冲阶梯

| PartId | 名称 | 旧（干重 / 推力 / Isp） | **新（干重 / 推力 / Isp）** | 角色与典型 TWR |
|---|---|---|---|---|
| engine_mite | Mite | 40 kg / 12 kN / 300 s | **50 kg / 22 kN / 315 s** | T0 0.625 m 探空/微探针（起飞 TWR 3.9） |
| engine_spark | Spark | 100 kg / 20 kN / 320 s | **120 kg / 32 kN / 340 s** | 1.25 m 小上面级/月面着陆级（Dustmoon TWR 2.5–2.7） |
| engine_reliant | Reliant | 320 kg / 240 kN / 285 s | **380 kg / 550 kN / 308 s** | 1.25/2.5 m 起飞级（发动机 TWR 148） |
| engine_terrier | Terrier | 180 kg / 80 kN / 340 s | **200 kg / 130 kN / 372 s** | 1.25 m 真空上面级（Mk1 上面级 TWR 2.3） |
| engine_kestrel | Kestrel | 800 kg / 120 kN / 330 s | **1200 kg / 600 kN / 368 s** | 2.5 m 真空上面级（M-6 上面级点火 TWR 1.67，彻底修复旧 0.67） |
| engine_forge | Forge | 3000 kg / 600 kN / 310 s | **3000 kg / 1300 kN / 322 s** | 2.5 m 单芯起飞级 |
| engine_mainsail | Mainsail | 6000 kg / 1500 kN / 310 s | **6000 kg / 2400 kN / 322 s** | 2.5 m 重型起飞级 / VAB 三级一级 |
| engine_vac_m | Vesta Vacuum | 1800 kg / 800 kN / 345 s | **1800 kg / 1500 kN / 376 s** | 2.5 m 真空上面级 / 重型三级上面级 |
| engine_heavy | Anvil | 9000 kg / 3000 kN / 315 s | **9000 kg / 6000 kN / 326 s** | 3.75 m 重型起飞级（发动机 TWR 68） |
| engine_vac_xl | Void Vacuum | 4200 kg / 1800 kN / 350 s | **4800 kg / 3600 kN / 384 s** | 3.75 m 真空上面级 |
| srb_hammer | Hammer SRB | 干 1500 / 燃 3000 / 220 kN / 220 s | **干 600 / 燃 4500 / 480 kN / 250 s** | 小型助推（干/燃 13%） |
| srb_kickback | Kickback SRB | 干 4500 / 燃 11000 / 700 kN / 220 s | **干 1800 / 燃 16000 / 1600 kN / 252 s** | 重型捆绑助推（干/燃 11%，4 枚提供 +200 m/s 航程与 4.2 起飞 TWR） |

真空发动机（`engine_vac_m` / `engine_vac_xl` / `engine_aether`）保留 3° 低速率万向节，其余 5°/8°。

### 3.3 新增部件

| PartId | 名称 | 类别 / 形状 | 干重 | 尺寸 (m) | 关键数值 | 成本 | 设计目的 |
|---|---|---|---:|---|---|---:|---|
| `engine_aether` | Aether Deep-Space Engine | Engine / Cone | 1800 kg | **2.5×2.5×3.4** | **320 kN，Isp 432 s**，3° 真空万向节 | 24000 | 低推力高比冲深空级：单次 M-9 + Aether 拖船 8.8 km/s；Ceria/Vesper 往返不再必须轨道加注 |
| `battery_xl` | Z-10000 Battery | Utility / Cube | 200 kg | 2.0×2.0×0.8 | **10000 EC** | 2600 | 深空长航时/月夜航运维电；为 2.5 m+ 平台提供 5× Z-2000 容量 |
| `solar_xl` | OX-8 Solar Wing | Utility / Cube | 360 kg | 2.4×2.4×0.12 | **24 EC/s**（bSolar） | 3600 | 4× OX-4 发电，抵消 Aether 拖船/深空居住舱的持续负载 |

（`engine_aether` 实际尺寸为 2.5 m 直径 × 3.4 m 长，与 Vesta/Void 同列。）

---

## 4. VAB 统一目录构建器（`CosmVesselAssembler.cpp`）

- **`CreateConfiguredRocket` 直接委托 `CreateCatalogRocket`**：STG/TNK/ENG/BST/PAY 所有旋钮组合都从目录件组装，旧硬编码“过程化配方”（改旋钮后 TWR≈0.94 无法起飞）已删除。
- **分级配方**（底部 → 顶部）：

| StageCount | 一级 | 二级 | 三级 |
|---|---|---|---|
| 1 | FL-T800 + Terrier | — | — |
| 2 | M-6 + Reliant | FL-T800 + Terrier | — |
| 3 | L-9 + Mainsail | M-6 + Kestrel | FL-T800 + Terrier |

  每一级顶部为 `Mk1 指令舱 + 气动头锥 + Mk16 伞`，一级底部 4× `fin_basic`，级间分离器归**下级** stage（`decoupler_m`/`decoupler_s`）。
- **旋钮语义**：`StageCount` 1–3；`TankScale` 1–3（每级同型储箱串列叠加）；`CoreEngineCount` 1–3（一级底部对称多机，推力线性叠加）；`BoosterCount` 0–4（`srb_kickback` 径向贴靠一级储箱表面，归 stage 0 与芯级同烧）；`PayloadMassKg` 0–40 t（自定义 `payload` 立方体，归最高级）。
- **默认 VAB 火箭（3 级）**：15 个部件 + 6 个星载仪器 = 21 件；湿重 **143,234 kg**，干重 **19,200 kg**；起飞 TWR **1.71**，各级点火 TWR **1.71 / 1.67 / 2.31**；理想总 Δv **12,834 m/s**。
- **默认 VAB 2 级**：湿重 36,079 kg；TWR **1.55 / 2.31**；总 Δv **8,892 m/s**。
- **默认 VAB 3 级 + 4 SRB**：湿重 214,434 kg；起飞 TWR **4.18**；总 Δv **13,035 m/s**（+201 m/s；实际收益更大：采用 MaxG 节流后高 TWR 一级的推进剂利用率提升）。
- **演示火箭 `CreateDemoRocket`**：保留原有 12 件程序化演示堆栈（`upper_tank`/`booster_tank` 等合成部件，18.3 t、起飞 TWR 5.4），它是自由飞行初始船、旧存档迁移（schema 1/2 的 `upper_tank` 等旧 PartId）以及着陆/坠毁/RCS 基线测试的固定夹具，不属于目录件体系；所有玩家可建造/可点旋钮的火箭（VAB 默认、`CosmCatalogCraft`、`ApplyVabConfig`、`CreateConfiguredRocket`）均走真实尺度目录件。
- `CreateDemoAircraft` 为地表飞行演示件（非目录推进部件），本轮未改。

---

## 5. MechJeb 风格上升规划器（`CosmAscentGuidance.cpp`）

### 5.1 状态机与阶段

| 内部 `ECosmAscentGuidanceMode` | 对外 `ECosmAscentPhase` | 行为 |
|---|---|---|
| `Vertical` | Climb | 全油门垂直上升；大气天体升空 500 m 或竖速 ≥50 m/s（无大气 150 m / 25 m/s）后转入俯仰程序。 |
| `GravityTurn` | Climb | 按高度分段的俯仰程序（见 5.2）做重力转弯；油门受 MaxQ 与过载限制；当远地点达到目标（150 km）且弹道已近水平（俯仰 ≥84° 或高度 ≥0.9 大气顶）时关机。 |
| `Coast` | Insertion | 零油门滑行至远地点，姿态保持水平切向；按开普勒远地点速度与预估圆化点火时长（Δv/(T/m)，从远地点前 0.5×t_burn 开始）决定点火时刻。 |
| `Circularize` | Insertion | 远地点附近满推（≤4 g）水平加速，径向通道做高度阻尼（`a_r = k(vr_des − vr) + g − vt²/r`，`vr_des = clamp((h_target − h)·0.02, ±60)`）；近圆后（近地点 ≥ 目标−5 km 且 e<0.02）关机，下一 tick 通过入轨契约 → `Orbit`。 |

- **对外阶段枚举不变**：`Climb / Insertion / Orbit / Failed / Cancelled`，现有 UI、任务脚本、检查点校验兼容；HUD 文案（`SCosmLandingControls`）根据内部 Mode 显示 “Coasting to apoapsis / Circularizing at apoapsis”。
- **入轨契约**（与旧版一致并保留）：束缚轨道、偏心率 <0.06、近地点 > `max(SafeWarpAltitude, 大气顶+25 km)`（Foundry-1 = 125 km）、远地点在 SOI 内；达成后 `FinishAscent(Orbit)` → `SetSasMode(Stability)` → `ToggleManual()` 切入 rails 解析轨道。
- **自动分级**：当前级燃料 <1 kg 即 `StageVessel()`；无后续级则 `Failed: No fuelled upper stage available`。分级判断在入轨契约之后，避免入轨瞬间误报。
- **绝对油门**：`StartAscent` 以 `SetAutomationCommand({Up, 0, 1.0, 0})` 点火（`ThrottleTarget=1.0`），之后每个控制周期下发绝对油门（不再用旧的 `ThrottleAxis` 速率环）。

### 5.2 俯仰程序（大气天体，按 `x = 离发射台高度 / 大气顶` 线性插值）

| x = h/AtmoTop | 0.012 | 0.03 | 0.06 | 0.10 | 0.16 | 0.24 | 0.35 | 0.50 | 0.70 | 0.90 |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 离垂直角度 (°) | 0 | 8 | 16 | 26 | 38 | 50 | 62 | 74 | 84 | 90 |

- 无大气天体：`θ = 90°·(1 − (1 − x)²)`，`x = 离台高度 / max(0.35·目标轨道高度, 5 km)`，快速转平后圆化。
- 目标轨道高度：大气天体 `max(大气顶 + 50 km, 安全跃迁高度 + 30 km)`（Foundry-1 = **150 km**）；无大气 `clamp(0.08·R, 20–150 km)`。
- 俯仰程序锚定离台高度而非速度（Foundry-1 发射台本身海拔约 4.9 km），使高推重比（带 4 SRB、TWR 4.2）与低推重比堆栈都能在同样的空气密度窗口内转平；过载节流把最大过载限制在 4 g，避免高推重比火箭把“竖直速度”浪费成过高的远地点。
- **载荷限制**：动压 `q = 0.5·ρ·v_air²`（空气相对速度，扣除地表共转）超过 42 kPa 时油门按 `min(1, (42 kPa / q)^4)` 收敛（硬限幅）；推力加速度超 4 g 时按 `4g / a` 节流。全程记录 `MaxDynamicPressurePa / MaxAccelerationG`。
- **入轨契约与圆化目标**：圆化阶段不以 125 km / e 0.06 的契约边缘结束，而是等到 `Pe ≥ 目标高度 − 5 km 且 e < 0.02` 才通过入轨契约；这样停车轨道稳定在 150 km 附近，留出 >15 km 的近地点余量。
- **横向通道**：以发射点 (Up, Tangent) 张成的轨道面法向 `Side = Up × Tangent` 做轻微位置/速度阻尼（±0.6 m/s²），而不是用月球轨道法向直接当平面法向（发射场纬度 41° 时两者不重合；`PlaneNormal` 字段保留用于检查点兼容）。

### 5.3 持久化

`FCosmAscentTask` 新增 `UPROPERTY`：`Mode`、`ModeStartTimeSec`、`TargetAltitudeM`、`MaxDynamicPressurePa`、`MaxAccelerationG`、`LastThrottle`、`LastTelemetryTimeSec`。`CosmFlightCheckpoint::ValidProgram` 校验其有限性/范围，存档与检查点自动携带。

---

## 6. 参考飞行器与流程阶梯（理想真空 Δv，`ComputeStats`）

| 级别 | 参考堆栈（目录件） | 湿重 (t) | 点火 TWR（逐级） | 总 Δv (m/s) | 预算结论 |
|---|---|---:|---|---:|---|
| T0 | probe_mini + FL-T100 + Mite + 分离器/头锥 | 0.58 | 3.89 | **2,783** | 覆盖 0.8–1.5 km/s 探空，不足以入轨 |
| T1 | Mk1 + 1.25 m 热盾 + Mk16 伞 + FL-T200 + Reliant + 头锥 | 3.98 | 14.08（节流） | **2,189** | 覆盖 1.9–2.3 km/s 亚轨道并回收 |
| T2 小 | 2×FL-T800+Reliant → FL-T800+Terrier+Mk1+热盾/伞 | 13.38 | 4.19 / 2.17 | **5,950** | 低于 6.6 km/s 入轨预算：定位为亚轨道/小型上面级，不越级替代 2.5 m 级 |
| T2 | **VAB 2 级**（M-6+Reliant → FL-T800+Terrier+Mk1） | 36.08 | 1.55 / 2.31 | **8,892** | 覆盖 6.6–6.8 km/s 入轨预算，余 ~2.1 km/s |
| T2 | **VAB 3 级**（L-9+Mainsail → M-6+Kestrel → FL-T800+Terrier+Mk1） | 143.23 | 1.71 / 1.67 / 2.31 | **12,834** | 入轨后余量 >5 km/s；带 2 t 载荷 10,412 m/s |
| T2 | VAB 3 级 + 4×Kickback | 214.43 | 4.18 / 1.67 / 2.31 | **13,035** | 比无助推 +201 m/s（旧版仅 +62 m/s） |
| T3 | Dustmoon 着陆器：lander_can + FL-T800 + Spark + 4×leg + Communotron 16 | 7.38 | 0.44（1 g）/ **2.71（Dustmoon）** | **2,714** | 覆盖下降 1.15 + 上升 1.15 = 2.3 km/s，余 ~0.41 km/s |
| T3/T4 | Aether 拖船：M-9 + Aether + Communotron 16 + Z-10000 + OX-8 | 46.87 | 0.70（1 g，仅真空） | **8,866** | 同罐 Vesta 拖船 7,717 m/s：Aether +1,149 m/s；覆盖 Ceria 单程 3.4 km/s + 返回或 Vesper 往返 |
| T3/T4 | Heavy 乘员：Jumbo+Anvil → L-9+Void+adapter → M-9+Vesta + Mk3+XL 热盾+XL 整流罩 | 336.26 | 1.82 / 2.29 / 2.81 | **10,382** | 总 Δv > 6.8 + 3.4 km/s：单次重型发射覆盖 LEO→Ceria 轨道 |
| T4 | Heavy + 着陆器载荷（lander_can+热盾+4 腿+通信）+ 4×Kickback | 404.28 | 3.13 / 2.34 / 2.98 | **11,494** | 扣除 6.8 km/s 上升余 4.69 km/s；实测上升通常 5.8–6.2 km/s 时余 5.3–5.7 km/s，覆盖 Dustmoon 往返（5.0–5.5） |
| 重型参考 | L-4 + Anvil → M-9 + Vesta → Mk3（W1 六件套） | 110.96 | 5.51 / 2.95 | **7,496** | 仍为可入轨的 W1 参考重型堆栈 |

**流程阶梯结论**：
- T0→T1→T2 每一级都有可验证的 Δv 窗口，低一级（T1 2.2 km/s、1.25 m 两级 5.95 km/s）不能可靠越级入轨；
- T2 2.5 m 两级/三级与 VAB 旋钮组合全部由目录件组装，默认路径无 TWR<1 的“陷阱”；过度加长储箱而不同步加发动机时会真实地卡在 1.05 起飞门槛（加 ENG 即可恢复）；
- T3 Dustmoon 往返（5.0–5.5 km/s）可由 VAB 三级入轨后剩余上面级（~5–6 km/s，或轨道加注）或 Heavy 单次发射覆盖；
- T4 Ceria 单程由 Heavy 乘员堆栈单次发射；Ceria+Vesper 完整往返（8–9 km/s）由 Aether 拖船在轨组装/加注或 Heavy+4 SRB+着陆器堆栈覆盖；Ember 地表往返仍为后期专用重型着陆器目标。

---

## 7. 实现文件与测试

### 7.1 代码
- `Plugins/CosmVessel/Source/CosmVessel/Private/CosmVesselPartCatalog.cpp`：储箱/发动机/SRB 真实尺度数值；新增 `engine_aether`、`battery_xl`、`solar_xl`；真空万向节判定含 `aether`。
- `Plugins/CosmVessel/Source/CosmVessel/Private/CosmVesselAssembler.cpp`：`CreateConfiguredRocket` 委托 `CreateCatalogRocket`；目录构建器支持 STG/TNK/ENG/BST/PAY 全部旋钮（1/2/3 级配方、多机、多箱、捆绑 SRB、自定义载荷）。
- `Source/CosmFoundry/Private/CosmCareerSubsystem.cpp`：职业模式发射水耗按真实储箱容量折算为 1 Water / 2 t 推进剂（一级默认 3 级火箭 62.017 Water，仍在 100 单位基地库存内）。
- `Source/CosmFoundry/Public/CosmAscentTask.h`：`ECosmAscentGuidanceMode` 与持久化规划字段。
- `Source/CosmFoundry/Private/CosmAscentGuidance.cpp`：MechJeb 风格上升规划器（§5）。
- `Source/CosmFoundry/Private/CosmFlightCheckpoint.cpp`：检查点校验新字段（上升子状态 + 自动节点燃烧羽化进度）。
- `Source/CosmFoundry/Private/SCosmLandingControls.cpp`：上升状态文案按内部 Mode 显示。
- `Source/CosmFoundry/Public/CosmFlightState.h`、`Private/CosmFlightControlSubsystem.cpp`：自动节点燃烧在最后若干帧按剩余 Δv 羽化油门（`ThrottleTarget`），把切停误差从“一帧推力 Δv”（约 5 m/s）压到 0.1 m/s 量级，避免数月滑行被一帧过冲打偏；修复了 `InterplanetaryWindow` 在真实尺度 Terrier（260 kN 双机）下 Ceria 捕获偏出 SOI 的问题。
- `Source/CosmFoundry/Private/CosmAutoTransfer.cpp`：`DesignLunarDepartureNode` 爬山步长表末段追加 0.2…0.001 m/s 细步长（目标引力聚焦使 0.5 m/s 对应 >100 km 近地点变化，旧表最小 0.5 m/s 会让中段修正停在 ~30 km 误差）。

### 7.2 自动化测试
- 更新：`CosmFoundry.Part.W1Catalog`（新发动机/储箱值 + 重型堆栈真实尺度断言）、`CosmFoundry.Vessel.ResourceSnapshot`（新储箱容量）、`CosmFoundry.Vab.ReferenceRockets`（2/3 级与 +4 SRB 的 Δv/TWR 窗口、上面级点火 TWR、旋钮路径与目录路径一致、3 级 +2 t 载荷预算）、`CosmFoundry.Baseline.PartMassAndThrust`（新 FL-T200/Terrier 的质心与力矩）、`CosmFoundry.Baseline.AssemblyLaunch`（新 VAB 3 级湿质心/分级质心）、`CosmFoundry.Baseline.CareerFirstFlight`（水耗 62.017）、`CosmFoundry.Flight.Landing.HardContact`（多段同时断裂 `LastDetachedVesselCount() >= 1`）。
- 新增：`CosmFoundry.Vab.ProgressionBudgets`（T0–T4 参考飞行器 Δv/TWR 窗口、3 个新部件数值、VAB 旋钮矩阵连通性/飞行动力学断言）、`CosmFoundry.Flight.AscentPlanner`（MechJeb 风格上升规划器从酒泉发射台到 150 km 停车轨道的玩法回归）。
- 玩法回归：`CosmFoundry.Flight.PadToDustmoon`、`CosmFoundry.Flight.InterplanetaryWindow`、`CosmFoundry.Flight.TransferCandidates`、`CosmFoundry.Flight.TransferPlannerWindow` 等（见验证文档）。

### 7.3 验证
构建、全量编辑器测试、玩法测试、ManualScale 性能与 AutoTransfer Smoke 的日志与报告编号记录在 `Docs/Verification/S13_PART_SCALE_ASCENT_2026-12-23.md`。
