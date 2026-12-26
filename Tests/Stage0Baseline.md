# 阶段 0 游戏行为基线

基线为 `v0.2.0`（`9abea45`）。行为验收通过现有游戏入口执行。模块演进见 [重构前后架构](../Docs/TARGET_ARCHITECTURE.md)。

## 运行

```powershell
.\Scripts\Build\Build.cmd
.\Scripts\Test\RunTests.cmd
.\Scripts\Test\RunTests.cmd -Game -TestFilter CosmFoundry.Baseline
.\Scripts\Test\RunTests.cmd -Game -TestFilter CosmFoundry.Flight
.\Scripts\Test\RunTests.cmd -Game -TestFilter CosmFoundry.Mods.FlightHardware+CosmFoundry.Mods.LocalPartLaunch -ModsDir Tests/Fixtures/Mods
.\Scripts\Test\RunTests.cmd -Game -TestFilter CosmFoundry.Persistence.SaveSurfaceFlight -Surface -RoundTripSlot SurfaceFlight
.\Scripts\Test\RunTests.cmd -Game -TestFilter CosmFoundry.Persistence.ResumeSurfaceFlight -LoadSlot SurfaceFlight
.\Scripts\Test\RunTests.cmd -RenderedGame -TestFilter CosmFoundry.Rendered+CosmFoundry.Baseline.Swarm
.\Scripts\Test\RunAutoTransferSmoke.cmd
```

无渲染用例在 Win64 的 `-game -nullrhi` 世界中运行，使用固定随机种子和 60 Hz 步长。各用例重新进入 `Entry`，等待游戏模式和飞船就绪后初始化场景。等待以墙钟计时，超时时记录具体步骤。游戏报告写入 `Saved/TestReports/Gameplay/`，日志写入 `Saved/Logs/GameplayTests-latest.log`。

`-RenderedGame` 在支持游戏渲染且系统可识别鼠标的 Win64 主机上以 1280×720 离屏运行。地图用例用视口中的模拟指针命中飞船标记，走现有的点击处理和 Slate 菜单。报告写入 `Saved/TestReports/RenderedGameplay/`，日志写入 `Saved/Logs/RenderedGameplayTests-latest.log`。

## 地月生涯的验证范围

三项工业场景各自在新世界中运行。受控落位用来稳定测试接地交接，实际轨迹另由 `CosmFoundry.Flight.PadToDustmoon`、`AutoTransferToDustmoon`、`ReturnFromDustmoon` 和着陆组验证。工业发射场景使用合成的前置任务凭据和返运清单，真实存读档、工厂结算、领料和升空。三项不能作为同一艘满载飞船无辅助往返的证明。手飞验收按[生涯流程](../Docs/Career.md)进行，出发前检查发动机、返航余量和通信。分别记录发射前、卸货后、加工后和新船离地时的船号、在途量、库存和项目余量。

## 回归场景

部分用例通过 QA 入口设置初始工况，执行和观察发生在实际游戏世界中。`MapVesselMenu` 与 `VabEditor` 属于渲染组。万件预览与万件分离在编辑器组中验证。自动转移、后台转移和连续飞行属于 `CosmFoundry.Flight`，地表保存和重启续飞属于 `CosmFoundry.Persistence`。

