# 07 · Flight & Control — 测试用例

FLT-RCS-ROT · `CosmFoundry.Flight.RcsPilotTurn` 检查实际按键、转矩、燃料、喷焰和总开关。 [RCS 验证](../../Verification/RCS_ATTITUDE_2027-01-02.md)

**2027-01-02**　`CosmFoundry.Flight.PadToDustmoon` 通过（`GameplayTests-20270102-013123.log`）：出发 1525.3/1525.3、中途修正与捕获各次点火按发动机积分 Δv 完成并羽化截止，`CosmAuto: complete target=Dustmoon`。`BackgroundTransferAfterSwitch`、`InterplanetaryWindow`（恒星 SOI 保持在轨，见[有限点火修复](../../Verification/AUTO_TRANSFER_FINITE_BURN_FIX_2027-01-02.md)）、`AutoTransferToDustmoon`、`ReturnFromDustmoon`、`D01DockCraft`、`VesselApproach.D01`、`ContinuousD01` 3/3 通过；编辑器全量 331/331（`Tests-20270102-015156.log`）。D01 换 Vesta 后的余量核对见[D01 燃料与部件核对](../../Verification/D01_FUEL_AND_PART_AUDIT_2027-01-02.md)。

FLT-COAST-01 · `CosmFoundry.Flight.PadToDustmoon` 检查出发到目标捕获的全过程。核对 `CosmAutoDiag: coast aim` 的距离与母星相对轨道，诊断输出不能代替捕获断言。 [接管回归](../../Verification/INTEGRATION_HANDOFF_2027-01-01.md)

**2026-12-26**　`-Game` 下运行 `CosmFoundry.Flight.AscentPlanner`、`CF25RAscentToOrbit`、`PadToDustmoon`、`Landing` 与 `ReentryProbe`（均使用 `CosmFoundry.Flight.` 前缀），检查峰值、剩余燃料、飞行遥测、着陆和 200 × 35 km 再入入口。

> 飞行、后台任务与地表巡航使用真实游戏世界，玩家面板使用离屏渲染。

## 发射场更换后的自动入轨

运行 `./Scripts/Test/RunTests.cmd -Game -TestFilter "CosmFoundry.Flight.AscentPlanner+CosmFoundry.Flight.PadToDustmoon"`。前者核对自动上升、载荷限制和入轨精度，后者核对从母星机库起飞、分级并转移到 Dustmoon 的完整链路。

## 1. 自动化

