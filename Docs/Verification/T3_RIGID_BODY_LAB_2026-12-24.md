# T3 刚体物理实验室（Rigid Body Lab）验证（2026-12-24）

> 范围：按[刚体物理测试设计](../Design/RIGID_BODY_TEST_DESIGN.md) T3 阶段实现 `ACosmRigidBodyLab` 九站点固定相机场景/HUD/开关、`CosmFoundry.Rendered.RigidBodyLab` 渲染自动化测试与 `RunRigidBodyLab.ps1` 一键脚本；截图落盘到 `Saved/Screenshots/RigidBodyLab/<station>_<step>.png` 并在日志中记录路径。
> 结论：**通过**（Lab 九站点 9/9 PASS、9 张截图存在；`RunRigidBodyLab.ps1` 核心 77/77 + 渲染 1/1 PASS；编辑器 223/223、Baseline+Flight 74/74、RenderedGame 4/4、ManualScale 1/1、smoke/Monitor PASS）。

## 1. 实现摘要

### 1.1 `ACosmRigidBodyLab`（`Source/CosmFoundry/Private/Lab/CosmRigidBodyLab.h/.cpp`）

- 开发/自动化专用 Actor，位于 `Private/Lab/`，不进入任何纯核心/插件模块；不使用主存档、不接管正常控制器输入。
- **九站点**：`1 FALL`、`2 THRUST`、`3 TOP`、`4 RCS`、`5 PAD`、`6 DOCK`、`7 CONTACT`、`8 DAMAGE`、`9 HANDOFF`，全部按 `1/120 s` 固定步推进固定模拟时长（`FALL/THRUST/RCS/DOCK/CONTACT/DAMAGE/HANDOFF` 2 s、`PAD` 4 s、`TOP` 5 s）。
  - FALL：四列 30/60/144/240 Hz `FCosmVesselFixedStepClock` 驱动同一自由落体半隐式步，对齐步数时位置/速度差 `<1e-9`，另一列 60 Hz legacy 步长作偏移对照。
  - THRUST：对称双体 Weld 合并簇，仅在 A 质心施加 `F=(0,0,4·m_A)`；用 `TotalLinearMomentum/AngularMomentum` 核对 `a=F/m`、`α=I⁻¹(r×F)`、`P`、`L`。
  - TOP：`I=diag(1,2,3)` 非对称陀螺近中间轴释放，核对 `L/E` 守恒与四元数归一。
  - RCS：偏心硬点局部冲量 `ApplyImpulseAtPointLocal` 与 COM 速度/角速度解析对照，并施加反向成对冲量核对总 `P/L` 回到初值。
  - PAD：旋转台面点与 `ω×r` 共转、表面相对速度、origin rebase 映射与接触计数（可视化/解析夹具；真实 `AVessel` 共转回归见 T2 的 RB-T10）。
  - DOCK：双体对接锁定与 `ReleaseJointWithImpulse` 解锁，核对锁定/解锁动量守恒与相对速度增量 `J(1/m_A+1/m_B)`。
  - CONTACT：球-地面恢复系数 `e=0.5` 弹跳、能量不增、接触点数/法向冲量/最大穿透与残差。
  - DAMAGE：A 单步 `1.6x` 脉冲后卸载（不瞬断、包络衰减、损伤保留）、B 持续 `1.3x` 过载在时间窗内断裂、C `2.0x` 首步瞬断，以及 `BreakJointsAndSplit` 质量/动量/角动量守恒。
  - HANDOFF：双体多体簇 `100` 次手动↔rails 交接（含两次偏移）与 `183` 天滑行解析审计（相位推进/半径/速度有界），用于 Lab 审计显示；真实 `AVessel` 组合回归见 T2 的 RB-D12。
- **固定相机/渲染**：`UCameraComponent` 覆盖 `CalcCamera`；独立方向光与 emissive 基础形体材质（`EmissiveMeshMaterial` 的 `Color` 参数）保证深空场景可见；相机后处理锁定固定曝光 `EV100=-1.5`，Lab 激活期间临时关闭 `r.AntiAliasingMethod`（EndPlay 恢复）以避免移动 HUD 数字的 TAA 重影；英文 HUD 使用 `UnlitText` 材质并固定在相机视锥内（`RIGID BODY LAB`/`STEP`/`ALPHA`/`KE`/`P`/`L`/`RESIDUAL`/`CONTACTS`/`ISLANDS`/`DAMAGE`/`REACTION` 等）。
- **开关与输入**：
  - CVar `cosm.RigidBody.Lab` 默认 `0`；`BeginPlay` 记录旧值并置 `1`，`EndPlay` 恢复旧值（同时恢复 AA CVar）。
  - 启动参数 `-CosmRigidBodyLab`（可选 `-CosmRigidBodyLabStation=<station>`），在 `ACosmFoundryGameMode::BeginPlay` 中调用 `FindOrSpawn`；控制台命令 `CosmRigidBodyLab [station=all|fall|thrust|top|rcs|pad|dock|contact|damage|handoff]` 用 `FAutoConsoleCommandWithWorldAndArgs` 注册。
  - 键盘 `1..9` 切换站点、`Space` 暂停（再按继续）、`R` 重置当前站、`L` 切换 Lab-only legacy 对照；`Pause` 状态下可 `StepOnce` 单步。
  - `RequestStationScreenshot(Suffix)` 先删除同名旧文件，再调用 `FScreenshotRequest::RequestScreenshot` 写到 `Saved/Screenshots/RigidBodyLab/<station>_<step>.png`，日志前缀 `CosmRigidBodyLab screenshot=...`。

