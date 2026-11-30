# 01 · Core Framework — 测试用例

> 自动化测试命名：`CosmFoundry.<Domain>.<Behavior>`  
> 当前测试总数：10（本模块 1 项）

## 1. 自动化

| ID | 测试 | 覆盖 | 状态 |
|---|---|---|---|
| CORE-A01 | `CosmFoundry.Arch.TraceCapture` | `CosmArchTrace` 开关、快照、嵌套 span、操作名 | PASS |
| CORE-A02 | `CosmFoundry.Core.OriginRoundTrip` | `ToWorldCm` / `ToUniverseM` 往返 | TODO |
| CORE-A03 | `CosmFoundry.Core.FrameDragSoiHandoff` | SOI handle 变化不产生 drag 脉冲 | TODO |
| CORE-A04 | `CosmFoundry.Core.WarpLockRestore` | 锁定/解锁恢复请求倍率 | TODO |
| CORE-A05 | `CosmFoundry.Core.EventBusChannel` | 同频道订阅/退订、跨频道隔离 | TODO |

### CORE-A01 现状

- 文件：`Source/CosmFoundry/Private/Tests/CosmFoundryAutomationTests.cpp`
- 断言：至少一个 operation；总 span ≥ 2；根 operation 包含 2 个 span；操作名保留。
- 运行：

```powershell
.\Scripts\Test\RunTests.cmd -TestFilter CosmFoundry.Arch
```

## 2. 手工验收

| ID | 场景 | 步骤 | 期望 |
|---|---|---|---|
| CORE-M01 | 时间倍率锁定 | 进入大气手动飞行，按时间加速 | 有效倍率保持 1×；退出大气后恢复请求倍率 |
| CORE-M02 | 浮动原点 | 从地表飞到 100 km 再返回 | 地形/飞船无整体跳变；日志无异常 rebase 循环 |
| CORE-M03 | SOI 交班 | 执行月球转移并跨 SOI | 行星/月球不整体位移；`CosmOrigin` 无异常 |
| CORE-M04 | 场景交接 | 发射到太空再返回地表 | 时间、燃料、级数保留 |
| CORE-M05 | 架构追踪 | F10 打开/关闭，执行 `CosmArchDump` | 窗口有操作树/调用图；文件生成 |

## 3. 日志断言

| 关键字 | 用途 |
|---|---|
| `CosmVis` | 行星可见层/高度/距离 |
| `CosmTouchdown` | PQS 着陆 |
| `CosmEVA` | 地表交接 |
| `CosmAuto` | 自动转移阶段 |
| `CosmOrigin` | origin rebase/frame drag（建议新增） |

## 4. 缺口

1. 没有无渲染 world 的 origin/time 测试；当前只能靠手工飞行。
2. 没有存档回归；CORE-T08 完成后必须增加“保存→读档→状态一致”测试。
3. 事件总线没有频道拼写校验测试。
