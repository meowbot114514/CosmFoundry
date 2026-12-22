# S13 部件真实尺度重设计、新部件与 MechJeb 风格上升规划器 — 2026-12-23

依据 `Docs/Refactor/PART_NUMERICAL_PROGRESSION_DESIGN_2026-12-22.md` 实施：

1. 原目录件按真实尺度重定数值（储箱 = 几何容积 × 0.93 × 930 kg/m³，干重≈8% 推进剂；发动机按真实推重比/推力；SRB 轻量化）；比冲取折中阶梯（起飞 308–326 s、真空上面级 368–384 s、深空 432 s）。
2. 新增 `engine_aether`（Aether 深空发动机，320 kN / 432 s / 1800 kg / 24000）、`battery_xl`（Z-10000，10000 EC / 200 kg / 2600）、`solar_xl`（OX-8，24 EC/s / 360 kg / 3600）。
3. VAB 统一目录构建器：`CreateConfiguredRocket` 委托 `CreateCatalogRocket`；STG 1–3 / TNK 1–3 / ENG 1–3 / BST 0–4 / PAY 0–40 t 全部从目录件组装（1/2/3 级配方、多机、同型储箱串列、Kickback 径向助推、自定义载荷）。
4. 上升制导重写为 MechJeb 风格状态机：垂直起飞 → 俯仰程序/重力转弯（离台高度、MaxQ 42 kPa 与 4 g 节流）→ 远地点 150 km 关机 → 水平滑行 → 远地点圆化（径向高度阻尼 + 切向加速）；`ECosmAscentPhase` 对外保持 `Climb/Insertion/Orbit/Failed/Cancelled`，内部子状态 `ECosmAscentGuidanceMode` 随任务持久化/检查点保存。
5. 暂不加科技/解锁门槛；用 `CosmFoundry.Vab.ProgressionBudgets` 等测试钉死 T0–T4 预算与 VAB 旋钮矩阵。

## 1. 变更文件

| 文件 | 内容 |
|---|---|
| `Plugins/CosmVessel/.../Private/CosmVesselPartCatalog.cpp` | 储箱/发动机/SRB 真实尺度数值；新增 3 个部件；真空万向节判定含 `aether` |
| `Plugins/CosmVessel/.../Private/CosmVesselAssembler.cpp` | `CreateConfiguredRocket` → `CreateCatalogRocket`；全旋钮目录构建器（1–3 级、TNK/ENG/BST/PAY）；`CreateDemoRocket` 保留旧程序化演示堆栈（自由飞行初始船/旧存档迁移/着陆与坠毁基线夹具） |
| `Source/CosmFoundry/Public/CosmAscentTask.h` | `ECosmAscentGuidanceMode`、`ModeStartTimeSec`、`TargetAltitudeM`、`MaxDynamicPressurePa`、`MaxAccelerationG`、`LastThrottle`、`LastTelemetryTimeSec` |
| `Source/CosmFoundry/Private/CosmAscentGuidance.cpp` | 新上升规划器（见 §2） |
| `Source/CosmFoundry/Private/CosmFlightCheckpoint.cpp` | 校验上升新字段与自动燃烧羽化字段 |
| `Source/CosmFoundry/Private/SCosmLandingControls.cpp` | 上升 HUD 文案按 Mode 显示 “Coasting to apoapsis / Circularizing at apoapsis” |
| `Source/CosmFoundry/Private/CosmCareerSubsystem.cpp` | 职业发射水耗改为 1 Water / 2 t 推进剂（默认 3 级 124,034 kg → 62.017 Water，仍在 100 单位初始库存内） |
| `Source/CosmFoundry/Public/CosmFlightState.h`、`Private/CosmFlightControlSubsystem.cpp` | 自动节点燃烧末段按剩余 Δv 羽化油门（`ThrottleTarget`），消除一帧推力 Δv 量级的过冲 |
| `Source/CosmFoundry/Private/CosmAutoTransfer.cpp` | `DesignLunarDepartureNode` 爬山步长表追加 0.2…0.001 m/s 细步长（引力聚焦下 0.5 m/s ≈ >100 km 近地点，旧表会让中段修正卡在 ~30 km） |
| 测试 | 新增 `CosmFoundry.Vab.ProgressionBudgets`、`CosmFoundry.Flight.AscentPlanner`；更新 W1Catalog / ResourceSnapshot / ReferenceRockets / PartMassAndThrust / AssemblyLaunch / CareerFirstFlight / HardContact |

