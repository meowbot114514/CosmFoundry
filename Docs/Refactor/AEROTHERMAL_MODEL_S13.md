# S13 气动热模型（Aerothermodynamics）设计与文献依据

> 2026-12-26 更新。以下保留 S13 历史方案。当前热损伤默认开启，实际模型、验收边界与开关见[飞船受热、冷却与烧蚀](../Design/VESSEL_HEAT.md)。

当时状态：**热损伤已停用**（`cosm.Vessel.HeatDamage=0`），加热/热流/烧蚀仍在计算并进遥测。
本文件记录文献脉络、当前实现为什么会在常规上升中把箭体烧穿，以及重建方案。

## 1. 当前实现与失效点

```cpp
HeatFluxWm2 = HeatFluxScale(coverage) * 1.83e-4
            * sqrt(DensityKgM3 / 0.5) * Speed^3;
HeatTempK += (HeatFluxWm2 * 0.0006 - 0.018 * (HeatTempK - 300.0)) * dt;
if (HeatTempK > HullMaxTemperatureK) { /* 整船断裂 */ }
```

实测（`PadToDustmoon` 上升段）：

```
temp=1500 limit=1500 shield=0.00 flux=172668 speed=1484.75
```

反推大气密度约为 0.0415 kg/m³（约 20 km 高度），按 Sutton-Graves
（K=1.7415e-4、R_n=0.5 m）复算得 164 kW/m² —— **热流量级本身是对的**。

问题在结构，不在系数：

| 缺陷 | 后果 |
|---|---|
| 全船**一个** `HeatTempK` | 把驻点热流施加到整支箭体 |
| 阈值取 `Max(部件上限)`，只在有隔热罩时更新 | 无罩箭体被按"最耐热部件"判据考核 |
| 一阶滞后 `0.018*(T-300)` | 时间常数 55 s，几乎不散热，任何 q>36 kW/m² 都会顶到 1500 K |
| 无辐射平衡、无热壁修正 | 高温时对流加热被高估（`1-h_w/h_∞` 项被忽略） |
| 无驻点半径概念 | 钝头/尖头没有区别，`R_n` 被硬编码成 0.5 m |

**结论**：真实火箭在 20 km、1.5 km/s 时，驻点确实可达 ~1350 K，但那是**鼻锥局部**，
箭体大面积只承受驻点热流的百分之几。当前实现把局部值当成了整体值。

## 2. 六个研究方向与代表文献

### 2.1 火箭外部气动特性

| 文献 | 要点 |
|---|---|
| Blevins, Campbell 等，*An Overview of the Characterization of the Space Launch Vehicle Aerodynamic Environments*，NASA MSFC，2014（AIAA） | 运载火箭各飞行段气动环境、气动数据库构建、CFD+风洞+飞行数据的工程流程 |
| Shea, Pinier, Curry，*Evaluation of Artemis I Aerodynamic Force and Moment Reconstructions…*，2024 | 用实际飞行数据反演气动力/力矩，Mach 0.20–3.50 与预测对比 |
| Chan 等，*…SLS Liftoff and Transition Environment*，NASA LaRC | 发射台干扰、地面风、离台瞬间的气动力矩 |
| Barrowman，*The Practical Calculation of the Aerodynamic Characteristics of Slender Finned Vehicles*，NASA/TM-2001-209983（1967） | 细长体法向力系数、压心、俯仰/滚转阻尼、亚/超声速阻力 —— 简化火箭气动的经典依据 |

**对模型的含义**：阻力/升力/压心可用 Barrowman 线性理论给出闭式表达，配合
`q = ½ρV²`、`D = qSC_D(Ma)`、`M = qSLC_m(Ma)`。跨声速区需要 `C_D(Ma)` 的查表插值，
不能用一个常数。

### 2.2 尾流、喷流与基底阻力

| 文献 | 要点 |
|---|---|
| Gusman, Housman, Kiris，*Best Practices for CFD Simulations of Launch Vehicle Ascent with Plumes*，AIAA 2011-1054 | Saturn V 级喷流建模、喷管出口边界、喷流诱导流动分离（PIFS）及其对 TPS 的影响 |
| Murthy，*Numerical Simulation of Base Flow of a Long Range Flight Vehicle*，Acta Astronautica 2012 | 基底回流区、剪切层、喷流随高度的膨胀 |

