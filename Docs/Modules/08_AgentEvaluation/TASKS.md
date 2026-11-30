# 08 · Agent & Evaluation — 开发任务

> 状态：TODO / DOING / DONE / BLOCKED

## 1. 已完成

| ID | 任务 | 优先级 | 状态 | 说明 |
|---|---|---|---|---|
| AGT-T01 | 固定月球任务流程 | P2 | DONE | `MissionMoonTransfer` 等，硬编码在控制器 |
| AGT-T02 | 自动转移入口 | P2 | DONE | 节点/有限点火，可被 Agent 复用 |

> 注：这两项不是 Agent 系统，只是现有可复用能力。

## 2. P0：环境骨架

| ID | 任务 | 状态 | 依赖 | 验收 |
|---|---|---|---|---|
| AGT-T03 | 创建 `Plugins/CosmAgent` | TODO | 无 | 模块可编译；无 Game 反向依赖 |
| AGT-T04 | `FCosmObservation` schema | TODO | 无 | 字段/单位/坐标系固定；JSON 序列化 |
| AGT-T05 | `FCosmAction` schema | TODO | 无 | 限幅/边沿触发/非法动作 |
| AGT-T06 | `UCosmAgentEnv::Reset/Step` | TODO | AGT-T04/05 | 无 UI 可运行；返回 obs/reward/done/info |
| AGT-T07 | Headless runner | TODO | AGT-T06 | `-nullrhi` 启动/退出/结果文件 |
| AGT-T08 | 固定步长 | TODO | AGT-T06 | 相同动作序列可复现 |

## 3. P0：任务

| ID | 任务 | 状态 | 验收 |
|---|---|---|---|
| AGT-T09 | `orbit_insertion` 任务 | TODO | 成功/失败/超时；无 UI |
| AGT-T10 | `land_site` 任务 | TODO | 着陆速度/位置/姿态判定 |
| AGT-T11 | `transfer_to_moon` 任务 | TODO | 进入 SOI/捕获/超时 |
| AGT-T12 | 任务注册表 | TODO | 按 ID 创建；参数可配 |

## 4. P1

| ID | 任务 | 状态 | 验收 |
|---|---|---|---|
| AGT-T13 | 评分系统 | TODO | 完成度/燃料/时间/安全/精度 |
| AGT-T14 | 回放记录/重放 | TODO | 同种子/动作一致；事件一致 |
| AGT-T15 | Python 桥 | TODO | 协议版本/请求响应/超时 |
| AGT-T16 | 观测/动作兼容层 | TODO | schema 1→2 迁移 |
| AGT-T17 | 多环境并行 | TODO | 每进程一 world；结果隔离 |

## 5. P2

| ID | 任务 | 状态 | 说明 |
|---|---|---|---|
| AGT-T18 | 课程/难度分级 | TODO | 轨道高度/目标/燃料随机化 |
| AGT-T19 | 可视化回放 | TODO | 3D 地图轨迹/事件时间线 |
| AGT-T20 | 排行榜/服务 | TODO | 本地/远程评测 |

## 6. 第一批交付顺序

1. `CosmAgent` 模块 + 观测/动作 schema（纯结构，无 world）。
2. `UCosmAgentEnv`：创建最小 world、飞船、时间；`Reset/Step`。
3. Headless runner + JSON 输出。
4. `orbit_insertion` 任务 + 一个脚本化 Agent（非 ML）验证闭环。
5. 评分/回放。

## 7. 风险

- 现有 `ACosmPlayerController` 承担太多控制逻辑，Agent 直接依赖会不稳定；需要先抽 `ICosmFlightCommand`（07 FLT-T13）。
- 观测字段一旦用于训练/评测，改动成本高；先小 schema，后扩展。
- 固定步长与现有帧率驱动逻辑冲突；需要仿真层支持固定 `dt`。
- Headless 下 PQS/渲染依赖要剥离，否则启动慢/不稳定。
