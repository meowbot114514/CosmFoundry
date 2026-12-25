# RCS 操作方案：总开关、平移键与 SAS 旁 HUD 面板（2026-12-25）

> 范围：为 RCS 增加独立的启动/关闭总开关、六个方向的独立控制键与按住平移，在飞行 HUD 的 SAS 面板右侧放置独立 `RCS` 操作面板，并让 RCS 平移在解析手动积分与近地 Chaos 刚体两条物理路径一致生效。  
> 关联：[飞行控制设计](../Modules/07_FlightControl/DESIGN.md)、[飞行控制测试](../Modules/07_FlightControl/TESTS.md)、[姿态控制](../Modules/05_PhysicsSimulation/ATTITUDE_CONTROL.md)、[飞行操作](../FlightOperations.md)、[存档与配方格式](../SAVE_AND_CRAFT_FORMATS.md)

## 1. 常见 RCS 操控调研

| 来源 | 常见约定 | 结论 |
|---|---|---|
| Kerbal Space Program | `R` 切换 RCS 总开关；平移 `H/N`（前/后）、`I/K`（下/上）、`J/L`（左/右）；`WASD/QE` 继续姿态；对接模式用 `Space` 切换旋转/平移 | 本作已用 `Space` 分级，不能照搬对接模式；采用 `R` + 六向字母键，姿态键保持 `WASD`/方向键 |
| Orbiter | 仪表板 RCS 模式选择器；`Numpad /` 切换 LIN/ROT；数字键盘执行平移/旋转 | 说明“显式状态 + 独立方向控制”是常见做法；本作用 HUD `RCS ON/OFF` 与状态行代替纯数字键盘模式切换 |
| NASA 航天飞机 / 阿波罗 | RHC（旋转手控器）与 THC（平移手控器）分离；独立的自动/手动、旋转/平移模式开关 | 支持平移控制与姿态操纵分开；本作新增持续平移通道，不与 SAS 姿态需求混用 |

## 2. 方案与键位

### 2.1 总开关与飞行 HUD

- `AVessel` 新增 `bRcsEnabled`（默认开启）、`IsRcsEnabled()`、`SetRcsEnabled()`、`ToggleRcs()`。关闭时 `StopRcs()` 立即清空定时脉冲与按住输入，`LastRcsOutput` 归零。
- 原生飞行 HUD 在底栏 `NavBall | SAS | RCS | MANEUVER NODE` 中把新 `RcsPanelBox` 放在 `SasPanelBox` 右侧相邻子槽（`RefreshFlightHudVisibility` 与 SAS 同步显隐；`RemoveFlightHud` 释放；`OnSurfaceLookPressed` 把该面板计入 HUD hover 保护）：
  - 标题 `RCS`，右上角 `[R]` 键提示；
  - `RCS ON` / `RCS OFF` 启动/关闭按钮（等价 `R` 键，点击走 `OnToggleRcs()`；无 RCS 喷口或已对接时禁用）；
  - 状态行：`READY - HOLD KEYS` / `FIRING` / `OFF - PRESS R` / `NO RCS JETS` / `NO POWER` / `DOCKED`；
  - 六个按住开火按钮：`FWD [H]`、`BACK [N]`、`LEFT [J]`、`RIGHT [L]`、`DOWN [I]`、`UP [K]`，按下写入 `VirtualRcsTranslation`，松开、失去鼠标按键、面板隐藏、地图/EVA 或失去链路时清零。
- 控制面板原 `RCS TRANSLATION` 折叠区保留 0.25 s 脉冲与 Balance 复选；RCS 关闭时提示先在 HUD 开启，并拒绝脉冲。

### 2.2 键位及冲突处理

