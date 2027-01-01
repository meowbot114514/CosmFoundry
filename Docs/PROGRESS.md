# CosmFoundry 阶段进度与收尾清单

2027-01-02 核对并推送 Windows 主工作树 `CosmFoundry-DocsMain`。**当前处于集成验收前。** 本地和远端 main 已同步（2027-01-01/02 集成提交 `f7c283e` 及两个等效分支归并提交；其后仅文档提交）。历史核对基线为 `14d4eff`；本页“工作树与合入范围”的计数保留该基线核对时的快照。远端分支已与本地同步；下载包及渲染/打包验收不能据此视为已具备相同功能。

## 2027-01-02 接管复测

[最新同版验收](Verification/INTEGRATION_HANDOFF_2027-01-01.md)通过编辑器 331/331、玩法专项 58/58，包含着陆、分级、发射库存、尾焰与 D01 对接。**2027-01-02 后续修复**：`PadToDustmoon`、`BackgroundTransferAfterSwitch`、`InterplanetaryWindow` 通过（[自动转移有限点火修复](Verification/AUTO_TRANSFER_FINITE_BURN_FIX_2027-01-02.md)）；D01 上面级核对后改用 Vesta，双发射锁定余量 3,790.82 kg（[D01 燃料与部件核对](Verification/D01_FUEL_AND_PART_AUDIT_2027-01-02.md)）。**仍需处理** D01 外段接近仍以 RCS 为主；有画面、性能与打包验收未做。

## 九个模块

表中“已接入”指工作区有实现。测试范围见下方记录。旧里程碑的完成率采用不同分母，不汇总为项目百分比。

| 模块与记录 | 已有能力 | 下次验收 |
|---|---|---|
| [01 核心框架](Modules/01_CoreFramework/STATUS.md) | 世界存档 schema 7，兼容读取 1–6。浮动原点、变速与多船状态已有回归记录。 [依据](SAVE_AND_CRAFT_FORMATS.md) | 用旧档跨场景验证船只、站点和运输任务恢复。 |
| [02 星球与地形](Modules/02_PlanetTerrain/STATUS.md) | PQS 地形、Planet Painter 导入、生态水文场与按星球种子选样的植被已接入。 [依据](Verification/ECOLOGY_HYDROLOGY_FIELD_2026-12-30.md) | 复查跨种子植被分布和旋转地表着陆。 |
| [03 部件](Modules/03_PartSystem/STATUS.md) | F-35A 与 F/A-18D 已有目录、气动和部件测试。模型检查覆盖 85 个 GLB 部件。 [依据](Verification/FA18D_AIRCRAFT_2026-12-31.md) | 逐项核对新资产依赖、凸包轮廓、活动面和打包加载。 |
| [04 机库与装配](Modules/04_AssemblySystem/STATUS.md) | 三列模型预览、节点吸附、自由拖移、整流罩绘制和相机操作已有实现。 [依据](Verification/VAB_EDITOR_REFINEMENT_2026-12-31.md) | 复查分级后重建、发动机显示和首次打开机库的停顿。 |
| [05 物理模拟](Modules/05_PhysicsSimulation/STATUS.md) | 轨道传播、局部来流、热传导与烧蚀已接入。F/A-18D 高迎角失速和力矩记录有专项回归。 [依据](Verification/FA18D_REAL_AERO_OPTIMIZATION_2026-12-31.md) | 近地接管、四腿支撑、甲板稳定和再起飞已过无渲染回归，待多帧率实机复验。 |
| [06 资源与殖民地](Modules/06_ResourceSystem/STATUS.md) | 推进剂、电量、RCS 消耗、对接调拨、殖民地生产与工业生涯已接入。 [依据](Career.md) | 地月工业全流程需贯通存读档、本地制造、再次发射和成品验收。 |
| [07 飞控与地图](Modules/07_FlightControl/STATUS.md) | 地图交互、SAS/RCS、机动和 D01 连续交会已接入。三种起点均有自动对接记录。 [依据](Verification/D01_CONTINUOUS_2027-01-01.md) | 在同一构建中验证有画面对接、手动接管和低余量退出。 |
| [08 智能体与评测](Modules/08_AgentEvaluation/STATUS.md) | 处于规划阶段。现有任务脚本、自动化测试和遥测可复用。 [依据](Modules/08_AgentEvaluation/REQUIREMENTS.md) | 独立观测、动作、评分与回放接口仍待实现。 |
| [09 通信](Modules/09_SignalSystem/STATUS.md) | 第 4 轮已接入逐流调度、站点供电预算、解析天气和可选链路模型，配置随存档恢复。 [依据](Verification/SIGNAL_SYSTEM_PHASE4_2027-01-01.md) | 生涯仅一条活动下行流。站点未逐秒扣电，旧雷达站注册表未重建。 |

