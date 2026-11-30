# CosmFoundry

KSP 式航天模拟 × 星球殖民建造的框架。UE 5.8，C++ 核心 + 数据资产内容。

当前里程碑：**P2.9 高空 PQS + 近地高精 tile + 体相对接触**——太空层保留 7 天体恒星系、SOI/轨道、3D 系统地图与飞船；太空世界的行星表面在 **40 km 以下**使用 **6 面 cube-sphere PQS**，近地 30/28 km 由高精 tile 接管；**40 km 以上只显示烘焙 shell**，PQS 停止流式构建，烘焙球壳同时保留 >5R 兜底，本地水文 tile 默认用于 30/28 km 近地接管和 E/Enter 独立地表世界。飞船是**数据驱动零件装配 + 分级 + 逐级独立燃料/delta-v**。本轮新增：**近地面默认本地高精 tile（`-CosmPqsOnly` 强制纯 PQS）**、**40 km 以上 PQS 休眠/只显示 shell（`-CosmPqsHigh` 可恢复）**、**视觉/物理双网格（线程池异步构建 + 主线程 PMC 上传 + PMC 池）**、**限制性四叉树 + 构建期边缘缝合/裙边**、**体相对接触积分（固定 1/120 s 子步进，无 body-fixed 钉住）**、**最近天体 LOD 仲裁**、**DetailNoiseStack（domain warp + Cellular 陨石坑）**、**顶点 biome 权重/可选权重材质**。此前已完成：严格邻接 LOD ≤1、同面 quad fanning、PQS chunk 中心定位修复、逐级独立贮箱、黑色地图底图、KSP 式机动节点、再入水平速度继承、双曲线地图、正式 VAB、霍曼窗口、时间调速、预烘焙星球/地面资产、火箭动画、100 km 发射交接、SOI patched-conic。

## 构建

```
"E:\UE\UE_5.8\Engine\Build\BatchFiles\Build.bat" CosmFoundryEditor Win64 Development -project="E:\uep\CosmFoundry\CosmFoundry.uproject" -DisableLiveCoding -NoUBA
```

`-NoUBA` 避免本机 UBA 队列偶发挂起；`-DisableLiveCoding` 保证直接链接加载的 DLL 与源码一致。

编译产物在 `Binaries/Win64/`。VS 2022 装在 `E:\VS2022`，包缓存 `E:\VSData\Cache`，DDC `E:\DDC`。

## 操作

### 太空层（默认出生：Foundry-1 大陆低地上空 400 km）

| 按键 | 功能 |
|---|---|
| 鼠标 | 视角 |
| W/S/A/D + Q/E | 观察者飞行 |
| `=` / `-` | 飞行速度 ×2 / ÷2 |
| `,` / `.` | 时间加速降/升（固定档位） |
| **H / Ctrl+T / Y / G / J / K / N** | **开发测试：双曲线逃逸 / 规划转移 / 时间×100 / 跳到转移窗口 / 执行月际转移 / 创建机动节点 / 20 km 再入测试** |
| **T / Shift+T** | **SAS 开关 / 循环 SAS 模式（稳定、顺行、逆行、径向、法向）** |
| **Shift+N** | **时间加速到当前机动节点，接近节点和低高度时自动降速并停住** |
| **U/I · O/P · PgUp/PgDn** | **机动节点 prograde ±50 / normal ±50 / 时间前后 1/8 周期** |
| **L** | **在近轨道（默认 < 600 km）着陆；单世界触地后 L 只提示，不再直接进 EVA** |
| **E** | **触地后进入地表/EVA 世界（与 L 分离）** |
| **M** | **进入/退出 3D 恒星系地图** |
| **V / F** | 登上最近飞船 / 返回观察者 |
| **W/S**（飞船） | 油门增/减 |
| **X**（飞船） | 切断油门 |
| **A/D · 方向键 · Q/E**（飞船） | 侧倾（推力矢量）/ 俯仰 / 偏航 |
| **按住左键拖动**（轨道飞船） | **旋转追尾相机（spring arm）；临时面板可见时用光标点按钮** |
| **按住左键拖动**（自由/轨道/追尾视角） | **鼠标转向；光标始终可见，松开左键即停止转向，油门/姿态键继续有效** |
| 输入焦点 | **先点击游戏视口**（不是标题栏或右侧面板）；全屏 Firefox/任务管理器等窗口若覆盖游戏会抢走鼠标/键盘，需先最小化。TEMP CONTROLS 默认折叠，面板容器不再全屏拦截点击。 |
| **V**（飞行中） | **循环 自动 → 自由 → 轨道 → 追尾 → 自动；手动选择会锁定，切回自动后恢复按轨道判定** |
| **鼠标滚轮**（飞船/地表火箭） | **摄像机缩放（地面与轨道通用，0.25×–6×）** |
| **Space**（飞船） | **释放当前分级** |
| **右键拖拽 / 滚轮 / 左键**（地图内） | 旋转 / 缩放 / 点选天体 |
| **TAB / R**（地图内） | 循环焦点 / 重设视野 |
| **W/S · X · Space · T · Z**（地图内） | 远程控制飞船：油门 / 切油门 / 分级 / SAS / 手动-轨道；打开地图不会中断引擎或手动飞行 |
| B | 太空层建造模式占位 |

飞船 HUD：分级、质量、燃料、推力、TWR、总 delta-v（按当前剩余分级重算）、Pe/Ap/e/T。轨道设计命令：`CosmCircularize`、`CosmSetOrbit <km>`、`CosmStage`、`CosmDrop <km>`（实验性）。

### 地表层（独立无缝 tile 世界）

| 按键 | 功能 |
|---|---|
| W/S/A/D | EVA 行走（飞行器状态下为飞行） |
| 按住左键拖动 | EVA 第三人称 / 飞行器第一人称视角；光标常驻，松开左键停止转向 |
| Space | EVA 跳跃（火箭内为分级） |
| Q/E | 飞行器下降 / 上升 |
| `=` / `-` | 移动/飞行速度 ×2 / ÷2 |
| **V** | EVA ↔ 大气飞行器（自动切换 LOD 档位） |
| **R** | **登上/离开地表火箭**（发射台在着陆点附近） |
| **VAB 面板** | **STG± / BST± / TNK± / ENG± / PAY± + APPLY：参数化正式装配界面** |
| **TIME 1/10/100/MAX** | **时间倍率预设；`CosmTimeScale <x>` 或 HUD 显示 `queued`** |
| **W/S + X + Space**（火箭） | **油门 / 切油门 / 分级；到 100 km 自动交接太空** |
| **A/D + 方向键**（火箭） | **侧倾 / 俯仰推力矢量** |
| **按住鼠标左键拖动**（火箭） | **旋转 spring-arm 相机**；光标常驻，临时按钮始终可点 |
| **F** | 返回太空，恢复着陆点上空 400 km |
| M / B / `,` / `.` | 地表不可用 |

地表 HUD：行星、群系、tile 坐标、地形、资源、当地海拔、重力、LOD 档位、高模 chunk 数、LOD 三角数、**土壤深度 / 基岩 / 裸露度**。

开发命令：`CosmLand`、`CosmOrbit`、`CosmVessel`、`CosmCircularize`、`CosmSetOrbit <km>`、`CosmStage`、`CosmEntry`、`CosmRocket`、`CosmLaunch`、`CosmRocketAlt <km>`、`CosmDrop <km>`（实验性，需启用 seamless patch）、`CosmFlyer`、`CosmFlyerAlt <km>`、`CosmTravel1km`、`CosmTravel10km`、`CosmFlyerHigh`、`CosmInfiniteFuel`、`CosmTimeScale <x>`、`CosmVab <stages> <boosters> <tank>`、`CosmEscape`、`CosmReentryTest <km>`、`CosmTransfer`、`CosmTransferWarp`、`CosmTransferExecute`、`CosmTransferClear`、`CosmNode`、`CosmNodeAdjust <axis> <m/s>`、`CosmNodeExecute`、`CosmNodeClear`。
命令行测试钩子：`-CosmSurface -CosmRocketAlt=100`（地表火箭直接到 100 km 触发发射交接）、`-CosmSurface -CosmAutoLaunch`（满油门从发射台自动上升）、`-CosmInfiniteFuel`、`-CosmNoSeamless`、`-CosmNoPQS`（关闭所有天体的近景四叉树，回退整球壳）、`-CosmPqsOnly`（强制纯 PQS 到地面，关闭 30/28 km 本地 tile 接管）、`-CosmPqsHigh`（恢复 40 km 以上的 PQS 流式显示，用于画质对比）、`-CosmRmbLook`（临时恢复右键拖动视角；默认左键）、`-CosmDropLanding`（进入太空世界 20 s 后把飞船放到已保存着陆点上空 20 km）、`-CosmNoRings` / `-CosmNoWater`（隐藏本地 tile 的 LOD 环/水面做隔离调试）、`-CosmRebakePlanets`（强制重新生成星球/地面资产）。调试键：`C` 同样触发着陆点 20 km 空投。

## 行星级地理模型

`CosmPlanetGeography`（CosmPlanetary）是轨道和地表的共同真值：

