# 星球美术与可复用生态分布

## 使用同一规则生成不同星球

在 Planet Lab 选择 Earth 类型配方，设置 Master 种子和 Climate 中的 Vegetation cover。不同种子独立生成大陆、气候和植被。改变植被覆盖率无需修改海陆种子。覆盖率为 0、无大气、气体密度为 0 或 Moon 配方均关闭植被。Foundry-1 走相同的规则，没有专用的森林位置表。

[生态采样](../../Plugins/CosmPlanetary/Source/CosmPlanetary/Public/CosmEcology.h) 接收星体固定坐标、相对海拔、温度、湿度、坡度，返回乔木、草地、湿地和寒冷程度。海水下、极寒、酷热及陡坡抑制植被。林斑采用 3.7 km 和 140 m 两个噪声尺度。树种倾向和密度随环境连续变化。

## 全球生态水文场（2026-12-30）

[FCosmPlanetEcologyField](../../Plugins/CosmPlanetary/Source/CosmPlanetary/Public/CosmEcologyField.h) 在 `UCosmPlanetGeography` 上按需烘焙一次 Earth 星球的全球粗网格（与气候网格同为约 0.7°，64..512 列）：集合 `EvalClimate` 的双季风带降水与雨影、坡面梯度、priority-flood 填洼湖泊、D8 最陡下降流累积与河网阈值，再合成土壤湿度、河岸/湖岸湿润度。`CosmEcology::Evaluate` 的 field-aware 重载在原有温度-湿度包络上叠加河流/湖泊 riparian 走廊、显式 Wetland 与 Aridity 信号；未传 field 时保留旧解析公式供独立工具和旧测试使用。

- 运行时 `ACosmPlanetActor::InitWithDefinition` 在游戏线程先完成烘焙，PQS 并行块、球壳、近景植被和 Planet Lab / Painter 只读同一份不可变 field；
- 近景植被按 field 跳过湖面并在河岸/湿地生成更密植被，远景顶点色通过 `HabitatTint` 使用相同河岸/干旱/湿地权重；
- Planet Lab 新增 `Rain`、`Rivers`、`Biomass` 图层，探针显示降水、土壤湿度、河流/湖泊与乔木/草地潜力，分析栏显示森林/湿地/河流占比；
- Planet Painter 的 Generated 预览先构建 field，并在 `HabitatTint` 后叠加山体阴影。

### 可选配方控制

`FCosmPlanetRecipe` 新增 6 个可选的 Earth 参数，旧预设缺失时回退默认值 1；默认值不写入 `CacheKey`，因此现有 `CosmSystem.json` 的烘焙资产哈希保持不变：

- **Climate**：`Wind strength`（`windStrength` 0.2..2，缩放降水强度）、`Ocean evaporation`（`oceanEvaporation` 0.2..2，缩放海洋水汽源）、`Rain shadow`（`rainShadow` 0.2..2，缩放迎风坡抬升降水/背风雨影）；
- **Hydrology**：`Wetland cover`（`wetlandBias` 0..2，缩放河岸/湿地湿润度与湿地植被阈值）、`River density`（`riverDensity` 0.25..3，降低/提高河网流量阈值）、`Lake abundance`（`lakeAbundance` 0.25..3，降低/提高填洼湖泊深度阈值）。

参数只在非默认值时参与 `CacheKey` 与预设保存，Planet Lab 会自动在 Climate / Hydrology 分组显示滑杆。

### 持久化缓存

`FCosmPlanetEcologyField` 支持二进制缓存（`SaveToFile` / `LoadFromFile`，魔数 `ECF2`，`CacheFormatVersion = 2`）：完整序列化宽度/高度、全部统计字段和 9 个格点数组，文件头校验魔数、版本、期望 CacheKey 与尺寸。`UCosmPlanetGeography::EnsureEcologyField` 对宽度 ≥192 的烘焙（Planet Lab Fine/Full、运行时首帧）优先从 `Saved/CosmPlanetAssets/Ecology_<hash>_<W>x<H>.ecofield` 加载，未命中才构建并写回；CacheKey 由配方 `Recipe.CacheKey()`、半径、海平面、基准温度、种子、板块数、大陆比例、海洋标记和海洋占比组成，任一输入或算法版本变化都会自动失效。