## 专项结论

- **飞行与对接**　[轨道地图](Design/MAP_INTERACTION.md)沿用 HUD、浮窗和原轨道配色。[D01](Verification/D01_CONTINUOUS_2027-01-01.md) 的 75 m、约 18.1 km 和双地面发射三条测试均覆盖接近、锁定、保持 30 秒、调拨 100 kg、释放并退至 20 m。双发射用预设窗口；上面级由 Forge 换为 Vesta 后追踪船锁定余量为 3,790.82 kg（此前 Forge 批次为 412.42 kg 与 7.33 kg）。菜单 27、28 只对应近距与双轨练习，自动锁定后由玩家继续操作。
- **气动、热与美术**　[跨声速参考](Verification/SUPERSONIC_AERO_REFERENCE_AND_VALIDATION_2026-12-31.md)、[整机几何与 SU2](Verification/FA18D_GEOMETRY_AND_SU2_2026-12-31.md)用于离线核对。[船体热模型](Design/VESSEL_HEAT.md)覆盖表层、内部和烧蚀。[超音速展示](Design/MACH_FLIGHT.md)提供五次通场和逐部件受力、质量与质心诊断。模型扫描通过不能证明每处凸包都贴合可见表面。
- **星球与时间**　[主星导入](Verification/PLANET_PAINTER_IMPORT_AND_NEW_HOME_2026-12-31.md)、[原点精度](Verification/ORIGIN_DOUBLE_AND_FLOAT_AUDIT_2026-12-29.md)与[变速](Verification/TIME_WARP_PRECISION_AND_AUTO_RATE_2026-12-30.md)有独立记录。验收需同时检查近地植被、落地和高倍率下的资源结算。
- **性能**　[专项场景](Performance/SPECIAL_SCENARIOS.md)旧基线 10 项共 28,456 帧，后续地形调整只复测其中 3 项。地图缩放时 LOD 使图元 P95 降低 93.3%，整帧 P95 仅下降 0.7%。机库预览复用使切换 P95 从 503.32 降至 18.62 ms，进程峰值增加 379 MiB。下一轮优先测 500 部件发射、机库冷启动和内存峰值。

## 验证记录

[接管与玩法回归](Verification/INTEGRATION_HANDOFF_2027-01-01.md)记录后续主工作树的实测与修复。

以下来自既有本地日志。各轮工程目录、时间和渲染模式不同，不能相加或作为同一候选构建的全量结果。日志默认在 `Saved/Logs/`，可移植说明见各模块链接。

| 批次 | 结果和覆盖范围 | 日志 |
|---|---|---|
| 01-01 编辑器 NullRHI | 326/326，含 Signal 17、Vessel 57、Part 42、Colony 31。模型扫描 85 个 GLB 部件，其中 24 个多形状或凸包部件，0 项失败 | `Tests-20270101-125701.log` |
| 01-01 收尾编辑器 NullRHI | **331/331**（新增 `Part.StageRebuild`、`Contact.MovingSurface`、`Vessel.EngineBatch`；含 PQS 碰撞就绪测试） | `Tests-20270101-170643.log` |
| 01-01 收尾玩法回归 | 信号 3/3 + 生涯首飞 1/1；`Flight.EnginePlumes` 1/1；`AssemblyLaunch`、`LandingAndEva`、`VectorEngineWheel` 3/3。`Flight.PadToDustmoon` 当时在自动转移滑行阶段超时 | `GameplayTests-20270101-170752.log`、`-170613.log`、`-170835.log` |
| 01-02 自动转移修复 | `PadToDustmoon` 1/1 PASS（出发/中途修正/捕获各次点火按发动机 Δv 完成）；`BackgroundTransferAfterSwitch`、`InterplanetaryWindow`（恒星 SOI 保持在轨）、`AutoTransferToDustmoon`、`ReturnFromDustmoon` 均 PASS | `GameplayTests-20270102-013123.log`、`-014457.log`、`-015114.log`、`-013345.log` |
| 01-02 D01 部件核对 | 上面级 Forge→Vesta：`D01DockCraft` 1/1、`VesselApproach.D01` 1/1、`ContinuousD01` 3/3（锁定 3,790.82 / 4,940.62 / 3,005.65 kg） | `GameplayTests-20270102-012421.log`、`-012516.log`、`-012845.log` |
| 01-02 编辑器（修复后） | **331/331 PASS** | `Tests-20270102-015156.log` |
| 01-02 信号与生涯回归 | 信号 3/3 + 生涯首飞 1/1 PASS | `GameplayTests-20270102-014835.log` |
| 01-01 对接玩法 | 10/10，含 3 个连续流程、目标丢失和锁定保护 | `Saved/TestReports/Docking/GameplayTests-20270101-124506.log` |
| 01-01 通信与生涯 | 遥控权限、地面供电、网络持久化 3/3，生涯首飞 1/1。此前失败的 PointingAndSolar 已在编辑器全量中通过 | `GameplayTests-20270101-125809.log`、`GameplayTests-20270101-125842.log` |
| 12-31 飞机玩法 | F/A-18D 失速、稳定性、系统，F-35A 发射与超音速，机库发射共 6/6。FA18DSystems 渲染复测曾因内存不足中断 | `GameplayTests-20261231-225036.log` |
| 12-31 超音速画面 | 1 个渲染用例内完成 5 次通场 | `Saved/TestReports/MachFlight/RenderedGameplayTests-20261231-124846.log` |