### 1.2 渲染自动化测试（`Source/CosmFoundry/Private/Tests/CosmRigidBodyLabTests.cpp`）

- 测试名 `CosmFoundry.Rendered.RigidBodyLab`；`if (!FApp::CanEverRender()) return true;`，因此 `-nullrhi` 编辑器运行不启动 Lab。
- 通过 `COSM_RIGID_BODY_LAB_STATION` 环境变量支持逐站或逗号分隔过滤（默认 `all`），供脚本 `-Station` 使用。
- 场景步骤：
  1. 校验控制台命令 `CosmRigidBodyLab station=all` 只生成一个 Lab Actor；核对初始站点 FALL、名称查找 TOP、legacy 切换、暂停单步递增固定步数；输出 `RBTest:Lab:Rendered spawn stationCount=9 fixedStep=1/120 substeps=2`。
  2. 逐站 `SetStationByIndex`，等待对应目标时长；断言 `Status.bPassed` 与 KE/P/L/Residual/Error/Damage 有限（无 NaN）；输出单行 `RBTest:Lab:Rendered station=... passed=1 detail=... shot=...`。
  3. 调用 `RequestStationScreenshot`，等待 5 帧后断言对应文件存在并输出 `RBTest:Lab:Rendered screenshot path=... exists=1`。
  4. cleanup 销毁 Lab Actor 并把 `cosm.RigidBody.Lab` 复位为 0。

### 1.3 一键脚本（`Scripts/Test/RunRigidBodyLab.ps1`）

- 参数：`-EngineRoot`、`-BuildFirst`、`-Station`（默认 `all`）、`-Static`。
- 先以 `-TestFilter CosmFoundry.Vessel+CosmFoundry.Contact+CosmFoundry.Multibody+CosmFoundry.Damage` 运行纯核心测试（77 项）；`-Static` 时通过即退出并跳过渲染。
- 再设置 `COSM_RIGID_BODY_LAB_STATION` 并运行 `-RenderedGame -TestFilter CosmFoundry.Rendered.RigidBodyLab`；成功后列出 9 张截图文件及大小。
- 任一步失败时把汇总日志复制为 `Saved/Logs/RigidBodyLab-failure-<stamp>.log` 并以非零退出；成功日志为 `Saved/Logs/RigidBodyLab-<stamp>.log`。

## 2. 九站点实测（最终代码日志）

