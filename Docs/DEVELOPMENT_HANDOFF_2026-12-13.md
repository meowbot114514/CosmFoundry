# CosmFoundry 开发交接 · 2026-12-13

**接手先看这里。** 当前可运行版本在本地集成工作树。共享 PQS 迁移已完成，下一步建议先修复星历缓存键冲突和测试误报，再开始部件模型与物理解耦。控制器大规模重构和 Runner 排障此前已暂缓。

本文件包含接手步骤、验收证据、建议路线、跨模块清单、80 个未关闭任务编号和 31 个待新增零件 ID。文末清单取自 [同日开发总表](DEVELOPMENT_BACKLOG_2026-12-13.md)，保留原始任务状态，方便对照代码复核。

> **2026-12-13 追加：S0 已完成。** 星历缓存键改为复合键并保留旧键失败对照；三个太阳测试在夹具缺失时改为报错，新增 `SolarFixtureGuard` 负例。编辑器 126/126、Baseline+Flight 50/50、渲染 4/4、地表存读档各 1/1，工作分支 `s0/correctness-20261213-042954`。命令、日志名与回退方式见 [S0 验证记录](Verification/S0_CORRECTNESS_2026-12-13.md)。下一步进入 S1 部件模型与物理解耦。
>
> **2026-12-13 追加：S1 已完成。** 零件定义拆为 `Visual`（网格/材质/枢轴）与 `Physics`（质量/尺寸/质心/惯量/碰撞代理/气动）；接地间隙改由物理代理计算，旧 schema 6 快照与 Mod 存档均可迁移读取。编辑器 129/129、Baseline+Flight 50/50、旧档读档、新档往返与 Mod 三次运行、渲染 4/4 均通过，见 [S1 验证记录](Verification/S1_PART_MODEL_2026-12-13.md)。下一步为 S2 物理 Phase 1B 完整惯量。
>
> **2026-12-13 追加：S2 已完成。** 整船惯量升级为带逆张量的 3×3 张量（`FCosmInertiaTensor`），按零件张量、安装旋转与约化质量平行轴合成；针状装配用特征值下限保护；飞行积分改用逆张量。对称装配数值与旧对角模型一致，偏心装配验证了惯性积与轴向耦合。编辑器 130/130、Baseline+Flight 50/50、旧档读档、存读档往返、渲染 4/4、Mod 三次运行均通过，见 [S2 验证记录](Verification/S2_INERTIA_2026-12-13.md)。下一步为 S3 执行机构（摆角/CMG/RCS 力矩）。
>
> **2026-12-13 追加：S3 部分完成（权限层 + 严格模式开关）。** 新增 `CosmActuators`：摆角/RCS/反作用轮逐轴力矩上限、电力与推进剂门槛、轮动量饱和与逐轴钳制；发动机与指令舱已带摆角/轮数据，HUD 显示 `AUTH` 与 `RW sat`。严格模式由 `cosm.ActuatorAuthority=1` 启用；默认仍走原合成助力，因为实测默认收紧电力门槛会使两个飞行场景超时，且真实摆角权限比现行手感低约六个数量级，必须与基线重录、RCS 内容扩容一起切换（SIM-T22）。编辑器 131/131、Baseline+Flight 50/50、渲染 4/4、存读档与 Mod 运行均通过，见 [S3 验证记录](Verification/S3_ACTUATORS_2026-12-13.md)。下一步为 S3b 调参与基线重录，或按路线进入 S4 连接/载荷/分离。
>
> **2026-12-13 追加：S4a 完成（径向分离 + 分离守恒证据）。** 径向分离器按挂点偏移（>1 cm）给出向外 1.5 m/s 冲量，轴向分离器保持 -Z；`BuildDecouplerLinks` 与 `FindStageDecouplerLink` 共用同一判定。新增分离夹具：部件数、湿质量、推进剂、姿态与角速度在 parent+child 两侧守恒（5 → 2+3 件、1470 → 700+770 kg、800 → 200+600 kg）。已知近似：母船不接收反向冲量（线性动量不守恒），列为 S4b，原因是需统一 rails/manual 速度存储并重录基线。编辑器 133/133、Baseline+Flight 50/50、渲染 4/4、存读档与太阳复测通过，见 [S4a 验证记录](Verification/S4A_SEPARATION_2026-12-13.md)。
>
> **2026-12-13 追加：S4b 完成（等量反向动量 + 角冲量）。** `InputStage` 在重建母船后按 `m_child/m_parent` 施加反冲，并按分离器挂点对母船/子船各自质心施加角冲量；`AddBodyRelativeVelocity` 同时更新手动帧与 rails 圆锥曲线（rails 失败才退出 rails）。线性动量逐分量守恒（176400/44100/29400），系统角动量保持为 0，子船相对速度仍为挂点方向的 1.5 m/s；万件分级夹具改为按释放瞬间母船速度断言并只校验耦合释放。编辑器 133/133、Baseline+Flight 50/50、太阳、存读档、渲染与 Mod 均通过，见 [S4b 验证记录](Verification/S4B_SEPARATION_MOMENTUM_2026-12-13.md)。S4 余下：断裂子树与逐关节拓扑、载荷/整流罩独立释放、rails 分级夹具。
>
> **2026-12-14 追加：S5a 完成（W1 21 件进入目录）。** 目录 48 → 69 件：微探针、Mk3 舱、S/M/XL 油箱与发动机、鼻锥/适配器、大小分离器、整流罩、径向分离器、重型尾翼、大对接口、XL RCS；发动机自动带摆角、指令舱带反作用轮、`docking_l` 自动获得端口规格。新增 `CosmFoundry.Part.W1Catalog`（21 个 ID + 能力 + 3.75 m 参考箭统计：18750 kg 干重、51250 kg 湿重、TWR 5.97、Δv 4767 m/s）。编辑器 134/134、Baseline+Flight 50/50、太阳、存读档、渲染与 Mod 全部通过，见 [S5a 验证记录](Verification/S5A_W1_CATALOG_2026-12-14.md)。ROSTER §4.3 的存量件调参与四台参考箭实飞仍待补（PART-T19 保持 DOING）；下一步为 S6 回收链（W2 8 件 + 伞/腿/隔热消费方）。
>
> **2026-12-14 追加：S6a 完成（W2 8 件 + 回收消费方）。** 目录 69 → 77 件：3 件隔热大底（2200 K）、3 顶伞（250/3500/6000 m²）、2 条着陆腿（18/22 m/s）。新增 `CosmRecovery` 纯函数模块，接入自动开伞（<2500 m、下降 >5 m/s、动压 <40 kPa）、伞阻力叠加、腿接触弹簧/阻尼缩放、隔热热流折减与 2200 K 过热阈值；`Vessel.RecoveryMath` / `Part.W2Recovery` / `Vessel.RecoveryCache` 覆盖。编辑器 137/137、Baseline+Flight 50/50、太阳、存读档、渲染与 Mod 全部通过，见 [S6a 验证记录](Verification/S6A_RECOVERY_2026-12-14.md)。边界：现有伞仍 50 m²（§4.3 调参留待载人舱全程再入验收）、无引导伞/主伞分段与烧蚀、开伞状态未存档、手动开伞键未绑定；W3 2 件电源未做。
>
> **2026-12-14 追加：S6b 完成（W3 电源 + 开伞存档 + 手动键）。** 目录 77 → **79 件**（ROSTER 目标数量达成）：`battery_l` 2000 EC、`solar_l` 6 EC/s，`Part.W3Power` 验证总线容量 2100 EC、半满 1050 EC 与日照回充。开伞状态进入 `FCosmVesselSystemsState`，存档往返后仍在开伞；恢复时要求仍有伞面积。新增 `DeployChutes` 动作绑定 F6（P 保留给调试节点），控制器转发到受控/地图船，HUD 提示更新。编辑器 138/138、Baseline+Flight 50/50、太阳、存读档、渲染与 Mod 全部通过，见 [S6b 验证记录](Verification/S6B_POWER_CHUTE_STATE_2026-12-14.md)。剩余：ROSTER §4.3 存量件调参与基线重录、W1 四台参考箭实飞、PART-T18 DataAsset/schema v2；下一步可进 S7 通用资源容器。
>
> **2026-12-14 追加：S7a 完成（资源容器基础层）。** 新增 `CosmResources`：`FCosmResourceType` 注册表（内置 LFO/MONO/EC）、`FCosmResourceContainer`（容量/转移/守恒）、`TransferAmount` 与 `MakeContainer`。对接燃料/电量调拨统一走容器数学（与旧公式 9 组用例逐项一致），`AVessel::GetResourceContainers` 生成“每级 LFO + 电总线 EC”的统一快照。存储仍是 `StageFuelKg`/电总线，全容器化留待 S7b。编辑器 140/140、Baseline+Flight 50/50、太阳、存读档、渲染与 Mod 全部通过，见 [S7a 验证记录](Verification/S7A_RESOURCES_2026-12-14.md)。S7b 待做：容器数组替换 `StageFuelKg`、MONO 消费、流率/优先级、资源 HUD 与守恒断言。
>
> **2026-12-14 追加：S7b 完成（资源守恒 + 飞船资源行）。** 新增 `CosmResources::SumAmount` / `AreConsistent`；调试 HUD 增加 `RESOURCES` 行，逐级显示 LFO、EC、伞/腿/隔热状态，容器不一致时标红。`CosmFoundry.Vessel.ResourceConservation` 覆盖分离（5200 kg / 450 EC 不变）、跨船调拨拒绝不丢料、容器与旧字段一致、600 s 时间加速只扣待机电量、阶段恢复保持燃料与电量。编辑器 141/141、Baseline+Flight 50/50、太阳、存读档、渲染与 Mod 全部通过，见 [S7b 验证记录](Verification/S7B_RESOURCE_CONSERVATION_2026-12-14.md)。仍未做：用容器数组替换 `StageFuelKg`（高风险，需与存量基线一起验收）、MONO 与 RCS 专用推进剂、专用资源面板。
> **2026-12-14 追加：S8a 完成（自转与固连坐标系）。** 新增 `FCosmBodyFrame`（角速度、`ω × r` 表面速度、固连↔惯性互转、圈数），行星场景子系统在星历更新时把参考天体自转推给已提升飞船；`cosm.SurfaceCorotation=1` 时停泊船以 `ω × r` 随地表同转。自转仍默认关闭（`cosm.PlanetRotation=0`），基线不变。同时修掉一个隐蔽 bug：`FVector::IsNearlyZero()` 默认容差 1e-4 会把 7.3e-5 rad/s 的行星自转判成零。编辑器 142/142、Baseline+Flight 50/50、太阳、存读档、渲染与 Mod 全部通过，见 [S8a 验证记录](Verification/S8A_BODY_FRAME_2026-12-14.md)。S8b 待做：起飞继承与大气共转、卫星根数定义面切换与旧档迁移、候选 B 参数捕获复测。> **2026-12-15 追加：S8b 完成（赤道面轨道 + 大气共转）。** `FCosmBodySpec/Info` 增加 `RotationPeriodSec`/`AxialTiltDeg`；`cosm.EquatorFrame=1` 时把母体相对根数按母体自旋转到惯性系并补 `ω × r` 速度项，默认 0 保持惯性面语义。`cosm.SurfaceCorotation=1` 时气动来流改为相对大气速度（`RelVel − ω × r`），起飞自然继承地表速度。新增 `Orbital.EquatorFrameMath`；编辑器 143/143、Baseline+Flight 50/50、太阳、存读档、渲染与 Mod 全部通过，见 [S8b 验证记录](Verification/S8B_EQUATOR_FRAME_2026-12-15.md)。两项开关默认关闭，旧档与已录基线不变；开启赤道面需要一次旧档迁移与基线重录。另新增总览页 [开发进度总览](Verification/PROGRESS_2026-12-15.md)。> **2026-12-15 追加：S8c 完成（连续性与尺度档案）。** ① `Orbital.TransitionContinuity`：72 组随机根数 × 3 个步长（60/48 196/250 000 s）验证“重建圆锥曲线”不注入速度跳变（最大位置误差 0.000 m、相对速度误差 1.14e-12），现场若再复现可排除轨道数学。② `CosmWorldScale` A/B 档案（B = 恒星 GM ×2、卫星距离 ×3、SOI ×1.5），`-CosmScale=B` 启用；存档头新增 `ScaleProfile`，跨档案读档直接拒绝，旧档默认 A。③ `Planetary.FrameConsistency` 验证行星姿态四元数与 `ω × r` 一致、固连点跨 3 天不变。编辑器 146/146、Baseline+Flight 50/50、太阳、存读档、渲染与 Mod 全部通过，见 [S8c 验证记录](Verification/S8C_CONTINUITY_SCALE_2026-12-15.md)。B 参数仍是候选值，未做捕获/转移标定与 A→B 迁移工具；地图/建筑/地面站尚未统一到固连帧。> **2026-12-15 追加：积压清理（存量件调参 + 整流罩释放 + rails 分级）。** ① ROSTER §4.3 落实：鼻锥 1.25 m/100 kg、三款尾翼改 `Wing` 分类、`tank_mono` 改名 Service Tank、三顶存量伞 50 → 120/1 200/1 800 m²（3.5 t 舱终速 ≈7.6 m/s）、着陆舱抗撞 12 m/s、六款油箱补 `Cost`；参考箭湿质心随之位移 5 mm，`Baseline.AssemblyLaunch` 两处期望已重录（10.490220 / 18.204303）。② 新增 `JettisonFairings()`：整流罩可单独抛放（侧向 4 m/s + `ω × r`、失败回滚），F9 触发，HUD 提示更新。③ 新增 `Part.RailsStaging`：rails 状态下分级，父子质量守恒、子船 2 件、速度无 NaN。编辑器 148/148、Baseline+Flight 50/50、太阳+rails 5/5、存读档、渲染与 Mod 全部通过，见 [积压清理记录](Verification/BACKLOG_CLEANUP_2026-12-15.md)。仍未清：S3b、S7c 容器化、PART-T18、断裂拓扑、W1 参考箭实飞、成品包验收。> **2026-12-15 追加：S3b 进展（满电修复 + 助力系数，默认值未翻）。** 修掉一个新船 bug：装配时电总线容量尚为 0，导致 `ChargeEC = 0`，新下线指令舱没电、SAS 与执行机构被电力门槛挡死；现在新船满电、后续分级/对接继承当前比例。新增 `cosm.ActuatorAssist`（默认 60）放大严格模式可用力矩但保留电力/推进剂/动量门槛。**默认仍为 0**：翻成严格后着陆制导报“燃料不足”，把助力放大到 1e5 仍同样失败，说明瓶颈是严格路径的力矩施加与制导耦合，需先重做着陆段姿态/推力分配。编辑器 148/148、Baseline+Flight 50/50 保持通过，见 [S3b 状态记录](Verification/S3B_STRICT_STATUS_2026-12-15.md)。