## 2. 新上升规划器（`CosmAscentGuidance.cpp`）

- 模式：`Vertical`（全油门垂直，升空 500 m 或竖速 ≥50 m/s；无大气 150 m / 25 m/s）→ `GravityTurn`（按离台高度的分段俯仰程序；大气天体 x=离台高度/大气顶 的 0/8/16/26/38/50/62/74/84/90° 节点，无大气快速转平）→ `Coast`（远地点 ≥ 目标高度且俯仰 ≥84° 或高度 ≥0.9 大气顶时关机，零油门水平滑行，按 `vr/(μ/r²−vt²/r)` 与圆化点火预估用时提前 0.5×t_burn 进入圆化）→ `Circularize`（径向通道 `a_r = 0.03(vr_des−vr)+g−vt²/r`，`vr_des=clamp((150 km−h)·0.02, ±60)`，切向满推且 ≤4 g）。
- 节流：`q = 0.5ρv_air² > 42 kPa` 按 `(42 kPa/q)^4` 限幅；推力加速度 >4 g 按 `4g/a` 限幅；`ThrottleTarget` 绝对油门。
- 自动分级：当前级燃料 <1 kg 即 `StageVessel()`，无后续级报 “No fuelled upper stage available”。
- 入轨契约：束缚、e<0.06、Pe>max(安全跃迁高度, 大气顶+25 km)；圆化阶段等待自身目标 `Pe ≥ 目标−5 km 且 e<0.02` 才完成，避免在 125 km / e=0.06 契约边缘提前结束。
- 横向通道：以 `Side = Up × Tangent` 做 ±0.6 m/s² 的平面保持阻尼（发射场纬度 41° 时月球轨道法向与当地水平面不垂直，`PlaneNormal` 字段仍保留原语义以兼容检查点断言）。
- 目标高度：大气天体 `max(大气顶+50 km, 安全跃迁高度+30 km)`（Foundry-1 = 150 km）；无大气 `clamp(0.08R, 20–150 km)`。

### 2.1 实测（`CosmFoundry.Flight.AscentPlanner`，VAB 默认 3 级，Foundry-1 酒泉发射台）

```text
CosmAscent: Vessel_1 ascent started target=150km
t=0s    mode=0(Vertical)  phase=0(Climb)     alt=4.9km  vr=0    vt=108  thr=100% q=0.0kPa mass=143234kg fuel=92535kg
t=10s   mode=1(GravityTurn)                  alt=5.3km  vr=75   vt=108  pitch=0.0  thr=100% q=1.5kPa
t=30s                                        alt=8.5km  vr=251  vt=127  pitch=9.5  thr=100% q=12.4kPa
t=60s                                        alt=20.3km vr=533  vt=372  pitch=36.7 thr=100% q=18.6kPa
t=90s                                        alt=39.9km vr=759  vt=990  pitch=62.0 thr=100% q=8.0kPa
t=120s                                       alt=64.5km vr=854  vt=2004 pitch=78.8 thr=86%  q=1.7kPa
t=130s  stage 0→1 (自动分级)                  alt=73.0km vr=822  vt=2226 pitch=83.0 thr=100% q=0.8kPa
cutoff  t=183.8s alt=109.9km vr=558 vt=3198 apo=150.0km pitch=90.0° mass=26573kg stage=1
t=299.4s circularize alt=148.4km vr=110 vt=2941 tApo=25s burn=49s mass=26573kg
t=345s  mode=3(Circularize)                  alt=151.7km vr=39  v=4277  thr=100% Pe=137.8km fuel=9723kg
CosmAscent: Vessel_1 Parking orbit achieved
Three-stage ascent reached 145.0 x 207.1 km (e=0.0143) at T=345.6 s with 9626 kg in stage 1 (maxQ 19.3 kPa, maxG 4.00)
```

对比旧制导（同一默认火箭旧数值）：424 s 入轨、消耗约 6.2 km/s；新部件 + 新规划器 345.6 s 入轨，最大动压 19.3 kPa、最大过载 4.00 g，二级剩余约 9.6 t 推进剂（随后由 `PadToDustmoon` 抛掉二级、用满油 4,109 kg 的三级完成 Dustmoon 转移与捕获）。

## 3. 验收证据

所有命令在 `C:\Users\meowb\.codex\worktrees\pr5-current-dev\CosmFoundry` 执行。生产代码在 `Build-CosmFoundryEditor-Development-20261223-013814.log` 后未再改动；`020234` 仅因测试文件（`CosmProgressionBudgetsTest.cpp` 把占位 `comm` 改为目录件 `antenna`，并让未知 PartId 直接报错）重编测试模块。

