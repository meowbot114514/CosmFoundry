# 全球生态水文场第一阶段与 Planet Lab 图层（2026-12-30）

## 1. 完成内容

按"多域构造噪声 + 全球粗网格气候水文烘焙 + 功能型生态场 + 统一表现层"方案先落地第一阶段：

### 1.1 `FCosmPlanetEcologyField`

新增：

- `Plugins/CosmPlanetary/Source/CosmPlanetary/Public/CosmEcologyField.h`
- `Plugins/CosmPlanetary/Source/CosmPlanetary/Private/CosmEcologyField.cpp`

在 `UCosmPlanetGeography::EnsureEcologyField()` 中按需构建（不进入 `FitPainterSeeds` 等热路径，Earth 配方才构建），分辨率为半径推导的约 0.7° 网格（64..512 列；预览 `Quick=112`、`Fine=256`、`Full` 使用默认高分辨率）：

1. 地形高度与 `EvalClimate` 双季风带/雨影降水、温度、基础湿度并行采样；
2. 粗网格坡度（`1 - 1/sqrt(1+grad²)`）供生态坡面约束；
3. Earth + 海洋世界运行全局水文：priority-flood 填洼（经度环绕、海洋/极缘出水口）→ 湖泊掩码（深度 >8 m）→ D8 最陡下降流方向 → 按 `Filled` 降序汇流累积 → 河网阈值与平滑河流掩码；
4. 土壤湿度 = 基础气候湿度/降水 + 河流流量 + 河岸/湖岸湿润度；
5. 输出确定性 `FCosmPlanetEcologyFieldStats`（陆地/水域、森林/草地/湿地占比、河流/湖泊格占比、平均降水/湿度、最大汇流量、构建耗时）。

`CosmEcology::Evaluate` 新增 field-aware 重载（传入 `const FCosmEcologySample*`）：在原有温度-湿度包络上叠加河岸走廊、湿地、干旱和湖泊排除；未传 field 时保留旧公式，兼容现有工具和测试。

### 1.2 统一接入

- `CosmPlanetGeography`：新增 `EnsureEcologyField` / `GetEcologyField` / `GetRecipe`，在 `Initialize` / `InitializeReliefFrom` 时清理旧 field；
- `ACosmPlanetActor::InitWithDefinition`：游戏线程初始化时烘焙一次，PQS 并行块、球壳、近景植被只读同一份不可变 field；
- `CosmPlanetVisual::HabitatTint`：读取 field 采样，生态色增加河岸绿带、干旱偏土色；
- `CosmPlantField::UpdateVegetation`：使用 field 采样，跳过湖泊格，植被密度/湿地高度随河岸和湿地变化；
- `FCosmPlanetPreview`：持有 `TSharedPtr<FCosmPlanetEcologyField>`，新增 `Rainfall / Hydrology / Biomass` 三层；`Probe` 输出降水、土壤湿度、河流/湖泊、乔木/草地潜力；`Analyze` 输出森林/湿地/河流占比；
- `SCosmPlanetLab`：底部图层增加 `Rain / Rivers / Biomass`（Moon 跳过水文/植被层），分析栏显示 `Forest / Wetland / Rivers` 百分比；
- `CosmPlanetPainter::FGeneratedMapJob`：生成前构建 field，`Generated` 预览叠加 `HabitatTint` 与山体阴影，使植被/河岸与地形起伏同时可见。

## 2. 数值表现（Foundry-1 风格配方）

`CosmFoundry.Planetary.EcologyField` 测试输出（224×112，约 13 ms）：

```text
land=0.424 forest=0.088 grass=0.203 wetland=0.034 river=0.0028 lake=0.0456
rain=0.303 moist=0.714 maxflow=119
```

即陆地中约 8.8% 达到乔木林阈值、20.3% 草地、3.4% 湿地；河网覆盖约 0.28% 网格，湖泊约 4.6% 网格。实际 Foundry-1 全分辨率网格在 Planet Lab 中的森林约 7.6%、湿地约 2.7%、河流约 0.1%。

## 3. 验证

构建：`CosmFoundryEditor Win64 Development` 通过（`Saved/Logs/Build-ecofield-20261230-200912.log`，以及后续增量构建）。所有测试在 C: 镜像完成：