| ID | 测试 | 覆盖 | 状态 |
|---|---|---|---|
| FLT-A01 | `CosmFoundry.Flight.SasModes` | 12 模式目标方向/收敛 | TODO |
| FLT-A02 | `CosmFoundry.Flight.InputSuppression` | 面板/地图/EVA 输入不穿透 | TODO |
| FLT-A03 | `CosmFoundry.Flight.CameraGroundClamp` | 地面相机不穿山 | TODO |
| FLT-A04 | `CosmFoundry.Flight.MapRestoreState` | 地图开关恢复 pawn/姿态/时间 | TODO |
| FLT-A05 | `CosmFoundry.Flight.ThrottleCut` | 油门轴/切断/虚拟输入 | TODO |
| FLT-A06 | `CosmFoundry.Flight.NodeEntry` | K/6/7/节点阶段入口 | TODO |
| FLT-A07 | `CosmFoundry.Flight.AutoTransferToDustmoon` / `BackgroundTransferAfterSwitch` | 月球任务等待实际点火窗口，换船后的窗口加速遵守后台飞船倍率限制 | CI |
| FLT-A08 | `CosmFoundry.Baseline.LandingAndEva` | 从第一人称出舱后恢复船体显示，初始相机朝向原船，其他飞船留在同一世界，PQS 步行、跳跃和回收 | PASS（2026-12-05，无渲染和离屏渲染） |
| FLT-A08b | `CosmFoundry.EVA.OrbitalMotion` / `CosmFoundry.EVA.CapsuleSweep` | 轨道惯性、旋转舱口速度、SOI 转换、登船限制、旋转墙体与移动船体的扫掠 | 新增 |
| FLT-A08c | `CosmFoundry.Baseline.OrbitalEva` | 真实操控入口下的真空出舱、短时滑行、登船和原点焦点恢复 | 新增 |
| FLT-A08d | `CosmFoundry.Feedback.Transitions` / `CosmFoundry.Feedback.PcmEnvelope` | 分级和接地事件去重、软硬着陆分类、无推力静音、振幅与衰减 | 新增 |
| FLT-A09 | `CosmFoundry.Baseline.PartMassAndThrust` | 三部件样船在真空关 SAS 后，偏置引擎耗油并产生预期力矩和转动 | PASS（2026-12-05，游戏无渲染） |
| FLT-A10 | `CosmFoundry.Performance.ManualScale` | 1/10/50 艘 manual 船：tick、积分、substeps、SAS、全局 rails/manual 计数 | PASS |
| FLT-A11 | `CosmFoundry.Flight.RestoreNodeBurn` / `BackgroundTransferAfterSwitch` | 在待点火和燃烧中往返存档，拒绝失效天体引用。另一艘船受控时读回并实飞至月球捕获 | PASS |
| FLT-A12 | `CosmFoundry.Flight.RecorderRoundTrip` / `CosmFoundry.Rendered.FlightInstruments` | 双船记录隔离、原历元续录、CSV 逐行读回。在游戏面板启停录制，切换高度字段并核对读数和本机配置，再编辑、运行、停止脚本 | PASS |
| FLT-A13 | `CosmFoundry.Flight.SurveyCruiseHold` | 在共享世界切换测绘飞机，实测地速、航向与离地高度，原地恢复存档后按键接管 | 自动化 |
| FLT-A14 | `CosmFoundry.Flight.PlannedOrbitOperations` | 检查五种轨道操作、队尾预测和参数校验，再执行有限点火并测量 260 km 目标远点 | PASS |
| FLT-A15 | `CosmFoundry.Flight.ScriptResume` | 所有步骤通过解析后才执行，分级后的等待、录制和下一步在读档后继续 | PASS |
| FLT-A16 | `CosmFoundry.Vessel.RcsBalance` / `CosmFoundry.Flight.RcsTranslation` | 偏心/旋转喷口、湿质心迁移和分级。无主发动机探测器喷射中读档后实测轨道面外速度和耗油量 | PASS |
| FLT-A17 | `Flight.Landing.CoastForecast` / `Atmosphere` / `Vacuum` / `HardContact` | 滑行预报与实际触地误差在 12 m、0.7 s 以内。两种天体上在点火中读档后，用积分器的首次接触事件核对软着陆来速。来不及制动的飞船以 81 m/s 触地，任务记录来速并判为失败 | PASS |
| FLT-A17b | `Flight.Landing.FromParkingOrbit` | 从 Dustmoon 的 14 km 圆轨道下降到前方指定坐标。发动机制动增量超过 650 m/s，首次物理接触的垂直速率为 0.41 m/s，落点误差小于 0.01 m | PASS |
| FLT-A18 | `Flight.VesselApproach.TwoOrbits` / `Docking` / `TargetLost` | 不同停泊轨道交会，相对速率低于 0.5 m/s。端口匹配与读档，0.5 m/s 分离。地图或殖民地视图打开时，原飞船成为从船后退出视图，接管和原点焦点应回到主船。目标在用时保留实例，消失后终止任务并切断推力 | PASS |
| FLT-A19 | `Flight.InterplanetaryWindow` | 从玩家入口排定到 Ceria 的窗口，核对转移弧和星历交点、实际停泊逃逸代价与点火时刻。双引擎探测器经过恒星参考系的中段修正后捕获并完成全部航段，最终近点高于地表、远点在 SOI 内，仍有余油 | PASS |
| FLT-A20 | `Mods.FlightHardware` / `Mods.LocalPartLaunch` | 加载真实部件包，核对侧向对接口位置、旋转后的两个 350 N 喷口及比冲耗量，发射自定义部件飞船 | PASS |
| FLT-A21 | `CosmFoundry.Contracts.StateMachine` / `Links` / `Dictionary` | 统一任务状态机合法/非法转换与记录、计划/预测/执行版本关联、不确定性发布门槛、新鲜度分类、参数字典单位/参考系完整性 | PASS（2026-12-23，179/179 编辑器全量） |
| FLT-A22 | `CosmFoundry.Flight.TransferCandidates` / `TransferCaptureProfiles` / `TransferPlannerWindow` | 多候选规划/捕获模式、搜索钳制、PLAN/TRACK 联动、[7] 执行；候选绑定 `PlanId/PlanVersion/SourceStateVersion`，状态版本变化/中止后旧计划过期，重算清除过期；求解失败保留旧候选并标 STALE | PASS（2026-12-23，3/3 玩法专项） |
| FLT-A23 | `CosmFoundry.Viz.Math` / `CosmFoundry.Flight.VisualizationWindows` | 显示单位 km/SI 转换与持久化、快照有效性/数据年龄/状态版本徽标、时间游标（过去环样本/未来轨道预测、±300 s 钳制、2D 剖面读数与 3D 标记） | PASS（2026-12-23） |
| FLT-A24 | `CosmFoundry.Flight.AscentPlanner` | 上升规划/分级/MaxQ-4g 包线；损失分解（理想推力/重力/阻力/转向）、约束峰值及时间、1 Hz 飞行剖面、模式更新日志、最终轨道误差与 `FCosmVizAscent` 快照；新增第七窗口 `ASCENT PERFORMANCE` | PASS（2026-12-23，`CosmAscentPerf: ideal=5672 gravity=1049 drag=89 steering=352`） |
| FLT-A25 | `CosmFoundry.Viz.Dispersion` | Monte Carlo 二体离散预测：样本数/置信度/种子/模型假设、RMS σ 与分位包络、确定性、零扰动、无效输入 | PASS（2026-12-23） |
| FLT-A26 | `TransferPlannerWindow` / `TransferCaptureProfiles` / `VisualizationWindows` / `AscentPlanner` | 执行报告（`auto-transfer[...]`/`node-burn`、START/NODE/BURN/COMPLETE/ABORTED、delta_v 与 arrival_pe/ap/e 偏差、`ActualStateVersion`）；`Nav.Explanation`（WHY/PLAN/CONSTRAINTS/NEXT/ABORT IF）；事件 CSV `mass_kg/fuel_kg`；快照 `Uncertainty` 与 `ORBIT` 包络 sparkline | PASS（2026-12-23） |
| FLT-A27 | `CosmFoundry.Flight.PorkchopPlot` | Porkchop 兄弟体网格（10×6、唯一 TOTAL dV 指标与模型假设、最优格、逐格指标一致性）、确定性、取消/超时/失败、控制器选项钳制与缓存、规划 JSON 导出（schema/candidates/uncertainty/execution/porkchop/explanation） | PASS（2026-12-23） |
| FLT-A28 | `CosmFoundry.Flight.VisualizationWindows`（布局预设） | 命名可视化预设保存/恢复/删除（七窗口位置/折叠、8 overlay、显示单位）、未知/空名拒绝 | PASS（2026-12-23） |
| FLT-A29 | `CosmFoundry.Vessel.FixedStepClock` / `RigidBodyState` / `FixedStepFrameRateIndependence` / `RigidBodyLegacyParity` | 1/120 s 固定步累加与余量 alpha、30/60/144/240 FPS 同模拟时间轨迹一致、半隐式平动/RK4 陀螺转动守恒、局部冲量、与旧 `FCosmVesselDynamics` 一致；S24 全量回归与 ManualScale 性能见 [S24 验证](../../Verification/S24_FIXED_STEP_RIGID_BODY_CORE_2026-12-23.md) | PASS（2026-12-23，编辑器 184/184、Baseline+Flight 65/65、RenderedGame 3/3、ManualScale 1/1） |
| FLT-A30 | `CosmFoundry.Contact.NarrowPhase` / `Restitution` / `InclineFriction` / `SphereStack` / `SoftPodConvergence` / `SoftEquilibriumAndNgs` | 球/盒-平面、球-球、球-盒解析窄相；恢复系数阈值与能量不增；斜面静/动摩擦；双球堆叠 10 s 稳定；四腿软接触 120/240 Hz 峰值/冲量差 <2% 与平衡压缩；软单自由度 mg/k、硬 NGS 不改速度、6-DOF 固定关节块行残差；S25 全量回归见 [S25 验证](../../Verification/S25_CONTACT_CONSTRAINT_SOLVER_2026-12-23.md) | PASS（2026-12-23，编辑器 190/190、Baseline+Flight 65/65、RenderedGame 3/3、ManualScale 1/1） |
| FLT-A31 | `CosmFoundry.Multibody.RigidClusterMerge` / `JointDefaults` / `FreeFallZeroInternalForce` / `EccentricThrustTorque` / `SpringDamperOscillator` / `BraceLoadSharingStatic` / `HardLoopEnergy` / `HingeAndSlider` / `DockingReleaseImpulse` / `MassRatio100` / `IslandsSleepDeterminism` | 刚性簇质量/COM/惯量/动量与解包相对位姿；柔性连接自由落体零内力；偏心推力 `a=F/m, α=I⁻¹(r×F)`；双体弹簧-阻尼解析与衰减；3 体闭环与 P1 `BraceLoadSharing` 6000 N/2000 N 静力对照；硬闭环无自增能；铰链/滑块自由 DOF 与锁定；对接解锁冲量守恒 ≤1e-8；1:100 质量比稳定有界；岛屿分组、0.5 s 休眠/外载唤醒与轨迹确定性；S26 全量回归见 [S26 验证](../../Verification/S26_MULTIBODY_FLEXIBLE_CLOSED_LOOP_2026-12-23.md) | PASS（2026-12-23，编辑器 201/201、Baseline+Flight 65/65、RenderedGame 3/3、ManualScale 1/1） |
| FLT-A32 | `CosmFoundry.Damage.TimeWindow` / `ImpulseAccumulation` / `CapacityAndSnapshot`；`CosmFoundry.Multibody.BreakJointsAndSplit` / `RailsHandoffCycles` / `ScalePerformance`；`CosmFoundry.FlightData.CheckpointJointDamage` / `LongCoast183Days`；`CosmFoundry.Flight.DamagePersistence` / `RailsHandoff100` | 峰值包络时间窗与持续过载失效步骤（80/80）、短尖峰衰减不瞬断、重复冲量第 5 次累计失效、极端 2.0x 瞬断、快照校验与容量覆盖；多体断边 3 分量质量/线/角动量误差 ≤1e-8；100 次多体/真实 AVessel 手动↔rails 交接与原点平移 1237.75 m 纠偏；183 天 Kepler/rails 滑行相位推进；20/100/500 部件纯核心 p99 0.049/0.301/1.778 ms（预算 0.5/2.0/8.0）；关节损伤存档/检查点可选字段与旧档/非法回退；`DamageWindow=0` 回滚 4/4；S27 全量回归见 [S27 验证](../../Verification/S27_DAMAGE_FRACTURE_HANDOFF_PERSISTENCE_2026-12-23.md) | PASS（2026-12-23，编辑器 213/213、Baseline+Flight 68/68、RenderedGame 3/3、ManualScale 1/1） |
| FLT-A33 | `CosmFoundry.Vessel.FixedStepInterpolation`；`CosmFoundry.Contact.RotatingSurface` / `CacheReset` / `EnergyAudit`；`CosmFoundry.Multibody.SphericalJoint` / `Cantilever` / `ReactionLedger` / `ClusterContact` / `SleepIslandContact` / `BreakSplitContinue` | T1 纯核心补洞：位置 lerp + 四元数最短弧 slerp/alpha 钳制/非有限净化；旋转表面摩擦带动与滚动、缓存 Reset/旧 FeatureId 隔离、e=0/e=0.5 能量审计；球形铰 3 硬线性行+3 转动自由与总 L 守恒、软关节偏置 COM 悬臂静挠度/根反力与卸载能量衰减、3 体柔性链外力+扭矩力/角动量账本及簇内质量份额、跨 Weld 簇重映射接触与 `BodyForces` 接触反力账本、休眠岛接触唤醒/再休眠/确定性、两次断裂拆分后继续步进与 `bRemoveJoints=false`；T1 全量回归见 [T1 验证](../../Verification/T1_RIGID_BODY_CORE_TESTS_2026-12-24.md) | PASS（2026-12-24，编辑器 223/223、Baseline+Flight 68/68、RenderedGame 3/3、ManualScale 1/1、smoke/Monitor PASS） |
| FLT-A34 | `CosmFoundry.Flight.FixedStepRenderPose` / `LaunchPadCoRotation` / `DamageSustainedWindow` / `RCSImpulsePoint` / `DamagePersistenceOldSave` / `RailsRebase183` | T2 真实 `AVessel` 集成：高空固定步 20 步、alpha 0/0.5/0.99 渲染外推与 30/60/144/240 FPS 轨迹一致；旋转发射台开/关静止 4 s + 单次真实 origin rebase、台面相对速度/唯一接触/无重复支撑；短脉冲不瞬断、持续过载断裂守恒与 `DamageWindow=0` 立即断裂；非零 COM RCS 小冲量 `Δv_com=J/m`、`Δω=I⁻¹r×J`、ForceLedger/RcsOutput 对应与关闭后自由转动 L/E 守恒（修复 legacy 自由飞行参考原点角冲量耦合）；旧式空数组/损坏存档读档校验与检查点旧字段兼容；100 次交接 + 真实 rebase + 183 天 rails 滑行映射/质量/速度连续无损伤；三条回滚线 `FixedStep=0` 2/2、`Solver=0` 2/2、`DamageWindow=0` 4/4 | PASS（2026-12-24，编辑器 223/223、Baseline+Flight 74/74、RenderedGame 3/3、ManualScale 1/1、smoke/Monitor PASS；见 [T2 验证](../../Verification/T2_RIGID_BODY_GAMEPLAY_2026-12-24.md)） |
| FLT-A35 | `CosmFoundry.Rendered.RigidBodyLab` / `RunRigidBodyLab.ps1` | T3 Rigid Body Lab：九个站点（FALL/THRUST/TOP/RCS/PAD/DOCK/CONTACT/DAMAGE/HANDOFF）固定 1/120 s 步推进并断言解析/守恒判据及数值有限；固定相机截图 9 张落盘 `Saved/Screenshots/RigidBodyLab/<station>_<step>.png`；控制台 `CosmRigidBodyLab [station=...]` 单实例生成、切站/暂停单步/legacy 对照；`-CosmRigidBodyLab` 启动参数与 `cosm.RigidBody.Lab` 开关退出恢复；`-nullrhi` 跳过；脚本先核心 77/77 再渲染 1/1 | PASS（2026-12-24，Editor 223/223、Baseline+Flight 74/74、RenderedGame 4/4、ManualScale 1/1、smoke/Monitor PASS；见 [T3 验证](../../Verification/T3_RIGID_BODY_LAB_2026-12-24.md)） |
| FLT-A36 | `CosmFoundry.Performance.BackgroundSwarmNoSolve` / `RunRigidBodyRollback.ps1` | T4 性能与回滚：真实手动 `AVessel` 在 10,000 条后台星群记录前后各 4 s 采样；断言不新增 Actor、`cosm.physics.bodies/islands=1`、`contacts/constraint_rows/solver_iterations=0` 不随后台增长、`manual_integration_ms` p95 ≤ 基线 +5%（`PERF-014A/014` 导出 CSV/Summary）；统一回滚脚本跑基线 8 项、`FixedStep=0` 2 项、`Solver=0` 2 项、`DamageWindow=0` 6 项（RB-D13），每行独立进程并校验通过数 | PASS（2026-12-24，RB-P02 1/1，p95 0.022702→0.019003 ms ≤ 0.023837 ms；回滚 4/4 行 8/2/2/6；Editor 223/223、Baseline+Flight 74/74、RenderedGame 4/4、ManualScale 1/1、Lab 77+1、smoke/Monitor PASS；见 [T4 验证](../../Verification/T4_RIGID_BODY_PERF_ROLLBACK_2026-12-24.md)） |
| FLT-A37 | `CosmFoundry.Flight.RcsControls` / `CosmFoundry.Flight.RcsChaosSurface` / `CosmFoundry.Rendered.RcsHud` | RCS 操作方案：`R` 键与 HUD `RCS ON/OFF` 总开关门控脉冲/权限/按住平移，关闭取消脉冲和输入，`FCosmVesselSteeringState.bRcsEnabled` 追加字段默认开启并随存读档保留；`H/N`（±X）、`K/I`（±Z）、`J/L`（±Y）按住连续平移、松开立即停止且不占用脉冲计时；近地 Chaos 刚体路径按喷口安装点施力产生横向速度；渲染 HUD 中 `RCS` 面板位于 SAS 面板右侧（同一底栏相邻子槽），含 `RCS ON/OFF` 与六个平移按钮，点击按钮切换船体状态并刷新标签；原着陆键 `L`→`G`，冲突调试键移至 `Ctrl` 组合 | PASS（2026-12-25，Editor 231/231、Baseline 29/29、Flight 58/58、Rendered 9/9、Landing 回退 12/12；见 [RCS 验证](../../Verification/RCS_CONTROLS_2026-12-25.md)） |
| FLT-A38 | `CosmFoundry.Flight.SasRetrogradeHold` / `CosmFoundry.Flight.MapRemoteAttitude` / `CosmFoundry.Rendered.FlightInstruments` | 实机测试问题修复回归：CF25R 着陆级 `PRO → RET` 手动力矩切换与保持（最终误差 0°、无控制轴符号翻转）、0.2 油门动力逆行保持、±0.2 m/s 零速抖动目标锁存、近垂直 8°/15° 阈值穿越无滚转参考翻转、大气再入段 RET 保持；横向 RCS 权限 0.1054 m/s²（`cfp-000049` 游戏目录 3000 N/喷口，模型铭牌仍 4×220 N）；打开地图后 `StepAttitudeControl` 经 `bRemoteControlActive` 继续用 SAS 阻尼 0.25 rad/s 残余角速度至 <0.05 rad/s，关闭地图正常恢复；`GetOrbitalSpeedMps`/`GetSurfaceSpeedMps` 双速度公式、顶部 HUD `orbital`/`surface`、飞行面板 `Orbital / surface speed X / Y m/s` 与地图 HUD `orb/surf` 同步显示（渲染测试断言面板双速度读数） | PASS（2026-12-26，Editor 235/235、Baseline 29/29、Flight 60/60、Rendered 9/9、Landing 回退 12/12、`ActuatorAuthority=0` RCS 4/4；见 [修复验证](../../Verification/FLIGHT_SAS_RCS_MAP_HUD_2026-12-26.md)） |
| FLT-A39 | `CosmFoundry.Map.OrbitMath` / `CosmFoundry.Flight.MapFocusAndPresentation` / `CosmFoundry.Rendered.MapOrbitControls` | 地图轨道与焦点升级：实际/机动预测共用 apsides、逃逸后父天体轨道、SOI 飞掠/捕获/撞击与目标 CA/TCA；自适应段数 48–512；机动六向手柄固定 56 px（三档缩放断言）；地图焦点支持 Vessel/SwarmRecord、`TAB` 循环和 `FOCUS VESSEL` 菜单；真实 `FarShell` 行星细节预览与关闭恢复；`ScreenPriority` 验证 B/Q/M 互斥切换；`VisualizationWindowDrag`/`TransferPlannerDrag` 验证真实 Slate 拖拽不跳中心；`VisualizationWindows` 保持通过 | PASS（2026-12-26，Editor 236/236、Baseline 29/29、Rendered 10/10、专项 7/7；见 [地图验证](../../Verification/MAP_ORBIT_UI_2026-12-26.md)） |
| FLT-A42 | `CosmFoundry.Flight.ManualReleaseDampsSpin` / `CosmFoundry.Flight.VectorEngineWheel` | 推力中摆角闭环与 SAS 关/开松杆滚转阻尼：点火长按滚转 4 s 释放后 1.5 s 内角速度 ≤ 0.0001 rad/s、喷口回中；无推力时摇杆→喷口偏转与回中保持 | PASS（2026-12-27，Editor 239/239、Baseline 29/29、Flight 67/67、Rendered 11/11；见 [验证](../../Verification/SKY_AND_MANUAL_CONTROL_2026-12-27.md)） |
| FLT-A41 | `CosmFoundry.Lighting.AtmosphereLook` / `CosmFoundry.Flight.LightingVabOverride` / `CosmFoundry.Flight.LightingNoPeriodicReset` | 光照环境统一（方案 A）：纯函数 look（地面/上层/轨道连续，夜面偏置仅低层大气，无大气回退）、单一 state/look Apply 与散射缓存、PostProcess 单写；天空光实时捕获与太阳 per-pixel 大气透射率；VAB override 固定 bias=0、天光×0.5、退出恢复且不重建大气；既有稳态无周期重置回归 | PASS（2026-12-26，Editor、Baseline、Flight、Rendered 全量通过；默认 PBR=1；见 [光照与月面验证](../../Verification/LIGHTING_AND_LUNAR_MORPHOLOGY_2026-12-26.md)） |
| FLT-A40 | `CosmFoundry.Map.OrbitMath` / `CosmFoundry.Flight.ManeuverNodeTimeDrag` / `CosmFoundry.Rendered.MapOrbitControls` | 机动节点中心沿轨道拖动 T+/T-：`ClosestOrbitOccurrence` 跨周期接缝连续与区间夹取；中心圆环 14 px/命中 18 px；`Begin/Update/EndManeuverTimeDrag` 连续改时并保留 P/N/R Δv、到上限夹取、`Esc`/取消恢复整链与 base override；多阶段后续阶段按同一时间差平移且阶段 1 不早于阶段 0 + 5 s；渲染视口验证节点中心与轨道后段屏幕点映射回轨道时间并驱动拖拽/取消恢复 | PASS（2026-12-26，Editor 236/236、Baseline 29/29、Flight 65/65、Rendered 10/10；见 [节点时间拖拽验证](../../Verification/MANEUVER_NODE_TIME_DRAG_2026-12-26.md)） |