- **球面 Voronoi 板块构造**：Foundry-1 为 **26 板块、36% 大陆板块、74% 海洋**的群岛型海洋世界（seed `912731`，基准温度 23°C）；每块有确定性的基高度。
- **连续基高度混合**：所有板块按角距离高斯加权，避免“最近板块切换”产生台阶/悬崖。
- **精确海洋占比**：对全球原始高度排序，按 `OceanFraction`（Foundry-1 = 0.74）取分位值作为海平面；大洋/大陆比例可控。
- **地球测高曲线重分布**：陆地按分位映射到地球式左偏高度曲线（大多数是低平原，山地只占少数高分位），避免整块大陆变成高原/雪台。
- **Domain warp**：用 3D simplex 扭曲板块边界，海岸线不再是规则多边形。
- **板块边界**：
  - 大陆-大陆碰撞 → 宽阔褶皱山脉（ridged noise）；
  - 洋-洋离散 → 洋中脊；
  - 大陆-洋俯冲 → 海沟 + 大陆侧海岸山脉。
- **多尺度 FBM** 叠加大陆内部起伏、洋盆深度和局部细节。
- **风带/雨影气候网格**：0–30° 信风、30–60° 西风、60–90° 极地东风；按纬度带做两圈纬向水汽平流，海洋蒸发、迎风坡抬升降雨、背风雨影和大陆性干燥；温度 = 纬度 + 海拔递减 + 噪声。轨道壳、地表和着陆点搜索共用该网格。
- **局地侵蚀/水文**（`FCosmHydrologyGrid`，着陆点 51.2 km patch、513×513、100 m 格）：
  - 热力侵蚀（talus）平滑陡坡；
  - priority-flood 填洼 → 湖泊（深度上限防止边缘人造大湖）；
  - D8 流向 + 汇流累积；
  - 河流阈值 → Chaikin 平滑中心线 → 亚格宽河流 signed-distance 场；
  - 河床下切、湖泊水面、边缘 fade 回解析地形。
- **土壤/基岩**：坡度/湿度/温度/海拔/侵蚀决定土层深度与裸露度；基岩分为 Granite / Basalt / Sandstone / Limestone / Sedimentary；影响颜色、肥力和矿产。
- **生态/着色**：海洋、浅海陆架、深海、冰封极海、沙滩、森林/草原/沙漠/冻原/高山/雪线；数据驱动群系矩阵。
- 所有函数都是 `(seed, plate count, continental fraction, radius, sea level, base temperature)` 的纯函数，线程安全，供 shell、局部地表和未来存档共用。

## 预烘焙星球资产（地面层 + 轨道层对齐）

- 启动时**不再每次程序化重算整个星球**：`UCosmGlobalSurfaceMap::BuildHexCached` 先读 `Content/CosmPlanetAssets/<Planet>_hex<f>.cosmplanet`，命中后直接构建轨道外壳；未命中才生成并保存。母星 Foundry-1 缓存约 35 MB、加载 **50–70 ms**；其他天体约 2–5 MB、加载 3–15 ms。
- 缓存包含：geodesic 粗 hex cells（中心/角点/海陆/高度/颜色）、陆地细分后的轨道网格（顶点方向/高度/颜色/索引）、以及源哈希（星球名、半径、seed、板块数、大陆比例、海平面、温度、海洋占比、hex 频率）。哈希/版本不匹配会自动回退重生成。
- **地面层同样有资产**：`Content/CosmPlanetAssets/Ground/<Planet>_<tile>_<hash>.cosmhydro` 保存一个 49.1 km tile 的 513×513 侵蚀高度、水面、汇流、河流/湖泊 mask 和河道场。地面 seed 现在按 **tile ID 固定**（不再是 landing point 随机），同一 tile 反复进出只加载同一个资产，地面与轨道共享同一 tile/planet seed。
- 生成/重建：删除对应文件或用 `-CosmRebakePlanets` 启动一次。正常日志：
  `CosmHexMap: Foundry-1 loaded baked planet asset Foundry_1_hex64.cosmplanet ... (procedural build skipped)`
  `CosmSurface: loaded baked ground asset Foundry_1_F1_45_47_L6_<hash>.cosmhydro ...`
- 说明文件：`Content/CosmPlanetAssets/README.txt`。

## 轨道视图

- 母星轨道外壳来自 **hex f=64 粗 cell + 陆地 3 级细分**（其他天体 f=16），启动时优先加载 `Foundry_1_hex64.cosmplanet` 烘焙资产；地表局部仍用 512/面 cube tile 高模覆盖层，两者共享同一 `CosmPlanetGeography` seed/参数。
- 400 km 观察者默认自动选在**日照面大陆低地**上空；当前母星已用 PlanetGen 管线完整替换为**干旱峡谷/撞击坑风格**：无海洋、30 板块、seed 604231、ridged canyon + crater + fbm，群系为 polar ice / basalt highland / salt flat / rust canyon / dune sea / regolith。旧海洋风格备份在 `E:\uep\planet_backup_20261125_1236`。
- Ceria 等天体仍保留海洋；极区海洋会按温度转成冰面。陆地有沙滩带、雪线、群系色（母星无海洋时没有海面/沙滩带）。
- 远景整球、大气边缘、恒星、轨道/3D 地图、飞船保持原架构。

## 连续 PQS 表面（shell 只做远景兜底）

按 KSP 的 PQS 方案，太空世界现在从 **远轨道一直到地面都使用同一套 cube-sphere PQS**，不再在 160 km 和 8 km 切换不同视觉层。这样三层之间的颜色、材质和几何风格保持一致。

1. **Scaled / far shell（> ~5 倍行星半径）**
   - `UCosmPlanetShellComponent`：hex 烘焙外壳、大气边缘、恒星/远天体。
   - 只在 PQS 尚未就绪（流式第一帧）、**40 km 以上**或距离 > 5R 时显示；远距离/地图不会出现空球。
2. **PQS 近中景（40 km–28/30 km）**
   - `UCosmTerrainLODComponent`：6 个立方体面，每个面一棵 quadtree；顶点从立方体面归一化到球面。
   - 根据相机距离/quad 弧长 split/merge；只构建焦点附近的可见 quad。
   - **严格邻接 LOD ≤1**：每帧收集可见叶子后，对四条边（含跨立方体面）做 3 点采样；相邻叶子细 2 级以上时强制细分粗的一侧，直到全图一致。
   - **quad fanning**：同面相邻叶子粗一级时，把细 chunk 的偶数边顶点保留、奇数边顶点压到粗 chunk 的弦上；跨面接缝仍用向下 skirt 兜底。
   - `MaxLODLevel=17`（近地 chunk 约 24 m），`GridRes=16`；每帧构建 6 个 chunk；LRU 缓存 3000 个 chunk。
   - 朝向更粗/未知邻居的半边带向下 skirt；同级/更细边由共享顶点与 fanning 密封。视觉块**不生成碰撞**，近地物理由隐藏的低模碰撞双胞胎负责（同一采样器/种子）；低 LOD 不投影避免大三角形阴影 acne。
   - chunk 顶点相对 chunk center 存放（double 相减后再转 cm），避免 2000 km 尺度 jitter。
3. **Local high-detail tile（仅 EVA/地表世界）**
   - `ACosmLocalMapActor` 仍负责独立地表世界的 49.1 km tile、5 m 网格、513×513 水文/侵蚀、土壤/基岩、4 级 LOD 环。
   - 太空世界的下降/着陆不再切换到它；按 E/Enter 进入地表世界后才加载。
   - 默认在 30 km 预生成隐藏的本地高精 tile，PQS 继续显示；到 28 km 且焦点周围 3×3 高模块/环准备完成后接管近地。`-CosmPqsOnly` 可强制 PQS 一直负责到地面。按 E/Enter 进入地表世界后仍加载独立 tile。

切换逻辑：
- `>40 km`：shell 可见，PQS 抑制且不构建；PQS 流式只在 40 km 以下启动。
- `40–28 km`：PQS 可见并流式构建；shell 继续作为兜底，直到 PQS chunk 密集覆盖。
- `<28 km`：本地高精 tile 接管近地。
- 触地/起飞使用 PQS 采样器给出的当前高度场；`E` 触地后进入独立地表/EVA 世界，`L` 只负责着陆。
- **体相对接触**：控制器每帧把当前 PQS 地面半径 + 40 m 净空交给 `AVessel` 的双精度弹簧/阻尼器；积分器在体相对 frame 内以固定 1/120 s 子步进（最多 8 步）求解，不再每帧把箭体钉在世界坐标。触地只做一次位置/姿态初始化，之后由接触力支撑，并用库仑式静摩擦防止停在斜坡上缓慢下滑，开油门自然起飞；地形 LOD 变化不会拖着物理体漂移。
- **着陆段摄像机**：50 m → 26 m 追尾，near clip 2 cm；相机 boom 挂在**未缩放的 SceneRoot**，不再继承火箭 2×2×6 缩放。
- **摄像机模式由轨道状态决定**：只有**闭合且近地点高于大气层 + 5 km** 的完整环绕轨道才自动使用轨道视角（北向上，与地图一致）；亚轨道、逃逸/双曲线、再入和大气内自动使用自由视角（**地表为下**，星球固定在屏幕下方）。飞行中按 `V` 在自动/自由/轨道/追尾间循环，手动选择后锁定，切回自动才恢复判定；不再占用 Backspace，避免与 CONTROLS 冲突。**鼠标光标常驻**，只有按住左键拖动才旋转视角；W/S/A/D/方向键等飞行输入始终可用；`-CosmRmbLook` 可临时恢复右键拖拽。太空相机在 `BeginPlay` 强制初始化到 Free/anchored，左键的 yaw/pitch 直接写入 spring-arm 的**绝对世界旋转**（不会旋转火箭本体），避免 Auto 未初始化时输入只改状态、画面不转。
- **滚轮缩放**：地面/轨道通用，0.25×–6×；由 PlayerController 直接处理 `MouseWheelAxis`，不再依赖 Pawn 未收到的输入轴。