## 接手工作区

| 项目 | 核对结果 |
|---|---|
| 当前工作树 | `C:\Users\meowb\.codex\worktrees\pr5-current-dev\CosmFoundry` |
| 集成分支 | `integrate/pr5-current-dev`，HEAD `fcf7284e187519830f5c3d912d611b2803b62829` |
| 本地记录的 origin/main | `5330ec0f359abeea0becc533a24ec572e49f1758`，含 PR #5。本次未刷新远端 |
| PQS 迁移前快照 | `local-snapshot/pqs-19fc1fd`，仅用于比较迁移前后的差异 |
| 并行开发目录 | `E:\uep\CosmFoundry`，分支 `refactor/pc-phase1-commands-input`。该目录有自己的未提交工作 |
| 引擎与目标 | `E:\UE\UE_5.8`，CosmFoundryEditor / Win64 / Development |

**当前提交不足以还原演示版本。** 写交接文档前，集成工作树有 74 个已修改文件、2 个删除和 30 个未跟踪文件。新增源文件、截图和设计说明都可能尚未纳入 Git。交接到另一台机器前应一起转移这些内容。不要直接用旧目录覆盖集成目录。

在 PowerShell 中先核对位置。若跨盘工作树触发 Git 所有权提示，可以只对该工作树使用下方命令级配置。