### 1.1 Rigid Body Lab（T3）

- 启动：`-CosmRigidBodyLab`（可选 `-CosmRigidBodyLabStation=<station>`）或控制台 `CosmRigidBodyLab [station=all|fall|thrust|top|rcs|pad|dock|contact|damage|handoff]`；`cosm.RigidBody.Lab` 默认 0，Lab 激活时置 1、EndPlay 恢复。
- 手动：`1..9` 切换站点，`Space` 暂停/继续，`R` 重置当前站，`L` 切换 `[LEGACY]` 对照标记；固定相机英文 HUD 显示 STEP/ALPHA/KE/P/L/RESIDUAL/CONTACTS/ISLANDS/DAMAGE/REACTION 与 `RESULT PASS`。
- 自动化：`Scripts\Test\RunRigidBodyLab.ps1 [-Station all] [-BuildFirst] [-Static]`；核心测试 77/77 + `CosmFoundry.Rendered.RigidBodyLab` 1/1，截图与日志路径见 [T3 验证](../../Verification/T3_RIGID_BODY_LAB_2026-12-24.md)。Lab 不进入纯核心或正常玩法路径，不写主存档。
- 性能/回滚（T4）：`Scripts\Test\RunRigidBodyRollback.ps1 [-BuildFirst]` 每次构建统一跑基线（8 项）+ `FixedStep=0`（2 项）+ `Solver=0`（2 项）+ `DamageWindow=0`（6 项）矩阵，日志 `Saved\Logs\RigidBodyRollback-<stamp>.log`，失败保存 `RigidBodyRollback-failure-<stamp>.log`；RB-P02 `Scripts\Test\RunTests.cmd -Game -TestFilter CosmFoundry.Performance.BackgroundSwarmNoSolve`（`PERF-014A/014` CSV/Summary 见 [T4 验证](../../Verification/T4_RIGID_BODY_PERF_ROLLBACK_2026-12-24.md)）。

