# 飞船气动一致性修复与后续标定方案

2026-12-28，基线 `08162de`。本轮重点是同一艘船在相同工况下得到一致的部件载荷、静稳定裕度和热流输入。保留现有球体、方块、锥体和机翼系数。本轮没有调整参考数据或放宽测试阈值。

## 1. 已落地的改动

| 问题 | 处理方式 | 可观察结果 |
| --- | --- | --- |
| 手动与 Chaos 的速度参考点不同 | 两条路径都从飞行参考原点换算到质心 | 绕偏心质心转动时，部件速度包含一次角速度贡献 |
| 质心马赫数和局部马赫数混用 | 按每个安装点的速度查表并计算跨声速倍率 | 同一部件以相同局部速度迎风，平移与转动的阻力一致 |
| 手动飞行固定衰减角速度 | 手动、接触求解关闭额外角阻尼，近地 Chaos 的刚体角阻尼设为零 | 无气动力矩、无操纵时的同轴自旋不再因进入稀薄空气而骤减 |
| 逆行 SAS 在转向时过冲 | 逆行角误差到速率指令的增益上限为 8 s⁻¹，执行器补偿已施加气动力矩 | 保留执行器力矩与动量约束，飞行员直接操纵时不作该补偿 |
| 风洞与 VAB 用不同斜率计算稳定裕度 | 复用 `CosmVesselAero::StaticMargin`，逐侧投影到来流法向 | 相同燃料、Mach 和轴向下可直接比较 |
| 12 g 限幅同时压低连接件载荷 | 保留积分限幅，在非撞击结构计算中恢复气动力及其惯性需求 | 限幅比例、原始合力与力矩可从飞行和风洞 CSV 读取 |

## 2. 计算约定

### 来流与气动热

位置用飞船局部米，速度用 m/s，角速度用 rad/s。`SyncManualStateFromChaos` 已经把 Chaos 的质心速度换回飞行参考原点。调用者先减去原点所在处的共转空气速度，`MakeAeroFlow` 再把角速度换成相对于大气的角速度。关闭共转时两个修正同时关闭。

```text
ω_rel = ω_ship − ω_air
v_com = v_root_air + ω_rel × r_com
v_i   = v_com + ω_rel × (r_i − r_com)
M_i   = |v_i| / a
q_i   = ρ |v_i|² / 2
```

气动与热力都调用 `FCosmAeroFlow::VelocityAtMps`。仪表仍报告质心速度、Mach 和动压。这里用同一高度的密度和声速，未在箭体两端重复采样大气。

### 自由转动与逆行控制

旧手动路径在密度大于零时每秒额外乘以 exp(−1.4)，即使没有物理力矩，角速度一秒后也只剩 24.7%。现由部件局部气动力矩、实际操纵与接触决定姿态响应。保留低层刚体接口的旧阻尼选项供兼容测试使用，也保留原有的角速度安全上限和飞行员松杆控制。

单独去掉阻尼后，Pathfinder 逆行入场角速度峰值升到 0.4090 rad/s。回测未改基线也无法通过相同的两条断言。原逆行速率指令随固定步长缩短而变得激进，接近目标时留给制动的角度偏小。按 0.5 rad/s 和 6 rad/s² 估算，制动角约 0.021 rad。增益限制为 8 s⁻¹ 时，约从 0.0625 rad 开始减速。该参数是游戏控制器标定值。

补偿取本步实际施加的气动力矩。执行器请求减去推力矩和该气动力矩后仍经过现有反作用轮与 RCS 权限分配。不会直接写入姿态，也不会给失电飞船增加可用力矩。

### 静稳定裕度

风洞和 VAB 使用零侧滑、零旋转、不开伞、无积分限幅的 ±2° 探针。按各自来流的法向投影取力差，再用俯仰力矩差除以力差与参考直径。法向响应不足时不给出该轴的裕度。VAB 采用满油、Mach 0.30、两轴较小值。风洞使用当前油量、Mach 和滚转平面。比较时先统一这些条件。飞行仪表的载荷加权作用中心不能代替这个导数。

