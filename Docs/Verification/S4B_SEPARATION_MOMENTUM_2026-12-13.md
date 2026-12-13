# S4b 分离动量与角动量守恒 · 2026-12-13

本文件记录 S4 的第二部分：把 S4a 里“母船不反冲”的近似改成等量反向动量，并给分离器挂点补上角冲量。S4a 记录见 [径向分离与分离守恒](S4A_SEPARATION_2026-12-13.md)。

## 1. 实现

`AVessel::InputStage` 在完成子船装配与母船重建后执行：

1. **线动量**：交接冲量仍定义为子船相对母船的速度增量 `Δv_c`，因此动量 `J = m_c Δv_c`；
   - 子船：`v_c = v_0 + Δv_c`（保持原有语义，子船速度断言不变）；
   - 母船：`v_h = v_0 − J / m_h`，由新方法 `AddBodyRelativeVelocity` 同时更新手动帧与 rails 状态。
2. **角冲量**：冲量作用在分离器挂点，分别对母船与子船的质心取矩：
   - 母船 `Δω_h = I_h⁻¹ (r_h × (−J))`；
   - 子船 `Δω_c = I_c⁻¹ (r_c × J)`，叠加在继承的母船角速度上。
   冲量点相同、方向相反，因此 `ΔL_轨道 + ΔL_自旋 = 0`，总角动量守恒。

`AddBodyRelativeVelocity` 的处理：

- 手动模式：直接叠加 `ManualRelVelMps` 与 `UniVelMps`（二者在本工程都存放星体相对速度）。
- rails 模式：叠加后调用 `ForceRailsState(UniPosM, UniVelMps)` 重建圆锥曲线，保证时间加速继续沿新速度；若重建失败（双曲/逃逸）才退回 `SetUniverseState`。

`AVessel` 增加 `GetInertiaTensorLocalKgM2` / `GetInverseInertiaTensorLocalKgM2` 只读接口，供测试与后续评分。

## 2. 数值验证

`CosmFoundry.Part.SeparationConservation` 夹具（两栖、径向分离器、初始角速度为 0）：

```text
Before staging: 1470.0 kg, 800.0 kg fuel, 5 parts
After staging:  parent 700.0 kg + child 770.0 kg = 1470.0 kg, fuel 800.0 kg
Child delta v:  ( 1.388,  0.505,  0.260) m/s
Parent delta v: (-1.527, -0.556, -0.287) m/s   (= −Δv_c · 770/700)
Linear momentum before (176400.00, 44100.00, 29400.00)
Linear momentum after  (176400.00, 44100.00, 29400.00)
Angular momentum before (0.000, 0.000, 0.000), after (-0.0000, 0.0000, -0.0000)
```

## 3. 对大质量分级夹具的适配

`CosmFoundry.Part.LargeVesselRelease` 原先假设“子船速度 = 初始速度 + 冲量”，且对所有历史子船重复断言。母船开始反冲后：

- 期望子船速度改为“释放瞬间的母船速度 + 本船相对冲量”；
- 只对存在分离器的耦合释放断言速度，纯碎片级不做速度断言；
- 其余断言（每级只含本级零件、燃料精确转移、部件数、视觉批次）不变。

## 4. 验证证据

构建：`CosmFoundryEditor Win64 Development`（`Saved/Logs/Build-CosmFoundryEditor-Development-20261213-191819.log`）。

| 检查 | 结果 | 日志 |
|---|---|---|
| `Part.SeparationDirection` + `Part.SeparationConservation` | 2/2 | `Saved/Logs/Tests-20261213-191058.log` |
| `Part.LargeVesselRelease`（万件分级夹具） | 1/1 | `Saved/Logs/Tests-20261213-191829.log` |
| 编辑器全量 `CosmFoundry` | 133/133 | `Saved/Logs/Tests-20261213-191858.log` |
| Baseline + Flight（`-Game`） | 50/50 | `Saved/Logs/GameplayTests-20261213-191929.log` |
| 星历/太阳复测 | 4/4 | `Saved/Logs/GameplayTests-20261213-192426.log` |
| 地表保存 / 恢复 | 1/1、1/1 | `Saved/Logs/GameplayTests-20261213-192444.log`、`-192521.log` |
| 渲染复测 4 场景 | 4/4 | `Saved/Logs/RenderedGameplayTests-20261213-192539.log` |
| Mod 保存 / 恢复 / 缺包拒绝 | 1/1 ×3 | `Saved/Logs/GameplayTests-20261213-192623.log`、`-192644.log`、`-192705.log` |

## 5. 行为影响

- 参考箭（中心分离器）反冲方向沿 −Z，母船速度变化约为 `m_child/m_parent × 1.5 m/s`；Baseline/Flight 50 项仍全部通过，说明自动上升与转移的容差可以吸收这部分反冲。
- 径向分离器现在同时产生母船反向平移与绕质心的转动；子船也会带上分离力矩引起的自旋，这是 S4 目标语义。
- rails 上分级会重建圆锥曲线；该路径尚未有专门夹具覆盖（现有一万件夹具在手动帧上分级），列为待补。

## 6. 未完成与下一步

- 断裂（结构失效）子树切离仍未与分离拓扑共用连接图：ASM-T10/T11。
- 载荷/整流罩的“载荷事件”仍按级释放，未单独建模为 payload release。
- rails 分级后的轨道要素、时间加速积分与读档一致性需要专项夹具。
- 分离冲量目前对所有安装点统一 1.5 m/s，后续可按分离器质量/弹簧参数配置。