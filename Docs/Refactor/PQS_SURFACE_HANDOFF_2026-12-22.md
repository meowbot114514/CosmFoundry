# PQS 地表一致性与行星美术交接 · 2026-12-22

## 1. 并行开发边界

分支 `surface/pqs-visual-physics-1222`，基线 `9a1ab67`。独立工作区 `C:/Users/meowb/.codex/worktrees/surface-pqs-1222/CosmFoundry`。当前已完成 G0/G1 首轮实现和海面修正。本文是新分支的交接入口，后续每步在文末追加提交、测试、结果和遗留问题。

- 原工作区 `pr5-current-dev` 正在进行部件数值重构。不要复制其未提交的装配器、部件目录或数值设计文件。地表开发先限定在 CosmPlanetary、专用测试和本文。后续如需改飞行器接触接口，单独提交适配层，先复核对方的结构和单位变更。
- 不共享 Binaries、Intermediate、Saved、临时存档和截图。Git 引用与引擎工具仍共用，避免并发覆盖同一日志、运行相同端口的调试服务或争用 Live Coding。每次集成前比较两分支相对共同祖先的文件清单。
- 原目录历史日志：Tests-20261222-224151 通过 173/173，GameplayTests-20261222-222413 通过 61/61。较晚的 Tests-20261222-234807 通过 171/173，W1Catalog 与 ResourceSnapshot 的推力、比冲、容量及分级燃料断言失败。均非新工作区实测。数值组应独立核对设计值和夹具。
- 已交付的 [P0 载荷账本](../Verification/S12_P0_RIGID_BODY_LEDGER_2026-12-22.md)、[P1 断裂和支撑](../Verification/S12_P1_JOINT_LOADS_FRACTURE_2026-12-22.md)、[实时转移规划](../Verification/S12_TRANSFER_PLANNER_2026-12-22.md) 是后续回归基线。P1 仍有大装配与闭环求解边界，独立分离船不等于每个部件都已独立积分。

## 2. 现状与证据

| 链路 | 已有基础 | 待核对风险 |
|---|---|---|
| [行星采样](../../Plugins/CosmPlanetary/Source/CosmPlanetary/Private/CosmPlanetActor.cpp) | GetHeightAtDirMeters 使用共享采样器 | SampleSurface 保存查询时刻，却使用当前 Actor 四元数。未来预测和回放可能采到错误经度 |
| [接触与预测](../../Source/CosmFoundry/Private/CosmFlightSurface.cpp) | SampleFloor 合并发射台，SampleContact 扩大安全范围 | 低于 5 km 时八方向取高，半径约为星体半径乘 0.00006，Foundry-1 约 120 m。远处凸起可能抬高机腹，5 km 边界可能突变。需要实测 |
| [飞行器](../../Plugins/CosmVessel/Source/CosmVessel/Private/CosmVesselActor.cpp) | 足端有各自作用点和反力 | SolveGear 共用中心半径和径向法线，倾斜飞行器测试不能证明真实斜坡接触正确 |
| [近景网格](../../Plugins/CosmPlanetary/Source/CosmPlanetary/Private/CosmTerrainQuad.cpp) 与 [流送](../../Plugins/CosmPlanetary/Source/CosmPlanetary/Private/CosmTerrainLODComponent.cpp) | 地块和碰撞网格共用采样器。CollisionGridRes 默认 0，沿用显示分辨率 | 解析高度、三角形内插高度与实际支撑面仍有差异。不可把拼接裙边当作地面 |
| [远景壳](../../Plugins/CosmPlanetary/Source/CosmPlanetary/Private/CosmPlanetShellComponent.cpp) 与 [材质](../../Plugins/CosmPlanetary/Source/CosmPlanetary/Private/CosmPlanetVisual.cpp) | 远景支持预烘焙六边形和全局贴图，近景已有草岩雪水权重 | 开启 WeightMaterial 后近景可把权重写入顶点色，远景仍传最终色。材质加载失败也可能把权重当颜色。需用启用、关闭、丢失资产三种配置验证 |
| [观察相机](../../Source/CosmFoundry/Private/CosmObserverPawn.cpp) | 可固定在星体上进行对照 | 初始化传入惯性 Up 与 LookRot，Tick 再乘星体旋转。先修复双重旋转，防止对照截图位置失真 |

