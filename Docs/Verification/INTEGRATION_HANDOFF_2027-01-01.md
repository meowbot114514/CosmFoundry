# 主工作树接管与玩法回归

承接[地形核对](PQS_INTEGRATION_2027-01-01.md)和[分级、摩擦、尾焰整合](WRAPUP_CONTACT_STAGING_PLUME_2027-01-01.md)。验证使用主工作树的 UE 5.8 Development Editor 和 NullRHI。每次通过仓库入口检查可见的 Aero Monitor 与 Flight Monitor，纯编辑器测试无受控飞船时不产生飞行遥测。

## 最新同版验收（2027-01-02）

主工作树 `Build-CosmFoundryEditor-Development-20270102-004233.log` 构建成功。以下两批均使用该构建。

| 范围 | 结果 | Saved/Logs 下的记录 |
|---|---|---|
| 编辑器 CosmFoundry | 331/331 | `Tests-20270102-005159.log` |
| Baseline、Flight.Landing、ChaosStageTransfer、EnginePlumes、D01DockCraft、VesselApproach | 58/58 | `GameplayTests-20270102-004433.log` |

四腿支撑根部高度 2.2000 m。旋转甲板 4 个支点、连续 121 次采样最大漂移 0.0015 cm、1 次接触。CoastForecast 保留撞击时差、位置与损伤断言并通过。D01 双发射、近距和双轨练习分别分离至 20.006、20.006、20.007 m。双发射锁定时剩 7.33 kg。PadToDustmoon 不在这 58 项中，最近独立运行仍失败。此处未覆盖有画面测试或 Win64 成品。

```powershell
.\Scripts\Build\Build.cmd
.\Scripts\Test\RunTests.cmd -Game -TestFilter CosmFoundry.Baseline+CosmFoundry.Flight.Landing+CosmFoundry.Flight.ChaosStageTransfer+CosmFoundry.Flight.EnginePlumes+CosmFoundry.Flight.D01DockCraft+CosmFoundry.Flight.VesselApproach
.\Scripts\Test\RunTests.cmd
```

## 接管时的证据

- `Tests-20270101-232819.log` 的 331 项编辑器测试全部通过，包含 CollisionReadiness、StageRebuild、MovingSurface 和 EngineBatch。
- `GameplayTests-20270101-233030.log` 的 Baseline 和 Flight.Landing 合计 46 项中有 6 项失败。首轮复测 `GameplayTests-20270101-233953.log` 中，发射物资和凸包支撑通过，三部件质心、四腿支撑、甲板稳定性、落地再起飞仍失败。

## 主工作树修复与复测（2027-01-02）

- `GameplayTests-20270101-235922.log` 复测 7 项通过 5 项，三部件的质心断言通过，原先固定的力矩期望失效。甲板稳定和落地再起飞通过，四腿试验仍出现 0.30 m 高度差。
- [圆柱支腿的碰撞体](../../Plugins/CosmVessel/Source/CosmVessel/Private/CosmChaosVesselBody.cpp)原先仅下移半行程，圆柱凸包顶点仍为收起时的长度。现在在局部轴上同步拉长凸包并调整密度计算用的体积，保持顶端支点及部件总质量。推力矩检查改用实际湿质心到偏心发动机的力臂乘以 130 kN 推力，保留 20 N·m 容差。
- `Build-CosmFoundryEditor-Development-20270102-000526.log` 构建成功。此前出现的 C1060、C1076、C3859 是内存不足导致的构建中断。一次错误筛选器匹配 0 项，未计入任何测试结果。
- `GameplayTests-20270102-001313.log` 定向复测 7/7。四腿支撑根部高度 2.2000 m。甲板连续 121 次采样最大漂移 0.0067 cm，接触事件 1 次。近地分级前后，模拟与理论质心 Z 分别同为 −620.963 cm 和 66.250 cm。

## 扩大回归与本轮边界