```powershell
$repo = 'C:\Users\meowb\.codex\worktrees\pr5-current-dev\CosmFoundry'
Set-Location -LiteralPath $repo
$safe = 'safe.directory=' + $repo.Replace('\','/')
git -c $safe status --short --branch --untracked-files=all
git -c $safe log -1 --oneline
git -c $safe worktree list
git -c $safe diff --stat local-snapshot/pqs-19fc1fd
```

最后一条命令只比较 Git 能看到的路径，新增文件以 status 为准。先读 [仓库约定](../AGENTS.md)、[共享地表迁移](Refactor/SHARED_PQS_WORLD.md) 和 [架构总览](ARCHITECTURE.md)。较早的 [待完成事项](PENDING_WORK.md) 与四轮排查记录可用于追溯，部分勾选和旧场景说明已经过期。

## 已经能工作的功能

| 领域 | 已实现 | 接手时注意 |
|---|---|---|
| 单一世界 | 同一 AVessel 完成发射、飞行、再入与着陆。EVA 和测绘切换控制权。独立 SurfaceRocket 已移除 | 保留局部切平面作测绘坐标。不要恢复关卡交接。CrossWorldFlight 是保留的测试名，断言要求世界和飞船不变 |
| 地形与光照 | 飞船、角色、机库、测绘使用同一行星高度数据。已有发射台解析支撑面、球形大气、日食与太阳方向 | 自转默认关闭。当前截图只覆盖特定地表场景，见 [EVA](Verification/PQS_SurfaceEva.png) 与 [登船后](Verification/PQS_SurfaceLanding.png) |
| 飞船 | 已提取动力学 Phase 1A、力矩式姿态控制基础、分级、供电、局部损伤、多端口对接与资源调拨 | 当前使用对角惯量。共享世界 Phase 1–8 完成不等于部件物理全部完成 |
| 时钟与星群 | 降速取消积压、多船事件句柄、失效飞船注销、轨道分段采样、手动区间插值和星历缓存 | 缓存键仍可冲突。已有性能数据只代表指定测试场景 |
| 玩法 | 生涯、科学数据传输、前哨、运输、发射领料、轨道和地表 EVA 已有实现 | 旧地表档通过导入转换到共享舰队，原有局部地貌不再生成。当前世界存档为 schema 6 |
| 地图与输入 | 恒定线宽、选中高亮、活动链路强度渐变、标点优先拾取。开发命令、输入及相机已部分拆分 | 活动链路和全部候选边含义不同。地图筛选与模式切换仍有改进空间 |