- 海拔基准只换算一次。地理生成器返回相对海拔，运行时地形采样器返回相对基准球的高度，后者需减去海平面高度。
- 地图与远景球壳读取已烘焙地貌及水体权重，在显示时叠加生态色。近地地形块先计算生态色，再做边缘插值。Planet Lab 自然色视图使用同一个着色函数。远景坡度由岩石权重近似，不能用于接地判断。
- [近地植被](../../Plugins/CosmPlanetary/Source/CosmPlanetary/Private/CosmPlanetArt.cpp) 使用星体固定的三维网格。单株随机流只取决于主种子和 9 m 格点编号。固定方向上重新采样地形、气候和 `FCosmPlanetEcologyField`，按生境选择物种：低温针叶、暖温阔叶、低矮灌木；湿地/高沼泽生成芦苇香蒲（Reed），干旱区河岸/湖岸的暖温乔木生成棕榈（Palm），寒冷无林带生成低矮高山垫状植被（Alpine）。湖泊格不生成植物。地形 LOD、加载顺序和浮动原点不进入随机种子。
- 远景植被（2026-12-30）采用以焦点星下点为中心的四级 LOD 环带，全部无碰撞、按物种/距离分组为 18 个 `UInstancedStaticMeshComponent` 批次：
  - `Near`：9 m 格距，0–110 m，6 种单株高细节原型（离地 ≤300 m 可见，投射阴影）；
  - `Mid`：36 m 格距，80–520 m，4 类低模树丛（阔叶/针叶/灌木/芦苇），每丛 6–8 棵（离地 ≤1200 m 可见）；
  - `Far`：128 m 格距，420–1900 m，4 类树群（每群 10–12 个树冠团，覆盖约 70 m 格胞，离地 ≤3000 m 可见）；
  - `Horizon`：256 m 格距，1700–6000 m，4 类宽幅林分（每分 7–8 个 4 边树冠团，覆盖约 160 m 格胞，离地 ≤2000 m 可见）。
  - 粗层按生态场 `Trees + Wetland*0.65 + Marsh*0.35` 决定是否成林（纯草地不生成），树种由乔木比例、寒冷度和湿地决定；随机种子在主种子上按层加盐，移动后按 25/80/250/600 m 阈值增量更新（缓存已采样格，只增删边缘格），每帧最多刷新一个粗层（轮询）以摊平首次构建和快速移动的采样开销。
  - 锚点每 8 km 重定位一次，保证 6 km 远景环仍处于精确局部坐标内。6 km 以外不再生成实例，由 PQS 地形块与远景球壳顶点色（`HabitatTint` / `ResolveSurfaceColor` 读取同一份生态场）延续森林底色；轨道高度隐藏所有植被批次。
  - 植被未参与资源采集、季节演替或生物种群模拟，地表建筑附近也未做植被清理；尚未实现按 PQS 块生命周期挂接的植被瓦片、遮挡剔除或 GPU 驱动实例化。

## 渲染改动

1. 保留 SurfaceAudit 和 SkyAudit 的海岸、月面和大气固定观察点，另外在向阳陆地上按生态条件搜索可见森林。原先只认 M_SurfaceDetail 的断言现检查地形实际使用的材质母版，排除云层和植被。
2. 星体坐标按 4096 m 整周期平移，降低原 256 m 重复感。使用连续切向基与屏幕导数过滤，跨块不依赖相机位置。噪声仍具有有限周期。
3. 地表材质分别输出基础色、粗糙度和世界空间扰动法线。内置 UV0 存单位方向 XY，UV1 与 UV2.x 存细节坐标，UV2.y 存水域或月面标记，UV3 存方向 Z 及坡度。自定义材质沿用原来的接口。
4. 海面高度已经展平，远景以水体权重识别海岸。浅海依赖原水深着色，水面粗糙度与双波列法线影响日照反射。波浪不改变碰撞和海拔。岸线仍受原始网格分辨率限制。
5. 有海洋及足够大气的星球使用单层半透明球壳。按纬度、程序噪声、种子和宇宙时间形成移动云带，地面用相同天气函数沿太阳方向偏移形成近似云影。当前未接入真实水汽输运、风场和体积云。
6. 轨道高度增强瑞利散射，调整低空饱和度、晨昏气溶胶暖色及高空曝光。未改变大气物理、地形高度、存档和碰撞。

## 验证入口

材质源位于 [Tools/PlanetArt](../../Tools/PlanetArt/BuildPlanetMaterials.py)，更改 HLSL 后需按脚本头部说明重建资产。默认使用 PBR，旧材质回退模式没有植被和云层。

- CosmFoundry.Planetary.HabitatSeeds 对 20261125、42、8191 各采样 1024 个方向，再重建第一组，逐点比较植被密度。该测试采用快速地理生成和水平坡面，计数不代表正式星球的森林覆盖率。
- CosmFoundry.Rendered.SurfaceAudit 检查海岸、月面、森林、PQS 和碰撞。CosmFoundry.Rendered.SkyAudit 检查大气层过渡和日夜场景。还需查看实机图像，并检查日志中是否存在着色器编译回退。
