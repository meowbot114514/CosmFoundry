# S3 执行机构与权限 · 2026-12-13

本文件记录交接文档 S3 的落地内容：SAS 力矩从"合成权限"改为可计算的执行机构权限（摆角、RCS、反作用轮），并给出电力、推进剂、力矩与动量上限。S2 记录见 [完整惯量](S2_INERTIA_2026-12-13.md)。

## 1. 实现

### 1.1 数据

- `FCosmEngineSpec` 新增 `GimbalRangeDeg`、`GimbalRateDegPerSec`。
- `UPartDefinition` 新增 `ReactionWheelTorqueNm`、`ReactionWheelMomentumNms`、`ReactionWheelECPerSec`。
- `CosmPartCatalog` 为发动机写入摆角（大气 5°/8°/s，真空 3°/5°/s），为指令舱写入按干质量缩放的三角反作用轮（`5000 Nm × clamp(干质量/900, 0.4, 4)`，动量容量 `500 Nms × 同系数`）。
- 旧存档与旧 Mod 无这些字段时按 0 处理，不需要迁移。

### 1.2 权限模型（`CosmActuators`）

纯函数 `CosmActuators::ComputeAuthority(Inputs)` 逐轴给出：

| 来源 | 上限 | 约束 |
|---|---|---|
| 摆角 Gimbal | `F·sin(range)` 在推力臂上的边界：`X = Side·(|armY|+|armZ|)` 等 | 需要推力 > 0 且当前级有推进剂 |
| RCS | 每个有燃料喷口的 `|r × F|` 逐轴求和（纯力矩上界） | 需要电力与当前级推进剂 |
| 反作用轮 / CMG | 每轴 `ReactionWheelTorqueNm × (1 − |Momentum|/Capacity)` | 需要电力；动量接近容量时权限趋零 |

`ClampTorque` 逐轴钳制请求并回传反作用轮承担的份额；`IntegrateWheelMomentum` 积分动量、在容量处饱和、空闲时缓慢泄放。

### 1.3 接线

- `AVessel::RebuildActuatorCache` 在每次装配/分级后汇总摆角与轮组能力；`BuildActuatorAuthority` 用当前推力、推力臂、湿质心、RCS 喷口、各级燃料、电力与轮动量计算权限。
- `StepAttitudeControl` 每次求出权限并缓存；`LastAttitudeTorqueLocalNm` 记录实际施加的力矩，供 HUD 和后续评分使用。
- 控制台变量 `cosm.ActuatorAuthority`：
  - `0`（默认）：保留原合成助力 `I·100 rad/s²`，飞行手感与已录基线不变。
  - `1`：严格模式，只用摆角/RCS/轮的真实权限，电力与推进剂不足即无权限。
- HUD 的 SAS 行在 SAS 开启时追加 `AUTH x/y/z Nm (G/R/W)  RW sat %`，可直接看到轴向权限与轮饱和。

## 2. 为什么严格模式还不是默认

先按"默认即严格"实现后又回退了，原因是可复现的：

- 默认路径加电力门槛后，`CosmFoundry.Flight.InterplanetaryWindow` 与 `CosmFoundry.Flight.PadToDustmoon` 两个场景超时（`GameplayTests-20261213-134139.log`）。原因是指令舱自带 50 EC 电池，装配时 `FillFraction()` 为 0 → `ChargeEC = 0` → `HasElectricalPower()` 为假 → SAS 无权限，自动上升与转移对准停摆。
- 即使修好初始电量，严格摆角权限对 271 t 参考箭约为 `1e-4 rad/s²` 量级，而现行合成助力是 `100 rad/s²`；两者相差六个数量级，所有依赖 35°/s 转向的自动上升、转移点火与着陆场景都需要重新录制基线（交接文档里对应 SIM-T22 P2）。

因此本轮交付的是**可计算的权限层 + 可切换的严格模式 + 诊断显示**，默认继续走兼容路径。切换默认值应与基线重录、RCS/游标发动机内容扩容一起做。

## 3. 验证证据

构建：`CosmFoundryEditor Win64 Development`（`Saved/Logs/Build-CosmFoundryEditor-Development-20261213-135031.log`）。

| 检查 | 结果 | 日志 |
|---|---|---|
| `CosmFoundry.Vessel.ActuatorAuthority` | 1/1 | `Saved/Logs/Tests-20261213-134040.log` |
| 编辑器全量 `CosmFoundry` | 131/131 | `Saved/Logs/Tests-20261213-135656.log` |
| Baseline + Flight（`-Game`） | 50/50 | `Saved/Logs/GameplayTests-20261213-135212.log` |
| 星历/太阳复测 | 4/4 | `Saved/Logs/GameplayTests-20261213-135732.log` |
| 地表保存 / 恢复 | 1/1、1/1 | `Saved/Logs/GameplayTests-20261213-135750.log`、`-135809.log` |
| 渲染复测 4 场景 | 4/4 | `Saved/Logs/RenderedGameplayTests-20261213-135827.log` |
| Mod 保存 / 恢复 / 缺包拒绝 | 1/1 ×3 | `Saved/Logs/GameplayTests-20261213-135922.log`、`-135943.log`、`-140003.log` |

`CosmFoundry.Vessel.ActuatorAuthority` 的关键数值：

```text
Gimbal authority:        17431.1 / 17431.1 / 0.0 Nm   (100 kN, 5°, 2 m 力臂)
RCS authority:           0.0 / 0.0 / 2000.0 Nm        (一对 ±1 m、±1 kN 喷口)
Half-saturated wheel:    2500.0 Nm, sat 0.50
Clamped torque:          100 / -200 / 150 Nm, wheel 50 / -50 / 50
Idle wheel momentum:     90.48 Nms（0.1/s 泄放）
```

中间失败证据保留在 `GameplayTests-20261213-134139.log`（两个飞行场景超时），修复为"严格模式才加电力门槛"后 `GameplayTests-20261213-135212.log` 恢复 50/50。

## 4. 未完成与下一步

- 摆角只按范围与力臂给上限，还没有摆角速率积分与伺服滞后；`GimbalRateDegPerSec` 已进数据但未参与动力学（属于 S3b 调参）。
- 反作用轮的 `ReactionWheelECPerSec` 已进数据，但电总线仍只按 0.002 EC/s 的 SAS 固定负载计费；轮耗电接入需要与电力基线一起改。
- RCS 权限用 `Σ|r×F|` 作为纯力矩上界，没有做"成对喷口选择 + 力抵消"的分配；严格模式的实际可用力矩会低于该上界。
- 接通严格模式需要：RCS/游标发动机内容扩容、`FillFraction` 初始电量策略、自动上升/转移/着陆基线重录（SIM-T22）。
- HUD 只显示合计与三源最大值；后续可在导航球旁画逐轴权限条。