## 建议的第一批提交

1. **S0a　星历缓存正确性。** 在同一缓存生命周期按下文两组天体与时刻交错查询，交换查询顺序。先保留失败结果，再用完整复合键替换 [缓存声明](../Plugins/CosmOrbital/Source/CosmOrbital/Public/CosmOrbitSubsystem.h) 与读写逻辑。核对天体句柄、采样时刻、位置、速度及混合舰队电量。
2. **S0b　自动化可信度。** 检查 SolarFleet、BackgroundSolarOrbit 和 SolarCacheMixed 的前置条件、样本数、退出码和日志。构造缺失环境或记录的负例，验证不会被计为成功。
3. **S0c　交付基线。** 分清已有本地改动、新增文件与本轮修复。重跑下方检查，保留场景名、分支、提交、实际通过数、失败日志和截图。发布前单独验收 Win64 包。
4. **S1　部件模型解耦。** 从 [部件定义](../Plugins/CosmVessel/Source/CosmVessel/Public/CosmVesselTypes.h)、[装配器](../Plugins/CosmVessel/Source/CosmVessel/Private/CosmVesselAssembler.cpp) 和 [动力学](../Plugins/CosmVessel/Source/CosmVessel/Private/CosmVesselDynamics.cpp) 开始。选一套对称和一套偏心装配，锁定物理结果，再替换外观。视觉配置管理网格、材质与枢轴修正，物理配置管理质量、局部质心、惯量及碰撞代理，安装点与喷口使用稳定的部件坐标。旧配方应可加载。替换外观后质量、惯量、连接点和接地间隙都应保持一致。

## 后续路线

以下为建议顺序。阶段号用于本交接，不替代各专题计划中的原编号。

| 阶段 | 建议交付 | 完成判据 |
|---|---|---|
| S0 | 正确性、测试和版本整理 | 复现用例转绿，干净检出能够构建 |
| S1 | 模型与物理解耦 | 换模型不改变飞行及接触 |
| S2 | 物理 Phase 1B 完整惯量 | 对称、偏心与对接装配结果正确 |
| S3 | Gimbal、CMG、RCS | 执行机构受电力、燃料与力矩上限约束 |
| S4 | 连接、载荷、分离 | 断裂与分离后状态守恒 |
| S5 | 正式模型与目录扩容 | 先交付 W1 的 21 件，W2、W3 随消费系统验收 |
| S6 | 伞、腿、隔热与回收 | 载人舱完成可复现的再入和软着陆 |
| S7 | 通用资源容器 | 分离、转移、读档和时间加速守恒 |
| S8 | 尺度、自转与轨道 | 候选参数通过捕获与旧档迁移测试后再启用 |
| S9 | PQS 材质与性能 | 多高度、多天体检查画面及帧耗 |
| S10 | 生涯与殖民扩展 | 完整生产和运输流程可存读档续玩 |
| S11 | 地图、通信与卫星群 | 分档核对拾取、路由、精度和 P95 |
| S12 | 控制器和技术债 | 模式、输入、界面、飞控状态归属清晰 |
| S13 | Agent 评测 | 可重置、可评分、可回放 |

## 验证与演示

以下为上一轮本机记录。日志位于 Saved，其他检出可能没有。渲染复测与完整套件存在重复场景，分组报告。

| 项目 | 既有结果 | 日志 |
|---|---|---|
| Win64 Development Editor | 构建成功 | `Saved/pqs-last.log` |
| 编辑器 | 125/125 | `Saved/Logs/Tests-20261213-031452.log` |
| Baseline / Flight | 28/28、22/22 | `Saved/Logs/GameplayTests-20261213-031353.log` |
| 最后一次渲染复测 | 4/4 | `Saved/Logs/RenderedGameplayTests-20261213-032101.log` |
| 跨进程保存与恢复 | 各 1/1 | `Saved/PQSSave.log`、`Saved/PQSResume.log` |

