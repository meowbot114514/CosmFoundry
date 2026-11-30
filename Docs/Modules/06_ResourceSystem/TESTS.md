# 06 · Resource System — 测试用例

> 当前：0 项专属自动化；燃料逻辑靠飞行/手动验收

## 1. 自动化

| ID | 测试 | 覆盖 | 状态 |
|---|---|---|---|
| RES-A01 | `CosmFoundry.Resources.MassFlow` | 推力/Isp/dt → 燃料消耗/Δv | TODO |
| RES-A02 | `CosmFoundry.Resources.StageIsolation` | 分级后燃料归属/总燃料 | TODO |
| RES-A03 | `CosmFoundry.Resources.ContainerLimits` | 容量/流率/负值 | TODO |
| RES-A04 | `CosmFoundry.Resources.ElectricCharge` | 电池/太阳能/消耗 | TODO（未实现） |
| RES-A05 | `CosmFoundry.Resources.ColonyFlow` | 生产/消耗/不足停机 | TODO |
| RES-A06 | `CosmFoundry.Resources.SaveRoundTrip` | 容器状态恢复 | TODO |

### RES-A01 期望

给定 `ThrustN=200 kN`、`Isp=300 s`、`dt=0.02 s`：

```text
m_dot = 200000 / (300 * 9.80665) ≈ 67.98 kg/s
Burn  ≈ 1.3596 kg
```

断言燃料减少量与公式一致（容差 1e-6）。

### RES-A02 期望

初始：

```text
Stage0 = 1000 kg
Stage1 = 500 kg
CurrentStage = 0
```

燃烧/分级后：

- `CurrentStage=1` 时总燃料只含 Stage1。
- Stage0 剩余不参与质量/推力。
- `GetCurrentStageFuelKg` 与数组一致。

## 2. 手工验收

| ID | 场景 | 步骤 | 期望 |
|---|---|---|---|
| RES-M01 | 发射燃烧 | 全油门直到熄火 | 燃料下降；质量下降；熄火提示 |
| RES-M02 | 分级 | 分离后继续燃烧 | 只用新级燃料；旧级不再提供推力 |
| RES-M03 | 无限燃料 | `-CosmInfiniteFuel` | 燃料保持满；质量不下降异常 |
| RES-M04 | 电池/太阳能 | 放置电池/太阳能板 | 当前不消耗 EC；记录为缺口 |
| RES-M05 | 殖民地流量 | 放置 Habitat | HUD 显示 Power/Air/Water 流量 |
| RES-M06 | 建造成本 | 资源不足时建造 | 当前不拦截；记录为缺口 |

## 3. 缺口

1. 燃料测试与 `AVessel`/World 耦合，尚未抽纯函数。
2. 电力/RCS/殖民地库存未实现，无法测试行为。
3. 没有资源守恒/顺序确定性测试。
4. 没有存档往返测试（依赖 01 全局存档）。
