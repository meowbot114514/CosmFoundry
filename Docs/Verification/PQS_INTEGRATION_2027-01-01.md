# PQS 地形与接触分支核对

> 本文保留第一轮核对结论。后续实施见[分级和尾焰](WRAPUP_CONTACT_STAGING_PLUME_2027-01-01.md)与[主工作树接管回归](INTEGRATION_HANDOFF_2027-01-01.md)。

2027-01-01 在 main 的 14d4eff 加本地开发改动上核对。未改动原工作树、存档格式、部件编号、地表高度或着色默认值。

## 本轮移入的行为

从 contact-1226 选择 CosmPlanetary 内的碰撞修复及自动化。保留主线异步采样、上传预算、可见块管理及原有场景回调。

- [碰撞上传与就绪查询](../../Plugins/CosmPlanetary/Source/CosmPlanetary/Private/CosmTerrainLODComponent.cpp)中，世界位置与星心位置都以厘米表示。旧代码对二者之差再乘 100，用速度外推位置且未回推朝向。改为按自转角速度与实际帧长，对相对星心的位置和朝向一起逆旋转。冻结自转或零时间步时不产生扫掠。
- 从体固坐标下的飞船参考点沿径向向下探测，距离受调用方 RadiusM 限制。先用本地包围盒粗筛，随后在刚体实际姿态下查询三角形。忽略仅查询、不阻挡物理刚体或未烘焙的网格。原先包围盒空角可误触发物理接管。
- [CollisionReadiness](../../Plugins/CosmPlanetary/Source/CosmPlanetary/Private/Tests/CosmPqsChunkPlacementTest.cpp)覆盖 60 和 240 Hz 的偏心点轨迹、冻结、零时间步、距离上限、斜面、空角、邻块补齐、共享边和仅查询网格。此用例检查接管条件，整船着陆仍需玩法回归。

## 11 个缺路径的去向

| 来源 | 原文件 | 处理 |
|---|---|---|
| planet-art-1225 | M_SurfaceDetail.uasset | 主线用 [CosmTerrain 资产](../../Content/CosmTerrain/M_SurfaceDetail.uasset)，默认 PBR 优先。保留现有引用，不引入第二个同名资产。 |
| planet-art-1225 | BuildDetailMaterial.py、SurfaceDetail.hlsl | [材质生成脚本](../../Scripts/Build/GenerateTerrainDetail.py)已内嵌地表着色代码，周期为 8192 m。旧版 256 m 算法留作独立试验。 |
| planet-art-1225 | CompareSurfaceDetail.ps1、compare.py | 主线已有 [SurfaceParity](../../Scripts/Test/RunSurfaceParity.ps1)、[帧分析](../../Scripts/Test/MeasureSurfaceFrames.py)和 [SurfaceAudit](../Design/PLANET_ART_ECOLOGY.md)。原脚本的开关和统计范围不同，旧数据不能直接拼接。 |
| contact-1226 | SURFACE_CONTACT_STAGING_2026-12-26.md | 保留在原工作树。该文的 239/239 和 92/92 只对应旧工程。 |
| contact-1226 | CosmSurfaceContact.h、CosmSurfaceContactTest.cpp | 待移植共转地面点摩擦。保留主线凸包分片和载荷记录，复查旋转甲板漂移及接触事件次数。 |
| contact-1226 | CosmStageRebuildTest.cpp | 待核对分离子树以外的同级贮箱、燃料分配、质心、惯量和重建后的碰撞体。 |
| contact-1226 | CosmVesselEngineVisuals.cpp、CosmEnginePlumeTests.cpp | 待将多发动机火箭尾焰和喷口定位与现有飞机喷口动画分开，验证停机、分级和批量实例。 |

对 contact-1226 的剩余源文件按 d59307e 做三方试合，冲突集中在 CosmChaosVesselBody.cpp、CosmVesselActor.cpp/.h、CosmVesselAssembler.cpp 共 18 处。试合只在 Saved 下进行。未把旧版盒体代理、飞船质量更新或喷口实现直接覆盖到主线。

### 分级的具体风险

[FindStageDecouplerLink](../../Plugins/CosmVessel/Source/CosmVessel/Private/CosmVesselAssembler.cpp)允许拓扑求出的释放子树小于整级。[InputStage](../../Plugins/CosmVessel/Source/CosmVessel/Private/CosmVesselActor.cpp)先把当前级燃料按子船容量截断后交给子船，再递增 CurrentStage。需检查留在母船一侧的同级部件是否随之从有效集合消失。此项为代码审查发现的风险，尚未在本轮构建复现。

复验样例取自旧工作树的 Part.StageRebuild。外接副箱和下级贮箱各 200 kg 容量，共装 100 kg 燃料。副箱在分离环上方，与下级同级。上一级另有 250 kg 燃料。单环分离时按充填率各分 50 kg，母船应有 300 kg 燃料，子船 50 kg。母船湿质量应为 740 kg，模板部件的分级不变。同时保留多环整级释放、无分离器和大规模残骸路径。

## 其他工作树

局部清单 `Saved/Review/worktrees-20270101.csv` 保存核对时的工作树、HEAD、状态、路径、大小和两侧 SHA-256。主工作树之外有 172 条记录，其中 63 条内容相同，98 条同路径内容不同，11 条主工作树无同名路径。文件名与哈希仅用于定位，不代表行为等价。

- CosmFoundry 和 pc-phase1-qa 的旧相机判断已演变为 UsesAnchoredCamera 与 IsSurveying 联合判断。飞船姿态输入还要保留远程控制分支。
- PR1-ReviewQA 的地表存档检查需按当前天体表与场景恢复顺序判断。主线 CosmSaveSubsystem 已检查未知、重复和无效天体。review-pr4 的已跟踪源码增量未发现主线同文件中缺失的长代码行，仍应以玩法测试为准。
- fairing-kit-1225 的预览配置与现有默认开启的 cosm.Parts.CF25 不同。map-orbits 已有轨道线、信号线与相应用例，需保留主线的地图批绘和交互路径。

## PQS 快照

19fc1fd 与 5383729 同以 fcf7284 为父提交。按快照改动的 52 个路径比较，39 个与 5383729 完全相同。其余 13 个路径涉及场景入口、玩家控制、光照、会话、测试和索引。后续基线已移除按世界 Z 轴施加的雾，改用球形大气，并将地表场景切换改为 PQS 接触。主工作树仍有全部 52 个路径。保留历史快照以供追溯，不整批回放旧场景入口。

## 复验

每次测试使用仓库入口打开或复用 Aero Monitor 与 Flight Monitor。纯编辑器世界没有受控飞船时无实时飞行数据。

```powershell
.\Scripts\Build\Build.cmd
.\Scripts\Test\RunTests.cmd
.\Scripts\Test\RunTests.cmd -Game -TestFilter CosmFoundry.Baseline+CosmFoundry.Flight.Landing
```