完整套件通过后又调整了控制面板、启动读档定时器和燃料断言，最终构建仅定向复测。此前没有重新制作成品包。存档验收应区分恢复瞬间的逐级燃料和后续发动机消耗。

在仓库根目录按 [构建说明](BUILD_AND_TEST.md) 执行。每步确认退出码和实际发现数，专项目录没有结果时先排查筛选条件。

```powershell
$ue = 'E:\UE\UE_5.8'
.\Scripts\Build\Build.cmd -EngineRoot $ue
.\Scripts\Test\RunTests.cmd -EngineRoot $ue
.\Scripts\Test\RunTests.cmd -EngineRoot $ue -Game -TestFilter 'CosmFoundry.Baseline+CosmFoundry.Flight'
.\Scripts\Test\RunTests.cmd -EngineRoot $ue -Game -TestFilter 'CosmFoundry.Vessel.BackgroundSolarOrbit+CosmFoundry.Vessel.SolarCacheMixed+CosmFoundry.Performance.SolarFleet'
.\Scripts\Test\RunTests.cmd -EngineRoot $ue -RenderedGame -TestFilter 'CosmFoundry.Baseline.CrossWorldFlight+CosmFoundry.Baseline.LandingAndEva+CosmFoundry.Baseline.LegacySurfaceImport+CosmFoundry.Flight.SurveyCruiseHold'
$slot = 'PQSQA_' + [guid]::NewGuid().ToString('N')
.\Scripts\Test\RunTests.cmd -EngineRoot $ue -Game -Surface -RoundTripSlot $slot -TestFilter CosmFoundry.Persistence.SaveSurfaceFlight
if ($LASTEXITCODE -eq 0) {
    .\Scripts\Test\RunTests.cmd -EngineRoot $ue -Game -LoadSlot $slot -TestFilter CosmFoundry.Persistence.ResumeSurfaceFlight
}
.\Scripts\CI\Test-ModuleDocs.ps1
.\Scripts\Test\TestPackagedTestInventory.ps1
git -c $safe diff --check
```

如果其他开发目录正在运行且构建提示 Live Coding 占用，之前在独立集成目录用下方命令成功构建。保留其他会话，不关闭用户的游戏。

```powershell
& "$ue\Engine\Build\BatchFiles\Build.bat" CosmFoundryEditor Win64 Development (Join-Path $repo 'CosmFoundry.uproject') -DisableLiveCoding -NoHotReloadFromIDE -WaitMutex
```

使用当前工作树演示地表出生时运行下方命令。按 E 出舱，W/S 调油门，X 切断油门，M 打开星图。沙盒控制台可用 `CosmFlyer` 测绘、`CosmRocket` 返回原船。更多入口见 [玩法基线](../Tests/Stage0Baseline.md)。

```powershell
& "$ue\Engine\Binaries\Win64\UnrealEditor.exe" (Join-Path $repo 'CosmFoundry.uproject') -game -windowed -ResX=1600 -ResY=900 -CosmSurface
```

---

## 工作清单阅读方法

下方四节保留同日总表的任务编号及零件 ID。原任务状态与当前判断分别列出。每次交接记录已做的修改、测试证据和剩余问题，避免把已完成的功能重复排期。

## 一、合入前优先处理