### LOD 与落地稳定性

- **四叉树迟滞**：已分裂的节点必须在焦点明显更远（1.35× 阈值）后才合并，避免临界距离反复 split/merge 导致闪烁。
- **父块包络**：子块未全部建好前继续渲染最近的已建祖先块，子块就绪后同帧替换，不出现空洞或共面 z-fighting。
- **分帧 + 分时**：PQS 每帧最多上传 6 个已完成的视觉块，线程池中最多 4 个并发构建；碰撞双胞胎每帧最多构建 1 个。本地 tile 高模块每帧 2 个，粗 LOD 环每帧最多重定心 1 个。
- **视觉/物理双网格**：PQS 视觉块不生成碰撞；近地块另有 6×6 的隐藏低模碰撞双胞胎，采样同一高度场/种子，视觉 LOD 变化不会把物理地面一起简化。默认触地接触主要使用 PQS 解析高度场，碰撞双胞胎用于低空机体/场景接触。
- **本地 tile（近地默认）**：30 km 预生成、28 km 接管；高精度半径 1.6 km（320 m 块）、近环 40 m 单元；环网格使用隐藏备用 mesh 建完再交换，旧环在交换前始终可见，重定心带迟滞。`-CosmPqsOnly` 可关闭接管。
- **PQS 边缘连续**：限制性四叉树保证邻接 LOD 差 ≤1。每条边按两个半段查询邻居，只有压到更粗邻居的半段才做 fanning，避免“一半粗、一半细”时整条边失效。构建期同时插值位置、面级全局 UV、解析法线和 Grass/Rock/Snow/Water 权重；水面/陆地混合边按渲染高度分类，消除绿色细缝和色调缝。裙边也只生成在朝向更粗/未知邻居的半边，同级/更细边不再生成多余竖墙；跨立方体面接缝和邻居后续分裂由这些半段裙边兜底，不在 Tick 中逐次重建（那样会让流式 chunk 饿死）。
- **相机防穿地**：PQS 和本地 tile 路径都用相机脚下 18 m 环采样钳制，不再钻进山坡看到背面/缺块。

### 大气分层与层间过渡

- **按高度三段大气**：`ACosmPlayerController::UpdateAtmosphereForAltitude` 以行星大气顶为归一化高度，在 **地表 / 上层 / 近轨道** 三档之间平滑插值：
  - 地表：更强 Mie 尘霾、较高 Rayleigh、暖色 ground albedo，天光/曝光更亮；
  - 上层：Mie 明显降低，Rayleigh 为主，天空更薄更蓝；
  - 近轨道：Mie 接近 0，Rayleigh 形成薄的蓝色/暖色行星边缘，Skylight 接近 0、曝光更暗、Bloom 更低。
- 大气参数变化按 **1 s / 800 m** 节流，避免 SkyAtmosphere LUT 每帧重建；Skylight 强度和 PostProcess 曝光/饱和度/Bloom 同步随高度调整。
- **层间颜色统一**：本地 tile 的高精块由逐 cell 颜色改为**逐顶点 PQS palette 采样**（保留本地河流覆盖），28 km tile 接管时主要变化是分辨率而不是色块。
- **层范围**：>40 km baked shell；40–28 km PQS + shell 兜底；<28 km 高精 tile。高空层与 PQS 使用同一套 biome/atmosphere tint，tile 使用同一 surface palette。
- 后续：shell 六边形顶点色平滑、体积云/高度雾分层（地表积云、上层薄云、近轨道云顶）。

### PlanetGen 式机制复刻

- **异步 chunk 构建**：PQS 顶点/索引/法线/颜色在 `Async(EAsyncExecution::ThreadPool)` 中生成，完成后主线程按预算上传到 PMC；`MaxAsyncChunkBuilds` 控制并发，不再让大块噪声采样卡游戏线程。
- **PMC Actor Pool**：PQS 视觉块被淘汰时进入 `ChunkMeshPool` 复用（`MaxPooledChunkMeshes`），不再每块 Spawn/Destroy；本地 tile 原有的 `ChunkPool` 继续使用。
- **多星球 LOD 仲裁**：`ACosmPlayerController::UpdatePlanetLODArbiter` 每 0.5 s 选最近天体，只允许它运行 PQS/高模；其他天体强制使用 baked shell。加入迟滞（挑战者必须明显更近）避免 SOI 边界抖动。
- **3D 噪声细节层**：`UPlanetDefinition::DetailNoiseStack` 在 `UCosmNoiseTerrainSampler` 和本地 tile 中同时叠加；所有行星默认加 domain-warped macro 层，无海洋/岩石天体再加 Cellular 陨石坑层。`-CosmRebakePlanets` 会把这些细节写入 far shell/PQS/local 共用的 baked assets。
- **顶点权重数据**：`FCosmSurfaceColor` / `FCosmChunkMeshData` 现在产出 Grass/Rock/Snow/Water 权重；`UPlanetDefinition::WeightMaterial` 是可选材质槽。默认仍使用最终 vertex color，避免没有权重材质时出现错误颜色；设置权重材质后 PQS 顶点色切换为权重通道。
- **地图拖拽**：地图打开时显式切到 `GameAndUI`，右键优先读取原始鼠标增量、缺失时回退到光标绝对位移，不再出现只能转一次或到屏幕边缘卡住。
- **地图天体**：每个天体用真实比例的实心球体渲染（`SurfaceRadiusM × MapScale`），不透明并参与深度测试；轨道线/标记会被球体正确遮挡，球体也会遮挡其后的轨道。地图专用 key/fill 灯只在本体上生效。

仍未做：跨立方体面 quad fanning 已停用（为避免邻居变化触发原地重建），跨面接缝由裙边覆盖；已构建 chunk 的 fanning 在邻居之后分裂时也由裙边兜底，直到该 chunk 被淘汰/重建。PQS 材质仍是顶点色/基本材质，海岸/气候边界近看块状；PQS 的河网/湖泊/土壤细节只在进入地表/EVA 世界后可见。

## 地表全局大 tile 地图

- **行星级地图先分六边形 tile**：`UCosmGlobalSurfaceMap::BuildHex` 在星球壳之前生成 geodesic hex sphere（母星 f=64，其他 f=16；固定 12 个五边形），每个 cell 采样中心高度、海/陆和群系色，完整覆盖整个星球；日志 `CosmHexMap: ... coarse hex sphere ... cells=40962 (pentagons=12)`。
- **再细分地貌**：陆地 hex cell 继续做 3 级三角细分（海洋 cell 1 级）采样精确高度/群系色，生成约 1.17M 顶点 / 746k 三角形的详细 hex 地形；日志 `landform subdivision ...`。hex 外缘做轻微暗边 + 每 cell 微色差，轨道视角能看出六边形结构。
- **最后才生成轨道模型**：`UCosmPlanetShellComponent` 只接收完成后的 hex 地形网格（位置/颜色/索引），不再独立采样地理函数；日志顺序固定为 `coarse hex sphere` → `landform subdivision` → `CosmPlanetShell: built exterior ... from hex terrain`。旧的 cube-sphere 完整地图保留为 fallback。
- 地表/着陆点仍使用 cube-sphere level-6 tile（Foundry-1 约 49.1 km）作为局部高分辨率覆盖层与交接坐标（`F1/45/47 L6`）；landmark 同时映射到最近的 hex cell（如 `H1846`），轨道 HUD 显示 `tile ... hex ...`。
- `FCosmLandingSite` 携带 tile 面/层/X/Y、tile 中心方向、尺寸和着陆点偏移；局部地图的 `(0,0)` 固定在 tile 中心，着陆点是 tile 内偏移。
- 局部地图是带曲率的 tile 补丁：每个顶点按 tile 中心 frame 映射回球面方向；曲率下坠保证 tile 边缘落在地平线下。局部水文 51.2 km 覆盖一个 level-6 tile，河流/湖泊/土壤/基岩是地面真相；PQS 负责 160–8 km 中景，本地 tile 在 8–0 km 提供最终细节。
- 轨道 HUD 显示 `SITE ... tile F1/45/47 L6 hex H1846 dist ...`；轨道中绘制站点信标、tile 四角和 hex 标签，使用真实球面采样。
- **精确映射**：地面/水面 z 都按 `R - sqrt(R² - d²)` 下坠；水面高度使用 `WaterLevelM - curvature`，角色/火箭/飞船舷置与碰撞都走同一曲面高度。

## 地表局部世界