## 3. 统一地表的约定

同一天体、同一地形版本、同一时刻、同一局部位置，应得到相同的地形定义。渲染根据屏幕误差选网格精度，接触按物理尺度取样。物理不能等异步渲染地块，也不能跟相机 LOD 改变。

1. 独立的只读地表查询以星体固定系单位方向为核心输入。惯性入口接受天体、时刻和天体相对位置，按该时刻的有效自转四元数逆旋转一次。固定系入口不再旋转。切换自转开关必须在当前、预测和回放保持一致。迁移时删除控制器已有的手动时刻补偿，避免二次修正。
2. 返回基准半径、原始地形高度、海面高度、是否有水、有效支撑半径、几何法线、表面速度、材质分类和数据版本。长度用米，速度用米每秒。明确区分海床、海面、固体地面及人工平台。先保留现有水面玩法，浮力另立任务。
3. 物理法线由固定物理距离的切平面双向差分得到，和显示细分无关。着色法线允许增加细节。平台提供独立的有限边界、平面法线与速度，不把平台永久写入整颗星球的基础高度。
4. 取样缓存键包含天体、局部位置、足迹尺度、采样规则和地形版本。查询时刻用于坐标转换和动态覆盖层。后台构网只读不可变数据，过期版本禁止回写。不能跨线程访问正在变化的 Actor。
5. 近地显示误差超限时，优先细分接触区域，必要时增加与原网格共边的局部补丁。避免在物理步内同步生成网格、切换独立地表场景或强行移动飞行器贴合画面。

## 4. 建议的提交顺序与停止条件

| 步骤 | 最小交付 | 验收 |
|---|---|---|
| G0 测量 | 修复观测点初始化。建立固定经纬度、固定视角、固定太阳高度的复现脚本。在同一条径向射线上记录原始地形、可见三角形交点、碰撞交点、平台与足端，区分未加载和真实误差 | 非零自转角进入观察模式无跳点。相同点在 1×、100×、重定位、跨面与 LOD 切换下可复测 |
| G1 统一查询 | 先增加带时刻的纯采样和兼容入口。迁移预测、飞行、EVA、选址和背景船，保留旧路径对照 | 转过四分之一周期后，预测与实际落点采样一致。无渲染时结果相同。自转关闭、极点、海岸、台边均覆盖 |
| G2 足端接触 | 每只脚按自身位置取高度、法线和地表速度。逐脚算相对速度、摩擦及冲量，沿用已有载荷账本。八向最大值只用于风险预判 | 在真实坡面依次接触，跨平台边缘时仅落在台内的脚受台面支撑。高处一侧不会隔空托起整船。保留硬着陆与断裂守恒测试 |
| G3 近远景一致 | 统一顶点颜色通道与材质回退。按同一份地貌、海岸、气候数据生成远景壳和近景权重。独立版本号失效重烘焙 | 在 109、110、111 km 双向穿越，匹配同一地标的岸线、雪线、色相和轮廓，排除曝光变化。比较受控光照下的成对截图 |
| G4 行星美术 | 先做 Foundry-1 沿海山地与 Dustmoon 坑缘两块样区，再扩展到其他天体 | 换材质后高度、着陆点、轨迹和结构载荷保持一致。山脊、坡积物和海岸在远中近景能对应 |
| G5 性能与发布 | 限制分裂、上传、碰撞烹饪各自预算，记录队列年龄与内存。用现有飞行监测对照 | 0–30 km 上升、低空横移、加速观测、近地多船和万条后台记录。比较 p50/p95/p99、最慢帧、缓存占用、缺块和接触误差 |

