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
| `DecouplerStageIsolation` | 直接运行 `CosmFoundry.Part.DecouplerStageIsolation`，或在三级船连续按两次 `Space`，观察两艘子船的部件。 | 第一次分离生成第一级子船；第二次分离只生成第二级子船，不再次克隆已抛掉的第一级硬件。 |
| `VabEditor` | 在机库把目录部件拖到船体节点，再把一个翼拖到空处；观察绿色吸附 ghost 与红色未连接件；选中已放置部件后按住拖动（不点 gizmo 轴）；点 `FIT` 吸附；拖动 `RELEASE ORDER` 中的上分离器到第一位；切换 `RADIAL` / `MIRROR X` 放置；按 `LAUNCH`。 | 拖入时 ghost 跟随鼠标，命中部件按接触点吸附到最近空闲节点；空处落件红色且不计入零件数/统计；直接拖动时部件及子树跟随鼠标，松开后连接或变红；`FIT` 后恢复连接；释放序列/阶段卡与统计随拖拽更新；镜像/径向副本位置正确；未连接件不会进入新船。 |
| `SignalRelay` | 用 `CosmSignalInfo` 查看默认船；执行 `CosmSignalRadarDemo` 在母星放置 3 个雷达站；确认飞行视图无线；按 `M` 查看地图信号线与建筑图标并缩放/旋转/点击雷达图标；按 `Q` 查看殖民地区块。 | 默认 demo 船带测试天线，显示 `Vessel_0 > DSN...`；雷达 demo 后出现 3 个实体 RadarStation、3 个殖民地/区块，运行时显示 3 个地面站；**飞行界面没有信号线**；地图显示 4 个终端、6 条链路和建筑图标，遮挡线按星球裁剪不穿透，图标贴合真实地表方向并随星球缩放，背面隐藏；点击图标打开殖民地。 |
| `SignalWarpFollow` | 雷达 demo 后按 `M` 开图，切高倍时间加速/推进时间，观察蓝线雷达节点和飞船端点。 | 雷达端点随星球轨道移动，飞船端点跟随当前飞船；信号图与连线每帧刷新，不出现固定屏幕节点或落后一整秒的连线。 |
| `SignalSatelliteStress` | 控制台 `CosmSignalSatelliteStress 10000`，等待生成；按 `M` 观察质点；`CosmPerfStats`；再执行 `CosmSignalSatelliteClear`。 | 日志 `CosmSatNet: records=10000/10000 bodies=5 deep=2000 connected≈9795 elapsed≈17ms`；记录无 Actor，带 probe/太阳能/电池/RCS/S+OPT 数据；随机高度/偏心率/倾角/RAAN/近地点/平近点角，约 20% 深空环日；飞行视图 5–50 km 用 HISM、5 km 内最多 8 个 AVessel；地图 ISM 质点 1 个 draw；直连 + 稀疏中继在后台线程构建（约 0.5 s），10k 稳定段 `CosmFrame` 平均约 230 FPS、1 s 窗口最大帧 7–11 ms。 |
| `DemoExperience` | 新进程启动 `-CosmDemoBase`，控制台 `CosmDemoExperience`；结束后关闭并重复一次。 | 自动完成雷达殖民地、区块放置 CMD/Solar、地图/SAS、120 条卫星记录与清理；`COMPLETE failures=0`，`bodies=5`；信号图为代表采样。 |
| `FiniteNodeBurn` | 在 Foundry-1 的 200 km 停泊轨道创建顺行 20 m/s 节点。夹具初始化到点火窗口附近，然后走 `EXEC`。 | 在节点仍有效时观测到推力和耗油，随后节点完成清理，油门保持切断至少 0.25 宇宙秒。 |
| `CancelNodeBurn` | 同样的点火准备，观测到推力和耗油后执行 `CosmNodeClear`。 | 清理节点，油门切断并持续保持。 |
| `ManualNodeBurn` | 用 `CosmNodeManualBurn` 开始同样的节点引导，等待超过点火时刻后按 `W`。 | 等待期间油门与燃料量保持。玩家给油后有耗油，节点完成时切断油门。 |
| `MapAndVesselSwitch` | 两艘独立飞船。开关地图后通过 `CosmNextVessel` 换船。 | 开图暂停自动重定位，关图恢复原船及重定位。换船使占有和原点焦点都转到目标船，并清除对该船的导航目标。 |
| `MapSAS` | 飞行中按 `M` 开图，按 `T` 开关 SAS、`Shift+T` 切模式，再按 `M` 返回。 | 地图内 SAS 指示灯/模式立即变化，返回飞行后仍保持；轨道上的飞船姿态按 SAS 目标旋转，而不是必须进入手动飞行才生效。 |
| `SeparateVesselPlans` | 两艘飞船分别建立 20 m/s 和 10 m/s 节点。在第二艘船上清理节点，再切回第一艘。 | 第二艘船的计划清理后，第一艘船保留自己的节点与目标速度增量。 |
| `MapVesselMenu` | 在渲染视口内命中另一艘船的地图标记，触发选船菜单和 `SWITCH CONTROL`。 | 菜单返回飞行视图，接管所选飞船并转移原点焦点，恢复重定位并清除对该船的导航目标。 |
| `LandingAndEva` | 在赤道基地发射台上方释放飞船，拉近到第一人称并等待 PQS 接触。通过 `E` 出舱，步行和跳跃后用 `F` 登船，再重复出舱和登船。 | 产生 Foundry-1 着陆记录。玩家与原船、另一艘飞船留在同一世界。出舱时恢复原船网格并朝向船体，步行高度与 PQS 采样一致。登船恢复飞船控制和原点焦点，销毁舱外角色。 |
| `ColonyPlacement` | 给建造管理器传入固定位置，分别提供陡坡与平地的命中法线。建筑定义含 0.5 秒施工、每秒产 2 电力及耗 0.25 水。 | 拒绝陡坡放置，平地放置一个建筑。建成后两个速率与定义一致，建筑在星历推进后仍对齐原天体上的锚点。 |
| `ColonyContentP3` | 在 Foundry-1 用控制台 `CosmColonyDemo 2` 建站，按 `M` 打开系统地图确认殖民地环与摘要；点击天体菜单 `OPEN COLONY VIEW` 返回该星球视图；推进时间等待相邻荒野被自动勘测；再飞到 Dustmoon 重复建站。 | 地图标签显示 `COLONY nD / nC`、勘测数和路线数；菜单能关闭地图并打开目标星球视图；新勘测地块为青色、不改变归属；两颗星球分别使用 earthlike/airless 规则集，流程无需改代码。 |
| `ColonyAnywhere` | 在轨道/飞行、独立地表、VAB 和系统地图中分别按 `Q` 打开殖民地视图；确认默认进入主基地近景；按住 look 键旋转、滚轮缩放；按 `Q` 返回 tile 视角；轻点另一个已归属区块（只选中）；点击 `AIM AT COLONY` 进入该区块近景；点击 `BACK TO TILES`；在左侧 `PLANETS` 列表连续切换主星→月球→主星，再按 `Q` 关闭；切换 LMB/RMB look。 | 每个入口都能打开；初始相机位于主基地区块地表上方约 1.6 km，围绕建筑群中心且可自由 yaw/pitch/缩放，相机 up 使用区块局部地表法线（地平线水平）；区块近景隐藏六边形 tile 线，`Q`/`BACK TO TILES` 返回整星球视角并恢复；轻点区块只选中、不移动相机；`AIM AT COLONY` 进入该区块近景；`BACK TO TILES` 退出且不会被重新拉回区块；多次切换天体后主星建筑、区块和相机不再错位/抖动；全星球网格无拖影；LMB/RMB 选项在飞行控制、机库和殖民地面板都可用；列表切换后相机与右侧面板更新。 |
| `ColonyBuildPlacement` | 运行 `CosmSignalRadarDemo` 建立带库存的雷达区块，按 `Q` 进入近景；在右侧 `BUILD · DISTRICT` 选择 `CMD`；移动鼠标查看 ghost；点击区块内地面；再选择 `SOLAR` 放置；`Esc` 取消。 | 11 个 stock building 按钮只在区块近景可用；ghost 只出现在聚焦区块；有效位置点击后日志出现 `CosmColonyBuild: placed ...`，库存扣减，建筑出现在场景/地图/殖民地建筑列表；无效坡度/面积/间距/库存显示原因；`Esc` 取消后 ghost 消失；tile overview 点击只选中，不出现 ghost。 |
| `ColonyEconomy` | 用 `CosmColonyDemo 2` 建站并生成 QA 库存（Water/Metal/Concrete），依次放置 `Solar`、`WaterExtractor`、`MetalMine`，等待后台结算；再在殖民地视图设计一条跨荒野路线。 | HUD 显示库存、缺料与在途量；Solar 产出 Power，WaterExtractor 消耗 Power/产出 Water，MetalMine 扣减矿床；库存不为负；路线面板显示容量/延迟，货物到达前在途、到达后进入目标区块库存。 |
| `ColonyShowcase` | 在 VAB 选好发射场后按 `F7`，或发射/落地 EVA 后按 `F7`；保持当前视角观察地表建筑；再按 `Q` 查看区块。 | 日志显示 1 mixed-use district / 8 buildings；当前火箭/发射场/EVA 周围出现指挥中心、雷达站、矿机、运输仓发射器、生产区、机库、研究所、发射场 8 座实体建筑，均贴地摆放；发射/EVA 视角能直接看到建筑位置；按 `Q` 可查看同一区块的建筑标记与多建筑名称。 |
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