- 使用同一张空关卡 `/Engine/Maps/Entry`，GameMode 按 `UCosmSessionSubsystem::bSurfaceMode` 分支；不注册天体，不生成轨道/飞船/3D 地图。
- **局部地图 = 大 tile 中心的带曲率切平面曲面**：
  - 每个局部 tile/顶点按 tile 中心 `FrameDir*R + FrameEast*X + FrameNorth*Y` 映射回行星单位方向；
  - 高度 = `行星海拔(dir) - 局部最低海拔 + 5m 级本地细节 - 曲率下坠(R - sqrt(R²-d²))`；
  - 曲率让远处地形和水面自然落到地平线以下，避免“无限平原”看到 LOD 边缘断崖；
  - 气候/群系按同一地理模型的温度/湿度/海拔判定；
  - 局部水表 = 若着陆点周边 25.6 km 采样触海，则取行星海平面的局部 z；否则取该范围内最低行星海拔（内陆湖/谷地）；水面网格同样按曲率弯曲；
  - 局部侵蚀/水文网格覆盖 51.2 km，河流/湖泊参与高度、分类、颜色和水面。
- **Distant-Horizons 式 4 级 LOD 环**（每环一个粗网格，按 snap 中心重建，环间用向下 bias + skirt 缝合）：

| 状态 | LOD0 | LOD1 | LOD2 | LOD3 地平线 | 高模 chunk |
|---|---|---|---|---|---|
| EVA | 1.6 km / 20 m | 6.4 km / 80 m | 25.6 km / 160 m | 102.4 km / 640 m | 640 m 半径（预取 960 m，121 chunks） |
| 飞行器 | 3.2 km / 40 m | 12.8 km / 160 m | 51.2 km / 320 m | **819.2 km / 5120 m** | 480 m 半径（预取 640 m，81 chunks） |

- 近/中环各约 53,760 三角形，远环 209,920，地平线环 204,800；EVA/VESSEL 总 LOD 约 527k 三角形，高模另计。远景不是“一块低模”，而是四级几何 LOD 环 + 高模 chunk。最外环的 skirt 会延伸到水面以下，曲率与距离雾一起隐藏地平线边缘。
- **飞行器升限 100 km AGL**：100 km 处可见地平线约 632 km，落在 819.2 km 最外环内。之前的 4 km 是旧 204.8 km 远环的可见性保护；现在远环扩到 819.2 km / 5.12 km 格，飞行器可以飞到大气层上沿。再往上（>100 km）局部切平面已经接近轨道尺度，需要真正的球面/轨道世界交接，`F` 仍返回太空层。
- **平滑法线**：LOD 环由逐 cell 平面法线改为高度网格法线（与高模一致的邻域梯度），远景山体/坡面不再硬折；水体法线朝上。
- **河网可见性**：100 m 水文格生成河网；高模/近环按 signed-distance 河宽渲染，粗环只做轻微水色 tint，避免 1 km 网格变成蓝色方块。
- 高模 chunk：32×32 tile（160 m），完整 5m/tile 平面着色；围绕玩家按距离优先级分帧流送，离开范围进入 `ChunkPool` 复用。
- 高模数据用 `ParallelFor` 生成；低模环高度/逐 cell 颜色也并行生成。
- 水面：64×64 曲面网格跟随最远 LOD 环中心，并施加同一曲率；河/湖/海岸作为低洼区域被水面覆盖，水平线不再是硬边。
- 大气飞行器：数据驱动机翼/双喷气/机身零件，第三人称追尾相机；当前是高度场跟随的 survey craft，不是完整升力/失速物理。

## 模块化飞船 / 轨道设计

- **数据模型**：`UVesselDefinition` = 零件实例（`UPartDefinition` + 相对变换 + `Stage`）。零件有干质量、引擎推力/Isp、贮箱容量、机翼面积/升力、占位形状和颜色。
- **运行时装配**：`CosmVesselAssembler` 计算总干质量、燃料、推力、TWR、逐级 delta-v（火箭方程）、机翼面积/升力面积；`BuildPartVisuals` 用基本形状装配零件层级。
- **演示火箭**：两级 + 芯级/助推器、3 台助推发动机、4 片尾翼、指令舱、整流罩；总湿重约 18.3 t，助推推力 960 kN，TWR 5.35，总 delta-v 约 6.23 km/s。
- **演示飞机**：机身/驾驶舱/双翼/尾翼/双喷气，翼面积 36.6 m²；表面飞行器用零件装配和第三人称相机。
- **燃料/分级**：`Space` 释放当前分级；剩余级重新计算质量/推力/delta-v；推力按 `thrust / mass` 加速，燃料按 `thrust / (Isp*g0)` 消耗；HUD 显示分级、质量、燃料、TWR、delta-v。
- **轨道设计**：
  - `CosmCircularize`：在当前半径/轨道平面内瞬时圆化，HUD 显示 dv；
  - `CosmSetOrbit <km>`：按当前轨道平面把飞船放到指定高度圆轨道（Pe=Ap=高度）；
  - `CosmStage`：分级；
  - 3D 地图继续绘制轨道椭圆、SOI、Pe/Ap 标记。
- **SAS**：`T` 开关，`Shift+T` 或面板 `SAS+` 循环 稳定 / 顺行 / 逆行 / 径向出 / 径向入 / 法向 / 反法向。姿态以 35°/s 收敛，手动摇杆输入优先；注意火箭推力轴是本体 +Z，SAS 用 `MakeFromZX` 对准目标，避免侧轴朝天。
- **机动节点与时间加速**：节点 HUD 实时显示 `T-` 倒计时；`Shift+N` / 面板 `WARP NODE` 自动切换到轨道模式并加速到节点，接近节点时按剩余时间逐级降速，到达后停表。安全上限按当前高度和近地点分档：<5 km 1×、<15 km 2×、<30 km 5×、<50 km 10×、<80 km 50×、<120 km 100×、<250 km 500×、<500 km 2000×、更高 10000×；低近地点轨道会按近地点降档，避免高速跳过再入段。地图时间徽章会显示 `(safety xN)`。
- **本地 tile 近地接管（默认）**：`ACosmPlayerController::UpdateSeamlessSurfaceMap` 在飞船进入 **30 km 以下**时在太空世界预生成一个隐藏的当前 subpoint `ACosmLocalMapActor`，复用地形/水文/水面，tile 锚点每帧跟随行星 universe position；PQS 继续负责高空可见表面，本地 tile 在后台流式构建（LOD 环分帧生成，避免一次性卡顿）。到 **28 km** 且焦点周围 3×3 高模块和全部 LOD 环就绪后，同一帧显示 tile 并抑制 PQS，本地 tile 在 28–0 km 接管；本地 tile 以全球海平面为水位零点，避免 PQS 低模把海岸画成海面、本地 tile 却是陆地的跳变。近地触地仍由 `AVessel` 的体相对接触求解，不再 body-fixed 钉住。`-CosmPqsOnly` 可强制纯 PQS 到地面。按 E 才进入独立地表/EVA 世界（L 只负责着陆）。

## 地面发射 / 100 km 交接 / 继承状态入轨 / 0–20 km 单世界触地

- **地表火箭** `ACosmSurfaceRocket`：使用同一套 `UVesselDefinition` / `CosmVesselAssembler` 零件与 stats，在局部地图的 (X,Y,Z) tile 框架里自由矢量飞行；有发射台、模块化零件、分级、燃料、TWR、HUD 和 spring-arm 相机。
- 发射台在着陆点附近的干燥 tile 上；EVA 按 **R** 登舱/离舱；W/S 油门，X 切油门，Space 分级。
- **上升到 100 km AGL** 时 `ACosmSurfaceRocket::TriggerLaunchHandoff` 写入 session 的**完整飞行状态**：
  - 在 tile frame 中的 `(FlightX, FlightY, FlightZ)` → 行星局部位置 `HandoffLocalPositionM`（相对行星中心，不是只传方向）；
  - 完整速度向量 `HandoffLocalVelocityMps`（水平 + 垂直，m/s，相对行星）；
  - 火箭姿态 `HandoffAttitudeUp` / `HandoffAttitudeForward`（行星局部）；
  - 分级、燃料、AGL、datum 高度和着陆 tile/landmark。
