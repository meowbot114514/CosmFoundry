# 01 · Core Framework — 开发任务

> 状态图例：`TODO` / `DOING` / `DONE` / `BLOCKED`  
> 优先级：P0 阻断主路径，P1 影响可用性，P2 优化/扩展

## 1. 已完成

| ID | 任务 | 优先级 | 状态 | 证据 |
|---|---|---|---|---|
| CORE-T01 | 宇宙时间单源、预设/自由倍率、锁定、上限 | P0 | DONE | `CosmTimeSubsystem.h/.cpp` |
| CORE-T02 | 双精度宇宙坐标 ↔ UE 世界厘米 | P0 | DONE | `CosmOriginSubsystem.h/.cpp` |
| CORE-T03 | Frame drag + 20 km rebase | P0 | DONE | `CosmOriginSubsystem.cpp` |
| CORE-T04 | SOI 切换 handle 保护 | P0 | DONE | `SetFrameBody` |
| CORE-T05 | 事件总线 C++/BP 双入口 | P1 | DONE | `CosmosEventBus.h` |
| CORE-T06 | 架构追踪与 F10 窗口 | P1 | DONE | `CosmArchTrace`、`CosmArchWindow` |
| CORE-T07 | 空间/地表 handoff 记录 | P1 | DONE | `CosmSessionSubsystem.h` |

## 2. 进行中

| ID | 任务 | 优先级 | 状态 | 依赖 | 验收 |
|---|---|---|---|---|---|
| CORE-T08 | 全局存档格式与 `USaveGame` 实现 | P1 | TODO | 各模块状态清单 | 保存/读取时间、天体、焦点、飞船、VAB、殖民地；schema 校验 |
| CORE-T09 | 存档版本迁移框架 | P1 | TODO | CORE-T08 | `schema` 升级有迁移函数；未知新版本明确拒绝 |
| CORE-T10 | 场景状态机（太空/地表/VAB/地图） | P2 | TODO | CORE-T08 | 进入/退出不丢时间、焦点、飞行状态 |
| CORE-T11 | 事件频道常量与 schema | P2 | TODO | 无 | 启动时校验订阅频道；文档列出所有频道 |
| CORE-T12 | Origin/Time 自动化回归 | P0 | TODO | 无 | 新增 3 个 Automation Test 全部通过 |

## 3. 下一步顺序

1. **CORE-T12**：先补时间/原点纯函数与无渲染回归，锁住现有行为。
2. **CORE-T08**：定义 `FCosmSaveGame` 的模块分片，先接时间/焦点/VAB，再接飞船/殖民地。
3. **CORE-T09**：在 `SAVE_AND_CRAFT_FORMATS.md` 增加全局存档 schema 章节。
4. **CORE-T11**：把当前散落的 `FName` 频道收敛到头文件常量。

## 4. 任务拆分建议

### CORE-T08 全局存档

- `FCosmSaveHeader`：`format = "cosmfoundry.save"`、`schema`、`game_version`、`universe_time`、`seed`。
- `FCosmSaveBody`：天体状态、焦点、飞船列表、VAB、殖民地、任务。
- 原子写入：临时文件 + 替换；失败保留旧档。
- 读档流程：校验 header → 迁移 → 恢复时间 → 恢复天体 → 恢复飞船/殖民地 → 重建世界。

### CORE-T12 回归

- `CosmFoundry.Core.OriginRoundTrip`
- `CosmFoundry.Core.FrameDragSoiHandoff`
- `CosmFoundry.Core.WarpLockRestore`

## 5. 风险

- 存档一旦发布就必须兼容；在 schema 未稳定前不要承诺“正式存档”。
- 场景切换与 origin rebase 交叉时容易出现一帧错位；需要无渲染 world 测试或日志断言。
