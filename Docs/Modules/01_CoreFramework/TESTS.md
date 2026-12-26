# 01 · Core Framework — 测试用例

**2026-12-26**　编辑器 `CosmFoundry.Orbital.AtmosphericLayers` 覆盖海平面、各温度层边界、层顶渐消、冷星球和真空。游戏 `CosmFoundry.Flight.AscentPlanner` 核对实际注册的母星参数。

> 自动化测试命名：`CosmFoundry.<Domain>.<Behavior>`  
> 当前全量自动化：31 项通过

## 1. 自动化

| ID | 测试 | 覆盖 | 状态 |
|---|---|---|---|
| CORE-A01 | `CosmFoundry.Arch.TraceCapture` | `CosmArchTrace` 开关、快照、嵌套 span、操作名 | PASS |
| CORE-A02 | `CosmFoundry.Core.OriginRoundTrip` | `ToWorldCm` / `ToUniverseM` 往返 | TODO |
| CORE-A03 | `CosmFoundry.Core.FrameDragSoiHandoff` | SOI handle 变化不产生 drag 脉冲 | TODO |
| CORE-A04 | `CosmFoundry.Core.WarpLockRestore` | 锁定/解锁恢复请求倍率 | TODO |
| CORE-A05 | `CosmFoundry.Core.EventBusChannel` | 同频道订阅/退订、跨频道隔离 | TODO |
| CORE-A06 | `CosmFoundry.Core.SaveRoundTrip` | 写盘/读回时间、天体、飞船位置/燃料、VAB、landing/handoff；schema 拒绝 | PASS |
| CORE-A07 | `CosmFoundry.Core.PlanetFrameAlignment` | 移动 SOI 锚点、同帧行星 Actor 变换、SOI 交班和两次连续 rebase | PASS |
| CORE-A08 | `CosmFoundry.Persistence.SaveSurfaceFlight` / `ResumeSurfaceFlight` | 写入有效地表飞行存档，拒绝引用缺失天体的副本，跨进程恢复有效存档 | CI |
| CORE-A09 | `CosmFoundry.Performance.ApiLifecycle` / `ThreadSafety` / `BufferOverflow` / `ExportReports` | Perf run 生命周期、线程聚合、有界缓冲、JSON/CSV 导出 | PASS |
| CORE-A10 | `CosmFoundry.Performance.WorldSmoke` / `TimeWarpSweep` / `OriginRebase` | 真实世界 Time/Origin/Orbital 链路、1/10/100/1000/100000× warp、10/50/200 次 rebase | PASS |
| CORE-A11 | `CosmFoundry.Map.OrbitMath` | 远/近点与轨道平面约定、缩放自适应段数、双曲逃逸到 SOI 的解析时刻/状态、逃逸后父天体束缚轨道、共面最近点、飞掠/捕获分类、机动世界代理限幅 | PASS（2026-12-26，Editor） |
| CORE-A12 | `CosmFoundry.Flight.MapFocusAndPresentation` / `CosmFoundry.Flight.ScreenPriority` | 地图真实行星 FarShell 预览与关闭恢复、缩放段数变化、飞行器焦点 `TAB`/焦点跟随、逃逸轨道注释执行；B 机库/Q 殖民地/M 地图互斥切换 | PASS（2026-12-26，`-Game`） |
| CORE-A13 | `CosmFoundry.Flight.VisualizationWindowDrag` / `CosmFoundry.Flight.TransferPlannerDrag` / `CosmFoundry.Rendered.MapOrbitControls` | 可视化窗口点击置顶与标题拖拽无中心跳动；转移规划器标题栏拖拽位移；屏幕机动六向手柄在缩放前后保持 56 px、目标近点注释执行、飞行器焦点居中 | PASS（2026-12-26，`-Game`/`-RenderedGame`） |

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
| CORE-M06 | 存档/读档 | `CosmQuickSave` → 退出 → `-CosmLoadSlot=quick` | 时间、飞船位置/速度/级数/燃料、VAB、landing 一致 |
| CORE-M07 | 存档拒绝 | 写一个 schema=99 的槽位后读档 | 明确报错，不加载、不覆盖旧档 |

## 3. 日志断言

| 关键字 | 用途 |
|---|---|
| `CosmVis` | 行星可见层/高度/距离 |
| `CosmTouchdown` | PQS 着陆 |
| `CosmEVA` | 地表交接 |
| `CosmAuto` | 自动转移阶段 |
| `CosmOrigin` | origin rebase/frame drag（建议新增） |

## 4. 缺口

1. 无渲染 world 已覆盖同帧映射和重复重定位，时间锁定仍需自动化测试。
2. 存档已有 DTO/写盘回归；仍缺“真实世界保存→重启→读档”的自动化（当前为手工 CORE-M06）。
3. 事件总线没有频道拼写校验测试。

## 5. 开局与暂停

- `CosmFoundry.Menu.Startup` 区分普通开局与命令行、自动化入口。
- `CosmFoundry.Menu.SaveRotation` 验证继续游戏的排序和自动存档轮换。
- `CosmFoundry.Baseline.PlayMenu` 通过真实的暂停状态、临时存档、失败与成功读档检查界面和控制权。手工步骤见[开局与续玩](../../PLAY_MENU.md)。