| 测试 | 结果 | 日志 |
|---|---|---|
| `CosmFoundry.Planetary.EcologyField`（新增：构建、降水/湿度/河湖范围、河网存在、植被非零、确定性重放） | 通过 | `Saved/Logs/Tests-ecofield-20261230-201709.log`、`Tests-ecofield-20261230-201823.log` |
| `CosmFoundry.PlanetLab.Coverage`、`Document`、`PainterFit`、`LayerIsolation`、`ImpactRelief`、`Planetary.HabitatSeeds` | 7/7 通过 | `Saved/Logs/Tests-ecofield2-20261230-201901.log` |
| `CosmFoundry.Baseline` 游戏基线 | 32/32 通过 | `Saved/Logs/GameplayTests-baseline-20261230-201901.log` |
| `-CosmPlanetLabSmoke` | 通过，`Saved/Screenshots/PlanetLab/Foundry-1-orbit.png` 显示陆地河网/绿色河岸、`Forest 7.6% Wetland 2.7% Rivers 0.1%` 与新增图层页签 | `Launch-planetlab-*.log` |
| `-CosmPlanetPainterSmoke` | 通过，`Foundry-1-painter-smoke.png` 中生成图包含植被/河岸色与地形阴影 | `Launch-painter-*.log` |

## 3.1 可选气候/水文配方参数

本轮继续加入 6 个向后兼容的可选参数（默认 1，缺失自动回退，不写入默认 CacheKey）：

- Climate：`windStrength`、`oceanEvaporation`、`rainShadow`（驱动 `BuildClimateGrid` 的降水强度、海洋水汽源和迎风坡抬升降水）
- Hydrology：`wetlandBias`、`riverDensity`、`lakeAbundance`（驱动 field 的湿度/湿地权重、河网阈值和填洼湖深阈值）

验证结果（`Saved/Logs/Tests-ecocontrols-20261230-202919.log`）：

- `CosmFoundry.Planetary.EcologyField` 通过：默认配方 `forest=0.088 grass=0.203 wetland=0.034 river=0.0028 lake=0.0456 rain=0.303 moist=0.714`；调高风/蒸发/雨影/河湖/湿地参数后的配方 `forest=0.136 wetland=0.069 river=0.0085 lake=0.0472 rain=0.384 moist=0.772`，并断言非默认控制改变 CacheKey、默认值不进入 CacheKey；
- `CosmFoundry.PlanetLab.StockClimate`、`Coverage`、`Document`、`PainterFit`、`LayerIsolation`、`Planetary.HabitatSeeds` 全部通过，确认旧预设/旧配置与默认烘焙哈希兼容；
- `CosmFoundry.Baseline` 游戏基线 32/32 通过（`Saved/Logs/GameplayTests-baseline-20261230-203016.log`），`-CosmPlanetLabSmoke` 通过，Planet Lab 新参数分组与图层正常显示。

## 3.2 持久化缓存

本轮继续实现了 `FCosmPlanetEcologyField` 二进制缓存（`SaveToFile` / `LoadFromFile`，魔数 `ECF2`，`CacheFormatVersion = 2`）：

- 文件位于 `Saved/CosmPlanetAssets/Ecology_<crc32(key)>_<Width>x<Height>.ecofield`；
- 文件头校验魔数、缓存版本、CacheKey 和尺寸，随后保存全部统计字段与 9 个格点数组（高度、温度、坡度、降水、湿度、汇流、河流、湖泊、湖深）；
- CacheKey 覆盖 `Recipe.CacheKey()`、半径、海平面、基准温度、种子、板块数、大陆比例、海洋标记和海洋占比；调参或改算法版本会自动换 key；
- `EnsureEcologyField` 对宽度 ≥192 的烘焙（Fine/Full/运行时）优先读缓存，未命中才构建并写回；Quick（112 列）不落盘；
- 新增测试：`SaveToFile`/`LoadFromFile` 往返采样一致，错误 CacheKey 被拒绝。

实测 Foundry-1 全分辨率 Coverage 从首次构建约 `378 ms` 降到命中缓存后的 `273 ms`；测试后镜像是 `Saved/CosmPlanetAssets/` 下生成了 `Ecology_53cf6855_256x128.ecofield`、`Ecology_53cf6855_500x250.ecofield` 等缓存文件。

验证日志：

- `Saved/Logs/Tests-ecocache-20261230-203932.log`：首次构建并写缓存，EcologyField + Coverage 通过；
- `Saved/Logs/Tests-ecocache2-20261230-204008.log`：命中缓存重跑，EcologyField + Coverage + StockClimate 通过；
- `Saved/Logs/GameplayTests-baseline-20261230-204008.log`：Baseline 32/32 通过。

## 3.3 物种功能型扩展

近景植被实例从 3 种扩展到 6 种功能型：原有 Shrub / Broadleaf / Conifer 之外新增：

- `Reed`：湿地/沼泽（`Wetland > 0.20` 或 `Marsh > 0.20`）的芦苇/香蒲，纵向按沼泽程度拉高；
- `Palm`：暖温（`TempC >= 12 C`）且位于河流/湖岸（`River01 >= 0.10`）的干旱/半干旱区乔木（绿洲/河岸棕榈）；
- `Alpine`：寒冷无林带（`Cold > 0.50` 且 `Trees < 0.10`）的低矮高山垫状植被。

