# CosmFoundry 开发交接 · 2026-12-20

## 接手先读

**下一项是 S12.3 逐部件施力和连接载荷。** 先让新算法并行计算、记录和对照，保持原有飞行轨迹与断裂判定。第一个可交付结果是能说明某个接头为什么受力、力从哪些部件传来，以及误差有多大。

| 项目 | 交接时状态 |
|---|---|
| 实际开发目录 | `C:/Users/meowb/.codex/worktrees/pr5-current-dev/CosmFoundry` |
| 分支 | `s0/correctness-20261213-042954` |
| HEAD | `349e068`，183 天恒星系进度快照 |
| 引擎与目标 | `E:/UE/UE_5.8`，CosmFoundryEditor Win64 Development |
| S12 保存位置 | **仅在上述本地工作区，尚未提交或推送**。交接文档写入前已有 22 个跟踪文件修改及 1 个未跟踪的 S12 设计文件 |

`E:/uep/CosmFoundry` 是另一个工作区。仅检出 HEAD 会缺失本轮实现。先检查 `git status -sb`、`git diff --stat` 和未跟踪文件，保留已有修改。移交或提交时一并包含 [S12 设计](Refactor/PART_RIGID_BODY_S12.md)、本文和文档索引。不要把本机 Saved 目录中的构建产物当成源码。

- [项目进度快照](PROGRESS_2026-12-20.md)记录 S0–S11 和此前待办。其工作区干净的描述只适用于当时的提交。
- [S12 设计与公式](Refactor/PART_RIGID_BODY_S12.md)说明模型、资料来源和验收标准。[原始物理计划](Refactor/ROCKET_PART_PHYSICS_PLAN.md)保留历史背景。
- [工程约定](../AGENTS.md)与[玩法基线](../Tests/Stage0Baseline.md)给出构建入口和相关场景。

## 运行时现状

飞行仍由 `AVessel` 进行整船双精度六自由度积分。部件已有身份、结构连接和部分独立受力计算。每个部件尚无独立运动状态，当前可视弯曲也不能用来推算结构载荷。

| 阶段 | 本轮已接入 | 仍需注意 |
|---|---|---|
| S12.0 诊断 | 手动积分下记录首次接触、首次损伤、结构失效及部件数量变化 | 约 20 Hz 抽样和事件当步，睡眠、切入 Rails 或场景结束会中断 |
| S12.1 接触 | 每个足端按碰撞代理、压缩和相对速度求力，平移积分前汇总，绕质心算力矩。修复原先丢失支撑力和压缩阻尼方向错误 | 目前共用局部切平面，机腹高度按直立装配估算。行程 0.6 m、触底刚度倍率 10 和摩擦上限系数 0.8 均为原型参数 |
| S12.2 结构 | VAB、飞行模块、装配、分离和飞行存档保留实例身份与显式连接。主连接断裂时可以通过已有支撑改接 | 只解决连通关系。并联支撑应力分配、独立接头寿命、连续破坏和真实多刚体尚未完成 |

### 调试入口

1. 启动游戏时加入 `-CosmImpactTrace`，在该次日志检索 `CosmImpact` 和 `CosmFracture`。`pre`、`event`、`post` 覆盖事件前后各约两秒仿真时间。核对部件数、连接数、质量、燃料、推力、气动载荷、足端数、冲量和速度。采样行中的冲量属于当步，不能直接累加为整段总冲量。
2. VAB 先查看目标部件的零基编号，选中已有主安装点的支撑杆，控制台执行 `CosmVabBrace 0` 连接到 0 号，重复执行解除。检查详情、撤销、重做、保存、重载和应用到飞行器。当前没有独立的拖拽式第二端编辑器。
3. 对照两类着陆。四腿软着陆应记录 `parts=5->5 joints=4`、四腿接触且无损伤。硬着陆样例曾记录 `parts=12->3`，该数量只适用于测试装配，不能作为任意火箭的判毁规则。

### 状态归属与代码入口

代码根目录为 [CosmVessel](../Plugins/CosmVessel/Source/CosmVessel/) 和 [主模块](../Source/CosmFoundry/)。

| 追踪路径 | 文件及关键函数 |
|---|---|
| 编辑、复制、保存、发射 | [CosmVabSubsystem.cpp](../Source/CosmFoundry/Private/CosmVabSubsystem.cpp) 的 `BuildDefinition`、`RebuildFromDefinition`、`ToggleSelectedBrace`、`LoadCraftFile` |
| 身份与模块 | [CosmVesselTypes.h](../Plugins/CosmVessel/Source/CosmVessel/Public/CosmVesselTypes.h) 的 `FCosmPartLinks` 和 [CosmPartModule.cpp](../Plugins/CosmVessel/Source/CosmVessel/Private/CosmPartModule.cpp) |
| 结构、载荷与分离 | [CosmStructure.cpp](../Plugins/CosmVessel/Source/CosmVessel/Private/CosmStructure.cpp) 的 `ValidateLinks`、`BuildGraph`、`ComputeJointLoad`、`RerouteAfterCut`、`PruneLinks`，以及 [子船装配](../Plugins/CosmVessel/Source/CosmVessel/Private/CosmVesselAssembler.cpp) |
| 物理与断裂 | [CosmVesselActor.cpp](../Plugins/CosmVessel/Source/CosmVessel/Private/CosmVesselActor.cpp) 的 `BuildModularAssembly`、`ApplyStats`、`IntegrateManualFlight`，[足端反力](../Plugins/CosmVessel/Source/CosmVessel/Private/CosmRecovery.cpp) 与 [损伤处理](../Plugins/CosmVessel/Source/CosmVessel/Private/CosmVesselDamage.cpp) |
| 存档与兼容 | [CosmSaveGame.h](../Source/CosmFoundry/Public/CosmSaveGame.h) 的 `FCosmVesselPartSave` 和 [CosmSaveSubsystem.cpp](../Source/CosmFoundry/Private/CosmSaveSubsystem.cpp) 的 `CaptureParts`、`RestoreParts` |