- **太空 GameMode 继承而不是重置**：直接用 `HandoffLocalPositionM` / `HandoffLocalVelocityMps` 生成飞船，姿态由 up/forward 传入；不再插入 160 km 圆轨道。随后 `CosmKepler::StateToElements` 计算真实的 osculating 轨道；亚轨道/双曲线状态保持手动飞行，HUD 显示实际 `Pe/Ap/e/T`。只有旧 session 没有完整状态时才回退到 160 km insertion assist。
- **入轨加载过渡 +5 km**：100 km 交接时把生成位置沿当地径向额外抬高 5 km（`LaunchTransitionAltitudeM`），让加速太空世界加载的 1–3 s 被这段“已飞过”的高度隐藏；日志 `load transition +5.0 km`。速度向量不变，实际轨道仍从抬高后的状态计算。
- **实测**：`-CosmRocketAlt=100` 的 dev hook 在 100 km 注入 1500 m/s 水平速度；日志 `CosmLaunch: inherited orbit Pe=-1865 km Ap=101 km e=0.880, v=1500 m/s`，截图 `E:\uep\launch_inherit_orbit.png`。这说明轨道来自地表速度向量；若要圆化，需要玩家继续点火抬升近地点。
- **再入完整速度继承**：`IssueEntryHandoff` 现在写入 `HandoffLocalPositionM` 和完整 `HandoffLocalVelocityMps`（相对行星的 3D 速度），地表 GameMode 把速度分解为径向 `vr` 与 tile 局部 `(East, North)` 水平分量，并传给 `ACosmSurfaceRocket::InitializeEntry`；再入火箭 HUD 显示 `vh`。实测日志 `CosmEntry: handoff ... v=(29,2845,-2764) m/s (vr -35, vh 3967)`，地表火箭 HUD `ROCKET [ENTRY] ... speed 3973 m/s vh 3966`。
- **0–20 km 单世界触地**：seamless patch 有效时不再在 20 km 自动切世界；飞船在太空世界继续下降，控制器用**当前 PQS 高度场**（含近地 8 点环采样）给出地面半径，接触由 `AVessel` 的体相对弹簧/阻尼器 + 固定子步进处理。触地时只做一次体相对位置/姿态初始化和着陆点记录，之后不钉世界坐标、不冻结积分器；HUD 显示 `TOUCHDOWN ... press E for surface/EVA`。按 E 才进入独立地表世界，并直接使用触地点 tile；L 只负责触地/着陆流程。实测日志 `CosmTouchdown: PQS landing in Foundry-1 ...`，单次触地、触地后 AGL 稳定。
- **无 patch 回退**：`-CosmNoSeamless` 或在 0–20 km 前 patch 不可用时，仍可走 20 km 地表关卡交接；`UpdateAtmosphericEntry` 对已在下落且未 arm 的飞船也会自动 arm，方便 `CosmReentryTest`/dev drop。
- **发射仍是 100 km 处的一次关卡加载**；再入在 120–0 km 是同一太空世界 + 同一/相邻 tile，最后按 E 才加载独立地表世界。单世界 patch 的 tile 重锚定/触地已完成验收，不再列在限制中。
- 自动测试：
  - `-CosmSurface -CosmRocketAlt=100`：发射台火箭直接到 100 km，继承完整状态；日志 `CosmLaunch: inherited state ...` / `CosmLaunch: inherited orbit ...`。
  - `-CosmSurface -CosmAutoLaunch`：满油门从发射台实际爬升，约 53 s 到 100 km 交接。
  - `-CosmSurface -CosmRocketAlt=100 -CosmNoSeamless` + 按 N：20 km 水平再入测试，自动触发地表交接；日志 `CosmEntry ... vh 3967`，截图 `E:\uep\entry_horizontal_surface2.png`。
  - 同一场景去掉 `-CosmNoSeamless` + 按 N/D1：0–20 km 单世界 PQS 触地；日志 `CosmTouchdown: PQS landing ...`，截图 `E:\uep\single_world_clear.png`。
  - `-ExecCmds="CosmVessel,CosmSetOrbit 90,CosmEntry"`：太空 → 地表再入火箭；实测 `E:\uep\entry_handoff_surface.png`。

### 飞船操控与相机

- **太空飞船**：`AVessel` 的相机改为 `USpringArmComponent` + 鼠标控制视角；发射/入轨交接后默认是**沿速度方向的追尾视角**（不再强制俯视行星），地面和轨道都可用**鼠标滚轮缩放**（每格约 15%，范围 0.25×–6×）。临时控制面板显示光标时，**按住左键拖动**旋转视角；松开左键恢复光标。`-CosmRmbLook` 可恢复右键。面板的 `LOOK`/`MAP` 按钮也能旋转视角/地图。
- **手动飞行**：登上飞船时 `bManualControlOverride=true`，`Z` 从 rails 切到手动并**不会被自动 rails 吞掉**；W/S 油门、X 切油门、A/D 侧倾推力矢量、方向键俯仰、Q/E 偏航、Space 分级、鼠标转视角。手动飞行用**双精度 SOI 相对积分**（不是 Chaos 刚体，避开 origin rebase 不支持物理场景的问题）；HUD 显示 `[MANUAL]`、油门条/推力、`nose->pro` 与当前轨道。按 `Z` 可随时回到 rails/时间加速（回 rails 时自动收油门）。
- **地表火箭**：同样使用 spring-arm 鼠标相机（**按住左键拖动**旋转，松开恢复光标；**滚轮缩放**）；A/D 是**侧倾推力矢量**（不是单纯自旋），方向键俯仰；HUD 显示 `throttle [####------]+60% / thrust kN / TWR / tilt roll,pitch`，油门条和 `+/-` 趋势直接显示推力加减；侧倾/俯仰也实时变化。`-CosmRmbLook` 可恢复右键。
- **HUD**：飞船单独绘制 `VESSEL ... throttle ... thrust ... nose->pro ...`、`DESIGN ...` 与 `ORBIT ...`；不再有控制器重复的 VESSEL 行。地表火箭显示 `ROCKET ... throttle ... thrust ... TWR ... tilt`。
- **实时轨道地图**：按 `M` 打开 3D 地图时，如果当前 pawn 是飞船，会**自动把镜头聚焦到飞船的 SOI 母体**（例如 Foundry-1），并绘制飞船当前的 osculating 轨道（黄色实时线 + Pe/Ap 标记）。地图打开时隐藏行星壳/地形/飞船实体，只保留系统点和轨道线；左侧 HUD 显示当前飞船 `Alt/Pe/Ap/e/T`，地图界面底部/`VESSEL LIVE ORBIT` 行同步刷新。
- **无限燃料测试**：控制面板 `FUEL INF`、控制台 `CosmInfiniteFuel` 或启动参数 `-CosmInfiniteFuel` 切换；开启后地表火箭/太空飞船每 tick 回满燃料，HUD 显示 `fuel INF`，用于测试入轨/圆化/转移而不受燃料限制。
- 截图：`E:\uep\maneuver_node_created2.png`（节点面板 `NODE T+0.2h dV 250 m/s Pe 200 km Ap 811 km`）、`E:\uep\maneuver_node_map2.png`（黑色地图 + 紫色节点/结果轨道）、`E:\uep\perstage_before.png`（逐级 HUD `stg 11000/11000 (tot 14200)`）、`E:\uep\perstage_after_burn.png`（只烧当前级 `stg 9773/11000`）、`E:\uep\perstage_after_stage.png`（分级后 `stg 3200/3200 (tot 3200)`）、`E:\uep\map_black_background.png`（黑色地图底图）、`E:\uep\launch_inherit_orbit.png`（继承 1500 m/s 地表速度后的真实 osculating 轨道 Pe=-1865 km/Ap=106 km/e=0.879，+5 km 过渡）、`E:\uep\single_world_clear.png`（0–20 km 单世界触地，按 L 进入地表）、`E:\uep\entry_horizontal_surface2.png`（再入水平速度继承：vh 3966 m/s）、`E:\uep\map_hyperbolic_route3.png`（双曲线逃逸地图路线）、`E:\uep\map_transfer_green.png`（Dustmoon 霍曼转移绿线 + ARRIVE 标签）、`E:\uep\transfer_executed.png`（执行后 Pe 200 km / Ap 6000 km）、`E:\uep\vab_applied_3stage.png`（正式 VAB 设计）、`E:\uep\ascent_throttle_12s.png`（100% 油门上升）、`E:\uep\rocket_plume_visible.png`（发动机尾焰）、`E:\uep\time_scale_rails_100.png`（rails + ×100 时间）、`E:\uep\hex_shell_200_panel.png`（六边形全球地形 + `FUEL INF`）、`E:\uep\orbit_route_map_final3.png`（实时黄色飞船轨道）、`E:\uep\control_panel_big_launch.png`（大号 LAUNCH 按钮）、`E:\uep\control_panel_hold_thrust2.png`（面板 THR- 100%→0%）、`E:\uep\surface_tile_map_final.png`（地表 tile HUD）、`E:\uep\space_soi_transition.png`（Foundry-1 → 日心 SOI）。

### 临时程序内控制面板（可删）

- 右侧常驻 **`TEMP CONTROLS`** 面板，鼠标点击即可操作所有主要功能；顶部 `HIDE` 收起，右下角 `CONTROLS` 重新展开。面板用 `GameAndUI` + 光标，按钮不抢键盘焦点。
- 面板按 `ACTIONS / ORBIT / MOVE / THROTTLE / VECTOR / CAMERA / MAP` 分组：
  - 顶部有一个**大号绿色上下文按钮**：EVA 时 `LAUNCH ROCKET`、发射台 `LAUNCH`、升空 `STAGE`、再入 `RETRO BURN`；比网格按钮更易点。
  - `ACTIONS`：`LAUNCH`（登箭/点火/上下文）、`ROCKET`（上下火箭）、`STAGE`、`CUT`、`RETRO`、`AIR/EVA`、`ORB/LAND`、`MAP`、`VESSEL`、`SURVEY`、`RAILS`、`ENTRY`。
  - `ORBIT`：`CIRC`、`160/200/500/1600` 圆轨道、`D10/D1`、`WARP±`、`SPD±`、`BUILD`、**`FUEL INF` 无限燃料**、**`HYPER` 双曲线测试**、**`REENTRY` 20 km 再入测试**。
  - **`VAB / TRANSFER`**：`STG±`（1–3 级）、`BST±`（0/2/4 助推器）、`TNK±`（1–3 拉长）、`ENG±`（1–3 核心机）、`PAY±`（0–40 t 载荷）、`APPLY` 应用为正式飞行器、`RESET`；上方实时显示湿质量/推力/TWR/dV。`XFER` 循环霍曼目标、`WINDOW` 跳到发射窗口、`EXEC` 执行月际辅助转移、`CLEAR`；`TIME 1/10/100/MAX` 时间倍率。
  - **`MANEUVER NODE`**：`NODE`、`T-`/`T+`、`PRO±`、`NRM±`、`RAD±`、`EXEC`、`CLEAR`；节点结果轨道实时画在地图上。
  - `MOVE`：`W/A/S/D`（按住）、`JUMP`、`UP/DOWN`（飞行器升降）、`RESET` 视角。
  - `THROTTLE / VECTOR`：`THR-/THR+`（按住）、`CUT`、`FULL`、`ROLL L/R`、`PIT U/D`、`YAW L/R`、`VEC 0`、`STAGE`。
  - `CAMERA / MAP`：`LOOK L/R/U/D`（按住）、`MAP L/R/U/D` 旋转、`FOCUS`、`REFIT`、`ZOOM±`。