第一轮建议门槛：平整台面静止 4 秒内单帧相对跳动小于 1 mm，连续接触一次。自然地面脚下可见几何与物理高度误差先以 p95 小于 5 cm 为目标，极值、样本量与坡度另报。若不满足，先按网格内插、坐标、时刻、平台覆盖分类。目标未经实测，不用于宣称现已达标。

## 5. 行星美术方向

- 轨道尺度先读大形。Foundry-1 以大陆轮廓、山脉走向、浅海陆架和极冠区分区域。Dustmoon 以暗色平原、明亮坑缘和放射状喷出物建立识别度。烘焙图和地图读取同一地貌分类，六边形行政边界单独叠加。
- 中尺度以坡度、曲率、湿度和海拔分配岩壁、坡积物、植被、雪线与河谷。冰层使用独立分类，避免将任何高亮水面都判作冰。近岸深浅过渡按水深计算并过滤，远景保留同一岸线。
- 近尺度使用星体局部坐标三平面投射，叠加米级岩层与厘米级颗粒、粗糙度和微法线。纹理锚点随自转移动，原点重定位不漂移。纯装饰不改变接触高度。可挡车或支撑足端的岩石必须注册独立物理代理。
- 先锁定曝光、太阳高度、相机焦距与天气，保存地表、2 km、30 km、110 km、轨道五档对照。云层、体积雾和水面反射在几何与底色一致后再加。

## 6. 验证入口与交接记录

在独立工作区根目录执行，按 [AGENTS.md](../../AGENTS.md) 和 [玩法基线](../../Tests/Stage0Baseline.md) 选取场景。

```powershell
git status -sb
.\Scripts\Build\Build.cmd -UseUBA -EngineRoot E:/UE/UE_5.8
.\Scripts\Test\RunTests.cmd -EngineRoot E:/UE/UE_5.8 -TestFilter CosmFoundry.Planetary
.\Scripts\Test\RunTests.cmd -EngineRoot E:/UE/UE_5.8 -RenderedGame -TestFilter CosmFoundry.Rendered.RotatingTerrain+CosmFoundry.Flight.Landing.PadStability+CosmFoundry.Flight.Landing.FourLegSupport
.\Scripts\Test\RunTests.cmd -EngineRoot E:/UE/UE_5.8 -Game -TestFilter CosmFoundry.Baseline+CosmFoundry.Flight
```

初始检查完成分支隔离、源码审查和方案整理。实际构建和测试见下方追加记录。每次交接补充基线提交、实际修改文件、运行参数、结果与未验证项。

### G0 · 现场误差测量

修正 CosmObserver 初始方向、朝向、焦点及微角度更新。控制台执行 CosmSurfaceProbe 采一次当前根节点和各腿尖。高度为相对基准球的米，foot=-1 表示根节点。visualM 取双缓冲当前段的三角形交点，排除裙边。collisionM 对已生成的碰撞组件做复杂射线，NA 表示无有效交点。terrainM 为裸地，floorM 合并水面和台面，contactM 为旧八方向安全包络，pointM 为测点高度。该命令不参与物理步。

### G1 · 按时刻统一采样

行星模块统一控制 cosm.PlanetRotation。SampleSurface 接受惯性系相对位置和查询时刻，SampleFixedSurface 接受星体固定坐标米。TerrainHeightM 始终是裸地，GetNaturalHeightM 合并海面，GetFloorHeightM 再合并台面，GetSurfaceHeightM 保留原接触安全包络，避免本阶段改变现有飞行器的地面保护策略。NaturalNormal 用固定米距差分，GetSurfaceVelocityMps 返回实际地板点的共转速度。EVA、预测、背景船沿原调用进入新接口。G2 再将包络从真实支撑中移除。材质分类、缓存版本化与独立足端求解未在本轮启用。

复现：飞行视角执行 CosmObserver 切换当前位置，或 CosmObserver 12 35 150 -30 -15 指定纬度、经度、离地米、偏航角、俯仰角。经纬为星体局部坐标，角度单位为度。再次执行 CosmObserver 返回。渲染自动化 CosmFoundry.Rendered.ObserverAnchor 与 CosmFoundry.Rendered.RotatingTerrain 记录探针及覆盖率。