### 载荷分流

令 s 为 12 g 合力限制产生的缩放系数，未限幅时为 1。求解器先保留绕步初质心的原始力矩和原始合力，再同比缩放逐件力与合力矩。飞行积分、控制器和逐件力记录使用实际施加值。

手动飞行的非撞击结构路径只对 Aero 行恢复原值，同时补回 (1−s)F/m 和 I⁻¹(1−s)τ，避免外力和惯性项不匹配。重力、推力、接触及撞击脉冲沿用原有规则。近地 Chaos 的撞击判定仍使用实际碰撞响应。没有新增对接体跨船连接损伤求解。

飞行 CSV 前 85 列不移位，末尾追加以下字段。风洞导出的总载荷区采用相同名称。

| 字段 | 含义 |
| --- | --- |
| `raw_force_n` | 限幅前气动合力的模，N，含已展开伞的阻力 |
| `raw_torque_nm` | 限幅前绕质心的气动力矩的模，N·m |
| `applied_scale` | 实际施加比例，范围 0 到 1 |

Aero Monitor 可读 35、85 和 88 列记录。新记录触发限幅时显示施加百分比，快照 JSON 也包含原始载荷。旧记录无此信息，保留旧标签。只接受固定 85 列的外部工具应切换到按表头读取。世界和飞船存档格式未变。

## 3. 验证与复现

UE 5.8 Development Editor 在独立副本构建，逐文件核对了本次修改的 C++、头文件和监控源码。最终 27 项编辑器测试、15 项无渲染游戏测试均通过。Aero Monitor 的 35、85、88 列回放及快照测试另行通过。监控测试首次在项目盘因样本超过实时窗口而显示 IDLE，改在本地副本复跑成功。没有放宽实时状态判据。

本机日志保存在项目的 `Saved/Logs/AeroQA-08162de/` 下。以 `Tests-20261228-161653.log` 和 `GameplayTests-20261228-215857.log` 为最终结果，`AeroBaselineSAS-1612.log` 为未修改版本对照。早期飞行日志分别记录了控制器振荡和测试目录缺少飞船配方的问题。

万件气动与热计算单步 P99 为 2.395 ms，不含场景、结构求解及渲染。标准带盾逆行再入峰值热流 179.53 kW/m²，舱温峰值 326.22 K，烧蚀量 10.264 kg。约 100 m 高度时主伞已打开，下降速度 4.7 m/s。该场景止于主伞下降，实际近地接触由独立着陆用例覆盖。

| 工况 | 未修改基线 | 本轮修复 | 判据 |
| --- | ---: | ---: | --- |
| Pathfinder 近垂直逆行最大误差 | 11.45° | 6.21° | < 8° |
| Pathfinder 入场最大角速度 | 0.2031 rad/s | 0.0052 rad/s | < 0.1 rad/s |
| 双等质量舱体，800 m/s 轴向来流 | 无专门用例 | 合力 649861.40 N，积分比例 0.325952 | 接头力 324930.70 N，与两端原始力差的一半一致 |

### 复现条件

复现时在项目根目录执行下列命令。独立验证目录须包含 `Tools/AeroReferenceData`、`Tests/Fixtures`、项目配置和内容资产。`PartMassAndThrust` 依赖 `Tests/Fixtures/PartPhysics/ThreePartCraft.json`，用例会将其复制到随机命名的临时装配槽。

