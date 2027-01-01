# 阶段性收尾：分级重建、共转面摩擦与多发动机尾焰整合（2027-01-01）

承接 [PQS 地形碰撞与历史工作树核对](PQS_INTEGRATION_2027-01-01.md)。主工作树 `CosmFoundry-DocsMain`，基线提交 `14d4eff` 加本地未提交改动（未提交、未推送）。未改动存档格式、部件编号或旧数值；来源工作树 `contact-1226` 只读未动。

## 1. 分级重建（contact-1226 → 主线）

- `AVessel::InputStage`（`CosmVesselActor.cpp`）：
  - 分离环只释放拓扑子树时，把留在母船一侧的同级部件提升到 `CurrentStage + 1` 的私有定义 `RetainedDefinition`，再整船重建；不再因 `CurrentStage++` 静默丢失同级部件、模块、碰撞体和推进剂。
  - 子船燃料按当前级充填率 × 子船容量（部分释放）或整级现有燃料（整级释放）；剩余燃料并入下一级（`NextStageFuelKg`），母船重建后写回当前级并夹到容量；子船写燃料后刷新 `UpdatePhysicsMass()`。
  - 分离前 `ExitChaosSurface()`（若处于近地 Chaos 刚体）；提交前清空逐步力/推力/万向节/RCS 缓存并 `WakeForRigidBodyCollision()`；重建后刷新 `LastActuatorAuthority`；子船继承 `bStrutsEnabled`；子船在参考原点重定心后共享母船地形基准接触采样并刷新自身执行机构权限。
  - 多分离环（同一级 `DecouplerCount != 1`）按整级列表释放，不用单环半空间裁剪其他环（`CosmVesselAssembler.cpp::FindStageDecouplerLink`）。
- `AVessel::GetPartMassKg` 只统计 `Stage >= CurrentStage` 的在船硬件（已抛级返回 0）。
- `AVessel::RecenterReferenceOriginToCenterOfMass` 在参考原点移到湿质心后重建 `StructureGraph` / `RcsJets` / 接头损伤拓扑，接头位置与 RCS 力臂与新坐标系一致。
- `CosmVesselAssembler::ComputeLowestPartBottomM` 对旋转过的代理盒按投影半尺寸求最低点（凸包部件保留 `HullSupportM`）。
- 新增 `CosmFoundry.Part.StageRebuild`（`CosmStagingTest.cpp`）：外接副箱与下级贮箱同级，单环分离后母船保留副箱并把它并入新级、燃料 300 kg / 子船 50 kg、总燃料与总质量守恒、湿质心 2680/740 m、子船惯量 600+220/6 kg·m²、关节坐标重定心；同时保留多环整级释放断言。

## 2. 共转面摩擦（contact-1226 → 主线）

- 新增私有头 `Plugins/CosmVessel/Source/CosmVessel/Private/CosmSurfaceContact.h`：`VelocityAtOffset`、`GroundPair`（地形/甲板干接触材质）、`FSupport`、`SolveFriction`（6 次迭代投影累计冲量，静态/滑动库仑上限，3 点以上共面支撑时约束俯仰/滚转只保留偏航，含角向响应）。
- `AVessel::TickChaosSurface`（`CosmVesselActor.cpp`）接触探针由射线改为实际朝向代理盒 sweep（`ECC_WorldStatic`、检查物理碰撞与响应、法线朝上）；发射甲板按 `CosmLaunchDeck` 标签取甲板顶法线；以自由加速度在支撑点间估算持续法向载荷，调用 `SolveFriction` 后经 `AddForceAtWorldCm` 施加切向力，并把“法向载荷 + 切向力”写入力台账；移除旧的线性减速度摩擦与角速度阻尼块。
- `CosmVabHangar.cpp` 发射台 `LaunchPad` 增加 `CosmLaunchDeck` 标签，甲板与地形使用不同干接触摩擦/恢复参数。
- 新增 `CosmFoundry.Contact.MovingSurface`（`CosmContactSolverTest.cpp`）：旋转面速度换算与退出逆变换、旋转代理盒有符号间隙、静摩擦不反向、滑动冲量 `mu_d N dt`、纯滚动零摩擦、纯自旋恢复力矩、斜面切向、卸载无摩擦、四点支撑抑制姿态修正漂移但保留偏航阻力。

## 3. 多发动机尾焰（contact-1226 → 主线）