- 按住类按钮（移动、油门、姿态、视角）使用 `OnPressed/OnReleased`，松开即清零；隐藏面板会自动清零，避免卡输入。鼠标视角默认**按住左键**，但面板打开或建造放置时不会启动左键视角，避免和按钮/放置点击冲突。
- 仍保留右下角的上下文按钮：`LAUNCH ROCKET → LAUNCH → STAGE → RETRO BURN`，方便快速操作。
- 截图：`E:\uep\control_panel_final.png`（面板全貌）、`E:\uep\control_panel_launch_ok.png`（点击 `LAUNCH` 后进入火箭）、`E:\uep\control_panel_hold_thrust2.png`（按住 `THR-` 把油门从 100% 降到 0%）。
- 代码位置：`ACosmPlayerController` 的 `CreateVirtualControlPanel / RemoveVirtualControlPanel / SetVirtualControlPanelOpen / ApplyVirtualInputs`，以及 pawns 的 `SetVirtualMoveInput / RequestJump / SetVirtualInputs / SetVirtualThrottleAxis / SetVirtualAttitude / CutThrottle / ToggleManual`；`CosmFoundry.Build.cs` 的 `Slate/SlateCore`。删除这些 TEMP 块即可移除。
- 这是临时操控实验，不参与存档/跨世界数据；后续替换成正式 UMG/手柄/触屏布局。

## 在轨 / 星际航行

- **天体绝对速度**：`FCosmBodyInfo` 携带 `UniVelMps`，由轨道子系统沿父链递推，SOI 边界转换时用绝对速度减去新父体速度，轨迹连续。
- **SOI patched-conic 转换**：飞船离开行星 SOI 时自动把圆锥曲线重根到恒星；进入行星/卫星 SOI 时重根到该天体。椭圆的 rails 状态保持；双曲线/无法解析的状态自动切到双精度手动积分。
- **HUD**：有表面的天体显示 `alt`，恒星/无表面天体显示 `r`（公里或 AU）；`ORBIT` 行对恒星也显示 Pe/Ap/e/T，超出 rails 的逃逸轨道显示 `escape/unbound`。
- **双曲线地图路线**：3D 地图对未绑定飞船从当前相对位置/速度直接求偏近点角/渐近线，裁剪到 SOI 半径后绘制橙红色双曲线；HUD 显示 `VESSEL ESCAPE e=... vInf=...`。径向/无角动量轨迹仍显示 `radial/unbound`。截图 `E:\uep\map_hyperbolic_route3.png`。
- **霍曼转移窗口规划**：`FCosmTransferPlan` 同时支持：
  - **月际转移**：目标为当前 SOI 天体的卫星（例如 Foundry-1 → Dustmoon），中心为当前天体，规划椭圆为半椭圆；
  - **行星际转移**：目标为同父天体的兄弟行星（例如 Foundry-1 → Cinder），中心为共同恒星，计算 `v∞`、从 200 km 停泊轨道的注入 Δv、相位角和下一次窗口。
  - 控制面板 `XFER` 循环目标，地图自动聚焦转移中心并绘制**亮绿色半椭圆 + ARRIVE/DEPART 标签**；`WINDOW` 在 rails 状态直接跳到窗口时刻；`EXEC` 对月际转移执行瞬时辅助 burn（dev，不扣燃料），行星际转移只规划导航。
- **KSP 式机动节点**：面板 `MANEUVER NODE` 在当前 osculating 轨道未来点创建节点：
  - `NODE` 在 1/4 周期处创建；`T-` / `T+` 以 1/8 周期移动节点；
  - `PRO± / NRM± / RAD±` 分别编辑顺行/法向/径向 Δv（50 m/s 步进）；
  - 地图绘制紫色节点球 + 编辑后的结果轨道（椭圆或双曲线），HUD 显示 `NODE T+... dV ... Pe/Ap/e`；
  - `EXEC` 跳到节点时刻并执行瞬时辅助 burn，`CLEAR` 清除。
  - 控制台：`CosmNode`、`CosmNodeAdjust <axis 0/1/2> <m/s>`、`CosmNodeExecute`、`CosmNodeClear`。
- **时间调速**：`UCosmTimeSubsystem` 增加自定义倍率 `SetWarpRate(0.1–10000×)`、固定档位 `SetWarpIndex`、`AddUniverseTime`；面板 `TIME 1/10/100/MAX`、按键 `Y`（×100）、控制台 `CosmTimeScale <x>`。手动飞行/大气内仍锁定 1×，HUD 显示 `TIME WARP x1 (queued x100)`；rails 状态可 1×…10000×。转移窗口 `WINDOW` 用精确 `SetUniverseTime` 跳转。
- 已验证：`CosmTransfer` 输出 `Foundry-1 -> Cinder ... window +2.0 d ... dv 1.79 km/s` / `SHIP -> Dustmoon ... window +0.9 h ... dv ...`；绿线 + 到达标签见 `E:\uep\map_transfer_green.png`，执行后 HUD `Pe 200 km Ap 6000 km e=0.569` 见 `E:\uep\transfer_executed.png`。

## 正式 VAB / 火箭动画

- **参数化正式 VAB**：`FCosmVabConfig`（级数/助推器/贮箱拉长/核心机数/载荷）→ `CosmVesselAssembler::CreateConfiguredRocket` 生成真实 `UVesselDefinition`，再由 `ACosmSurfaceRocket::ApplyVabConfig` / `AVessel::ApplyVabConfig` 重建零件、质量、推力、TWR、dV 和根部高度。配置写入 session，发射交接后太空飞船继续使用同一设计（不是回退 demo）。
- **逐级独立贮箱**：`FCosmVesselStats` 增加按级号索引的 `StageFuelCapacityKg/StageDryMassKg/StageThrustN/StageIspSec`；飞船和地表火箭各维护 `StageFuelKg[]`。燃烧只扣当前级，HUD 显示 `fuel stg 11000/11000 (tot 14200) kg`；分级后只保留上级燃料（实测 burn 4 s 后 `stg 9773/11000 (tot 12973)`，分级后 `stg 3200/3200 (tot 3200)`）。跨世界 `HandoffStageFuelKg` 保留完整逐级状态。
- **黑色地图底图**：地图打开时隐藏 `ASkyAtmosphere / AExponentialHeightFog / ASkyLight / ADirectionalLight`，只保留黑色星空背景、天体点、轨道/转移线和飞船点。截图 `E:\uep\map_black_background.png`。
- 面板 `VAB / TRANSFER` 实时显示 `wet mass / thrust / TWR / dV`；`APPLY` 应用，`RESET` 回到 stock 两级。`CosmVab <stages> <boosters> <tank>` 可快速测试。
- **火箭动画**：`CosmRocketFx` 为地表火箭和太空飞船生成双层发动机锥、橙色点光和闪烁/随油门伸缩；手动推力时相机轻微抖动；分级触发 0.55 s 橙色闪光。无 Niagara 资产依赖，后续可替换为正式 VFX。
- 截图：`E:\uep\vab_applied_3stage.png`（VAB 应用后的 3 核心机/拉长贮箱火箭）、`E:\uep\ascent_throttle_12s.png`（100% 油门上升）、`E:\uep\time_scale_rails_100.png`（rails + ×100 时间）。

## 跨世界数据

`FCosmLandingSite` 现在包含：

- 行星名、半径、地表重力、大气顶、着陆方向、局部种子、群系、温度、湿度；
- **PlanetSeed / TectonicPlateCount / ContinentalPlateFraction / PlanetSeaLevelM / PlanetBaseTemperatureC / bPlanetHasOcean / PlanetOceanFraction / LandingElevationM**——让地表世界在没有太空 Actor 的情况下复现同一颗行星（含连续板块、海洋占比和测高曲线）。
- **HandoffMode / HandoffDirection / HandoffAltitudeM / HandoffFuelKg / HandoffStageFuelKg / HandoffStage / HandoffVerticalSpeedMps / HandoffLocalPositionM / HandoffLocalVelocityMps / HandoffAttitudeUp / HandoffAttitudeForward**——发射与再入交接保留方向、逐级燃料、分级、完整位置/速度/姿态；再入把水平轨道速度分解进地表 tile 的 East/North 轴。
- **bHasVabConfig / VabConfig**——地表 VAB 设计跨世界进入太空飞船，不再回退 demo 火箭。