一键复测脚本 [RunSurfaceParity.ps1](../../Scripts/Test/RunSurfaceParity.ps1) 接受 -EngineRoot 与 -BuildFirst，依次运行行星组、关闭自转的时刻查询、带渲染的观测点与着陆测试。观察点纬度 12°、经度 35°、离地 150 m、偏航 -30°、俯仰 -15°。太阳随物理时钟演进，不冻结光照。

### 首轮验证与并行检查 · 2026-12-23

仅在 surface-pqs-1222 工作区运行。首轮行星 15/15、关闭自转 SurfaceEpoch 1/1、渲染 4/4、Baseline + Flight 61/61。详见 Saved/Logs/Tests-20261223-001325.log、Tests-20261223-002149.log、RenderedGameplayTests-20261223-002330.log、GameplayTests-20261223-001713.log。

12°、35° 样点位于海域。1× 和 100× 同点结果一致。海床 -2484.90010 m，海面 1200 m。启用独立水球时，visualM 和 collisionM 采的是海床，pqsDeltaM 和 collisionDeltaM 应与海床比较。另加 oceanMeshM 直接测量无碰撞水球的三角形，oceanDeltaM 相对解析海平面计算。它是几何测量，不含材质顶点位移。两个低空采样不足以证明 P95 达标。

并行分支已推进到 dee9829。与该版本同名的修改文件是 CosmPlayerController.cpp 与 CosmLandingGuidanceTests.cpp，当前变更行不重叠。集成前再次按共同祖先核对，不要直接覆盖整文件。

### G1 补充 · 海面几何

独立水球实测记录 RenderedGameplayTests-20261223-112036.log。纬度 12° 经度 35° 海平面为 1200 m，独立水球三角面交点 993.96706 m，低 206.03294 m。原因是 256×128 球面分段的弦差。默认让 PQS 视觉和碰撞共用海平面钳制，LOD 距离按钳制后的中心估算。裸地高度仍保留用于陆架着色与底层查询。启动参数 -CosmLegacyOceanSphere 可在采用独立水球的行星上对照旧实现。-CosmNoOcean 保留原有裸底调试行为。水面是否支撑飞行器的玩法保持不变，尚无浮力与水下碰撞。独立水球字段 NA 时，使用 separateOcean、oceanVisible 和 pqsDeltaM 区分模式。

### G0/G1 双精度复测与最终构建

UE 5.8 的 FMath::GetTForSegmentPlaneIntersect 将参数转成 float。在行星尺度的射线上，旧探针报告的厘米级残差包含量化误差。现在求交使用 double 和三角形重心坐标。前面记录的旧水球约 206 m 结论成立，精确数值以下表为准。碰撞命中仍来自已烹饪的复杂碰撞查询。

| 12°、35°，离海面 150 m | 旧独立水球 | 默认 PQS 海面 |
|---|---:|---:|
| 解析海平面 | 1200 m | 1200 m |
| 水面几何交点 | 994.01783 m | 1200.00000 m |
| 海床原始数据 | -2484.90010 m | -2484.90010 m |
| 碰撞几何语义 | 海床 | 海平面 |
| 海面几何相对解析误差 | -205.98217 m | 五位小数内为零 |

新模式在 1× 和 100× 下均通过 5 mm 深水样点断言。低空另两次 LOD 10 采样误差为 -1.91、-1.84 mm。这些是离散样本，不代表海岸混合三角形、全星 P95 或渲染像素误差。旧模式启动参数仅用于对照，不建议与裸海床开关同时使用。

最终构建日志位于本工作区 Saved/Logs，前缀 Build-CosmFoundryEditor-Development-20261223-112730。编辑器全量 Tests-20261223-113044 通过 174/174。复测脚本结果为行星组 15/15、自转关闭 1/1、带渲染 4/4，日志分别为 Tests-20261223-112739、Tests-20261223-112804 和 RenderedGameplayTests-20261223-112829。旧水球对照 SurfaceOldSphere.log 通过 1/1。上述专项与全量有重复，不要累加。