**对模型的含义**：基底阻力随高度/喷流膨胀变化，至少在 `C_D` 中加一个
"发动机工作时基底阻力减半"的修正项；喷流对尾部热环境的影响可先按经验系数处理。

### 2.3 高超声速气动效应

| 文献 | 要点 |
|---|---|
| Knight & Mortazavi，*Hypersonic Shock Wave Transitional Boundary Layer Interactions – A Review*，Acta Astronautica 151 (2018) 296–317 | 激波/边界层干扰、转捩、局部热流峰值可远高于层流基准 |
| Jiang, Liu, Luo 等，*Thermochemical Non-equilibrium Effects on Hypersonic SWTBLI*，Acta Astronautica 192 (2022) | 振动能、化学非平衡、真实气体与理想气体的差异 |
| Olynick & Venkatapathy，*Computational Aerothermodynamic Design Issues for Hypersonic Vehicles*，NASA Ames，2004 | 高超声速 CFD 的工程实践、湍流模型与验证 |

**对模型的含义**：上升段（Ma < 8）可先用**量热完全气体 + 工程关联式**；
只有在再入/高马赫场景才需要真实气体与非平衡。转捩带来的局部热流放大可用
一个 1.5–3 倍的湍流放大因子近似，并按"最坏情况"用于 TPS 选型。

### 2.4 大气气动加热（核心）

| 文献 | 要点 |
|---|---|
| Sutton & Graves，*A General Stagnation-Point Convective-Heating Equation for Arbitrary Gas Mixtures*，NASA TR R-376，1971 | 驻点对流热流工程关联式 |
| Fay & Riddell，*Theory of Stagnation Point Heat Transfer in Dissociated Air*，J. Aerospace Sci. 25(2) 1958, 73–85 | 解离空气驻点传热的理论基础 |
| Hackett，*Aerothermodynamic Heating Due to Shock/Laminar BLI…*，AIAA 93-3135 | 激波/层流边界层干扰下的实测热流 |
| Rivell，*Notes on Earth Atmospheric Entry*，NASA/TP-2006-213486 | 再入动力学、对流+辐射加热、TPS、烧蚀的综合教材 |

**Sutton-Graves**（地球空气，SI）：

```
q_s = K * sqrt(rho / R_n) * V^3        K = 1.7415e-4
```

- 与 `sqrt(rho)` 成正比 → 加热峰值出现在"中间高度"，不在动压峰值；
- 与 `1/sqrt(R_n)` 成反比 → 钝头降低热流；
- 与 `V^3` 成正比 → 速度是主导量。

**动压峰值 ≠ 热流峰值**：`q_dyn = ½ρV²` 与 `q_s ∝ sqrt(ρ)V³` 的峰值高度不同，
不能拿 Max-Q 当热载荷判据。

### 2.5 热防护与结构热响应

| 文献 | 要点 |
|---|---|
| *History and State of the Art in Advanced Thermal Protection Systems*（ORNL 报告） | TPS 材料谱系、烧蚀/难熔金属/陶瓷基复合材料，热流可达 30 kW/cm² |
| *Ceramic Matrix Composite (CMC) TPS and Hot Structures*（NASA NTRS 20210020301） | 被动绝热结构、发射率、热载荷积分 `∫q dt` 的设计方法 |
| NASA TFAWS TPS 短课程（Blosser） | 气动加热基础、辐射平衡温度、TPS 尺寸与结构解耦 |

**辐射平衡温度**（无烧蚀、无导热时的上限）：

```
eps * sigma * T_w^4 = q_s      =>  T_w = (q_s / (eps*sigma))^(1/4)
```

取 `eps=0.85`、`q_s = 164 kW/m²` 得 **T_w ≈ 1357 K** —— 与实测的 1500 K 同量级，
说明当前**温度数量级并不离谱**，离谱的是"整船都这个温度"。

### 2.6 轨迹与气动热耦合

- 高度、速度、攻角共同决定 `q_s`；攻角增大使迎风面热流上升、背风面下降；
- 最大热载荷 = `∫q dt`，决定 TPS 厚度（CMC/TPS 报告的核心指标）；
- 六自由度仿真中的热环境需要与制导回路耦合（热约束可能要求压低弹道）。

## 3. 重建方案（S13）

