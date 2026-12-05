# 阶段 0 游戏行为基线

基线为 `v0.2.0`（`9abea45`）。行为验收通过现有游戏入口执行。模块演进见 [重构前后架构](../Docs/TARGET_ARCHITECTURE.md)。

## 运行

```powershell
.\Scripts\Build\Build.cmd
.\Scripts\Test\RunTests.cmd
.\Scripts\Test\RunTests.cmd -Game -TestFilter CosmFoundry.Baseline
.\Scripts\Test\RunTests.cmd -Game -TestFilter CosmFoundry.Flight
.\Scripts\Test\RunTests.cmd -Game -TestFilter CosmFoundry.Persistence.SaveSurfaceFlight -Surface -RoundTripSlot SurfaceFlight
.\Scripts\Test\RunTests.cmd -Game -TestFilter CosmFoundry.Persistence.ResumeSurfaceFlight -LoadSlot SurfaceFlight
.\Scripts\Test\RunTests.cmd -RenderedGame -TestFilter CosmFoundry.Rendered.MapVesselMenu
.\Scripts\Test\RunAutoTransferSmoke.cmd
```

无渲染用例在 Win64 的 `-game -nullrhi` 世界中运行，使用固定随机种子和 60 Hz 步长。各用例重新进入 `Entry`，等待游戏模式和飞船就绪后初始化场景。等待以墙钟计时，超时时记录具体步骤。游戏报告写入 `Saved/TestReports/Gameplay/`，日志写入 `Saved/Logs/GameplayTests-latest.log`。

`-RenderedGame` 在支持游戏渲染且系统可识别鼠标的 Win64 主机上以 1280×720 离屏运行。地图用例用视口中的模拟指针命中飞船标记，走现有的点击处理和 Slate 菜单。报告写入 `Saved/TestReports/RenderedGameplay/`，日志写入 `Saved/Logs/RenderedGameplayTests-latest.log`。

## 回归场景

部分基线用例通过 QA 入口设置初始工况，执行和观察发生在实际游戏世界中。`MapVesselMenu` 属于渲染组。自动转移、后台转移和连续飞行属于 `CosmFoundry.Flight`，地表保存和重启续飞属于 `CosmFoundry.Persistence`，其余表中用例属于 `CosmFoundry.Baseline`。