日志：`Saved\Logs\RenderedGameplayTests-20261224-025814.log`（RenderedGame 4/4 内），单独 Lab 日志 `Saved\Logs\RenderedGameplayTests-20261224-025656.log`；路径前缀 `Saved\Screenshots\RigidBodyLab\`。

| 站点 | 模拟时间 | 关键实测（`RBTest:Lab:Rendered`） | 截图 | 结果 |
|---|---:|---|---|---|
| FALL | 2.017 s | `steps=240/242/241/242 aligned=240 alignedSpread=0.00e+00 legacyErr=2.45e-01 KE=46.2078` | `FALL_242.png` | PASS |
| THRUST | 2.017 s | `dvErr=0.000% dwErr=0.000% dP=1.11e-16 dL=9.33e-10 KE=129.2487 P=(0,0,80.67) L=(0,7.593,0)` | `THRUST_242.png` | PASS |
| TOP | 5.000 s | `LErr=3.52e-11 EErr=7.62e-12 qErr=2.22e-16 KE=1.7550 L=(0.1,1.0,3.0) omega=1.158` | `TOP_600.png` | PASS |
| RCS | 2.017 s | `dvErr=2.78e-17 dwErr=0.00e+00 pairP=0.00e+00 pairL=0.00e+00 paired=1 KE=4.8029` | `RCS_242.png` | PASS |
| PAD | 4.017 s | `drift=0.0000cm relV=9.93e-16 surfaceV=3.600 rebase=1 mapErr=1.91e-10 contacts=1 KE=648.0` | `PAD_482.png` | PASS |
| DOCK | 2.017 s | `relSpeed=0.1500 dvErr=0.00e+00 dP=0.00e+00 dL=1.11e-16 joints=0 islands=2 KE=10.4879` | `DOCK_242.png` | PASS |
| CONTACT | 2.017 s | `vOut=2.541 ratioErr=1.11e-16 contacts=126 islands=1 normalNs=24.777 maxPen=0.0178 energyErr=1.11e-16` | `CONTACT_242.png` | PASS |
| DAMAGE | 2.017 s | `A D=0.110 Uenv=0.000 (pulse 0.025) fail=0 ; B failStep=80 D=1.000 ; C failStep=1 ; split=1.27e-16` | `DAMAGE_242.png` | PASS |
| HANDOFF | 2.017 s | `cycles=100 drift=0.00e+00 mapErr=1.42e-06 phase=96738.6 rad r=2200000 v=13460.4 rebases=1` | `HANDOFF_242.png` | PASS |

截图样例（文档副本）：[THRUST](T3_RigidBodyLab_THRUST.png)、[DAMAGE](T3_RigidBodyLab_DAMAGE.png)。

## 3. 脚本与全量回归（最终代码）

| 检查 | 结果 | 日志/报告 |
|---|---|---|
| Editor 构建 | **BUILD SUCCEEDED** | `Saved\Logs\Build-CosmFoundryEditor-Development-20261224-025536.log` |
| `RunRigidBodyLab.ps1 -Station all` | 核心 **77/77 PASS** + 渲染 **1/1 PASS** + 9 张截图 | `Saved\Logs\RigidBodyLab-20261224-025627.log`；核心 `Tests-20261224-025628.log`；渲染 `RenderedGameplayTests-20261224-025656.log` |
| `RunRigidBodyLab.ps1 -Static` | 核心 77/77 PASS，跳过渲染 | `Saved\Logs\RigidBodyLab-20261224-025434.log` |
| 编辑器全量 `CosmFoundry` | **223/223 PASS** | `Saved\Logs\Tests-20261224-025734.log` |
| 玩法 `CosmFoundry.Baseline+CosmFoundry.Flight` | **74/74 PASS** | `Saved\Logs\GameplayTests-20261224-025930.log` |
| RenderedGame `VisualizationWindows+TransferPlannerWindow+PorkchopPlot+RigidBodyLab` | **4/4 PASS** | `Saved\Logs\RenderedGameplayTests-20261224-025814.log` |
| 玩法性能 `CosmFoundry.Performance.ManualScale` | **1/1 PASS** | `Saved\Logs\GameplayTests-20261224-025900.log`；报告 `PERF-004-20261223-185915-001` |
| 自动转移 smoke | **PASS** | `Saved\Logs\AutoTransferSmoke-20261224-025324.log` |
| 桌面监测 `Tools\FlightMonitor\Test.ps1` | **PASS** | `Saved\Tools\Test-74cb0ef75f0e4c5b829abd31d29c620e` |

`ManualScale` 最终代码指标（`PERF-004-20261223-185915-001`，`manual_integration_ms`）：count=130944，mean=0.008022，median=0.008497，p95=0.011399，p99=0.025600，max=1.386099 ms；相对 T2（p95=0.013400）无回归。

## 4. 手工检查清单

1. 以 `-CosmRigidBodyLab` 启动（可选 `-CosmRigidBodyLabStation=top`）或控制台执行 `CosmRigidBodyLab station=fall`：固定相机出现深空场景、彩色方块/地面与英文 HUD，`cosm.RigidBody.Lab` 为 1。
2. 依次按 `1..9`：站点切换并重置计时/状态；`L` 切换 `[LEGACY]` 标记；`Space` 暂停显示 `PAUSED`，再按恢复；`R` 重置当前站点。
3. 退出 Lab（结束 PIE/销毁 Actor）后 `cosm.RigidBody.Lab` 与 `r.AntiAliasingMethod` 恢复原值，不写入存档。
4. 运行 `Scripts\Test\RunRigidBodyLab.ps1 -Station all`（或先 `-BuildFirst`）可复现 9 张 `Saved/Screenshots/RigidBodyLab/<station>_<step>.png` 与日志，并在故意失败时生成 `Saved/Logs/RigidBodyLab-failure-*.log`。

## 5. 已知边界

1. Lab 站点 1–9 是确定性纯核心/轻量解析夹具与可视化；真实 `AVessel`/存档路径的 L2 回归仍由 T2 的 `CosmFoundry.Flight.FixedStepRenderPose/LaunchPadCoRotation/DamageSustainedWindow/RCSImpulsePoint/DamagePersistenceOldSave/RailsRebase183` 承担。
2. `HANDOFF` 的 100 次交接 + 183 天滑行在站点重置时完成确定性审计，站点期间只做绕轨标记动画；真实 `AVessel` 183 天组合回归见 T2 RB-D12。
3. 截图为确定性固定相机记录与人工检查材料，测试只断言文件存在、站点指标与有限性，不做像素级比对；为消除 HUD 动态数字的 TAA 重影，Lab 激活期间临时关闭 AA 并在 `EndPlay` 恢复。
4. `RunRigidBodyLab.ps1 -Static` 运行环境未定义 `COSM_RIGID_BODY_LAB_STATION` 时使用默认 `all`；`-Station` 过滤通过环境变量传递，退出时恢复原值。
5. 本阶段未修改任何纯核心数学、`AVessel` 公共 API 或默认玩法物理路径；T4 的后台 Swarm 性能断言与统一回滚矩阵在 T4 阶段完成并单独记录。
