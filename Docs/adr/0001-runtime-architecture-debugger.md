# ADR 0001: 运行时架构调试器使用反射 + 轻量 span 追踪

- 状态：Accepted
- 日期：2026-12-01
- 决策者：CosmFoundry 开发
- 相关模块：`CosmCore`、`CosmFoundry`

## 背景

项目模块多、调用链长，自动转移/地图/地表/ VAB 的状态机跨多个 tick 和 SOI。仅靠日志和静态架构图无法回答“刚才按 7 时实际调用了什么”。需要：

- 随开发自动反映新增类和调用；
- 不引入外部 profiler 才能查看；
- 可在游戏内打开，不影响自动转移飞行；
- 不修改模拟状态。

## 决策

1. `CosmCore` 提供 `CosmArchTrace`：
   - `COSM_ARCH_SCOPE` / `COSM_ARCH_SCOPE_CAT` 记录真实 span；
   - 线程安全、环形缓冲、关闭时近零开销；
   - 低层求解器未处于用户操作时不创建根操作。
2. `CosmFoundry` 提供 `SCosmArchWindow`：
   - Operations 列表 + 执行栈；
   - 选中操作调用图；
   - 反射扫描 `/Script/Cosm*` 的 Structure 页。
3. 操作入口：`F10` 与 `CosmArch*` Exec。
4. 窗口仅作为观察者；不写飞船、不跳时间、不改轨道。
5. 光标在面板上时抑制飞行鼠标 look / 放置 / 地图滚轮，避免 UI 点击污染相机。

## 替代方案

| 方案 | 优点 | 缺点 | 为何不选 |
|---|---|---|---|
| Unreal Insights 外部 trace | 完整、成熟 | 需外部工具、难在游戏内按操作查看 | 保留为性能分析，不作为日常架构窗口 |
| 纯静态源码扫描 | 无运行时开销 | 无法反映实际分支/调用顺序 | 反射结构页已覆盖静态部分 |
| 全量 UFunction hook | 自动覆盖所有函数 | 侵入引擎、性能/稳定性风险高 | 采用显式 span，按需扩展 |

## 后果

### 正面

- 新增类自动出现在 Structure 页。
- 新增 `COSM_ARCH_*` 一行即可进入调用树/图。
- 已通过该窗口发现 `7` 同时绑定自动转移和旧 `WarpTransfer` 的输入冲突并修复。

### 负面 / 债务

- 未插桩的 C++ 调用不可见；覆盖范围取决于宏。
- 开启时锁竞争和字符串/内存开销增加，仅适合开发。
- 环缓冲会丢弃旧操作。

## 验证

- 自动化：`CosmFoundry.Arch.TraceCapture`。
- 手工：按 `7` 后 Operations 出现 `CosmAutoTransfer` 33 spans；按 7 不再出现 `CosmTransferWarp -> SetUniverseTime`。
- 输入：光标在面板上点击不产生 `CosmLook` / `OnConfirmPlacement`；面板外正常。

## 迁移/回滚

- 删除窗口不影响模拟；`CosmArchTrace` 关闭时不记录。
- 若开销不可接受，可只在 `WITH_DEV_AUTOMATION_TESTS`/编辑器构建保留窗口。