- `CosmRocketFx`（CosmCore）改为 `FExhaust` + `FEnginePlumes`：两层共享实例化锥体批次（外层/内层）加单个点光源，实例数量与发动机数量无关；`Update/Reset` 按实际推力与额定推力缩放长度/宽度并按喷口出口定位。
- `CosmVesselAssembler::BuildPartVisuals` 增加可选 `TMap<int32, FEngineVisual>* OutEngineVisuals`（结构：`Component + InstanceIndex`），小船单件与 256 件以上批处理实例都记录发动机可视化映射。
- `AVessel` 以 `EnginePlumes` / `EngineMeshByPart` / `EngineExhausts` 取代单个 `FEnginePlume`（原固定 `(0,0,-1250)` 尾焰）：
  - `UpdateEngineVisuals(double TimeSec)`：当前级万向节发动机按 `GetEngineNozzleDirectionLocal` 转动喷管；推力阶段按 `ForceLedger` 的 Engine 行生成尾焰，轴跟随真实摆角力向量，出口从 `Nozzle` socket 或网格/子细节包围盒最低点求取；批处理实例按实例姿态定位；飞机整体喷口跳过，保留原有飞机尾焰视觉。
  - 油门归零/停机、分级/重建、对接、深空质点模式及销毁时清空实例批次。
- 新增 `CosmFoundry.Vessel.EngineBatch`（编辑器）与 `CosmFoundry.Flight.EnginePlumes`（玩法）。玩法用例按主线闭环摆角适配：持续压杆 + 25% 油门下喷口峰值约 0.5°（0.009 rad），不再达到 contact-1226 开环 5° 的 0.01 rad 门限，故触发门限改为 0.005 rad；仍逐行断言喷口轴与 `-Row.ForceLocalN` 一致、尾焰根点贴合渲染喷口、分级与收油门后批次归零。

## 4. 构建与测试

| 项 | 结果 | 日志 |
|---|---|---|
| 构建（分级+摩擦） | Succeeded；`CosmVesselActor.cpp` / `CosmVesselAssembler.cpp` / 测试增量 | `Build-CosmFoundryEditor-Development-20270101-164212.log`、`-164553.log`、`-164736.log` |
| 构建（尾焰，公开头 + 新用例） | Succeeded 401.49 s，UBT 已识别新文件 `CosmEnginePlumeTests.cpp` | `Build-CosmFoundryEditor-Development-20270101-165059.log`、`-170113.log`、`-170405.log`、`-170604.log` |
| 定向编辑器：Part | 43/43 PASS（含新增 `Part.StageRebuild`） | `Tests-20270101-164238.log` |
| 定向编辑器：Contact + StageRebuild | 12/12 PASS（含新增 `Contact.MovingSurface`） | `Tests-20270101-164746.log` |
| 定向编辑器：EngineBatch | 1/1 PASS | `Tests-20270101-165747.log` |
| 全量编辑器 `CosmFoundry` | **331/331 PASS**（前一轮 328 + 3 项新用例） | `Tests-20270101-170643.log` |
| 玩法：信号 3 项 + `CareerFirstFlight` | **4/4 PASS** | `GameplayTests-20270101-170752.log` |
| 玩法：`Flight.EnginePlumes` | **1/1 PASS** | `GameplayTests-20270101-170613.log` |
| 玩法：`Baseline.AssemblyLaunch`、`Baseline.LandingAndEva`、`Flight.VectorEngineWheel` | **3/3 PASS** | `GameplayTests-20270101-170835.log` |
| 玩法：`Flight.PadToDustmoon` | **Fail（既有自动转移缺口）**：上升、分级、入轨正常（`stage=1`、出发节点 dV 1525 m/s 已执行）；随后 `CosmAutoDiag phase=2 step=0/1 nodeValid=0 burnActive=0 status=COAST x1000` 滑行至 `t≈144k s` 仍未到达 Dustmoon 轨道后超时 | 同上 |

抓取过程失败日志：`Tests-20270101-164002.log`（首次 `StageRebuild` 暴露 `FindStageDecouplerLink` 多环与接触偏移顺序，已修复）、`GameplayTests-20270101-165818.log`（`EnginePlumes` 原 0.01 rad 门限与主线闭环摆角不匹配，已适配）。

## 5. 已知边界与未完成

- `PadToDustmoon` 失败发生在自动转移的滑行/到达阶段，与本轮改动的接触/分级/视觉无直接路径；上升段与分级已验证正常。该项在 `Docs/PENDING_WORK.md` 中已有 W7/W8 自动转移与基线数值待重录记录，本轮未修改导航/自动转移代码。**2027-01-02 后续**：该超时已定位为旧式转移点火按惯性速度变化计量导致提前截止，修复后 `PadToDustmoon` 已通过，见 [自动转移有限点火修复](AUTO_TRANSFER_FINITE_BURN_FIX_2027-01-02.md)。
- 本轮未重跑：渲染组（`CosmFoundry.Rendered.*`）、Win64 打包启动与资源加载、D01 全量 10 项、旧档跨场景迁移、十项性能场景。
- 其余历史工作树（`fairing-kit-1225`、`map-orbits`、`planet-art-1225`、`PR1-ReviewQA`、`review-pr4`、`pc-phase1-qa`、`CosmFoundry`）按 [PQS 核对](PQS_INTEGRATION_2027-01-01.md) 已确认由主线后续实现覆盖，本轮未再合入。
- 所有改动留在工作树，未提交、未推送。