## 工作树与合入范围

**首轮核对已完成。** [PQS 与接触分支核对](Verification/PQS_INTEGRATION_2027-01-01.md)逐项列出 11 个路径的去向及旧快照差异。主工作树已移入地形碰撞修复，沿用现有材质；第 2 轮又移入 contact-1226 的分级重建（含保留同级部件）、共转面摩擦与多发动机尾焰，见 [收尾整合验证](Verification/WRAPUP_CONTACT_STAGING_PLUME_2027-01-01.md)。以下数字为核对前的快照。

文档整理前，主工作树有 71 个已跟踪文件修改、323 个未跟踪文件，含源模型、UE 资产、工具和测试。按 `git status -suall` 逐文件统计。共核对 21 个登记工作树，另有下列 8 个带改动。按相对路径对照主工作树，内容比较时忽略 CRLF 差异。相同路径可能已有后续重写。

| 工作树 | 改动文件 | 同路径内容不同 | 主树缺路径 |
|---|---:|---:|---:|
| CosmFoundry | 41 | 27 | 0 |
| CosmFoundry-PR1-ReviewQA | 14 | 14 | 0 |
| contact-1226 | 23 | 17 | 6 |
| fairing-kit-1225 | 48 | 5 | 0 |
| map-orbits | 16 | 15 | 0 |
| pc-phase1-qa | 13 | 8 | 0 |
| planet-art-1225 | 8 | 3 | 5 |
| review-pr4 | 9 | 9 | 0 |

- `contact-1226` 涉及接触与分级交接文档、CosmSurfaceContact.h、CosmVesselEngineVisuals.cpp，以及 StageRebuild、SurfaceContact、EnginePlume 三组测试。主树已有 HasReadyCollisionNear，需按物理行为和用例逐项对照。
- `planet-art-1225` 涉及 M_SurfaceDetail.uasset、CompareSurfaceDetail.ps1、BuildDetailMaterial.py、SurfaceDetail.hlsl、compare.py。需确认材质引用与对照图后再决定保留范围。
- 本地未按提交拓扑合入的分支中，`git cherry main <分支>` 显示 feature/map-signal-display 的 1 个及 fix/pr1-review-blockers 的 55 个提交均有等效补丁。local-snapshot/pqs-19fc1fd 的历史快照未匹配，已单独比对其 52 个路径。该比较不含未提交改动。

## 建议收尾顺序

1. **P0 飞行与合入。** 已修复自动转移有限点火计量（`PadToDustmoon` 通过）、后台转移降倍率请求（`BackgroundTransferAfterSwitch` 通过）与恒星 SOI 过渡后离开 rails（`InterplanetaryWindow` 通过），并完成 D01 上面级 Vesta 换型与燃料核对；继续逐组确认其他工作树是否还有未被覆盖的改动，明确源码、原始模型、运行资产、自动化和文档清单，在干净检出中确认资源可加载。
2. **P0 同版验证。** 固定候选提交和构建，在每次测试前运行[双监视器检查](../Scripts/Test/StartTestMonitors.ps1)，确认 Aero Monitor 与 Flight Monitor 实时跟随。重跑编辑器全量、玩法、D01、通信、旧档和飞机渲染，记录版本、日志和中断。补做 Win64 包内启动与资源加载。
3. **P1 体验与性能。** 同机同设置重跑十项场景，复核帧时间、峰值内存、首开和发射尖峰。贯通生涯首飞至地月工业再发射。
4. **P2 后续开发。** 单独排期多条并发数据流下的通信模型、站点动态扣电与旧站迁移，以及智能体评测接口。

更新本页时同步[模块索引](Modules/README.md)和对应模块记录。带日期的报告保留当时环境和结果。
