# 自动转移有限点火与后台转移修复（2027-01-02）

承接 [主工作树接管与玩法回归](INTEGRATION_HANDOFF_2027-01-01.md) 中单独复跑失败的 `CosmFoundry.Flight.PadToDustmoon`。

## 1. 根因：旧式转移点火按惯性速度变化计量

- `CosmFlightControlSubsystem.cpp` 的 `AdvanceBurn` 在设置了 `NodeBurnEngineBaselineMps` 时按发动机积分 Δv（`AVessel::EngineDeltaVMps`）计量点火进度，并启用末帧油门羽化截止；否则退回“当前惯性速度 − 点火时速度”的矢量差作为进度与完成条件。
- 此前只有非 Transfer 来源、或 `ActiveTransferPlan.bOptimizedWindow` 的转移会设置基线。**普通（非优化窗口）自动转移**的出发/中途修正点火走的是惯性速度分支：
  - 惯性速度变化包含点火期间的重力与姿态误差，完成判定只看矢量模长，不看沿指令方向的进度；羽化也不生效。
  - 实测 `PadToDustmoon` 出发点火目标 1525.5 m/s，日志 `progress=1449.8 / total=1525.5 delivered=1` 提前结束；中途修正目标 635.1 m/s，`progress=414.4 / total=635.1 delivered=1`，沿指令方向只完成 65%，之后滑行预测最近距离约 5,961 km（Dustmoon SOI 1,478 km）导致超时。
- 修复：`BeginNodeBurn` 现在对所有自动点火都记录 `NodeBurnEngineBaselineMps = Vessel.GetEngineDeltaVMps()`（点火时再刷新一次基线，防止滑行/前次点火污染），使旧式转移同样按发动机 Δv 计量、按 0.2 m/s 容差和末帧羽化截止。

## 2. 附带修复：后台转移无法退出等待倍率

- `PadToDustmoon` 修复后，扩大验证 `CosmFoundry.Flight.BackgroundTransferAfterSwitch`（玩家切到另一艘船后原船在后台自动转移）暴露：`FCosmAutomaticTransfer::RequestWarp(0)` 仅在 `bOwnsWarp` 时生效；玩家切走后 `bOwnsWarp=false`，点火等待结束需要从 1000× 降到 1× 的请求被忽略。
- 后果：后台船在点火对齐阶段仍处于高倍率请求；`UpdateModes` 的 `bWarpRailRequested` 规则立刻把它放回 rails，姿态无法转动（日志 `CosmBurnAlign: align=-0.6688 need=0.9962 rails=1`），中途修正点火永远无法开始。
- 修复：`RequestWarp` 允许 `Index == 0` 始终生效（降低倍率不需要 warp 所有权；非零倍率仍只在 `bOwnsWarp` 或自身点火等待时申请）。

## 3. 验证

| 测试 | 结果 | 关键日志 |
|---|---|---|
| `CosmFoundry.Flight.PadToDustmoon` | **PASS** | `GameplayTests-20270102-013123.log`：上升入轨 145.1 km Pe / 4109 kg；出发 1525.3/1525.3、中途修正 270→实际 269.6/273.4、SOI 捕获与圆化各次点火全部 `delivered=1`，`CosmAuto: complete target=Dustmoon` |
| `CosmFoundry.Flight.BackgroundTransferAfterSwitch` | **PASS** | `GameplayTests-20270102-014457.log`（`RequestWarp(0)` 修复后） |
| `CosmFoundry.Flight.InterplanetaryWindow` | **PASS** | `GameplayTests-20270102-015114.log`（恒星 SOI 轨道保护修复后）：逃逸 3367.8、中心修正 54.4 / 3.0、到达 361.4、圆化 7.3 m/s 各次点火均 `delivered=1`，`CosmAuto: complete target=Ceria` |
| `CosmFoundry.Flight.AutoTransferToDustmoon` | PASS | `GameplayTests-20270102-013345.log` |
| `CosmFoundry.Flight.ReturnFromDustmoon` | PASS | 同上 |
| 编辑器全量 `CosmFoundry` | **331/331 PASS** | `Tests-20270102-015156.log`（当前构建） |

## 4. 附带修复：恒星 SOI 过渡后自动转移离开 rails

- `InterplanetaryWindow` 扩大验证时超时：出发逃逸点火完成、越过 Foundry-1 SOI 进入恒星 SOI 后心跳立即变为 `Rails=0`、`warpIdx=0`，自动转移随即挂起恒星参考系中心修正（`centre burn dV 54 m/s`, `dep=+259200 s`），但等待节点的跳跃/加速只在 `Vessel->IsOnRails()` 时执行，`GetWarpCap()` 又因不在轨返回 1×，于是以 1× 空等 259,200 模拟秒直至 420 s 超时。
- 根因：`AVessel::Tick` 在 `AdvanceRails()` 之后的轨道保护只允许 `PostInfo.bHasSurface` 的天体；恒星没有地表/大气，`PostAltM` 保持 0，条件 `PostAltM < AtmTop + LeaveRailsMarginM && !bPostPeriapsisSafe` 成立，于是每次 SOI 过渡到恒星就把高倍率轨道船切回手动并清零 warp。
- 修复：`CosmVesselActor.cpp` 中该保护对 `RailsParent` 有效、`GM > 0` 且 `!bHasSurface` 的中心天体视为解析滑行安全（`PostAltM = Max`，`bPostPeriapsisSafe = true`），不再把日心滑行船拉回手动。恒星本就支持解析滑行（`AdvanceRails` / 搜索中的中心天体路径已处理）。

## 5. 改动文件

- `Source/CosmFoundry/Private/CosmFlightControlSubsystem.cpp`
- `Source/CosmFoundry/Private/CosmAutoTransfer.cpp`
- `Plugins/CosmVessel/Source/CosmVessel/Private/CosmVesselActor.cpp`（恒星 SOI 后保持在轨）