| 用例 | 入口与准备 | 验收结果 |
| --- | --- | --- |
| `LargeCraftPreview` | 编辑器运行 `CosmFoundry.Vab.LargeCraftPreview`，使用含 10,000 件的旧式配方和真实机库预览。 | 拾取指定部件，删除 100 件子树并撤销后再次拾取。未连接件保持可见，从发射定义排除。 |
| `LargeVesselRelease` | 编辑器运行 `CosmFoundry.Part.LargeVesselRelease`，对四级各 2,500 件的船连续分离三次。 | 核对保留的上面级、独立子船、碎片变换和剩余燃料。模拟生成失败后可重试。 |
| `SwarmCameraParity` | 在同一游戏世界里，分别从地图接管普通部署的飞船和同轨道状态的后台飞船。 | 切换当帧及随后两帧，核对控制权、参考原点、级号、燃料、SAS、相机弹簧臂，以及相机组件和实际玩家视点相对船体的位姿。 |
| `SwarmMapRoundTrip` | 运行 `CosmFoundry.Baseline.SwarmMapRoundTrip`，生成 10,000 艘卫星，打开地图，提升并降级一艘绕行星运行的卫星。 | 前景标点随轨道运动，固定场景超过 97% 的终端连通。卫星回到轨道记录后位置和父天体相对速度连续，清理后恢复原网络。 |
| `AssemblyLaunch` | 进入 VAB 发射默认装配，按 `W` 起飞并分离第一级，然后在同一艘船上准备近轨道上升状态。 | 新船的装配与 VAB 一致，实际耗油并抬升至少 5 m。分级后保留上面级燃料，可由手动飞行切入 Foundry-1 稳定轨道。 |
| `DecouplerStageIsolation` | 直接运行 `CosmFoundry.Part.DecouplerStageIsolation`，或在三级船连续按两次 `Space`，观察两艘子船的部件。 | 第一次分离生成第一级子船；第二次分离只生成第二级子船，不再次克隆已抛掉的第一级硬件。 |
| `VabEditor` | 在机库把目录部件拖到船体节点，再把一个翼拖到空处；观察绿色吸附 ghost 与红色未连接件；选中已放置部件后按住拖动（不点 gizmo 轴）；点 `FIT` 吸附；拖动 `RELEASE ORDER` 中的上分离器到第一位；切换 `RADIAL` / `MIRROR X` 放置；按 `LAUNCH`。 | 拖入时 ghost 跟随鼠标，命中部件按接触点吸附到最近空闲节点；空处落件红色且不计入零件数/统计；直接拖动时部件及子树跟随鼠标，松开后连接或变红；`FIT` 后恢复连接；释放序列/阶段卡与统计随拖拽更新；镜像/径向副本位置正确；未连接件不会进入新船。 |
| `SignalRelay` | 用 `CosmSignalInfo` 查看默认船；执行 `CosmSignalRadarDemo` 在母星放置 3 个雷达站；确认飞行视图无线；按 `M` 查看地图信号线与建筑图标并缩放/旋转/点击雷达图标；按 `Q` 查看殖民地区块。 | 默认 demo 船带测试天线，显示 `Vessel_0 > DSN...`；雷达 demo 后出现 3 个实体 RadarStation、3 个殖民地/区块，运行时显示 3 个地面站；**飞行界面没有信号线**；地图显示 4 个终端、6 条链路和建筑图标，遮挡线按星球裁剪不穿透，图标贴合真实地表方向并随星球缩放，背面隐藏；点击图标打开殖民地。 |
| `SignalWarpFollow` | 雷达 demo 后按 `M` 开图，切高倍时间加速/推进时间，观察蓝线雷达节点和飞船端点。 | 雷达端点随星球轨道移动，飞船端点跟随当前飞船；信号图与连线每帧刷新，不出现固定屏幕节点或落后一整秒的连线。 |
| `SignalSatelliteStress` | 控制台 `CosmSignalSatelliteStress 10000`，按 `M` 检查地图，再执行 `CosmPerfStats` 和 `CosmSignalSatelliteClear`。 | 固定场景生成 10,000 条记录，其中 2,000 条深空记录，约 9,795 个终端连通。缩放时轨道和信号线保持屏幕线宽，选中轨道高亮，当前路由链路按信号余量在红黄绿之间渐变。重叠的卫星标点可通过候选列表点选。 |
| `DemoExperience` | 新进程启动 `-CosmDemoBase`，控制台 `CosmDemoExperience`；结束后关闭并重复一次。 | 自动完成雷达殖民地、区块放置 CMD/Solar、地图/SAS、120 条卫星记录与清理；`COMPLETE failures=0`，`bodies=5`；信号图为代表采样。 |
| `FiniteNodeBurn` | 在 Foundry-1 的 200 km 停泊轨道创建顺行 20 m/s 节点。夹具初始化到点火窗口附近，然后走 `EXEC`。 | 在节点仍有效时观测到推力和耗油，随后节点完成清理，油门保持切断至少 0.25 宇宙秒。 |
| `CancelNodeBurn` | 同样的点火准备，观测到推力和耗油后执行 `CosmNodeClear`。 | 清理节点，油门切断并持续保持。 |
| `ManualNodeBurn` | 用 `CosmNodeManualBurn` 开始同样的节点引导，等待超过点火时刻后按 `W`。 | 等待期间油门与燃料量保持。玩家给油后有耗油，节点完成时切断油门。 |
| `RestoreNodeBurn` | 分别在等待点火和已耗油时保存、清除并读回节点。另将档内参考天体换为缺失名称。 | 两次恢复相同飞船、阶段、燃料、油门及点火基准，实际完成点火。损坏档保留正在进行的飞行。 |
| `RecorderRoundTrip` / `FlightInstruments` | 打开 `0 → FLIGHT INSTRUMENTS`，按 `REC`，换船、存读档、切回记录船并导出。在 `FIELDS` 勾选高度，在 `MISSION SCRIPT` 输入并运行脚本。 | 各船独立续录，CSV 的 GUID、参考天体、历元和燃料与实测一致。离屏渲染验证录制启停、高度读数与配置同步、脚本运行及停止。 |
| `PlannedOrbitOperations` / `ScriptResume` | 飞行面板编排轨道操作，执行机动，或在脚本中等待、分级、录制并保存。 | 有限点火把实际远点送至 260 km。读回脚本按原历元继续，分级只发生一次。 |
| `Landing.CoastForecast` / `Atmosphere` / `Vacuum` / `FromParkingOrbit` / `HardContact` | 打开 `LANDING GUIDANCE`，预测滑行接地，输入经纬度并开始下降。另从 Dustmoon 14 km 停泊轨道开始，以及从 7 m 高度以 85 m/s 下降。 | 对照实飞落点和时刻，用首次物理接触的来速核对软着陆结果。高速工况保留接触求解器施加冲量前的来速，并判为硬着陆。 |
| `VesselApproach.TwoOrbits` / `Docking` | 地图设定飞船目标，打开 `RENDEZVOUS & DOCKING`。异轨交会后可在 2 km 内启动对接。 | 检查相对速度、端口规格、接近中读档、锁定后读档，以及解锁后两船的分离速度。 |
| `Flight.D01DockCraft` / `VesselApproach.D01` / `DockingGuard` | VAB 载入 D01 并入轨，在地图选中被动目标，按 0 展开对接面板并启动 D01。 | [D01 流程](../Docs/Verification/ORBITAL_DOCKING_D01_2026-12-27.md)覆盖同一对接口锁定 30 s、读档后恢复、100 kg 净调拨、解除并退至 20 m，以及关闭 RCS 和持续拒绝后的停推。 |
| `InterplanetaryWindow` | 双 Terrier 探测器用 `6` 预览至 Ceria 的窗口，按 `7` 执行。 | 检查转移弧、优化后的逃逸代价与实际点火。飞船从 Foundry-1 出发，跨过恒星和 Ceria 的 SOI，完成捕获与圆化，并保有剩余推进剂。 |
| `RcsTranslation` / `Mods.FlightHardware` | 在无主发动机的探测器上发出 RCS 脉冲，并从内容包加载带侧向对接口的部件。 | 验证所装喷口、姿态、平移速度、耗料，读档继续剩余脉冲。 |
| `SurveyCruiseHold` | 从轨道进入地表测绘飞机，在 `SURVEY CRUISE` 设置航向 5°、离地 85 m、地速 20 m/s。巡航中存档并读回。 | 由地表切平面实际位移核对地速和航向，按地形核对高度。原工况续飞，按 `W` 恢复手飞。 |
| `MapAndVesselSwitch` | 两艘独立飞船。开关地图后通过 `CosmNextVessel` 换船。 | 开图暂停自动重定位，关图恢复原船及重定位。换船使占有和原点焦点都转到目标船，并清除对该船的导航目标。 |
| `MapSAS` | 飞行中按 `M` 开图，按 `T` 开关 SAS、`Shift+T` 切模式，再按 `M` 返回。 | 地图内 SAS 指示灯/模式立即变化，返回飞行后仍保持；轨道上的飞船姿态按 SAS 目标旋转，而不是必须进入手动飞行才生效。 |
| `SeparateVesselPlans` | 两艘飞船分别建立 20 m/s 和 10 m/s 节点。在第二艘船上清理节点，再切回第一艘。 | 第二艘船的计划清理后，第一艘船保留自己的节点与目标速度增量。 |
| `MapVesselMenu` | 在渲染视口点击另一艘船的标记，再点击 `SWITCH TO VESSEL`。重新开图，对后台卫星点选两次，等 0.6 秒再接管。接管后重新开图，等 0.6 秒再返回，最后切回普通飞船。 | 每次接管都转移占有和原点焦点，恢复重定位。原导航目标被接管时清除。卫星第一击选中，第二击提升。等待读取菜单及查看地图期间卫星保持活跃，切回普通飞船后恢复为后台记录。 |
| `LandingAndEva` | 在赤道基地发射台上方释放飞船，拉近到第一人称并等待 PQS 接触。通过 `E` 出舱，步行和跳跃后用 `F` 登船，再重复出舱和登船。 | 产生 Foundry-1 着陆记录。玩家与原船、另一艘飞船留在同一世界。出舱时恢复原船网格并朝向船体，步行高度与 PQS 采样一致。登船恢复飞船控制和原点焦点，销毁舱外角色。 |
| `OrbitalEva` | 在 Foundry-1 的 200 km 圆轨道关闭推力，按 `E` 保持驾驶，按 `Enter` 出舱，在舱口旁按 `F` 登船。 | 时间倍率回到 1×，角色随船滑行。返舱恢复原船控制权和原点焦点，销毁舱外角色。 |
| `ColonyManagementFlow` | 使用新生涯和本地供货已完成的任务阶段。在 B 将首船设为项目，点 Q SUPPLY，追踪 PrecisionParts 和 RareMinerals，切换供需图层、运输、基地近景和天体，再回到 B。 | 操作实际 Slate 控件，切换不扣料，恢复的装配保留项目 ID 和地块备料。 |
| `InterbodyRoundTrip` | 本地供货完成的生涯夹具补足发射区库存。从机库选择 Dustmoon 发射，测试控制两端接地状态，在有矿地块部署，推进 240 秒，装 3 箱返航。授权双向运输与迁移。 | 机上载荷和入住人数守恒。不能空仓、空油或重复装货。返运证明 150 kg，后台先补满 5 吨水的安全库存，再送优先进口食品，实收矿物和乘员均增加。 |
| `IndustrialRollout` | 使用本地供货后的阶段、真实母基地与默认火箭。验证部分归集、改量、取消、失败释放、重试。精密部件缺 1 时保存临时世界档，推进 60 秒作为断航对照。读回原档并恢复项目配方，向交付接口提供载有 2 箱月矿的测试航次，推进同样时长。 | 断航仍缺 1。交付后车间实耗 2 箱并产 1 件，项目归集对应部件。正常机库发射只扣一次，不重复扣水，仅同一船实际升高超过 100 m 后判定成功。 |
| `ColonyPlacement` | 给建造管理器传入固定位置，分别提供陡坡与平地的命中法线。建筑定义含 0.5 秒施工、每秒产 2 电力及耗 0.25 水。 | 拒绝陡坡放置，平地放置一个建筑。建成后两个速率与定义一致，建筑在星历推进后仍对齐原天体上的锚点。 |
| `ColonyContentP3` | 在 Foundry-1 用控制台 `CosmColonyDemo 2` 建站，按 `M` 打开系统地图确认殖民地环与摘要；点击天体菜单 `OPEN COLONY VIEW` 返回该星球视图；推进时间等待相邻荒野被自动勘测；再飞到 Dustmoon 重复建站。 | 地图标签显示 `COLONY nD / nC`、勘测数和路线数；菜单能关闭地图并打开目标星球视图；新勘测地块为青色、不改变归属；两颗星球分别使用 earthlike/airless 规则集，流程无需改代码。 |
| `ColonyAnywhere` | 在轨道/飞行、共享地表、VAB 和系统地图中分别按 `Q` 打开殖民地视图；确认默认进入主基地近景；按住 look 键旋转、滚轮缩放；按 `Q` 返回 tile 视角；轻点另一个已归属区块（只选中）；点击 `AIM AT COLONY` 进入该区块近景；点击 `BACK TO TILES`；在左侧 `PLANETS` 列表连续切换主星→月球→主星，再按 `Q` 关闭；切换 LMB/RMB look。 | 每个入口都能打开；初始相机位于主基地区块地表上方约 1.6 km，围绕建筑群中心且可自由 yaw/pitch/缩放，相机 up 使用区块局部地表法线（地平线水平）；区块近景隐藏六边形 tile 线，`Q`/`BACK TO TILES` 返回整星球视角并恢复；轻点区块只选中、不移动相机；`AIM AT COLONY` 进入该区块近景；`BACK TO TILES` 退出且不会被重新拉回区块；多次切换天体后主星建筑、区块和相机不再错位/抖动；全星球网格无拖影；LMB/RMB 选项在飞行控制、机库和殖民地面板都可用；列表切换后相机与右侧面板更新。 |
| `ColonyBuildPlacement` | 运行 `CosmSignalRadarDemo` 建立带库存的雷达区块，按 `Q` 进入近景；在右侧 `BUILD · DISTRICT` 选择 `CMD`；移动鼠标查看 ghost；点击区块内地面；再选择 `SOLAR` 放置；`Esc` 取消。 | 11 个 stock building 按钮只在区块近景可用；ghost 只出现在聚焦区块；有效位置点击后日志出现 `CosmColonyBuild: placed ...`，库存扣减，建筑出现在场景/地图/殖民地建筑列表；无效坡度/面积/间距/库存显示原因；`Esc` 取消后 ghost 消失；tile overview 点击只选中，不出现 ghost。 |
| `ColonyEconomy` | 用 `CosmColonyDemo 2` 建站并生成 QA 库存（Water/Metal/Concrete），依次放置 `Solar`、`WaterExtractor`、`MetalMine`，等待后台结算；再在殖民地视图设计一条跨荒野路线。 | HUD 显示库存、缺料与在途量；Solar 产出 Power，WaterExtractor 消耗 Power/产出 Water，MetalMine 扣减矿床；库存不为负；路线面板显示容量/延迟，货物到达前在途、到达后进入目标区块库存。 |
| `ColonyShowcase` | 在 VAB 选好发射场后按 `F7`，或发射/落地 EVA 后按 `F7`；保持当前视角观察地表建筑；再按 `Q` 查看区块。 | 日志显示 1 mixed-use district / 8 buildings；当前火箭/发射场/EVA 周围出现指挥中心、雷达站、矿机、运输仓发射器、生产区、机库、研究所、发射场 8 座实体建筑，均贴地摆放；发射/EVA 视角能直接看到建筑位置；按 `Q` 可查看同一区块的建筑标记与多建筑名称。 |
| `LegacySaveRestore` | 从固定的 schema 1/2 样本分别复制到临时测试槽，使用现有存档子系统加载。 | schema 1 恢复 1234.5 s 的宇宙时刻、单船 rails 状态与 137 kg 燃料。schema 2 重建两艘船，正确接管 83 kg 燃料的三件部件飞船，另一艘保有 41 kg 燃料。 |
| `EphemerisAndRebase` | 在宇宙历元读取原版星系，将焦点船分别移到原点两侧，触发两次 UE 世界原点重定位。 | 校验 7 个天体的父子关系、母星球的历元状态及场景位置。重定位前后同一点的宇宙坐标和离基准半径的高度允许 0.02 m 舍入差。 |
| `LegacyCraft` | 把固定的 schema 1 两级飞船配方复制到临时槽，通过 VAB 载入后再次保存。 | 原样写出零件 ID、挂载关系、分级、对称配置与变换，旋转允许 0.0001° 的序列化误差。 |
| `SoiContinuity` | 将飞船置于 Dustmoon 的 SOI 边缘外 15 m，关油门，在 1× 时间下自然进入月球参考系。 | 以恒星惯性系比较相邻步。位置与线性外推相差小于 0.6 m，绝对速度每步变化小于 0.15 m/s。用例等到飞船实际重锚到月球。 |
| `CrossWorldFlight` | 置飞船于 Foundry-1 的 25 km 基准高度，执行 `CosmEntry` 后使用高度夹具升至 100 km。 | 测试名保持兼容。核对同一世界、同一 Actor、GUID、位置、速度、姿态、第 1 级和 121 kg 燃料。 |
| `Schema3WorldRestore` | 以原版生成零件的飞船与已完工建筑保存世界，改变当前状态，再读回正常档和引用无效零件的存档。 | 正常读档恢复时钟、飞船、燃料、建筑及 GUID。无效存档保留当前世界与磁盘文件。 |
| `AutoTransferToDustmoon` | 使用原版启动时的 Foundry-1 停泊轨道和 `CosmAutoTransfer`，运行完整转移。 | 通过实际有限点火和捕获进入 Dustmoon 的束缚轨道，近月点在表面上方，远月点在 SOI 内。 |
| `BackgroundTransferAfterSwitch` | 原船离轨点火期间，用 `CosmNextVessel` 接管另一艘停泊船，保存并读回。 | 原船在无人操控的情况下消耗燃料并完成 Dustmoon 捕获。第二艘船保持占有、停泊轨道和燃料。 |
| `PadToDustmoon` | 从 VAB 发射原版三级火箭，使用 SAS、油门和正常分级飞出大气，再由实际达到的停泊轨道启动自动转移。 | 从发射台到捕获使用同一艘飞船。逐步核对上升的位置和速度连续性，以及分级、耗油、入轨和最终的 Dustmoon 束缚轨道。 |
| `LegacySurfaceImport` | 从共享飞船构造旧地表格式，先指定无效天体，再恢复有效天体。 | 无效输入保留时钟和控制权。正确导入后保留装配、身份与燃料，重新保存只写共享舰队。 |
| `SaveSurfaceFlight` / `ResumeSurfaceFlight` | 首个进程用 `-CosmSurface` 在 PQS 上出生并点火，离地 40 m 后保存。第二个进程通过 `-CosmLoadSlot` 读档。 | 同一 GUID、级数、推力状态和天体相对位置，燃料考虑读档后已经消耗的物理步。 |