### 3.1 分层结构

```
大气模型(已有) → 气动系数 C_D(Ma), C_L(Ma), C_m(Ma)   [Barrowman + 查表]
      ↓
逐部件驻点/迎风热流  q_i = K sqrt(rho/R_n,i) V^3 * f_i(攻角, 位置)
      ↓
逐部件热平衡（集中热容 + 辐射 + 可选烧蚀）
      ↓
逐部件判据   T_i > MaxTemperatureK_i  →  该部件失效（不是整船）
```

### 3.2 关键公式

| 量 | 公式 | 说明 |
|---|---|---|
| 驻点热流 | `q_s = 1.7415e-4 * sqrt(rho/R_n) * V^3` | `R_n` 取部件迎风曲率半径 |
| 迎风面分配 | `q_i = q_s * eta_i`，`eta_i = 0.05…1.0` | 鼻锥 1.0，柱段按 `sin(局部激波角)` 衰减，背风面 <0.02 |
| 辐射散热 | `q_rad = eps*sigma*(T_i^4 - T_env^4)` | `eps=0.85`（裸金属可降到 0.3） |
| 集中热容 | `m_i c_p dT_i/dt = A_i (q_i - q_rad) - k_cond(T_i - T_struct)` | 每部件独立，`c_p` 按材料 |
| 烧蚀 | `dm/dt = -A_i * AblationRate(q_i)`，`coverage -= …` | 现有 `ApplyAblation` 保留 |
| 失效 | `T_i > MaxTemperatureK_i` 或累计烧蚀 > 厚度 | 逐部件、可连续 |

### 3.3 参数与默认值

| 参数 | 建议值 | 依据 |
|---|---|---|
| Sutton-Graves K | `1.7415e-4` | NASA TR R-376 |
| 发射率 eps | 0.85（TPS）/ 0.3（裸金属） | Shuttle TPS、TFAWS 课程 |
| 鼻锥 `R_n` | 0.1–1.0 m，按部件几何 | 无罩箭体取整流罩头部半径 |
| 迎风分配 `eta` | 鼻锥 1.0、柱段 0.05–0.2、背风 0.01 | Knight & Mortazavi 的干扰放大上限 |
| 裸铝蒙皮上限 | ~450 K | 材料常识 |
| 钢/钛蒙皮 | ~800–1000 K | 同上 |
| 带 TPS 部件 | 1200–1500 K | 现有 `MaxTemperatureK` |

### 3.4 与现有代码的接口

| 现有 | 改为 |
|---|---|
| `HeatFluxWm2`（单值） | `TArray<FCosmPartHeat> PartHeat`，含 `FluxWm2 / TempK / AblationKg` |
| `HeatTempK`（全船） | 每部件温度，HUD 显示最热部件 |
| `HullMaxTemperatureK` | 每部件 `MaxTemperatureK`，判据逐件 |
| `bAeroFailure`（整船） | 逐件失效 → 该件脱离（走既有 `ResolveStructuralFailure` 的部件移除路径） |
| `cosm.Vessel.HeatDamage=0` | 新模型验收后默认 1 |

### 3.5 验收

1. **解析对照**：给定 `(rho, V, R_n)`，`q_s` 与 Sutton-Graves 手算一致（1e-9 相对误差）；
2. **辐射平衡**：恒定热流下 `T → (q/(eps*sigma))^0.25`，误差 <1%；
3. **上升剖面**：`PadToDustmoon` 全程无热失效，且鼻锥峰值温度落在 900–1400 K 的合理区间；
4. **再入剖面**：高马赫再入时鼻锥超过 1500 K 并失效，验证判据有效；
5. **无罩 vs 有罩**：同一剖面下带 TPS 部件温度显著低于裸件；
6. **动压峰值 ≠ 热流峰值**：在一次飞行中两者出现时刻不同（回归断言）。

## 4. 待办

1. 逐部件热状态数据结构与遥测字段；
2. `C_D(Ma)`/`C_L(Ma)` 查表替换常系数（Barrowman + Artemis I 数据形态）；
3. 基底阻力与喷流修正；
4. 烧蚀与厚度耦合（现有 ablation 仅按覆盖率）；
5. 热-结构耦合（热应力进入载荷判据）；
6. 验收 1–6 落地后再打开 `cosm.Vessel.HeatDamage`。