2026-12-10 在 Win64 Development Editor 构建上复跑。编辑器 81/81，游戏行为与飞行 40/40，离屏渲染 5/5，自定义部件 2/2。独立进程保存与重启续飞各 1/1，Dustmoon 转移冒烟测试通过。命令和各场景的初始条件见[游戏行为基线](../../../Tests/Stage0Baseline.md)。

## 2. 多星球 QA（控制器入口）

```powershell
# 依次巡测 5 个天体
... -game -windowed -CosmInfiniteFuel -CosmPlanetTour

# 单天体
... -game -windowed -CosmInfiniteFuel -CosmStartBody=Vesper -CosmStartAlt=80
```

控制台：

```text
CosmOrbitBody <BodyName> <AltitudeKm>
```

用途：

- 验证 `UpdatePlanetLODArbiter` 在 SOI 切换时把 PQS 详细权交给正确天体。
- 验证 shell → PQS → 近地/着陆的显示切换。
- 复现并回归 Vesper/Ceria 错误仲裁、六边形 shell 等视觉问题。

## 3. 无渲染 smoke

`RunAutoTransferSmoke.ps1` 覆盖：

- 控制器 timer 启动自动转移。
- 目标选择/Dustmoon 路线。
- 节点/有限点火入口。
- `CosmSmoke: AutoTransfer PASS`。