| 建议 | 范围 | 工作与验收 |
|---|---|---|
| P0 | 星历缓存键 | [现有实现](../Plugins/CosmOrbital/Source/CosmOrbital/Private/CosmOrbitSubsystem.cpp#L289) 将天体编号左移 32 位后与时间位异或，直接作为唯一键。天体 2 在 2097152 s 与天体 7 在 2097162 s 同为 0x4140000200000000。改为比较两个字段的复合键。两种查询顺序及开关缓存均须返回正确天体与时刻。 |
| P0 | 回归结果可信度 | [性能测试](../Source/CosmFoundry/Private/Tests/CosmPerformanceScenarios.cpp) 缺少世界或记录时可能仅写 AddInfo 并正常返回。必需夹具缺失时应报错，允许跳过的场景单独记录。核对实际样本数和测试名。 |
| P0 | 版本整理 | 当前工作树有大量本地修改及未跟踪源文件。对照旧目录 E:/uep/CosmFoundry，保留并行修改，核对新增、删除、依赖及测试证据后分批提交。从干净检出验证 Unity 和非 Unity 编译。 |
| P1 | 最终构建 | [共享世界记录](Refactor/SHARED_PQS_WORLD.md) 显示编辑器 125、基线 28、飞行 22 项通过后仍有小改。最后一版仅定向复测。完整复跑、打包 Win64、全新安装启动、旧档迁移及重启验收。 |
| P1 | CI | 核实自托管 Runner、VBox 历史锁冲突和 hardening、云环境及 GitHub Actions 队列。此前已暂缓 Runner，本次未在线复查。 |

## 二、跨模块研发清单

### 1. 飞船物理、正式模型与装配

依据 [物理计划](Refactor/ROCKET_PART_PHYSICS_PLAN.md)、[姿态控制](Modules/05_PhysicsSimulation/ATTITUDE_CONTROL.md) 和 [零件目录](Modules/03_PartSystem/ROSTER.md)。

- [ ] **模型可替换性**。视觉网格、缩放、枢轴、材质与质量、碰撞代理、局部质心、惯量、安装点分开。用同一部件切换简模和正式模型，核对质量、惯量、挂点、喷口、接地间隙及旧配方。
- [ ] **物理 Phase 1B**。完整 3×3 惯量、逆惯量、局部轴旋转、平行轴合成与近奇异保护。燃料变化、分级、断裂、对接时刷新。对称船保持旧基线，偏心装配验证耦合角响应。
- [ ] **状态连续性**。旧关卡交接已退出正常玩法。改测手动与轨道、前后台、读档、对接和分离边界的角速度、姿态、控制目标、油门、RCS、部件及连接状态。
- [ ] **真实姿态控制**。摆角范围及速率、控制力矩、CMG 和 RCS 纯力矩分配。摇杆按角速度控制，显示轴向权限和饱和度。断电、无燃料和零权限下检查 SAS，联调自动上升与机动对准。
- [ ] **接触和结构**。已有发射台支撑及局部断裂。补逐点夹持释放、接触平滑、部件连接图、多关节边、支撑杆、轴向与剪切及弯扭载荷，统一子树切离和损伤。
- [ ] **分离与推进**。按挂点确定径向分离方向。逐喷口记录位置、方向、推力和比冲，围绕对接后的湿质心分配。验证对称力矩抵消、守恒、高质量比和近地碎片接触。
- [ ] **回收与热**。整流罩动作级、伞具分段展开及阻力、着陆腿多点缓冲、隔热和烧蚀、部件耐温及发动机过热。保存逐件展开和损坏状态。
- [ ] **VAB**。统一装配与 HUD 的分级质量、推重比、速度增量和燃料。联动对称组、数值输入、框选、多选、子装配与蓝图，回归三级参考箭建造至两次分离。
- [ ] **内容工具链**。明确 DataAsset 和内容包的来源关系，推进零件 schema v2、配方迁移、模块生命周期、分类筛选及单位检查。新增 ID 见第四节。

### 2. 共享世界、地形与光照

- [ ] 验证陡坡、海岸、高速撞击、发射台边缘、离船后留在地面的非受控飞船、浮动原点、地形流送和多船基地同场。
- [ ] 固定位置巡测 Foundry-1、Dustmoon、Ceria、Vesper 的裂缝、暗面网格、海陆颜色与跨面接缝。改善裙边、法线切线、水位和低 LOD 海岸。当前 EVA 样例已恢复可见。
- [ ] 材质字段已经预留。接入动态材质实例、法线、权重、资源缺失回退和近景、球壳、海洋切换。测量碰撞生成耗时、内存、四叉树和异步任务取消。
- [ ] 自转默认关闭。统一星体固连与惯性坐标，复核停泊船、步行角色、建筑朝向、测绘航向、初始发射速度、大气相对速度、地面站和地图标记。
- [ ] 验证昼夜、极区、跨 SOI 首帧及不同大气天体。用真实旧档补测空中火箭、巡航飞机、Mod 天体和机库。长距离测绘重定位后读档，核实标记、地块和实际位置一致。
- [ ] 清理已失效的旧模式查询、调试开关及旧文档，保留旧档必需的序列化字段。无需重新引入独立地表世界。

### 3. 时间、星系尺度与轨道

依据 [尺度说明](WorldScale.md)、[真实尺度提案](WorldScale_Real.md) 和 [历史排查](PENDING_WORK.md)。

- [ ] 在候选 B 星系复现长等待后手动转解析轨道的速度跳变，核对状态历元、母体位移与速度。默认星系通过不能证明候选参数通过。
- [ ] 确定卫星轨道以惯性面还是行星赤道为基准。处理开启自转后的捕获偏差、点火偏轴和中途修正。复跑发射至 Dustmoon 捕获。
- [ ] 确认是否采用 B 参数，再调整恒星引力、卫星距离与半径、行星参数和 SOI。制定旧档保护策略，重录月球任务说明和断言。SOI 间距测试已有实现。
- [ ] 多船点火句柄与失效飞船注销已接入。补真实多船并发、读档重建、同刻事件、取消改期、低帧率长积压、跨 SOI 的日食积分与采样失败回退。
- [ ] 对混合轨道、不同电量和起始时刻反复测量逐船误差、断电时刻、P95 和整帧开销。以前 1000 船推进 600 宇宙秒的 17.03 ms 为一次舰队更新耗时。

### 4. 资源、殖民地和生涯

- [ ] 资源类型、密度、容器容量、流率和供给优先级。迁移主推进剂、RCS 专用推进剂、电网、分级隔离、调拨、存档和 HUD。保留现有 EC 和分级燃料行为。
- [ ] 地面补给、船站交换、资源转换和 ISRU。验证预留失败、部分到货、重试与资源守恒。
- [ ] [生涯](Career.md) 已有观测、数据回传、建站、货运和发射领料。补首次发射至下一次本地制造发射的整局验收，分别在科研回传、载人、货运、领料阶段重载。
- [ ] [殖民系统](COLONY_ARCHITECTURE.md) 接入太阳能、风、水潜力对实际产率的影响。长期按 [发展计划](COLONY_PROGRESSION_PLAN.md) 推进人口成熟、住房维生、自动客运、岗位匹配、跨天体补给、深空研究与轨道建造。

### 5. 地图、信号、EVA 与控制器

- [ ] 地图类别、轨道组与信号筛选。当前显示活动链路和余量渐变，候选边可做独立诊断视图。区分遮挡、距离不足与稀疏图漏连。
- [ ] 复测 [历史星群问题](SWARM_OPEN_ISSUES.md) 中的密集拾取、重复高亮、首次建图停顿与相机。切船与地图往返已有回归。量化 100、1000、10000 艘的帧耗、近场代理分档与低端画质。
- [ ] 共享带宽争用、传输队列、优先级、地面站和已知中继持久化。回归断联、断电、恢复及任务自主执行。
- [ ] [EVA](EVA_Design.md) 已有轨道和地表出舱。可选扩展包括跨船登舱、舱内行走、太空服消耗、再入与舱外存档。当前读档恢复原船控制。
- [ ] [控制器拆分](Refactor/PLAYER_CONTROLLER_SPLIT_PLAN.md) 已拆部分命令、输入和相机。剩余地图、模式管理、UI 与通知、共享地表交互、飞控业务及调试接口。主文件实测 11070 行，头文件仍有 94 个 Exec。按此前决定暂缓大规模技术债重构。
- [ ] 可配置键位、手柄、控制权仲裁、外部自动驾驶接口、文本输入焦点、DPI、本地化和相机查询优化。

### 6. 长期独立方向

- 评测插件尚未建立。按 AGT 任务定义环境、动作与观测、评分、回放和 Python 桥，再评估并行、课程和排行榜。
- 多体引力、激波、体素洞穴、侵蚀沉积、GPU 细分属于可选方向，分别评估成本。

## 三、九个模块的原始待办索引

共 80 条未关闭标签，其中 TODO 74 条、DOING 6 条。原优先级缺失时用 —。右栏标出已落地的部分及建议处理方式。

### [01_CoreFramework](Modules/01_CoreFramework/TASKS.md) · 4 条

| 编号 | 原任务 | 状态 | 原优先级 | 复核说明 |
|---|---|---|---|---|
| CORE-T09 | 存档版本迁移框架 | DOING | P1 | 已支持 schema 6 和旧档，补通用迁移链。 |
| CORE-T10 | 场景状态机（太空/地表/VAB/地图） | TODO | P2 | 世界已统一，改为控制模式管理。 |
| CORE-T11 | 事件频道常量与 schema | TODO | P2 | — |
| CORE-T12 | Origin/Time 自动化回归 | TODO | P0 | 已有时间与原点相关用例，核对旧验收条件再关闭。 |

### [02_PlanetTerrain](Modules/02_PlanetTerrain/TASKS.md) · 16 条

| 编号 | 原任务 | 状态 | 原优先级 | 复核说明 |
|---|---|---|---|---|
| PLAN-T33 | 海面/陆地颜色块排查 | TODO | P0 | — |
| PLAN-T36 | 水面/陆地低 LOD 颜色改进 | TODO | P1 | — |
| PLAN-T43 | 低空裂缝/flange 收尾 | DOING | P0 | — |
| PLAN-T15 | PQS 水面/海洋统一 | TODO | — | — |
| PLAN-T16 | 实际飞行接缝回归 | DOING | — | — |
| PLAN-T28 | 近地 PQS 网格/暗面视觉排查 | TODO | — | 单个 EVA 截图已恢复，其他地点仍待验收。 |
| PLAN-T18 | 跨面 UV/材质接缝 | TODO | — | — |
| PLAN-T19 | 自适应 skirt 深度 | TODO | — | — |
| PLAN-T20 | 碰撞性能测量 | TODO | — | — |
| PLAN-T21 | 四叉树遍历成本 | TODO | — | — |
| PLAN-T22 | 异步构建取消/超时 | TODO | — | — |
| PLAN-T23 | 法线切线基连续化 | TODO | — | — |
| PLAN-T24 | 体素/洞穴后端 | TODO | — | — |
| PLAN-T25 | RVT/权重材质 | TODO | — | — |
| PLAN-T26 | 侵蚀/沉积 | TODO | — | — |
| PLAN-T27 | GPU 驱动细分 | TODO | — | — |

### [03_PartSystem](Modules/03_PartSystem/TASKS.md) · 9 条

| 编号 | 原任务 | 状态 | 原优先级 | 复核说明 |
|---|---|---|---|---|
| PART-T08 | 定义 `UCosmPartModule` 接口 | DOING | P1 | — |
| PART-T10 | 目录迁移到 DataAsset | TODO | P1 | — |
| PART-T11 | 零件 schema/迁移 | TODO | P1 | — |
| PART-T12 | 电池/太阳能消费者（RCS 已由 `CosmRcs` 接入） | TODO | P1 | EC 供电已实现，仅核对容器化和剩余消费者。 |
| PART-T13 | 零件目录 UI 增强 | TODO | P2 | — |
| PART-T18 | 内容 schema v2（分类/尺寸/旗帜全字段） | TODO | P0 | — |
| PART-T19 | W1 结构闭环 21 件 | TODO | P0 | — |
| PART-T20 | 径向分离方向 | TODO | P0 | — |
| PART-T21 | W2 回收链 8 件 + 伞/腿/隔热消费方 | TODO | P1 | — |

### [04_AssemblySystem](Modules/04_AssemblySystem/TASKS.md) · 6 条

| 编号 | 原任务 | 状态 | 原优先级 | 复核说明 |
|---|---|---|---|---|
| ASM-T10 | 显式分离拓扑 | DOING | P1 | 已有分级、独立子船和对接，剩径向连接及图结构。 |
| ASM-T11 | 物理接头/结构失效 | TODO | P1 | 已有局部断裂，补多关节载荷。 |
| ASM-T12 | 子装配/蓝图 | TODO | P2 | — |
| ASM-T13 | craft schema 迁移框架 | TODO | P1 | — |
| ASM-T14 | 对称组编辑 | TODO | P1 | — |
| ASM-T16 | 统计与飞行一致性 | TODO | P0 | — |

### [05_PhysicsSimulation](Modules/05_PhysicsSimulation/TASKS.md) · 9 条

| 编号 | 原任务 | 状态 | 原优先级 | 复核说明 |
|---|---|---|---|---|
| SIM-T12 | n-body 可选求解器 | TODO | P2 | — |
| SIM-T13 | 固定步长/可重放 manual | TODO | P2 | 已有固定子步，缺确定性回放验收。 |
| SIM-T14 | 分离/对接约束 | TODO | P1 | 已有多端口对接，补物理约束与守恒。 |
| SIM-T15 | 热模型分层/烧蚀 | TODO | P2 | — |
| SIM-T16 | 气动跨音速/激波 | TODO | P2 | — |
| SIM-T17 | 自动转移闭环修正 | TODO | P1 | 默认星系已通过，重点检查长窗口。 |
| SIM-T18 | 碰撞/接触回归 | TODO | P1 | 已有着陆回归，补极端地形和多体接触。 |
| SIM-T21 | 整箭力矩操控 P2：摆角/CMG/RCS 真实权限 | TODO | P1 | — |
| SIM-T22 | 整箭力矩操控 P3：调参/基线重录 | TODO | P2 | — |

### [06_ResourceSystem](Modules/06_ResourceSystem/TASKS.md) · 9 条

| 编号 | 原任务 | 状态 | 原优先级 | 复核说明 |
|---|---|---|---|---|
| RES-T07 | `FCosmResourceType` + 注册表 | TODO | P0 | — |
| RES-T08 | `FCosmResourceContainer` | TODO | P0 | — |
| RES-T09 | 飞船容器化（替代裸 `StageFuelKg`） | TODO | P0 | — |
| RES-T10 | 电力容器/太阳能/消耗 | TODO | P1 | 已有电网，剩统一容器和接口。 |
| RES-T11 | RCS 资源/姿态 | TODO | P1 | 已有推进、平移和消耗，补专用资源与姿态分配。 |
| RES-T13 | 资源存档 | TODO | P1 | — |
| RES-T14 | 资源 UI | DOING | P1 | — |
| RES-T15 | ISRU/转换 | TODO | P2 | — |
| RES-T16 | 飞船↔殖民地传输 | TODO | P2 | 区分现有飞船间调拨及殖民地货运。 |

### [07_FlightControl](Modules/07_FlightControl/TASKS.md) · 7 条

| 编号 | 原任务 | 状态 | 原优先级 | 复核说明 |
|---|---|---|---|---|
| FLT-T10 | 拆分 `ACosmPlayerController` | TODO | P1 | Phase 1 已完成，按共享世界调整后续范围。 |
| FLT-T11 | Enhanced Input 迁移 | TODO | P1 | — |
| FLT-T12 | 控制权仲裁 | TODO | P1 | 复用已有信号与驾驶权限。 |
| FLT-T13 | 自动驾驶 API | TODO | P1 | — |
| FLT-T14 | SAS 自动化测试 | TODO | P0 | 已有姿态测试，补整船执行机构验收。 |
| FLT-T15 | 地图状态恢复测试 | TODO | P1 | 已有 SwarmMapRoundTrip 等，核对后关闭。 |
| FLT-T17 | 相机 PQS 采样优化 | TODO | P2 | — |

### [08_AgentEvaluation](Modules/08_AgentEvaluation/TASKS.md) · 18 条

| 编号 | 原任务 | 状态 | 原优先级 | 复核说明 |
|---|---|---|---|---|
| AGT-T03 | 创建 `Plugins/CosmAgent` | TODO | — | — |
| AGT-T04 | `FCosmObservation` schema | TODO | — | — |
| AGT-T05 | `FCosmAction` schema | TODO | — | — |
| AGT-T06 | `UCosmAgentEnv::Reset/Step` | TODO | — | — |
| AGT-T07 | Headless runner | TODO | — | — |
| AGT-T08 | 固定步长 | TODO | — | — |
| AGT-T09 | `orbit_insertion` 任务 | TODO | — | — |
| AGT-T10 | `land_site` 任务 | TODO | — | — |
| AGT-T11 | `transfer_to_moon` 任务 | TODO | — | — |
| AGT-T12 | 任务注册表 | TODO | — | — |
| AGT-T13 | 评分系统 | TODO | — | — |
| AGT-T14 | 回放记录/重放 | TODO | — | — |
| AGT-T15 | Python 桥 | TODO | — | — |
| AGT-T16 | 观测/动作兼容层 | TODO | — | — |
| AGT-T17 | 多环境并行 | TODO | — | — |
| AGT-T18 | 课程/难度分级 | TODO | — | — |
| AGT-T19 | 可视化回放 | TODO | — | — |
| AGT-T20 | 排行榜/服务 | TODO | — | — |

### [09_SignalSystem](Modules/09_SignalSystem/TASKS.md) · 2 条

| 编号 | 原任务 | 状态 | 原优先级 | 复核说明 |
|---|---|---|---|---|
| SIG-T13 | 链路调度/带宽争用 | TODO | — | — |
| SIG-T14 | 存档 | TODO | — | — |

## 四、零件增量明细

按内置目录与目标清单比对，48 件基础件，计划增加 31 件，目标 79 件。统计不包括玩家 Mod。

- W1 结构和动力，21 件。`probe_mini`、`pod_mk3`、`tank_tiny`、`tank_m_short`、`tank_m_long`、`tank_l_short`、`engine_mite`、`engine_vac_m`、`engine_heavy`、`engine_vac_xl`、`nose_cone_s`、`nose_cone_xl`、`adapter_s`、`adapter_l`、`decoupler_tiny`、`decoupler_xl`、`fairing_xl`、`radial_decoupler`、`fin_large`、`docking_l`、`rcs_thruster_l`。

- W2 回收和防热，8 件。`heat_shield_s`、`heat_shield_m`、`heat_shield_xl`、`parachute_s`、`parachute_l`、`parachute_xl`、`landing_leg_m`、`landing_leg_xl`。

- W3 电源，2 件。`battery_l`、`solar_l`。
