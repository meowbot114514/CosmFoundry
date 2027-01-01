# 08 · Agent & Evaluation — 当前进度

> [阶段核对 · 2027-01-01](../../PROGRESS.md)　处于规划阶段。现有任务脚本、自动化测试和遥测可复用。 [详细依据](../../Modules/08_AgentEvaluation/REQUIREMENTS.md)
>
> **下一步**　独立观测、动作、评分与回放接口仍待实现。

下方保留各轮开发记录，日期和估算仅适用于对应阶段。

> 更新：2026-12-01  
> 成熟度：Planned  
> 完成度：8%

## 1. 已完成

- 无 `CosmAgent` / `CosmEval` 插件。
- 现有可复用能力：
  - 固定月球任务流程（`MissionMoonTransfer` 等）。
  - 节点/有限点火自动转移。
  - 无渲染 smoke 启动模式（`RunAutoTransferSmoke`）。
  - `F10` 架构追踪可用于调试。

## 2. 未开始

- 观测/动作 schema。
- `Reset/Step` 环境。
- 任务/成功失败/评分。
- 回放/headless runner/Python 桥。
- 课程/并行评测。

## 3. 验证基线

| 项 | 结果 |
|---|---|
| 构建 | N/A（模块不存在） |
| 本模块自动化 | 0 项 |
| Headless | 仅有自动转移 smoke，不是 Agent 环境 |

## 4. 已知风险

1. **控制器耦合**：Agent 若直接依赖 `ACosmPlayerController`，会被 UI/输入/相机状态污染。
2. **非确定性**：现有 manual 积分未声明固定步长，回放可能不一致。
3. **cheat/越权**：必须禁止 Agent 调用 `SetUniverseState` / `SetUniverseTime` 等传送接口。
4. **PQS/渲染依赖**：headless 需要剥离渲染/地形流式，否则启动慢且不稳定。
5. **观测 schema 过早膨胀**：先小后大，避免训练数据/评测脚本频繁失效。

## 5. 下一里程碑

**M8：可运行的最小 Agent 环境**

1. `Plugins/CosmAgent` 骨架。
2. `FCosmObservation` / `FCosmAction` schema 1。
3. `Reset/Step` + `orbit_insertion` 任务。
4. Headless runner + JSON 结果。
5. 一个脚本化 Agent 完成入轨，证明闭环。

验收：

```text
- 无 UI/渲染启动
- Reset -> 多步 Step -> 成功/失败
- 结果文件包含任务/种子/分数/时间/燃料
```

## 6. 相关文档

- [需求](REQUIREMENTS.md)
- [技术设计](DESIGN.md)
- [开发任务](TASKS.md)
- [测试用例](TESTS.md)
- [模块索引](../README.md)
- [自动转移与地图修复](../../AutoTransferAndMapFixes.md)
