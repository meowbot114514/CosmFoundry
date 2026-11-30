# 01 · Core Framework — 需求

> 模块：Core Framework  
> 文档版本：2026-12-01  
> 状态：Beta  
> 关联：`Plugins/CosmCore`、`UCosmSessionSubsystem`、`ACosmFoundryGameMode`

## 1. 目标

为所有 Cosm 模块提供唯一、可验证的底层契约：

- 一个宇宙时间源。
- 一套双精度宇宙坐标与 UE 世界坐标的映射。
- 一个不依赖硬引用的跨模块事件总线。
- 一个明确的场景/会话交接模型。
- 可追踪的运行时操作与足够的诊断信息。

## 2. 非目标

- 不在本模块实现轨道力学、地形、飞船或资源逻辑。
- 不实现 n-body；当前只提供时间与坐标基础设施。
- 不实现多人网络同步。
- 不实现云存档/账号系统。

## 3. 功能需求

| ID | 需求 | 优先级 | 验收标准 |
|---|---|---|---|
| CORE-01 | 宇宙时间必须由 `UCosmTimeSubsystem` 单点推进 | P0 | 全仓库搜索不到自动转移路径直接写 `SetUniverseTime`；所有 rails 运动是 `UniverseTime` 的函数 |
| CORE-02 | 时间倍率支持预设、自由倍率、锁定与安全上限 | P0 | 大气内/手动飞行锁定为 1×；解锁后恢复请求倍率；上限可被控制器改写 |
| CORE-03 | 宇宙坐标使用双精度米，UE 世界使用厘米 | P0 | `ToWorldCm` / `ToUniverseM` 往返误差只来自 double→float 的预期范围；跨 origin rebase 的状态保存为 UniM |
| CORE-04 | 浮动原点必须同时支持 frame drag 与 rebase | P0 | 行星在 rails 上移动时，地表附近 actor 不被拖走；焦点离原点 >20 km 时触发 rebase |
| CORE-05 | SOI 切换不得把两个天体之间的距离计入 frame drag | P0 | `SetFrameBody` 在 handle 变化时重置 `LastFrameBodyUniM`；SOI 交班不产生整世界位移 |
| CORE-06 | 事件总线支持 C++ 按频道订阅和 Blueprint 全量监听 | P1 | `SubscribeNative` / `UnsubscribeNative` 可用；`OnAnyEvent` 能收到所有 `Publish` |
| CORE-07 | 空间世界与地表世界通过明确的 handoff 记录交接 | P1 | `FCosmLandingSite`、`ECosmHandoffMode`、飞行状态/燃料/级数可跨世界保留 |
| CORE-08 | 运行时架构追踪可开关、可快照、可导出 | P1 | `F10` 窗口可打开；`CosmArchDump` 生成 `Saved/CosmArchitecture.txt` |
| CORE-09 | 提供全局存档/读档与版本迁移 | P1 | 至少保存时间、天体状态、飞船状态、VAB、殖民地；旧版本可迁移或明确拒绝 |
| CORE-10 | 场景切换可恢复且可诊断 | P2 | 进入/离开地表、VAB、地图模式不丢时间/焦点/飞行状态 |

## 4. 非功能需求

- **确定性**：相同种子、相同时间、相同输入应得到相同状态（当前只保证纯函数部分）。
- **可观测性**：关键路径有 `CosmArch` span 或日志关键字。
- **性能**：origin rebase 不得每帧触发；事件总线发布不得分配大量临时对象。
- **可测试性**：时间/坐标/事件总线应能在无 `UWorld` 的情况下做纯函数测试，或提供无渲染 world 测试入口。
- **兼容性**：存档格式必须有 `format` / `schema`，新版本拒绝未知 schema。

## 5. 依赖与边界

- 上游：UE `Core` / `CoreUObject` / `Engine`。
- 下游：`CosmPlanetary`、`CosmOrbital`、`CosmVessel`、`CosmColony`、Game 层。
- 禁止：`CosmCore` 依赖任何其他 Cosm 插件或 Game 模块。

## 6. 当前明确缺口

1. 没有 `USaveGame` 或等价的全局存档系统；`UCosmSessionSubsystem` 只是内存桥。
2. 没有自定义 `UGameInstance`；场景管理仍由 `OpenLevel` + GameMode 承担。
3. 时间/原点缺少自动化回归测试，主要靠运行日志和手工验证。
4. 事件总线没有频道 schema/版本约束，频道名是自由字符串。

## 7. 变更记录

| 日期 | 变更 |
|---|---|
| 2026-12-01 | 建立模块文档；确认 Core 现状与存档缺口 |