- 同一构建的 `Tests-20270102-001819.log` 编辑器 331/331，`GameplayTests-20270102-002059.log` 玩法 57/58。甲板试验在不同接管时刻只剩一个支撑点。刚体接管前计算最低点时仍在使用未伸展的支腿凸包。现已在局部空间用相同的轴向比例计算支撑距离和碰撞顶点。保留 1 cm 漂移门限与四点支撑断言。
- D01 双发射锁定剩余 7.33 kg，保持 30 秒后接收 100 kg，释放至 20.006 m。与旧批次的 412.42 kg 差异较大，不能据此承诺任意发射窗口都有足够余量。
- 单独复测 `GameplayTests-20270102-002900.log`。PadToDustmoon 仍超时。滑行开始时按实际轨道采样预测最近距离约 5,961 km，明显超过影响球半径 1,478 km。中途修正规划的速度增量为 635.1 m/s，结束日志记录 progress=414.4、delivered=1。应追查有限时长点火的速度增量记录和停止条件，暂不能据此判定推力不足。
- `Build-CosmFoundryEditor-Development-20270102-003054.log` 再次构建成功。随后 `GameplayTests-20270102-003321.log` 中 FourLegSupport、PadStability、TouchdownTakeoff 和 ChaosStageTransfer 4/4 通过。

## 接管后的地形覆盖

`Tests-20270102-003354.log` 331/331。同期 `GameplayTests-20270102-003411.log` 57/58，甲板 121 次采样最大漂移 0.0025 cm，4 个支点通过。CoastForecast 在预测 6.52 秒触地时没有及时报告碰撞，日志出现低于地面数千米的轨迹，到 122.27 秒才记录接触。该次异常未在前两轮观察到。

主线原先只在创建刚体时检查地形碰撞。现在持续检查活动刚体下方的可用碰撞块，入口与退出距离分别为 60 m 和 90 m，非正常时间倍率回到解析求解。若尚未接触且没有待处理的撞击事件，参考点下的预期支撑位置低于地面超过 0.5 m 时也回退。分级后从留在船上的质心上方发起探测。该保护不能代替对渲染模式、帧率和地形流送时序的长期验证。

## 改动与验收标准

- [发射台](../../Source/CosmFoundry/Private/CosmVabSubsystem.cpp)的非工业库存按机库显示位置查找，保持预算查询和扣料使用同一地块。实际发射仍按发射时刻计算位置与朝向。工业生涯保留体固坐标换算。
- [质量基线](../../Source/CosmFoundry/Private/Tests/CosmGameplayBaselineTests.cpp)以机库装配后的三个部件局部位置、旋转和各自物理质心计算一阶矩。独立固定三件干质量为 900、170、200 kg，验证满箱 2054 kg、部分装载 900 kg 和空箱，保持 0.00001 m 误差门限。
- [支撑点基线](../../Source/CosmFoundry/Private/Tests/CosmLandingGuidanceTests.cpp)核对 Mk1 实际凸包顶点与四个向下探测方向的极值，移除旧立方体底面假设。近地分级用 ChaosStageTransfer 检查分级前后刚体质量、质心、碰撞部件和分离冲量。一个部件可含多个凸包，按部件索引去重。
- [共转面摩擦](../../Plugins/CosmVessel/Source/CosmVessel/Private/CosmVesselActor.cpp)先将 Chaos 世界速度换回相对天体的惯性速度，再减去支撑面速度。原点跟随地表移动时，缺失的参考系速度会使静止飞船出现虚假滑移。[复合刚体](../../Plugins/CosmVessel/Source/CosmVessel/Private/CosmChaosVesselBody.cpp)在焊接和燃料变化后更新整体质量空间的平移，保留主轴旋转，首次接触前保留速度。
- [自动转移](../../Source/CosmFoundry/Private/CosmAutoTransfer.cpp)的滑行诊断按采样时刻扣除母星宇宙位置，使目标和飞船在同一参考系比较。该调整只影响距离日志。飞往 Dustmoon 的超时仍需单独核对。

## 后续修复（2027-01-02）

- [D01 燃料与部件核对](D01_FUEL_AND_PART_AUDIT_2027-01-02.md)：储箱数值一致（约 930 kg/m³、干重比 8.0–8.3%）；D01 上面级由 Forge 换为真空发动机 Vesta，双发射锁定余量由 7.33 kg 提升为 3,790.82 kg；`D01DockCraft`、`VesselApproach.D01`、`ContinuousD01` 3/3 通过。
- [自动转移有限点火与后台转移修复](AUTO_TRANSFER_FINITE_BURN_FIX_2027-01-02.md)：旧式自动转移点火改按发动机积分 Δv 计量并启用末帧羽化截止，`PadToDustmoon` 通过；`RequestWarp(0)` 允许无 warp 所有权时降回 1×，`BackgroundTransferAfterSwitch` 通过；恒星 SOI 过渡保护不再把日心滑行船切回手动，`InterplanetaryWindow` 通过。`AutoTransferToDustmoon`、`ReturnFromDustmoon` 与编辑器 331/331 通过。