接手顺序建议：先核对 S13/S14 期间对控制器、飞行器和测试的改动。G2 从独立的足端查询适配器与受控斜坡样例入手。需要变更 CosmVessel 数值逻辑之前先划清接口边界。G3 再做海岸跨 LOD、110 km 切换、权重材质回退和美术校准。当前未做多点 P95、浮力、水下地形碰撞或整颗行星的渲染性能验收。

最终版完整玩法 GameplayTests-20261223-112935.log 通过 61/61。相对 f7d16639 复查，双方同名文件 2 个，临时副本三方预检冲突数 0。未切换或合并其他分支，尚未做合并后的语义回归。

## G2 逐脚接触，2026-12-23

### G2.1 分离实际地板和预测包络

CosmFlightSurface::SampleContact 使用 SampleFloor 的物理高度，合并裸地、海平面和射线实际命中的台面。台面低于自然地形时使用自然法线。PadRadiusAt 可返回台面的惯性系法线。原八向最高值只在 PredictCoast 的 SampleRisk 使用，因而保守预测可能早于真实触地。控制器、存档恢复、着陆引导和船腹支撑不再被附近的高点托起。CosmSurfaceProbe 的坡度使用生效表面法线。

### G2.2 接入支腿与载荷

场景在推送星体角速度时向各飞行器提供无捕获的足端查询函数，不引入插件反向依赖。手动积分在根位置距地面小于最长腿尖距加 100 米时，按子步时刻和每只脚的惯性系相对位置采样。支腿压缩量为地板点减脚尖后的法向投影。质心线速度减去脚下地板共转速度，转入船体系后叠加船体角速度叉乘质心到脚尖的力臂。地表角速度只扣一次。

CosmRecovery::SolveGear 逐脚计算阻尼、弹簧与受摩擦锥限制的切向力，保持原部件载荷账本。初次碰撞取各脚自身法向闭合速度最大的接触点。事件速度参数保留船体相对天体速度，损伤判断使用该脚相对地面的速度。单脚查询失败时该脚无支撑。未绑定世界查询的纯求解测试沿用平面输入，发射锁定与船腹径向响应保留。未修改存档结构、姿态积分与结构断裂规则。

### G2.3 验证入口

在地表工作树运行 Scripts/Test/RunSurfaceParity.ps1 -EngineRoot E:/UE/UE_5.8 -BuildFirst。GearSurface 校验混合法线、空脚、共转、摩擦、力矩和撞击脚选择。PadStability 检查距台心 29 米和 31 米两个采样点。FourLegSupport 验证各部件载荷与静压缩。SlopeSupport 在星体固定坐标搜索自然斜坡，沿上坡方向对齐四腿舱，读取实际载荷顺序。

### G2.4 实测结果

Saved/Logs 下 Tests-20261223-125141 通过 175/175，GameplayTests-20261223-125219 通过 61/61，含硬着陆、重复撞击、局部断裂和断裂船队读档。随后只增加斜坡用例、共用四腿测试夹具及更新复测脚本。Build-CosmFoundryEditor-Development-20261223-130031 成功，RenderedGameplayTests-20261223-130041 通过 5/5，与玩法组有重叠。自然坡度 6.093°，先只有上坡侧承重，后两侧同时受力。四腿静压缩 0.3627 m，理论 0.3629 m。平台 241 样本最大漂移 0.0020 cm，接触事件 1 次。

对 s0/correctness-20261213-042954 的 32713c6c 临时副本三方预检通过，重叠 4 文件为 CosmVesselActor.cpp/.h、CosmPlayerController.cpp、CosmLandingGuidanceTests.cpp。未合并，未验证合并后的语义。台边覆盖解析台面范围和求解器空脚两层测试，尚未覆盖完整跨台翻倒。未做多船同时落地性能压测。G3 接续海岸跨 LOD、110 km 切换及材质美术校准。

