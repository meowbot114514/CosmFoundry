# 坠毁/滑行接触重复触发修复（2026-12-24）

> 触发：默认四腿飞行器在手动试飞中坠毁后，HUD 每帧刷出 `IMPACT 13.7 m/s exceeded 8.0 m/s | Inspect surviving systems`；游戏日志单次崩溃产生 5047 条 `CosmTouchdown: Vessel_0 CRASH` 与 7167 条 `CosmImpact: before fracture`（日志 7 MB）。
> 结论：**通过**。Landing 12/12、Editor 226/226、Baseline 29/29、Flight 52/52、Rendered 8/8、VisualizationWindows 1/1、Monitor 3/3、ManualScale 1/1、AutoTransfer smoke PASS；实机 `-Scenario drop` 坠毁后 8 s 内仅 2 条 `CosmTouchdown CRASH` / 2 条 `CosmImpact`（修复前单次崩溃 5047 条 CRASH、7167 条 impact），`CosmManualJump` 0 条。

## 1. 根因

- 坠毁后默认箭体断裂为 2 个幸存部件（`command_pod` + `nose_cone`，总质量 1020 kg，无腿）。幸存部件全部位于根原点上方（最低代理角点 `z=+2.55 m`）。
- S28 P0 的 `RebuildRecoveryCache()` 中 `LowestCornerZ` 初始化为 `0.0` 后取 `min`：对全部角点为正的幸存体得到 `LowestCornerZ=0`，`HullContactMarginM = 0.5`（应为 `0.5 + 2.55 = 3.05`），导致船腹支撑点落在根原点上方、而 `RestDist` 锚点平面在根原点下方，两套接触互相冲突；同时幸存体姿态翻转后，接触点位于根原点下方。
- `IntegrateManualFlight()` 在求解结束后只用 `PenetrationEnd = RestDist - DistEnd`（根原点到径向平面）判断是否脱离接触；幸存体翻转/根部悬空、实际舱体接触地面时该值 `< -0.25`，于是每个步长都把 `bTouchingTerrain` 清零并清空 `LastTerrainContactMps`。下一步 `ObserveContact` 再次触发 `ApplyContactDamage`，形成 120 Hz 重复撞击：`CosmImpact` / `CosmFractureTrigger` / `CosmTouchdown CRASH` 无限循环。
- `ApplyContactDamage` 使用 `AddOnScreenDebugMessage(-1, ...)`，每次调用都追加一条新红字，最终铺满屏幕；`ObserveContact` 也没有对连续撞击做时间去抖。
- 附带发现：`CosmManualJump` 诊断条件只看 `SimSeconds < 0.1 && 位移 > 10 m`，正常 120 km 轨道手动飞行（4.3 km/s）每步都满足，正常飞行日志也被刷屏。

## 2. 修复

1. **`AVessel::RebuildRecoveryCache()`**：`LowestCornerZ` 初值改为 `TNumericLimits<double>::Max()`（空角点回退 0）。幸存体 `HullContactMarginM=3.05`，支撑点与 `RestDist`/`GroundContactClearanceM` 平面一致。
2. **`AVessel::IntegrateManualFlight()` 几何间隙**：新增 `LowestSurfaceGapM(Pos, Att, Elapsed)`，按实际姿态和真实地面采样计算所有接触特征（根平面、旋转后的船腹支撑点、腿尖）的最小有符号间隙（正=脱离）；同时用于接触求解器激活判断和步末脱离判断，脱离条件为 `EndGapM > 0.25`。翻转幸存体在地面滑行/翻滚时不再每步误判为脱离。
3. **撞击去抖与 HUD**：
   - `AVessel` 新增 `LastImpactDamageTimeSec`；`ObserveContact` 中超过 `CrashToleranceMps` 的撞击伤害与结构冲击加速度按模拟时间 0.5 s 去抖；
   - `ApplyContactDamage` 的 HUD 警告改用固定 key `0x434F534D494D5041`，重复警告替换旧行而不是堆叠。
4. **诊断日志**：`CosmManualJump` 仅在地面参考系有效且离地 `< 5000 m` 时输出，轨道滑行不再刷警告。
5. **回归测试**：`CosmFoundry.Flight.Landing.CoastForecast` 在首次撞击后继续观察 3 s，统计 `OnTerrainContact` 事件数并断言 `<= 4`（修复前为 133）；同时在回调当时记录 `LastTerrainContactMps`，避免后续物理事件影响“预阻尼速度”断言。

## 3. 验证

| 项 | 结果 | 日志 |
|---|---|---|
| `CosmFoundry.Flight.Landing.CoastForecast`（含撞击去抖断言） | **PASS**（3 s 内接触事件 3 次，修复前 133 次） | `Saved\Logs\GameplayTests-20261224-222926.log` |
| Flight 全量（含 Landing 12 项） | **52/52 PASS** | `Saved\Logs\GameplayTests-20261224-223044.log` |
| Editor 全量 | **226/226 PASS** | `Saved\Logs\Tests-20261224-223954.log` |
| Baseline 全量 | **29/29 PASS** | `Saved\Logs\GameplayTests-20261224-224049.log` |
| Rendered / VisualizationWindows | **8/8 PASS** / **1/1 PASS** | `Saved\Logs\RenderedGameplayTests-20261224-224234.log` / `-224454.log` |
| Monitor / ManualScale / smoke | **3/3 PASS** / **1/1 PASS** / **PASS** | `Saved\Logs\GameplayTests-20261224-224536.log` / `-224611.log` / `AutoTransferSmoke-20261224-224642.log` |

## 4. 实机确认

- **复现验证**：`Scripts\Test\RunGame.ps1 -Scenario drop`（`Launch-drop-20261224-224748.log`）在 14:48:57 将默认 16 部件四腿船投放至 20 km 高度；14:50:22.729 首次坠毁（垂直 -238.1 m/s、水平 23.5 m/s，16 部件断裂为 2 部件），1.59 s 后幸存体第二次撞击（垂直 -14.1 m/s、水平 192.8 m/s）。观察 8 s 后统计：`CosmTouchdown: Vessel_0 CRASH` **2 条**、`CosmImpact: before fracture` **2 条**、`CosmManualJump` **0 条**，无 HUD 重复刷屏；修复前同场景单次崩溃产生 5047 条 CRASH / 7167 条 impact。
- **后续启动**：`RunGame.ps1 -Scenario normal` 已重新启动（`UnrealEditor PID 8548`，`Launch-normal-20261224-225040.log`），14:51:01 世界就绪、14:51:02 `assembled 'Vessel_0' stage=0 parts=16 meshes=16`，5 s 后 `CosmManualJump` 0 条；游戏窗口保留运行供继续手动测试。