- `PartId` 是型号。`InstanceId` 在装配内稳定，跨飞行器查找使用飞行器持久 ID 加部件 ID。数组下标会因切离和重建改变。复制件产生新 ID，分离保留原件 ID。
- VAB JSON 新增 `instance_id` 和 `braces`，编辑时仍使用 `parent` 与 `attach`。运行时与飞行存档保存 `Links`。旧装配缺全部身份时才走几何推断，推断存在大装配上限。新数据拒绝混合身份、重复 ID、悬空端点、主链循环和重复支撑。避免用旧客户端回存新版本装配。
- `ParentOf` 和 `ChildrenOf` 只表达主树，`Joints` 还包含附加支撑。分级后原索引仍可能存在，遍历时检查 `CurrentStage`。不要用部件数组长度代替当前有效部件数。

## 验证记录

以下为本机 `Saved/Logs/` 中的日志文件名。日志不会随 Git 自动移交。各轮存在重复用例，不要合计为独立测试数。

| 构建时点 | 结果 | 日志 |
|---|---|---|
| S12.1 带渲染、120 Hz、开启诊断 | 3/3。四腿压缩 0.3627 m，理论 0.3629 m。发射台 481 个样本，最大漂移 0.0021 cm，单次接触 | `S12FinalTrace.log` |
| S12.2 中间构建 | Baseline + Flight 52/52 | `GameplayTests-20261220-232551.log` |
| 最终构建 | UE 编译成功 | `Build-CosmFoundryEditor-Development-20261220-233231.log` |
| 最终构建 | 编辑器 162/162，包含显式连接图与已释放级过滤 | `Tests-20261220-233323.log` |
| 最终构建 | 玩法专项 5/5，覆盖 AssemblyLaunch、LegacyCraft、LegacySaveRestore、VabBraceRoundTrip、LocalFracture | `GameplayTests-20261220-233255.log` |

**验证缺口**　最后加入已释放级过滤、支撑杆详情与 VAB 往返测试后，未重新跑完整玩法套件。接手时先补此项并保留日志，作为 S12.3 对照。没有新的 Win64 打包或远端 CI 结论。

### 在开发工作区复跑

使用 PowerShell。若 UE 提示 Live Coding 占用，先确认并关闭对应项目的旧游戏实例。以下命令逐条运行，失败时先检查对应时间戳日志。

```powershell
Set-Location 'C:/Users/meowb/.codex/worktrees/pr5-current-dev/CosmFoundry'
git status -sb
git diff --check
.\Scripts\Build\Build.cmd -UseUBA -EngineRoot E:/UE/UE_5.8
.\Scripts\Test\RunTests.cmd -EngineRoot E:/UE/UE_5.8 -Game -TestFilter CosmFoundry.Baseline+CosmFoundry.Flight
.\Scripts\Test\RunTests.cmd -EngineRoot E:/UE/UE_5.8 -TestFilter CosmFoundry
.\Scripts\Test\RunTests.cmd -EngineRoot E:/UE/UE_5.8 -RenderedGame -TestFilter CosmFoundry.Flight.Landing.FourLegSupport+CosmFoundry.Flight.Landing.HardContact+CosmFoundry.Flight.Landing.PadStability
```

## 下一步实施顺序

### S12.3 首个改动

1. **先保留失效前载荷。** `ResolveStructuralFailure` 先调用 `CutThrottle()`，随后才读取 `Throttle * MaxThrustN`。从积分点传入该步实际施加的推力和力矩快照。用部分推力、缺燃料和撞击切油门三种场景验证，不能让失效处理改写失效前的输入。
2. 按实例记录每步质量、质心、世界或局部坐标标识、作用点、力、纯力矩和冲量。优先接现有发动机、RCS、气动力和足端。当前 `SolveGear` 只返回汇总结果，下一步需把每只脚映射到零件 ID。区分 N 与 N·s、米与 UE 厘米。
3. 在无闭环的树上做自底向上汇总，按分支惯性需求减实际外力得到截面内力，所有力矩换算到同一连接点。输出拉压、剪切、弯曲和扭转分量。均匀重力自由落体内力应接近零，悬臂端载荷应产生 FL 弯矩。闭环先标明未求解，不能把每条支撑都记成承受全部载荷。
4. 对照旧解，验证中心与偏心推力、对称四腿、单腿偏载、燃料消耗、分级前后质量与动量、120/240 Hz 收敛。新旧载荷只比较，不要重复施力。通过后再接入破坏判据。

### 后续边界

- **S12.4** 按部件健康、指令源和供电供油路径重建幸存机体能力。当前撞击仍可整船禁用，碎片仍依赖网格生成和简化弹道。优先复现损坏后剩余机体异常，再处理连续断裂与整段残骸守恒。
- **S12.5** 独立刚体、关节、闭环载荷和碰撞。**S12.6** 睡眠、轨道托管、存档和大规模性能验证。保留共享 PQS、同一时刻的天体运动及万艘后台数据模式。
- 其他待办沿用进度快照，包括低空 PQS 尖峰、殖民地高倍率、地图细节与打包。P8 遥测超时写盘及对象、异步任务可视化未在本轮处理。