| 输入 | 功能 | 说明 |
|---|---|---|
| `R` | RCS 总开关 | 普通飞行中生效；测绘/舱外的 `R` 仍登船，地图 `R` 仍重新取景，殖民地总览 `R` 仍切换聚焦（`OnToggleRcs` 按上下文返回） |
| `H` / `N` | 平移前（+X）/ 后（−X） | 按住持续；船体局部轴 |
| `K` / `I` | 平移上（+Z）/ 下（−Z） | 按住持续 |
| `L` / `J` | 平移右（+Y）/ 左（−Y） | 按住持续 |
| `G` | 当前星下点辅助着陆（`LandOnSurface`） | 原 `L` 键；文档、HUD 提示与 `OnLandOnSurface` 消息同步改为 `G` |
| `Ctrl+H`、`Ctrl+G`、`Ctrl+J`、`Ctrl+K`、`Ctrl+N`、`Ctrl+U/I`、`Ctrl+O/P` | 原 `H/G/J/K/N/U/I/O/P` 调试快捷键 | legacy 映射可能在不按修饰键时触发，处理器内再次检查 `Ctrl`；`Shift+N` 仍为节点跃迁；`Ctrl/Alt/Shift` 按住时不采样 RCS 平移键 |
| `W/S`、`A/D`、方向键、`T`、`Space` | 油门、滚转、俯仰/偏航、SAS、分级 | 保持不变 |

### 2.3 物理与状态

- `SetRcsTranslationInput(LocalTranslation, bBalance=true)`：本地轴输入限幅 1；与脉冲使用同一可用性门控（总开关、可操作损伤、有喷口、有电、未对接），否则清零并返回 false；首次从零变为非零时退出 rails 并把时间加速归零；`0` 清除。非玩家控制（EVA、地图、切换飞船）或 `RestoreSteeringState` 时清零，避免旧船残留平移；着陆休眠时持续平移输入也纳入唤醒条件。
- `IntegrateRcs`：按住输入优先于定时脉冲且不消耗脉冲计时；门控 `bRcsEnabled`、`CanOperateAfterDamage()`、`HasRcs()`、`HasElectricalPower()`、未对接、当前级燃料；按 `CosmRcs::Allocate` 以湿质心平衡分配，推进剂按分级燃料池与比冲结算（`bInfiniteFuel` 保持原行为），`LastRcsStepFraction = PoweredSec / SimSec`。按住平移固定按湿质心平衡；脉冲仍按调用方 `bBalance`。
- `BuildActuatorAuthority`：RCS 关闭时不传入 `RcsJets`，SAS/手动姿态不再获得 RCS 力矩权限；`GetRcsAuthority` 在关闭、损伤、断电或对接时返回 0。`cosm.ActuatorAuthority=0` 回退分支不变。
- 自动对接：`StartRendezvous(bDock=true)` 在 RCS 关闭时报错并提示先开启；进近中关闭则终止为 `RCS switched off during approach`；非对接交会仍可在 RCS 关闭时回退主发动机。
- 近地 Chaos：`TickChaosSurface` 调用同一 `IntegrateRcs`，随后按 `LastRcsStepFraction × JetFractions` 对每个喷口用 `AddForceAtWorldCm` 在其安装点施加力，平移与配平力矩与解析路径一致。
- 存档/检查点：`FCosmVesselSteeringState` 仅末尾追加 `bool bRcsEnabled = true`；`CaptureSteeringState`/`RestoreSteeringState` 往返；`HasPersistentSteering` 在 `!bRcsEnabled` 时也保存检查点，使关闭状态在存读档后保留；旧存档/旧检查点缺字段时按默认成员 `true` 读取。`ApplyCraftDefinition` 新装配船体恢复开启；EVA 请求额外要求无按住平移输入。

## 3. 自动化与回归验证

新增/扩展测试：