| 检查项 | 命令 | 结果 | 日志 / 报告 |
|---|---|---|---|
| 编辑器构建 | `Scripts\Build\Build.cmd` | BUILD SUCCEEDED | `Saved\Logs\Build-CosmFoundryEditor-Development-20261223-020234.log`（全量生产构建 `...-013814.log`） |
| 编辑器全量测试 | `Scripts\Test\RunTests.cmd` | **174/174 PASS** | `Saved\Logs\Tests-20261223-020413.log` |
| 玩法回归（Baseline+Flight） | `Scripts\Test\RunTests.cmd -Game -TestFilter CosmFoundry.Baseline+CosmFoundry.Flight` | **62/62 PASS** | `Saved\Logs\GameplayTests-20261223-014039.log` |
| 性能（ManualScale） | `Scripts\Test\RunTests.cmd -Game -TestFilter CosmFoundry.Performance.ManualScale` | **1/1 PASS** | `Saved\Logs\GameplayTests-20261223-015716.log`；`Saved\TestReports\Performance\PERF-004\PERF-004-20261222-175734-001\Summary.json` |
| 自动转移冒烟 | `Scripts\Test\RunAutoTransferSmoke.cmd` | **PASS** | `Saved\Logs\AutoTransferSmoke-20261223-020027.log`（复制为 `AutoTransferSmoke-latest.log`） |

### 3.1 关键实测

- **上升规划器（`CosmFoundry.Flight.AscentPlanner`）**：VAB 默认 3 级 345.6 s 入轨 **145.0 × 207.1 km（e=0.0143）**，二级剩余 9,626 kg；maxQ 19.3 kPa、maxG 4.00；先验证超箱单机（TWR<1.05）被拒绝且无残留任务。
- **流程演练（`CosmFoundry.Flight.PadToDustmoon`）**：`VAB ascent achieved 145.0 km periapsis at T=348.2 s with 4109 kg remaining`，随后 `CosmAuto: complete target=Dustmoon`，并完成返航 `CosmAuto: complete target=Foundry-1`。
- **职业首飞（`CosmFoundry.Baseline.CareerFirstFlight`）**：水耗 62.017（1 Water / 2 t 推进剂），仍在基地 100 单位初始库存内。
- **自动转移（`CosmFoundry.Flight.InterplanetaryWindow`）**：`engine_terrier` 双机（260 kN）逃逸 3,368 m/s → 中心修正 494 m/s → 中段修正 3 m/s → `SOI transition Foundry -> Ceria at 411394 km, v 679 m/s` → `post-capture pe=57377.8 km ap=233777.3 km e=0.600` → `circularize Pe dV=110` → `CosmAuto: complete target=Ceria`。
- **性能（`PERF-004-20261222-175734-001`，NullRHI，5 s / 5,472 帧）**：`manual_integration_count` 130,416；`manual_integration_ms` median 0.0164 ms / max 1.511 ms；`ledger_rows` median 1 / max 13；`ledger_force_n` median 148,285 N / max 2,160,344 N；`max_joint_utilization` median 1.30e-14 / max **0.021024**（与改前 `PERF-004-20261222-145134-001` 的 0.0210 一致）。
- **冒烟**：`CosmSmoke: AutoTransfer PASS target=Dustmoon phase=1 status=AUTO TRANSFER: ON -> Dustmoon  leg 1/1  DEPARTURE node dV 1483 m/s  Pe 220 km`。

## 4. 测试更新说明

