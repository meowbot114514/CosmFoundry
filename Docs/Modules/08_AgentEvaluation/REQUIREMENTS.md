# 08 · Agent & Evaluation — 需求

> 模块：Agent & Evaluation  
> 文档版本：2026-12-01  
> 状态：Planned  
> 关联：目前只有 `ACosmPlayerController` 的固定 `Mission*` 流程，没有 Agent 代码

## 1. 目标

把 CosmFoundry 变成可自动评测的航天任务环境：

- 稳定观测（Observation）：轨道、飞船、目标、资源、时间。
- 稳定动作（Action）：油门、姿态、分级、节点、时间加速。
- 任务（Task/Mission）：目标、约束、终止条件、成功判定。
- 评分（Score）：任务完成度、燃料、时间、安全性、效率。
- 回放（Replay）：记录/重放观测-动作-状态，支持复盘。
- 无渲染/无 UI 的 headless 评测。
- 与外部 Agent（Python/C++）通过明确协议交互。

## 2. 非目标

- 本阶段不训练强化学习模型。
- 不做多人竞技/排行榜服务。
- 不做完整自然语言任务生成。
- 不把 Agent 逻辑塞进 `ACosmPlayerController`。

## 3. 功能需求

| ID | 需求 | 优先级 | 验收标准 |
|---|---|---|---|
| AGT-01 | 观测 schema | P0 | 固定字段/单位/坐标系；版本化 |
| AGT-02 | 动作 schema | P0 | 离散+连续动作；非法动作被拒绝/裁剪 |
| AGT-03 | 环境接口 `Reset/Step` | P0 | `Step(action) -> observation, reward, done, info` |
| AGT-04 | 任务定义 | P0 | 至少：入轨、转移、着陆、返回 |
| AGT-05 | 成功/失败判定 | P0 | 明确终止条件；不依赖 UI |
| AGT-06 | 评分 | P1 | 完成度/燃料/时间/安全/精度可配置 |
| AGT-07 | 回放记录 | P1 | 观测/动作/时间/种子可保存/重放 |
| AGT-08 | Headless 运行 | P0 | 无渲染、固定步长、可并行 |
| AGT-09 | 确定性 | P0 | 相同种子/动作序列得到一致结果（容差内） |
| AGT-10 | Python/C++ 桥 | P1 | 本地 socket/HTTP/共享内存；协议版本化 |
| AGT-11 | 课程/任务集 | P2 | 难度分级、随机化参数 |
| AGT-12 | 可视化回放 | P2 | 3D 地图/轨迹/事件时间线 |

## 4. 非功能需求

- **稳定接口**：观测/动作字段不随重构频繁变化；变更升版本。
- **性能**：headless 可 > 实时；Step 不阻塞渲染/UI。
- **可复现**：种子、时间步、动作序列、游戏版本写入回放。
- **安全**：Agent 不能直接写内存/调用 cheat；只能通过动作接口。

## 5. 依赖与边界

- 上游：01 Core（时间/原点）、02 Planet、05 Physics、06 Resources、07 Flight。
- 下游：外部训练/评测工具。
- 禁止：Agent 直接访问 `ACosmPlayerController` 私有状态或调用 `SetUniverseState` 等 teleport 接口。

## 6. 当前实现范围

- 无 `CosmAgent` 插件。
- `ACosmPlayerController` 有固定任务方法：
  - `MissionMoonTransfer`
  - `MissionCaptureCurrent`
  - `MissionReturnHome`
  - `MissionCircularize`
  - `UpdateMissionFlow`
- 这些是硬编码流程，不是可配置任务/评分系统。

## 7. 变更记录

| 日期 | 变更 |
|---|---|
| 2026-12-01 | 建立模块文档；确认 Agent/Evaluation 尚未实现 |