| 用例 | 入口与准备 | 验收结果 |
| --- | --- | --- |
| `AssemblyLaunch` | 进入 VAB 发射默认装配，按 `W` 起飞并分离第一级，然后在同一艘船上准备近轨道上升状态。 | 新船的装配与 VAB 一致，实际耗油并抬升至少 5 m。分级后保留上面级燃料，可由手动飞行切入 Foundry-1 稳定轨道。 |
| `FiniteNodeBurn` | 在 Foundry-1 的 200 km 停泊轨道创建顺行 20 m/s 节点。夹具初始化到点火窗口附近，然后走 `EXEC`。 | 在节点仍有效时观测到推力和耗油，随后节点完成清理，油门保持切断至少 0.25 宇宙秒。 |
| `CancelNodeBurn` | 同样的点火准备，观测到推力和耗油后执行 `CosmNodeClear`。 | 清理节点，油门切断并持续保持。 |
| `ManualNodeBurn` | 用 `CosmNodeManualBurn` 开始同样的节点引导，等待超过点火时刻后按 `W`。 | 等待期间油门与燃料量保持。玩家给油后有耗油，节点完成时切断油门。 |
| `MapAndVesselSwitch` | 两艘独立飞船。开关地图后通过 `CosmNextVessel` 换船。 | 开图暂停自动重定位，关图恢复原船及重定位。换船使占有和原点焦点都转到目标船，并清除对该船的导航目标。 |
| `SeparateVesselPlans` | 两艘飞船分别建立 20 m/s 和 10 m/s 节点。在第二艘船上清理节点，再切回第一艘。 | 第二艘船的计划清理后，第一艘船保留自己的节点与目标速度增量。 |
| `MapVesselMenu` | 在渲染视口内命中另一艘船的地图标记，触发选船菜单和 `SWITCH CONTROL`。 | 菜单返回飞行视图，接管所选飞船并转移原点焦点，恢复重定位并清除对该船的导航目标。 |
| `LandingAndEva` | 在赤道基地发射台上方释放飞船，拉近到第一人称并等待 PQS 接触。通过 `E` 出舱，步行和跳跃后用 `F` 登船，再重复出舱和登船。 | 产生 Foundry-1 着陆记录。玩家与原船、另一艘飞船留在同一世界。出舱时恢复原船网格并朝向船体，步行高度与 PQS 采样一致。登船恢复飞船控制和原点焦点，销毁舱外角色。 |
| `ColonyPlacement` | 给建造管理器传入固定位置，分别提供陡坡与平地的命中法线。建筑定义含 0.5 秒施工、每秒产 2 电力及耗 0.25 水。 | 拒绝陡坡放置，平地放置一个建筑。建成后两个速率与定义一致，建筑在星历推进后仍对齐原天体上的锚点。 |
| `LegacySaveRestore` | 从固定的 schema 1/2 样本分别复制到临时测试槽，使用现有存档子系统加载。 | schema 1 恢复 1234.5 s 的宇宙时刻、单船 rails 状态与 137 kg 燃料。schema 2 重建两艘船，正确接管 83 kg 燃料的三件部件飞船，另一艘保有 41 kg 燃料。 |
| `EphemerisAndRebase` | 在宇宙历元读取原版星系，将焦点船分别移到原点两侧，触发两次 UE 世界原点重定位。 | 校验 7 个天体的父子关系、母星球的历元状态及场景位置。重定位前后同一点的宇宙坐标和离基准半径的高度允许 0.02 m 舍入差。 |
| `LegacyCraft` | 把固定的 schema 1 两级飞船配方复制到临时槽，通过 VAB 载入后再次保存。 | 原样写出零件 ID、挂载关系、分级、对称配置与变换，旋转允许 0.0001° 的序列化误差。 |
| `SoiContinuity` | 将飞船置于 Dustmoon 的 SOI 边缘外 15 m，关油门，在 1× 时间下自然进入月球参考系。 | 以恒星惯性系比较相邻步。位置与线性外推相差小于 0.6 m，绝对速度每步变化小于 0.15 m/s。用例等到飞船实际重锚到月球。 |
| `CrossWorldFlight` | 置飞船于 Foundry-1 的 25 km 基准高度并赋予水平速度，执行 `CosmEntry`。等待地表火箭落地，再用高度夹具触发正常的 100 km 升空交接。 | 两次实际换世界。核对飞船 GUID、天体参考系、位置、速度、姿态、第 1 级和 121 kg 燃料。 |
| `Schema3WorldRestore` | 以原版生成零件的飞船与已完工建筑保存世界，改变当前状态，再读回正常档和引用无效零件的存档。 | 正常读档恢复时钟、飞船、燃料、建筑及 GUID。无效存档保留当前世界与磁盘文件。 |
| `AutoTransferToDustmoon` | 使用原版启动时的 Foundry-1 停泊轨道和 `CosmAutoTransfer`，运行完整转移。 | 通过实际有限点火和捕获进入 Dustmoon 的束缚轨道，近月点在表面上方，远月点在 SOI 内。 |
| `BackgroundTransferAfterSwitch` | 原船离轨点火期间，用 `CosmNextVessel` 接管另一艘停泊船。 | 原船在无人操控的情况下消耗燃料并完成 Dustmoon 捕获。第二艘船保持占有、停泊轨道和燃料。 |
| `PadToDustmoon` | 从 VAB 发射原版三级火箭，使用 SAS、油门和正常分级飞出大气，再由实际达到的停泊轨道启动自动转移。 | 从发射台到捕获使用同一艘飞船。逐步核对上升的位置和速度连续性，以及分级、耗油、入轨和最终的 Dustmoon 束缚轨道。 |
| `SaveSurfaceFlight` / `ResumeSurfaceFlight` | 首个进程启动独立地表火箭、改变俯仰并在持续给油时存档。第二个进程从普通启动路径用 `-CosmLoadSlot` 读档。 | 加载原着陆点和同一枚火箭，核对控制、分级、俯仰、油门、燃料及首批模拟步的位姿与速度。火箭继续爬升并耗油。 |

世界存档样本位于 [`Fixtures/Stage0`](Fixtures/Stage0)。两份样本都由 `v0.2.0` 的 `UCosmSaveGame` 结构和 UE 序列化器生成。schema 1 样本使用单船兼容字段，schema 2 样本使用多船字段。测试读取固定字节，使用独立槽名并在读回后清理测试槽。格式背景见 [存档与飞船配方](../Docs/SAVE_AND_CRAFT_FORMATS.md)。

## 本地 Mod 与 Win64 成品验收

用 Development 包从新建的用户数据目录执行。先启用 [本地样包](Fixtures/Mods/example.flightpack)，从 VAB 发射并保存，在新的进程中读回同一艘船。最后再次重启，只移走包，验证缺包提示与世界、存档内容保持一致。

```powershell
.\Scripts\Build\Package.cmd -ArchiveDir .\Saved\Package\Refactored
.\Scripts\Test\RunPackagedChecks.ps1 -PackageArchive .\Saved\Package\Refactored
```

附加 `-BaselineArchive` 指向同一引擎和缓存构建的 `v0.2.0` Development 包时，脚本在同一个默认启动视角以 1280×720 离屏渲染。每包采集 600 帧，丢弃起始 120 帧，比较帧时间中位数、P95、`Entry` 加载时间和星球缓存读入时长。日志、JSON 和性能 CSV 写入 `Saved/TestReports/Packaged-*/`。

画面、地形缝及人工操作步骤见 [手工验收清单](ManualChecks.md)。