## 4. 手工验收

| ID | 场景 | 步骤 | 期望 |
|---|---|---|---|
| FLT-M01 | 发射 | 全油门/姿态/分级 | 响应平滑；HUD 正确 |
| FLT-M02 | SAS | 循环 12 模式 | 目标方向正确；无明显振荡 |
| FLT-M03 | 相机 | 地面/低空/轨道切换 | 不穿山；模式切换平滑 |
| FLT-M04 | 地图 | M 打开/选择目标/关闭 | 飞行状态/时间/姿态恢复 |
| FLT-M05 | 节点 | K 创建/调整/执行 | 节点/预测/点火一致 |
| FLT-M06 | UI 抑制 | 指针在面板上拖动 | 相机不转；按钮正常 |
| FLT-M07 | 地表 EVA | 接地后用滚轮拉近到第一人称，按 `E`，用 `WASD` 移动、空格跳跃，再按 `F` | 初始镜头中可见原船，玩家和飞船共享同一地表，登船后恢复原船控制 |
| FLT-M07b | 舱内反馈 | 启用声音，在发射台点火、改变油门、分级并切断推力，再将菜单音量调为零并重复 | 推力增强时轰鸣增强，分级音只响一次，切断后停止。静音下仍显示当前级及推进剂余量 |
| FLT-M08 | PQS 着陆 | 从 10 km 降落到地面 | 相机/接触稳定；无 tile 接管 |

## 5. 缺口

1. 输入/相机/SAS 没有自动化；主要靠手工。
2. 没有 Enhanced Input 上下文测试。
3. 没有控制权仲裁测试（功能未实现）。
4. 太空 EVA 出舱后持续向外喷气，确认超距或超速时保留角色并显示舱门方位；靠近后按住 `X` 制动并按 `F` 登船。