世界存档样本位于 [`Fixtures/Stage0`](Fixtures/Stage0)。两份样本都由 `v0.2.0` 的 `UCosmSaveGame` 结构和 UE 序列化器生成。schema 1 样本使用单船兼容字段，schema 2 样本使用多船字段。测试读取固定字节，使用独立槽名并在读回后清理测试槽。格式背景见 [存档与飞船配方](../Docs/SAVE_AND_CRAFT_FORMATS.md)。

## 本地 Mod 与 Win64 成品验收

用 Development 包从新建的用户数据目录执行。先启用 [本地样包](Fixtures/Mods/example.flightpack)，从 VAB 发射并保存，在新的进程中读回同一艘船。最后再次重启，只移走包，验证缺包提示与世界、存档内容保持一致。

```powershell
.\Scripts\Build\Package.cmd -ArchiveDir .\Saved\Package\Refactored
.\Scripts\Test\RunPackagedChecks.ps1 -PackageArchive .\Saved\Package\Refactored
```

附加 `-BaselineArchive` 指向同一引擎和缓存构建的 `v0.2.0` Development 包时，脚本在同一个默认启动视角以 1280×720 离屏渲染。每包采集 600 帧，丢弃起始 120 帧，比较帧时间中位数、P95、`Entry` 加载时间和星球缓存读入时长。日志、JSON 和性能 CSV 写入 `Saved/TestReports/Packaged-*/`。

画面、地形缝及人工操作步骤见 [手工验收清单](ManualChecks.md)。