## 模块架构

```
CosmCore        宇宙坐标(double/米)、浮点原点+frame drag、可加速/自定义倍率时间、事件总线、程序化火箭 FX
CosmPlanetary   噪声库、星球/群系定义、板块构造地理模型、气候网格、局地侵蚀/水文网格、远景整球壳、预烘焙 hex/地面资产
CosmOrbital     开普勒解析解、轨道要素反解、天体注册表、SOI/引力查询、世界锚定
CosmVessel      零件数据、参数化 VAB 装配/统计、分级+逐级贮箱、on-rails/off-rails 飞行、轨道设计、双曲线/转移规划接口
CosmColony      建筑定义、放置校验、施工状态机、资源网络
CosmFoundry     双世界薄壳：GameMode、PlayerController、SurveyPawn、SurfaceCharacter、SurfaceFlyer(模块化飞机)、LocalMapActor(4级LOD环+高模chunk+水文)、SessionSubsystem、转移窗口/触地/VAB 面板
```

依赖规则不变：`CosmColony → CosmOrbital → CosmPlanetary → CosmCore`；`CosmVessel → CosmOrbital`。

## 坐标契约

- 太空：宇宙米/double；UE 厘米/float；frame drag + origin rebase。
- 地表：局部 Actor 在原点；`(X,Y)` 为着陆点切平面米坐标；Z 为相对局部水表的米。
- 行星方向：`normalize(LandingDir*PlanetRadiusM + East*X + North*Y)`；所有地理/气候查询用这个方向。
- 地表跨世界只传 `FCosmLandingSite` + `SpaceTimeSec`，不传 Actor/UE 世界坐标。

## 风格替换点

| 占位 | 替换点 |
|---|---|
| 行星地理 = 板块 + 侵蚀 + 水文 | `UCosmPlanetGeography` / `FCosmHydrologyGrid`；以后可换更高分辨率 GPU/分块地形、真实水力侵蚀 |
| 轨道整球 = 512/面顶点色 | `UCosmPlanetShellComponent` / 换行星材质、法线、云层、RVT |
| 地表高模 chunk = 每 tile 平面色 PMC | `BuildHighChunk` / 换地形材质/实例化 |
| 地表 LOD 环 = 逐 cell 平面色 PMC | `RebuildLodRing` / 换 LOD 材质或几何 clipmap |
| 水面 = 不透明曲面网格 | `RebuildWaterPlane` / 水体材质、游泳、河流网络 |
| EVA = 圆柱占位 / 飞行器 = 基本形状装配 | `ACosmSurfaceCharacter` / `ACosmSurfaceFlyer` + `UVesselDefinition` |
| 散布物未渲染 | `UBiomeDefinition::Scatter` → ISM |
| 输入/ HUD / 地图 | 运行时键位/AddOnScreenDebugMessage/DebugDraw |

## 尺度 / 精度 / 远景渲染参考（KSP + Outer Wilds）

参考：
- Bilibili《【熟肉】电子游戏的太阳系是怎么回事？【星际拓荒】【坎巴拉太空计划】》（xen-42，2025）——精度、浮动原点、远处物体、渲染、物理。
- Unite 2013《Building a new universe in Kerbal Space Program》（Felipe Falanghe / Mike Geelan）——floating origin、scaled space、分离的 near/far 摄像机、双精度轨道状态、patched conics、on-rails/off-rails。
- Outer Wilds 的 22 分钟手工太阳系、行星相对物理与近距离高精度模拟。

CosmFoundry 当前对应实现：
- **双精度宇宙坐标**：`UCosmCore` 的 `FVector` 在米制 universe 空间；天体/飞船状态用 double，UE 世界坐标只在渲染时由 `UCosmOriginSubsystem` 映射。
- **浮动原点**：origin subsystem 随焦点 rebase；飞船/行星 actor transform 只是视图，`UniPosM/UniVelMps` 才是权威状态。
- **SOI 相对手动积分**：`AVessel::IntegrateManualFlight` 在父体相对双精度 frame 积分，避开 Chaos 不支持 origin rebase 的问题。
- **分离近/远摄像机**：3D 地图是压缩的 scaled-space 视图；飞行视图仍是真实尺度，行星外壳/局部 tile 在两个世界分离。
- **解析轨道 + patched conics**：行星/飞船在 rails 上是 universe time 的解析函数；SOI 边界重根圆锥曲线；手动/大气内切回相对积分。
- **KSP 式机动节点**：未来轨道点 + prograde/normal/radial Δv，实时重算结果椭圆/双曲线。

仍缺：飞行视图中的 scaled-space 远景代理（目前只在地图压缩）、动态 near/far 平面与多摄像机图层、真正多体引力、星际尺度坐标分段。下一步可在飞行视图加入“远景缩比代理 + 摄像机 near/far 自适应”，避免极远天体在真实尺度下 z-fighting/过小。

## 已知限制

- 太空层所有可着陆天体已启用 **Scaled shell + PQS quadtree**；近地默认在 28 km 交给高精本地 tile（`-CosmPqsOnly` 可强制 PQS 到地面），E/Enter 独立地表世界也使用本地 tile。PQS 已实现严格邻接 LOD ≤1（含跨面约束）、构建期半边 quad fanning/属性缝合和半段裙边兜底；视觉块不生成碰撞，近地物理使用同一采样器的隐藏低模双胞胎。PQS 材质目前仍是顶点色/基本材质（已产出 biome 权重，可选权重材质），海岸/气候边界近看会块状，粗 LOD 的顶点色仍有色阶；彻底平滑需要 per-pixel/RVT 材质。PQS 海面为了消除深度色块已改为统一海色（浅海陆架细节只在本地 tile）。本地 tile 的 LOD 环仍是几何拼片，已用**分层内孔 + 禁用环阴影**避免粗环盖住高模/相机，但还不是 PQS 的连续细分。
- 气候是**纬向风带 + 雨影 + 温度/湿度网格**的简化模型；还没有洋流/海温异常、季节迁移、真实大气环流和 Whittaker 群系。
- 局地水文是 **100 m 格 / 51.2 km patch**：河流宽度、分叉和湖泊形状仍是格子级近似；没有地下水、泥沙输运、动态洪水。
- 地表是**全局 cube-sphere 大 tile 网格**的当前 tile 曲面补丁（49.1 km/tile），不是整球单网格；整个行星由同一确定性 tile 覆盖，但只有当前 tile 加载高模/水文细节。
- 行星外表使用 **geodesic hex f=64（母星）/ f=16（其他）** + 陆地 3 级细分；hex 是行星级粗模（约几十 km），局部 5m 地形仍来自当前 cube tile 覆盖层。轨道地图的 hex 边界/颜色有轻微暗边以显示 tiling。
- 3D 地图绘制椭圆轨道和当前 SOI 内的双曲线；逃逸路线在 SOI 半径处裁剪，尚未把父体级 patched-conic 的下一段双曲线拼成一条连续路线。地图现在隐藏天空/大气/光照使用**专用黑色背景**，保留轨道/转移/天体/飞船点；尚未加网格、赤道面或目标选择高亮。
- `FUEL INF`/`-CosmInfiniteFuel` 是进程内测试开关，不存档；对地表火箭和太空飞船都生效。
- `+5 km` 入轨过渡是加载时间隐藏，不是物理飞行段；实际轨道从抬高后的状态计算。
- LOD 环是平铺方形网格 + bias/skirt，重叠处有轻微穿插/接缝；远处仍逐 cell 平面着色，平滑法线已经接入。
- PQS 视觉块现在从线程池返回、主线程每帧最多上传 6 个；碰撞双胞胎每帧 1 个。进入/大跨度传送后近地 chunk 仍需要数秒补齐，期间远壳/父块保持可见。
- 无地表碰撞/物理；角色是高度场跟随占位；水体不可游泳；飞行器是 survey craft，不是完整升力/失速模型。
- **近地默认交给本地 tile**：120–28 km 在同一太空世界由 PQS 显示，30 km 预生成隐藏 tile，28 km 交接后由高精 tile 负责到地面；触地由体相对弹簧/阻尼接触 + 固定子步进处理，不钉世界坐标。`-CosmPqsOnly` 才强制纯 PQS 到地面。按 E 才加载独立地表世界（L 只负责着陆）。
- **发射仍是 100 km 关卡加载**；再入 fallback 会把完整水平速度带入地表火箭，但再入火箭在 49 km tile 内以 4 km/s 横穿时会很快离开高模 chunk 范围，最终以独立地表世界为准。PQS 触地接触不模拟轮胎/起落架/浮力。
- 飞船在**手动飞行**模式下时间加速锁定为 1x；要高倍时间加速先按 F 回观察者或按 Z 让飞船回 rails。地表火箭的推力矢量限制在 **±80°（近自由矢量）**，没有真实万向节/气动舵面。飞船手动飞行是相对积分，不参与 Chaos 碰撞。
- 在轨/星际：SOI patched-conic 转换和日心 HUD 已接入；双曲线地图路线已接入；霍曼窗口规划已接入（月际 + 行星际），但只支持同父天体/当前天体的卫星目标，尚无任意倾角/非共面转移、逃逸注入自动执行和机动节点编辑。
- 椭圆轨道 only；飞船 rails 姿态不积分；高速再入无 CCD；大气仅参数定义/本地 SkyAtmosphere。
- 模块化飞船已改为**逐级独立贮箱**：燃烧只消耗当前级，HUD 显示 `stg x/y (tot z)`，分级后上级保留原有燃料；跨地表/太空交接也携带 `HandoffStageFuelKg` 数组。尚未做跨级输送/燃料管线、级间交叉供给和真实贮箱压力。
- 发射台是基本圆柱占位；水面/海洋着陆是水面停靠占位，没有溅落/浮力；**VAB 是参数化预置（级数/助推器/拉长/核心机/载荷），不是自由拖拽式零件编辑器**；逐级独立贮箱仍未完成。
- 模块化飞船是**基本形状占位**；分级/燃料/推力/delta-v 已数据驱动，但没有真实气动、热流、再入、部件分离碎片；火箭动画是程序化锥/灯光/闪光占位。
- 地表除种子/着陆记录外不持久化；地表期间太空时间冻结。
- 椭圆轨道 only；飞船 rails 姿态不积分；高速再入无 CCD；大气仅参数定义/本地 SkyAtmosphere。