## G3 远景壳与近地表，2026-12-23

### G3.1 颜色、权重、缓存

CosmPlanetVisual 统一近远景采样。PQS 使用与壳相同的气候来源，非高度色带地形使用相同 8 米差分坡度。去掉远景六边形边线染色及近景单独覆盖浅海颜色。草岩雪水权重归一化，积雪覆盖岩石。PQS 工作者始终生成底色和权重，提交时只在权重材质成功解析后选择权重。六边形壳、网格壳、直接采样壳与旧水球同步处理。SurfaceChannels 覆盖关闭、加载成功和缺失回退，加载成功用引擎材质验证通道选择，缺失样例预期有 G3Missing 警告。未制作正式混合材质。

CosmGlobalSurfaceMap 的 HexFormatVersion=6，文件名增加 _v6，保留旧版。线性颜色按线性字节读回，单独缓存 RGBA 权重。SurfaceShadingVersion=2 与文件版本独立，调色、气候窗口、雪线和坡度阈值纳入哈希。首次使用自动重烘焙。生成的二进制缓存被 Git 忽略。

### G3.2 海岸与切换

六边形陆海统一三分边界，单元内复用中心与辐条，混合三角形二分跨海岸的两条边并重新查询真实地形。改变的是远景网格，未改地形高度场或碰撞。110 km 预热开启容差 1 厘米，已开启的流送上升超过 110.15 km 再退出。95/100 km 壳层迟滞继续生效。

### G3.3 验收与集成

RunSurfaceParity.ps1 加入 CosmFoundry.Rendered.SurfaceHandoff。观测器固定在向阳近海点，手动曝光，垂直俯视，同一相机依次采集 111、110、109、100、95、94、95、100、109、110、111 km。Saved/Screenshots/WindowsEditor/G3_* 每次覆盖。每 8×8 像素采一个点计算同高度往返 RGB 平均绝对差。初版 RenderedGameplayTests-20261223-175221 在 110 km 反复重置流送，差值 13.301/255。对比用于发现跳变，不能代表不同高度间的配准误差。星体仍在自转。

S25 预检发现与 G2 在 CosmVesselActor.cpp 的 4 段冲突。合并时在 ComputeNearestContactGapM、Legs.PlaneOffset 对应约束生成和 FootDepthEnd 脱离判断都使用逐脚采样，保留真实碰撞点。不要同时施加 S25 冲量和 G2 弹簧力。仅合并旧 SolveGear 回退路径会导致主求解器绕开 G2。需在集成分支重测斜坡、台边、撞击和断裂。

### G3.4 结果和剩余风险

最终构建 Build-CosmFoundryEditor-Development-20261223-175604。Tests-20261223-175809 通过 176/176，RenderedGameplayTests-20261223-175705 通过 6/6。每对 14400 个像素样本，111、110、109、100、95 km 往返 RGB MAE 依次为 0.511、1.070、1.009、0.328、0.292（满量程 255）。110 km 两次均在流送，95 km 两次均为 PQS 独立显示。111 km 纯壳仍比 109 km 近景模糊，细小海湾和岛屿有差异。此样点未覆盖雪线、固定太阳角度或斜视地平线。下一步建议按可见海岸误差细分并压缩深海内部网格，再做第二组高纬样点。

Foundry-1 壳由 1409832 增至 2635122 三角形。新版缓存 78.7 MB，实测细分构建 2109 ms，热加载 155–173 ms（离散样本）。未验证 GPU 帧时预算。S25 预检基准 cc733079，另外三个重叠文件无文本冲突，未对其他工作树执行写操作。

### G3.5 海岸细化与深海减面

着色及网格缓存版本 3。对跨岸边按从水到陆的固定方向做三次二分，混合色带最多占原边长约八分之一。深海仅在中心和原三分网格样本全部低于浅海着色带时简化，保留全部边界点，六边形内部从 54 个三角形减至 18 个。未修改物理采样。
