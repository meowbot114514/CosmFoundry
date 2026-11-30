# 01 · Core Framework — 当前进度

> 更新：2026-12-01  
> 成熟度：Beta  
> 完成度：55%

## 1. 已完成

- `UCosmTimeSubsystem`：宇宙时间单源、预设/自由倍率、锁定、倍率上限、`AdvanceAndGetDelta`。
- `UCosmOriginSubsystem`：双精度宇宙米 ↔ UE 厘米、frame drag、20 km rebase、SOI handle 保护。
- `UCosmosEventBusSubsystem`：C++ 按频道订阅/退订、Blueprint `OnAnyEvent`。
- `CosmArchTrace` + F10 运行时架构窗口：操作树、调用图、反射结构、dump。
- `UCosmSessionSubsystem`：着陆记录、时间、handoff 飞行状态、燃料/级数、VAB 配置。
- `ACosmFoundryGameMode`：按 `bSurfaceMode` 启动太空/地表层。

## 2. 进行中

- 全局存档设计（CORE-T08）：尚未写代码；需要先定义各模块状态分片。
- 时间/原点自动化回归（CORE-T12）：尚未添加。

## 3. 验证基线

| 项 | 结果 |
|---|---|
| 构建 | `CosmFoundryEditor Win64 Development` 通过 |
| 自动化测试 | 11/11 通过（本模块 1 项） |
| 手工 | 着陆/起飞/自动转移路径可用；无专门 origin 回归 |

## 4. 已知风险

1. **无持久化**：退出进程后除 VAB craft 外没有恢复能力。
2. **场景双层模型**：太空世界内 EVA 与独立地表层并存，会话状态可能分叉。
3. **时间跳变遗留**：旧调试命令仍可写 `SetUniverseTime`；自动转移主路径已清理。
4. **事件频道无 schema**：拼写错误只能靠运行时发现。
5. **Origin 测试缺失**：当前依赖日志与手工飞行，回归成本高。

## 5. 下一里程碑

**M1：可保存的单次运行状态**

- 定义 `FCosmSaveGame` header/body。
- 保存/恢复：宇宙时间、焦点、天体轨道状态、玩家飞船状态、VAB 配置。
- 增加 `CosmFoundry.Core.SaveRoundTrip` 自动化测试（无渲染或最小 world）。

验收：

```text
保存 -> 退出 -> 读档 -> 时间/焦点/飞船轨道/VAB 与保存前一致（容差内）
```

## 6. 相关文档

- [需求](REQUIREMENTS.md)
- [技术设计](DESIGN.md)
- [开发任务](TASKS.md)
- [测试用例](TESTS.md)
- [模块索引](../README.md)
