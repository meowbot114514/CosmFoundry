# 05 · Physics & Simulation — 需求

> 模块：Physics & Simulation  
> 文档版本：2026-12-01  
> 状态：Beta  
> 关联：`Plugins/CosmOrbital`、`AVessel`、`CosmVesselAero`、`FCosmManeuverNode`

## 1. 目标

提供 KSP 式的双模式飞行模拟：

- 天体在 rails 上，由轨道根数解析传播。
- 飞船在远轨道可切 rails，高倍速稳定。
- 近地/大气/接触使用体相对手动积分。
- 重力来自最深 SOI 天体的二体模型。
- SOI 切换正确重根，不破坏轨道。
- 机动节点/有限点火/自动转移不直接写状态。
- 气动、再入热、结构载荷有可观测的近似模型。

## 2. 非目标

- 本阶段不做 n-body 长期积分。
- 不做刚体关节/柔性结构有限元。
- 不做完整 CFD 气动。
- 不做相对论/多恒星系统。
- 不做多人确定性锁步。

## 3. 功能需求

| ID | 需求 | 优先级 | 验收标准 |
|---|---|---|---|
| SIM-01 | 天体注册、父级、轨道根数、SOI 半径 | P0 | `UCosmOrbitSubsystem` 可注册/查询；位置是时间函数 |
| SIM-02 | 轨道状态 ↔ 根数往返（椭圆/双曲） | P0 | Kepler 椭圆/双曲测试通过 |
| SIM-03 | 最深 SOI 重力 | P0 | `CalcGravityMps2` 返回当前 SOI 天体的二体加速度 |
| SIM-04 | 飞船 rails/manual 双模式 | P0 | 远轨道 rails；大气/近地 manual；有滞回边距 |
| SIM-05 | Manual 体相对双精度积分 | P0 | 不因天体 rails 运动产生虚假横向速度 |
| SIM-06 | SOI 重根 | P0 | 进入新 SOI 时以新天体为父重算根数；双曲回退 manual |
| SIM-07 | 机动节点：时间 + P/N/R Δv + 预测轨道 | P0 | 节点可创建/编辑/删除；预测轨道合理 |
| SIM-08 | 有限点火 | P0 | 按 Δv/推力/质量流率计算点火时长；不瞬时改速度 |
| SIM-09 | 自动转移 | P0 | Lambert/相位窗/捕获椭圆/圆轨；不使用时间跳转或直接状态写入 |
| SIM-10 | 气动阻力/升力/压心 | P1 | 大气内随动压/攻角变化；机翼产生升力 |
| SIM-11 | 再入热 | P1 | 热流/温度上升；过高导致失效/解体 |
| SIM-12 | 结构载荷/接头失效 | P1 | 过载/动压/推力导致警告/失效 |
| SIM-13 | 碰撞/地面接触 | P1 | PQS 高度场弹簧接触；不穿地/不抖动 |
| SIM-14 | 时间加速安全 | P0 | 大气/手动锁定 1×；近地 warp cap |
| SIM-15 | 确定性/可重放 | P2 | 固定输入/固定步长得到一致状态 |

## 4. 非功能需求

- **稳定性**：高倍速 rails 不漂移；manual 积分在接触/大气下不发散。
- **精度**：双精度位置/速度；SOI 重根不丢能量（在模型误差内）。
- **可观测性**：HUD/日志显示轨道、SOI、Δv、热、载荷、模式。
- **性能**：天体解析传播 O(bodies)；飞船 manual 积分固定子步。
- **可测试性**：Kepler/Lambert/SOI 数学必须无 `UWorld` 测试。

## 5. 关键约束

1. **自动转移不得 teleport**：不得 `SetUniverseTime` 跳转，不得直接写最终轨道。
2. **SOI 切换必须重根**：不能把旧父体速度/位置混入新 SOI。
3. **Rails 与 manual 的状态转换必须有滞回**，避免阈值附近抖动。
4. **手动飞行以体相对状态为准**，绝对位置只用于显示/交接。

## 6. 当前实现范围

- `CosmKepler`：`StateToElements`、`SolveState`（椭圆/双曲）。
- `CosmLambert`：通用变量 Lambert，供自动转移。
- `UCosmOrbitSubsystem`：天体注册、SOI、重力、rails 位置、frame anchor。
- `AVessel`：rails/manual、SOI 重根、SAS、气动、再入热、结构失效、地面接触。
- `FCosmManeuverNode` / `FCosmTransferPlan`：节点链、转移阶段。
- 自动转移 smoke：目标 Dustmoon，有限节点点火。

## 7. 变更记录

| 日期 | 变更 |
|---|---|
| 2026-12-01 | 建立模块文档；确认 n-body/碰撞/热/确定性缺口 |
