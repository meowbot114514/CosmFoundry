# CosmFoundry 开发与修改总表 · 更新至 2026-12-15

**当前入口**　[进度、审查发现和验收步骤](Verification/PROGRESS_2026-12-15.md) · [九个模块](Modules/README.md)

工作树 `C:\Users\meowb\.codex\worktrees\pr5-current-dev\CosmFoundry`，分支 `s0/correctness-20261213-042954`，审查版本 `291de16`。交接快照 `5383729` 已包含此前未提交的 PQS 工作。后续 20 个提交已在本地保存，GitHub main 为 `5330ec0`。

## 当前优先级

| 顺序 | 下一项工作 | 验收方式 |
|---|---|---|
| P1 · S3b | **已定位并修复零权限**：默认飞船部件没有摆角/反作用轮；补齐后严格着陆 5/5 | 剩余：反作用轮按船体惯量定级（S3c），再翻 `cosm.ActuatorAuthority=1` 并重录基线 |
| P1 · S8b | 补自转周期和倾角注册，明确赤道惯性与固连坐标 | 真实星系开关对照、旧档与卫星捕获 |
| P2 · S8c / S2 | 明确 B 档缩放范围，检查完整惯量与姿态控制 | 分层验证天体参数，偏心装配与对接后实测姿态响应 |
| P2 · S4–S7 | 连接图、断裂载荷、分段开伞、烧蚀、正式模型、容器化 | 四台参考箭实飞，逐船验证资源与分离守恒 |
| 发布前 | Win64 成品包、干净安装、CI 与 Git 元数据 | 保存实际构建、运行和重启证据 |

星历缓存键与太阳测试误报已修复。视觉与物理定义拆分、完整惯量、径向分离及动量守恒已实现。W1–W3 共 31 件已入目录，现有 79 件。已支持 F6 开伞、F9 抛整流罩、资源快照和新船满电。旧部件调参与解析轨道分级测试已完成。

最新已有日志为编辑器 **149/149**、默认玩法与飞行 **50/50**、渲染复测 **4/4**。严格模式、自转和 B 档仍为实验配置。九个模块有 **77 条未关闭标签**（66 TODO、11 DOING）。原表中的 PART-T12、PART-T20、RES-T07 已关闭。

---

## 历史资料 · 2026-12-13

下文保留交接时的版本、命令、任务编号与后续分阶段记录。旧分支、80 条待办、31 件待新增和早期测试数字仅作历史对照，执行顺序以上方复核为准。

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