- `CosmFoundry.Part.W1Catalog`：发动机/储箱断言更新为真实尺度（Mite 22 kN/315 s、Vesta 1.5 MN/376 s、Anvil 6 MN/326 s、Void 3.6 MN/384 s；FL-T100 342 kg、L-4 46,221 kg）；重型六件套（L-4+Anvil / M-9+Vesta / Mk3）改为湿重 110,957 kg、起飞 TWR 5.51、Δv 7,496 m/s、级燃料 46,221 / 41,086 kg。
- `CosmFoundry.Vessel.ResourceSnapshot`：测试夹具 `tank_m_short`（M-3）与 `tank_s_short`（FL-T200）的容器容量断言更新为真实尺度 13,695 / 2,054 kg（原 5,500 / 1,800）。
- `CosmFoundry.Vab.ReferenceRockets`：2 级 12 件 / 3 级 15 件 / +4 SRB 19 件；2 级 Δv>6,600、3 级>9,500、+4 SRB>9,800；每级上面级点火 TWR>1.3；3 级 +2 t 载荷 TWR>1.4 且 Δv>9,500（实测 10,412 m/s、TWR 1.69）；`CreateConfiguredRocket` 与 `CreateCatalogRocket` 数值逐项一致；微小探针 TWR>2.0、Δv>2,500。
- **新增 `CosmFoundry.Vab.ProgressionBudgets`**：3 个新部件数值；T0 微探针（2,783 m/s / TWR 3.89）、T1 Mk1 亚轨道（2,189 m/s / TWR 14.08）、T2 1.25 m 两级（5,950 m/s，<6.6 km/s 不越级）、VAB 2 级（8,892 m/s / TWR 1.55 / 上面级 2.31）、VAB 3 级（12,834 m/s / 1.71/1.67/2.31）、+4 SRB（+201 m/s、TWR 4.18）、Dustmoon 着陆器（2,714 m/s、Dustmoon TWR 2.71）、Aether 拖船（8,866 m/s、1 g TWR 0.70，比 Vesta 同罐 7,717 m/s 多 1,149 m/s）、Heavy 乘员（10,382 m/s、1.82/2.29/2.81）、Heavy 着陆器+4 SRB（11,494 m/s、TWR 3.13 / 2.34 / 2.98）；VAB 旋钮全矩阵（3 级数 × 3 箱数 × 3 机数 × 3 助推档 × 3 载荷档 = 243 组合）连通性/单栈与 54 个可飞组合的 TWR/Δv 断言。参考堆栈的通信件使用目录件 `antenna`（Communotron 16，20 kg）；`BuildStack` 对未知 PartId 直接报错，不再静默跳过。
- `CosmFoundry.Baseline.PartMassAndThrust`：FL-T200 170 kg 干 + 2,054 kg 燃料、Terrier 130 kN；三件套满油/半油/空油质心 (0.045126, 2.871540) / (0.069124, 3.069124) / (0.118110, 3.472441) m；偏置发动机力矩 −91,633.57 Nm。
- `CosmFoundry.Baseline.AssemblyLaunch`：默认 3 级湿质心 10.157567 m、分级后湿质心 17.188802 m（重新记录）。
- `CosmFoundry.Baseline.CareerFirstFlight`：水耗 62.017（1 Water / 2 t 推进剂）。
- `CosmFoundry.Flight.Landing.HardContact`：多段同时断裂允许 `LastDetachedVesselCount() >= 1`。
- **新增 `CosmFoundry.Flight.AscentPlanner`**（玩法）：拒绝超箱单机（TWR<1.05、无残留任务）→ VAB 3 级发射 → 垂直/重力转弯/滑行/圆化全模式 → 自动分级 → 145×207 km（e=0.0143）→ 负载包线（maxQ<48 kPa、maxG<4.10）→ 上面级余油 >5 t。
- `CosmFoundry.Flight.InterplanetaryWindow`：节点燃烧羽化 + 爬山细步长后通过（Ceria 捕获后 110 m/s 圆化，`complete target=Ceria`）。

## 5. 已知限制 / 后续

- 未加科技/解锁门槛（按决定）；重型/深空部件从开局即可用。
- Aether 引擎 1 g 推重比 0.70，仅设计为真空/上面级或拖船动力，不能单独从 Foundry-1 地面起飞；`StartAscent` 的 1.05 TWR 门槛会正确拒绝。
- VAB `TNK+` 而不同步 `ENG+` 时推重比会跌破 1.05（真实设计约束），`StartAscent` 返回 “thrust-to-mass above 1.05” 说明；加引擎即可恢复，预算测试覆盖了这些组合。
- 目录件以外的演示堆栈（`CreateDemoRocket`、`CreateDemoAircraft`）保持原程序化数值：前者是自由飞行初始船/旧存档迁移/着陆与断裂基线测试的固定夹具，不属于玩家可建造部件体系。
- 自动转移的 `InterplanetaryWindow` 依赖旧的两体 + 中段修正链；本轮只做了羽化切停与细步长爬山的最小修复，未重写自动转移精度模型。
- `Docs/Modules/03_PartSystem/ROSTER.md` 等历史文档保留旧数值描述，以本设计/验证文档与 `CosmVesselPartCatalog.cpp` 为准。