- `CosmFoundry.Flight.RcsControls`（`CosmFlightAssistantTests.cpp`）：默认开启与旧状态默认值；`ToggleRCS` 动作与物理 `R` 键切换；关闭后 `GetRcsAuthority==0`、脉冲与按住平移均被拒绝、无残留输入且不离开 rails；重新开启后恢复；按住 `H` 输入为 +X 并退出 rails，松开清零；按住 `K` 持续 +Z 平移产生速度增量、耗油、`GetRcsRemainingSec()==0`，松开后 `LastRcsStepFraction==0` 且滑行不再加速；关闭状态存读档后仍保持关闭且再开启可恢复。
- `CosmFoundry.Flight.RcsChaosSurface`（`CosmLandingGuidanceTests.cpp`）：信号卫星进入近地 Chaos 刚体气泡后在 20 m 高度按住 `J` 平移 0.3 s，记录 Chaos 路径 `IsRcsTranslating()` 与喷口施力产生的横向速度变化，并确认未损伤。
- `CosmFoundry.Rendered.RcsHud`（`CosmGameplayBaselineTests.cpp`）：真实视口中 SAS 与 RCS 面板同属底栏同一父容器且 RCS 为 SAS 的下一个相邻子槽；两面板可见；RCS 面板含 `RCS ON` 按钮与 `FWD [H]/BACK [N]/LEFT [J]/RIGHT [L]/DOWN [I]/UP [K]` 六个按钮；点击 `RCS ON` 切换船体为关闭并在下一帧显示 `RCS OFF`，再次点击恢复开启。

最终代码构建：`Saved/Logs/Build-CosmFoundryEditor-Development-20261225-222154.log` 通过。

| 检查 | 结果 | 日志 |
|---|---|---|
| RCS 专项 `-Game -TestFilter CosmFoundry.Flight.Rcs` | **4/4 通过**（`RcsControls`、`RcsChaosSurface`、`RcsTranslation`、`RCSImpulsePoint`） | `Saved/Logs/GameplayTests-20261225-222252.log` |
| RCS HUD 渲染 `-RenderedGame -TestFilter CosmFoundry.Rendered.RcsHud` | **1/1 通过** | `Saved/Logs/RenderedGameplayTests-20261225-222329.log` |
| 飞行全量 `-Game -TestFilter CosmFoundry.Flight` | **58/58 通过**（既有 56 项 + 新增 2 项） | `Saved/Logs/GameplayTests-20261225-222409.log` |
| 渲染全量 `-RenderedGame -TestFilter CosmFoundry.Rendered` | **9/9 通过**（含新增 `RcsHud`） | `Saved/Logs/RenderedGameplayTests-20261225-223529.log` |
| Landing 解析回退 `-Game -Cvar cosm.Chaos.SurfacePhysics=0 -TestFilter CosmFoundry.Flight.Landing` | **12/12 通过** | `Saved/Logs/GameplayTests-20261225-223842.log` |
| Editor 全量 `RunTests.cmd` | **231/231 通过** | `Saved/Logs/Tests-20261225-225605.log` |
| 玩法基线 `-Game -TestFilter CosmFoundry.Baseline` | **29/29 通过** | `Saved/Logs/GameplayTests-20261225-225711.log` |
| `cosm.ActuatorAuthority=0` 回退 RCS 专项 | **4/4 通过** | `Saved/Logs/GameplayTests-20261225-225852.log` |

## 4. 兼容性与已知限制

- 旧存档与旧飞控检查点：`bRcsEnabled` 只追加在 `FCosmVesselSteeringState` 末尾并带默认成员 `true`；旧档缺字段时保持 RCS 开启，不改变既有存档行为。关闭状态存读档由 `RcsControls` 用例覆盖。
- RCS 总开关默认开启（与 KSP 新船默认关闭不同），保留旧存档、现有自动交会/对接与测试语义；关闭后所有手动与自动 RCS 输出都停止，自动对接会提示先开启。
- 原 `L` 辅助着陆键迁移为 `G`，活动文档、HUD 提示与 README 键位表已同步；`H/I/J/K/N/G/U/O/P` 调试快捷键改为 `Ctrl` 组合（`Shift+N` 保留）。历史验证/归档文档中的旧按键记录未改写。
- RCS 仍使用现有分级液体推进剂池与比冲，不新增单组元推进剂资源；左右/前后/上下平移保持原有喷口分配算法与 `cosm.ActuatorAuthority=0` 回退。