每个植物原型仍然只在首次使用时用 `MakePlantMesh` 创建一次并复用 `UInstancedStaticMeshComponent` 批次；更新后 `CosmFoundry.Baseline` 32/32 通过（`Saved/Logs/GameplayTests-baseline-20261230-204343.log`）。

## 3.4 远景植被 LOD（PQS 远距离显示优化）

原先植被只覆盖焦点周围 110 m 的单环带，抬头或离地后只剩地表生态色。本轮将 `CosmPlantGrid` 扩展为通用 `VisitLattice(Center, R, Pitch, RangeM, ...)`，并在 `CosmPlantField` 中实现以焦点星下点为中心的四级无碰撞 LOD 环带：

| 层级 | 格距 | 环带 | 可见离地 | 原型 | 格内覆盖 |
| --- | --- | --- | --- | --- | --- |
| Near | 9 m | 0–110 m | ≤300 m | 6 种单株（投射阴影） | 单株 |
| Mid | 36 m | 80–520 m | ≤1200 m | 4 类低模树丛（6–8 棵） | 约 20 m |
| Far | 128 m | 420–1900 m | ≤3000 m | 4 类树群（10–12 个树冠团） | 约 70 m |
| Horizon | 256 m | 1700–6000 m | ≤2000 m | 4 类宽幅林分（7–8 个 4 边树冠团） | 约 160 m |

- 粗层由生态场 `Trees + Wetland*0.65 + Marsh*0.35` 决定成林概率，纯草地保持干净；格点随机流在主种子基础上按层加盐，既有 `Near` 物种与随机流保持不变。
- 移动增量阈值 25/80/250/600 m，已采样格缓存复用，只增删边缘格；每帧最多刷新一个粗层（轮询），首次加载与快速移动不会在单帧集中采样。
- 锚点重定位阈值从 2 km 提高到 8 km，使 6 km 远景环仍处于精确局部坐标内；6 km 之外由 PQS 地形块 / 远景球壳的 `HabitatTint` 生态色继续表现森林；轨道高度隐藏全部植被批次。
- `G4_Forest` 的批次断言从固定 3 放宽为 `3..18`（`Near 6 + Mid 4 + Far 4 + Horizon 4`）。

验证：

- 新增渲染测试 `CosmFoundry.Rendered.VegetationLod`（1280×720，PBR 材质）：在 Foundry-1 向阳森林点分别于离地 28 m / 700 m / 2400 m 检查可见实例并截图。
  - `Saved/Logs/RenderedVegLod-20261230-211217.log`：`Success`；`frame=0 alt=28 m visible=2150 batches=18`、`frame=1 alt=700 m visible=1726 batches=18`、`frame=2 alt=2400 m visible=372 batches=18`；
  - 截图 `Saved/Screenshots/WindowsEditor/G5_Forest_0028m.png`、`G5_Forest_0700m.png`、`G5_Forest_2400m.png`：地面视角可见树丛/树群/林分延伸至海岸与天际线；700 m 仍可见 1726 个实例覆盖下方地面；2400 m 俯视（-58°）可见 Far 层 372 个树群沿焦点星下点分布。
- `CosmFoundry.Planetary.ScreenLod` 新增 Mid/Far/Horizon 三层格点断言（唯一、有界、环带内、确定性）：`Saved/Logs/Tests-plantlod-20261230-211038.log`（ScreenLod + EcologyField + HabitatSeeds + Coverage 4/4 通过）。
- `CosmFoundry.Baseline` 32/32 通过：`Saved/Logs/GameplayTests-baseline-20261230-210839.log`。
- 镜像同步说明：C: 镜像原先缺少 `Content/Cosm/Materials/Planet/M_Cosm_Foliage.uasset`、`M_Cosm_Clouds.uasset` 且 `M_Cosm_Terrain_Blend.uasset` 为旧版，渲染植被测试因此找不到 `M_Cosm_Foliage`；已从 E: 同步这 3 个 Planet 材质后测试通过。

## 4. 后续阶段

- 增加更多 `Ecology/Noise Domains` 配方参数与版本 3 迁移（本轮已加入 6 个兼容的可选 Climate/Hydrology 参数）；
- 局部高分辨率生态采样（沿河/湖岸加密）、季节融雪与季相变化；
- 按 PQS 块生命周期挂接的远景植被瓦片、距离淡出/遮挡剔除或 GPU 驱动实例化；现有四层实例仍以焦点星下点为中心。
