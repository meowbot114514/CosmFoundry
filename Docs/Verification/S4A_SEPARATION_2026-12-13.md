# S4a 径向分离与分离守恒 · 2026-12-13

本文件记录 S4（连接、载荷、分离）的第一部分：径向分离方向改为由挂点几何决定，并补上分离前后部件/质量/推进剂/姿态守恒的自动化证据。S3 记录见 [执行机构](S3_ACTUATORS_2026-12-13.md)。

## 1. 径向分离方向

`CosmVesselAssembler` 新增内部函数 `SeparationImpulseFor(OffsetM)`：

- 分离器安装点的水平偏移 `(|x|,|y|)` 超过 1 cm → 视为径向分离，冲量沿偏移方向向外，大小取历史默认值 1.5 m/s。
- 否则保持原轴向 `-Z` 的 1.5 m/s，参考箭（中心分离器 + 侧挂 SRB）行为不变。

两条入口都使用同一函数：

- `BuildDecouplerLinks`（存档/诊断/调试看到的连接表）。
- `FindStageDecouplerLink`（`AVessel::InputStage` 真正生成子船的路径）。

`AVessel` 新增只读接口 `GetAngularVelocityLocalRad()`，供分离测试与后续评分使用。

## 2. 守恒语义

| 项目 | 本轮结论 | 证据 |
|---|---|---|
| 部件 | 释放前后 `parent + child` 部件数不变 | 100 件夹具：`5 → 2 + 3` |
| 质量 | `parent + child` 湿质量不变 | 1470.0 → 700.0 + 770.0 kg |
| 推进剂 | `parent + child` 燃料不变 | 800.0 → 200.0 + 600.0 kg |
| 姿态 | 子船继承释放瞬间的四元数 | 逐分量一致 |
| 角速度 | 子船继承释放瞬间的体轴角速度 | 逐分量一致 |
| 相对速度 | 子船相对母船的速度增量等于挂点方向上的 1.5 m/s | 旋转后的期望向量逐分量一致（1.388, 0.505, 0.260） |

已知近似：当前分离模型把 1.5 m/s 定义为**子船相对母船**的速度增量，母船只被减去 0；即线性动量不守恒（相当于把母船视为无限重）。改成等量反向冲量需要统一 rails/manual 两套速度存储（`UniVelMps` 在手动模式下是体相对量，`SetBodyRelativeState` 还会强制离开 rails），并与自动上升/转移的基线一起重录，因此单独列为 S4b。测试里已用 `The parent keeps its velocity in this release model` 显式固定当前语义，避免后续误改。

## 3. 验证证据

构建：`CosmFoundryEditor Win64 Development`（`Saved/Logs/Build-CosmFoundryEditor-Development-20261213-183224.log`）。

| 检查 | 结果 | 日志 |
|---|---|---|
| `CosmFoundry.Part.SeparationDirection` + `SeparationConservation` | 2/2 | `Saved/Logs/Tests-20261213-183233.log` |
| 编辑器全量 `CosmFoundry` | 133/133 | `Saved/Logs/Tests-20261213-183303.log` |
| Baseline + Flight（`-Game`） | 50/50 | `Saved/Logs/GameplayTests-20261213-183334.log` |
| 星历/太阳复测 | 4/4 | `Saved/Logs/GameplayTests-20261213-183830.log` |
| 地表保存 / 恢复 | 1/1、1/1 | `GameplayTests-20261213-183848.log`、`-183907.log` |
| 渲染复测 4 场景 | 4/4 | `Saved/Logs/RenderedGameplayTests-20261213-183925.log` |

方向测试数值：

```text
Stack impulse:  (0.00, 0.00, -1.50)
Radial impulse: (1.50, 0.00, 0.00)
```

## 4. 未完成与下一步

- **S4b 线性动量守恒**：母船按 `m_child/m_parent` 反向接收冲量；需要统一的 rails/manual 速度更新路径与基线复跑。
- 角动量目前只继承角速度，未按分离器的力臂给母船/子船加分离力矩；随 S4b 一起评估。
- 断裂（结构失效）目前走本地子树切离与碎片生成，还没有与径向方向、逐关节载荷共用同一套拓扑；对应 ASM-T10/T11。
- 载荷/整流罩释放仍是“按级分离”，未单独建模为载荷事件；PART-T19/W1 内容扩容后再接。
- `Stats.PartCount` 与质量守恒已有自动化，但燃料混合比、EC 容量在分离侧的逐项守恒仍只有部分断言，建议补 `Child EC = 母船 FillFraction × 子船容量` 的显式用例。