```powershell
.\Scripts\Build\Build.cmd
.\Scripts\Test\RunTests.cmd -TestFilter "CosmFoundry.AeroValidation+CosmFoundry.Part.Aero+CosmFoundry.Part.CatalogConsistency+CosmFoundry.AeroLab+CosmFoundry.Vessel.Thermal+CosmFoundry.Part.ManualDynamicsParity+CosmFoundry.Vessel.RigidBody"
.\Scripts\Test\RunTests.cmd -Game -TestFilter "CosmFoundry.Flight.AeroIntegration+CosmFoundry.Baseline.PartMassAndThrust+CosmFoundry.Flight.Thermal+CosmFoundry.Flight.ReentryProbe+CosmFoundry.Flight.CF25RAscentToOrbit+CosmFoundry.Flight.AscentPlanner+CosmFoundry.Flight.StructuralLoads+CosmFoundry.Flight.DamageSustainedWindow+CosmFoundry.Flight.SasRetrogradeHold+CosmFoundry.Flight.Landing.PadStability+CosmFoundry.Flight.RigidBody.RotatingLandingSettle+CosmFoundry.Flight.RigidBody.AdapterCompound+CosmFoundry.Baseline.AssemblyLaunch+CosmFoundry.Flight.Landing.Atmosphere"
.\Tools\AeroMonitor\Test.ps1
```

### 如何排查飞行与风洞读数差异

1. 固定同一装配和级号，记录燃料、姿态、角速度与动压。关掉风洞限幅，先比较未限幅工况。风洞的静态扫描没有转速，也不执行开伞、烧蚀或分离。
2. 比较静稳定性时，将风洞设为满油、Mach 0.30、零侧滑，在滚转 0° 和 90° 各记录一次 `pitch_margin_d`。两轴都有有效响应时，较小值应与 VAB 预览一致。飞行仪表中的载荷加权压心不能代替该值。
3. 若记录中 `limited=1`，检查 `applied_scale`。应用后的合力模应等于 `raw_force_n × applied_scale`，力矩模应等于 `raw_torque_nm × applied_scale`。不要将推力或 `load_n` 代入这两个关系。
4. 比较自由转动时，关闭 SAS 和自动引导，等待松杆制动窗口结束。隔离测试中的双舱沿轴迎风，设定初始自旋 0.5 rad/s，一步后仍为 0.5 rad/s。存在侧风、偏心或舵控时不要求角速度恒定。

### 回滚

角阻尼与逆行 SAS 改动应一并复核。载荷恢复与惯性修正必须成对保留或撤销。若回退记录器，保留可兼容旧记录的监控工具即可。没有新增存档迁移步骤。

## 4. 仍待解决的模型误差

1. **中高攻角阻力**。基线 AGARD-B 在 Mach 1.00、6° 时前体 Cd 为 0.0662，参考为 0.0524。先将翼面法向阻力、诱导阻力、侧向横流和底阻分列导出，确认参考面积与底阻扣除一致。用部分工况拟合并保留其余工况检验，比较升力斜率、阻力和力矩，防止改善阻力时破坏压心。暂不统一缩放 Cd。
2. **复杂装配遮挡**。现有六向投影对多块遮挡只取最强单件。先用并联助推器、两块半遮挡板和偏置整流罩建立离线投影面积基准，测试轴向、斜向及旋转对称性。随后对比六向、26 向缓存与局部投影并集，按误差和万件 P99 决定是否切换。端板接触面积不能被重复扣除。
3. **钝头与尾流**。完整返回舱和孤立浅球冠须分别标定。先覆盖同口径带背壳与裸盾、发动机点火和熄火，再引入随间距变化的底压修正。暂不把完整 Apollo 舱的测量值直接用作单枚防热盾系数。
4. **控制面和稀薄气体**。可动舵面先验证偏转力矩符号、有效动压、速率限制和失电回中。雷诺数和稀薄流修正需要补充黏度、特征长度及对应参考数据。两项都应独立验收。

相关资料见[气动实现](VESSEL_AERO.md)、[参考数据与误差](AERO_VALIDATION.md)、[风洞](AERO_LAB.md)和[飞行监控](AERO_MONITOR.md)。