## 参考方向

本版地理模型参考了 Red Blob Games 的球面 Voronoi 板块生成、Cortial et al. *Procedural Tectonic Planets*（2019）的板块/俯冲/碰撞/洋中脊框架、**Global Fantasy Map Generator** 的连续板块偏移、海洋占比分位海平面、地球测高曲线、水文（priority-flood → D8 → 汇流 → 河网/湖泊）、风带/雨影、以及 **Gleba** 的板块构造/地表水与土壤/基岩/土壤深度驱动群系的方向，还有 Minecraft **Distant Horizons** 的多级 LOD 思路。没有直接移植第三方代码；当前已落地连续板块、海洋占比、测高曲线、热力侵蚀、priority-flood/D8 汇流、Chaikin 河网、风带/雨影气候、土壤/基岩、曲率、4 级 LOD、预烘焙星球/地面资产。尚未落地：完整水力侵蚀、洋流/海温异常、季节、真实大气环流、自由拖拽 VAB、任意非共面转移规划。

## 路线图

P0 ✅ 骨架+编译验证 → P1 ✅ 行星系+3D 行星/地图 → P1.5 ✅ 板块地理 + 无缝地表 + 4级 LOD 环 + 轨道大陆/大洋 → P1.75 ✅ 侵蚀/水文/风带雨影/土壤基岩 + 模块化火箭/飞机 + 分级/燃料 + 轨道设计命令 → P1.9 ✅ 发射台 + 地表火箭 + 100 km 发射交接 + 完整状态继承入轨 + 完整地表地图→星球外表 + 120–20 km 无缝 tile + SOI 转换 → P2.0 ✅ 0–20 km 单世界触地 + 再入水平速度继承 + 双曲线地图 + 正式 VAB + 霍曼窗口/时间跳转 + 时间调速 + 预烘焙星球/地面资产 + 火箭动画 → P2.5a ✅ 逐级独立贮箱 + 黑色地图底图 → **P2.5b 🚧 KSP 式机动节点（已）+ 自由拖拽 VAB + 任意非共面转移 + 地图网格/赤道面（待）** → P3 地表内容化（真实材质/水体/散布/云层/水力侵蚀）→ P4 建造与资源网络 → P5 殖民模拟。

## �ر������ع���2026-11-25��

- ���� Foundry-1 ʹ�� `surfaceProfile` ���������ر�������Ƶ�ʰ��������ڣ����/ƫ�ư� `relief` �������ţ����ͬһ��ģ������������뾶������
- `heightColors` ��������ɫ��`oceanSphere=true` ʱʹ�ö���ƽ�������򣨰뾶 = R + seaLevel + 1 m����PQS ˮ�µ��β���ѹƽ������ tile �ӹܺ��лر���ˮ�档
- `renderTransitions` ���� shell/PQS/tile��
  - `shellPqsFadeStart/End` Ĭ�� 65/60 km
  - `pqsTileFadeStart/End` Ĭ�� 32/28 km
- 65 km �������ú決 shell�����Ƕ��⹹�� 5122 ƽ�� cube-sphere ������� 400 km ������ӽǣ�hex ���������ڵ�ͼ/�ؿ顣
- �ر�/�ϲ�/�����������Ϊ�� Rayleigh ��ɫ�ֲ㣬�Ƴ�ůɫ Mie ����+�Ȼ�ɫ��ɵ���ɫ�����������������������ڵ����Ρ�
- SAS ���� `NODE` / `ANTI-NODE`��ָ��ǰ�����ڵ�� burn ����`Shift+T` ѭ��ģʽ���ڵ�ɾ�����Զ��ص� STABILITY��`T` ���� SAS��
- �� `-CosmPqsHigh` ��ʧЧ�����ɸ߶��� JSON �� `renderTransitions` ���ơ�`-CosmRebakePlanets` �ᰴ�� profile ��ϣ���º決���� shell��
- ���� EVA �ر��������ڰ��������������Ƕ��壬����ͬһ Profile sampler ���� tile��ɭ��/̦ԭ�����б���ˮλ 924 m������ 1318 m��tile �߶�/ˮ��/��ɫ��̫�� PQS ���룬���ٳ�������Բ�̻����ˮλ������̫�����ع����Ҳͬ��������
- ����ӽǸ�Ϊ��ס���ʱ������꣨GameOnly + ���ع�꣩��ʹ��ԭʼ��� delta���ɿ���ָ��ɼ����� GameAndUI���ռ�ê������� EVA/�ر������ֱ��Ӧ�� yaw/pitch�����������ɼ�����µ� AddYawInput/GetInputMouseDelta ��ֵ��HUD ��ť��ͣʱ�����������
- shell/PQS �����ٴ��ϵ�Ϊ **100/95 km**��100 km ��ʼ PQS ��ʽ��95 km �������� shell��tile ��Ϊ 32/28 km��
- ����ӽ�Ĭ�� 0.65��/px��Y ��Ĭ�Ϸ�ת���ɿ���̨ `CosmLookSensitivity 1.2`��`CosmLookInvert 0` ���������϶���֡���������Ƶ�֡���λ�ƣ�����ͻ�䡣
- �ӽ�Ĭ�ϸĻ� **�Ҽ��϶�**��`-CosmLmbLook` ���л������`-CosmRmbLook` �Ա����ܣ���������Ĭ�� 0.65��/px��Y ��Ĭ�Ϸ�ת���ɿ���̨ `CosmLookSensitivity 1.0` / `CosmLookInvert 0` ������
- shell/PQS �л����� `shellPqsBuffer`��Ĭ�� **10000 m**����PQS �� `shellPqsFadeStart + 10 km` ��ʼԤ����ʽ��shell ������ `shellPqsFadeEnd - 10 km` ��Ϊ��ȶ��ף���ǰ�� 110 km ��ʼ PQS Ԥ�ȣ�95 km ���彻�ӣ�85 km ����ȫ���� shell��
- �����ͼ����ʱ�Զ� framing ��ǰ�ɴ����������ɴ�������������ڵ㣨�½ڵ� dV=0����������嵯������ȷ�ϲ˵���FOCUS THIS BODY / SET AS TARGET / CANCEL����SET AS TARGET ���� 3D ��ͼ������ɫ TARGET ��ǡ�Ŀ��ͬʱ�� SAS TARGET/ANTI-TARGET ʹ�á�
- SAS ����ģʽ��STABILITY��PROGRADE��RETROGRADE��RADIAL OUT/IN��NORMAL/ANTI-NORMAL��NODE/ANTI-NODE��TARGET/ANTI-TARGET��`T` ���ء�`Shift+T` ѭ�����޽ڵ�/Ŀ��ʱ�Զ�������Ӧģʽ��
- �����ڵ�����������ֶ����еĹ��Ҫ�� epoch ��Ϊ��ǰ����ʱ�䣨֮ǰ�� 0 �ᵼ�½ڵ�������ȫ���󣩣�Radial ��������Ϊ Prograde �� Normal�����⣩��֮ǰ Normal �� Prograde ʹ RAD+ ���ڡ�
- ���� HUD����Ļ�·��������� KSP �����̬�򣨵�ƽ��/������/��תָ�� + prograde/retrograde/radial/normal/node/target ��ǣ����Ա��� SAS ״̬�����ء�MODE+ �� 12 ��ģʽֱѡ��ť��STA/PRO/RET/RAD��/NRM/A-NRM/NODE/A-NODE/TGT/A-TGT/OFF����
- �����ڵ���壺��ʾ dV/P/N/R��T����WARP/EXEC/CLEAR��STOP��AUTO BURN��MAN BURN��`AUTO BURN` ����ݵ�ǰ������/Isp/ʪ����/��ǰ��ȼ�ϼ��� Tsiolkovsky ȼ��ʱ��������ȼ��ʱ����ǰ warp �����㣬SAS ��׼ burn ���Զ������Ų��� dV ���ʱ�жϣ�`MAN BURN` ֻ�����׼���ȴ�������ţ�����ͬ���Զ��жϡ�
