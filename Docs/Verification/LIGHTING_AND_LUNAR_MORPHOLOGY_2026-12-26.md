# 光照环境统一与 Dustmoon 月球形态修复验证（2026-12-26）

> 分支：`feat/lighting-pbr-20261226`（基线 `main` `03266dd`）  
> 关联：[核心框架状态](../Modules/01_CoreFramework/STATUS.md)、[核心框架测试](../Modules/01_CoreFramework/TESTS.md)、[行星地形状态](../Modules/02_PlanetTerrain/STATUS.md)、[飞行控制状态](../Modules/07_FlightControl/STATUS.md)、[飞行控制测试](../Modules/07_FlightControl/TESTS.md)

## 1. 光照环境统一（方案 A：保留实时天空捕获）

- **单一权威**：`UCosmosLightingSubsystem` 成为唯一调度者；`UpdateAtmosphereForAltitude` 只计算并提交 `FCosmAtmosphereLook`（纯函数 `CosmLighting::BuildAtmosphereLook`），不再直接遍历改写 `ACosmosLightingRig`/`APostProcessVolume`；`UCosmVabSubsystem::UpdateStarLighting` 不再旋转太阳/补光或写曝光，只保留机库局部灯随日落的比例调节。
- **统一 Apply**：`ACosmosLightingRig::ApplyEnvironment` 一次写入太阳/补光/SkyLight 强度、SkyAtmosphere 散射参数与后处理曝光/泛光/饱和度；散射参数按 `FCosmAtmosphereLook::AtmosphereEquals` 缓存，稳态零重复写入；`UCosmosLightingSubsystem` 统一写 PostProcess（`AutoExposureBias` 等目标不变时跳过）。
- **方案 A**：`SkyLight` 保持 `SLS_CapturedScene` + `bRealTimeCapture=true`，环境光/反射实时跟随 SkyAtmosphere；`CosmSpaceSky` 的银河穹顶/环境光共享 `CosmLighting::NightFactorFromSunElevationSin` 与 `CosmLighting::AtmosphereSpaceVisibility`，夜空/晨昏阈值与主光一致。
- **太阳 per-pixel 大气透射率**：`SunLight->bPerPixelAtmosphereTransmittance = true`。UE 的全局太阳透射率 `FAtmosphereSetup::GetTransmittanceAtGroundLevel` 假设相机位于世界 +Z 极点，Foundry-1 在 +X 轨道位置时太阳位于世界地平线方向，会把太阳光染成纯红（lit 材质近黑仅红通道）；per-pixel 透射率改为按像素真实视线/太阳高度计算后，Foundry-1 白天地表恢复为正常暖色光照。
- **地面大气 look 校准**：`BuildAtmosphereLook` 地面档改为 Rayleigh 散射尺度 `0.16 → 0.085`（接近地球光学厚度，直射阳光不再因蓝光过度消光而偏橙）、Mie 雾改为中性灰 `(0.30, 0.29, 0.27)`（原先蓝染 Mie 让地平线偏青）、地面 `SkyLuminanceFactor` ×3.2、地面曝光 bias `-2.6 → -2.1`；上层/轨道档（H≥0.55→1，bias -0.95、Rayleigh 0.32）与无大气 look 保持不变。
- **VAB 摄影棚 override**：`SetVabMode` 通过 `UCosmosLightingSubsystem::SetVabOverride(true, 0.0, 0.5)` 固定曝光 bias 并将天空光基强度减半；退出清除并恢复飞行 look。避免机库内太阳方向/曝光被多处写入竞争。
- **可观测性**：`ACosmosLightingRig::GetAtmosphereApplyCount()` 与既有 `GetSkyIntensitySetCount()` 用于验证稳态无冗余写入。

## 2. Dustmoon 陨石坑生成修复（月球形态资料 → 新生成方式）

### 2.1 资料结论（NASA / USGS / 文献）

- 月球**简单坑**：直径约 ≲ 10–15 km，碗形、圆底、隆起坑缘；新鲜坑深径比约 0.18–0.20，坑缘高度约 0.04–0.05 倍直径；无中央峰、无宽平底（NASA *Moon Craters*；USGS Pike 1980 *Geometric Interpretation of Lunar Craters*）。
- 月球**简单→复杂过渡**：约 15–20 km（月海约 14 km，高地约 17 km；NASA 取 ~15 km），由重力控制（Dustmoon g=1.6 与月球 1.62 接近，沿用 16 km）。
- **复杂坑**（D ≳ 16 km）：平底、台阶状滑塌内壁（terraces）、中央隆起/中央峰；深度比随直径增大降至约 0.04–0.10；坑缘相对更低（约 0.025–0.03 D）；更大者出现多环/盆地。
- **溅射物**：坑缘外连续溅射毯随距离衰减，新鲜坑具明亮辐射纹/次生坑链（本轮以高度/坡度/坑缘亮色近似，未单独烘焙反照率射线）。
- **月海与高地**：月海为低反照率玄武岩平原，地形平缓、撞击坑密度显著低于高地，可有皱岭；高地饱和撞击、坑叠坑、亮坑缘与溅射物发育。月坑累积尺寸分布近似 `N(>D) ∝ D^-2`。

### 2.2 原生成方式的问题

- `CosmNoise::CraterField` 在 `EvalHeightMeters` 中先乘 `Layer.Frequency`，内部又乘一次，Dustmoon `frequency=24` 实际变成 576；形成大量直径约 1 km、深达约 1.8 km 的陡直筒形坑（旧验证文档 `PQS_SURFACE_HANDOFF_2026-12-22.md` 已记录）。
- 所有坑共用同一碗形+高斯缘，没有简单/复杂坑过渡、中央峰、阶地、溅射毯、月海/高地差异，也没有多尺度陨石坑统计。

### 2.3 新生成方式：`ECosmNoiseType::LunarCrater`（JSON `lunar_crater`）

- 新增 `CosmNoise::LunarCraterMorphology / LunarCraterProfileMeters / LunarCraterField`（`Plugins/CosmPlanetary/Source/CosmPlanetary/Private/CosmNoise.cpp`），`CosmSystem.json` 的 Dustmoon 改为单层 `lunar_crater`（`frequency=32, amplitude=0.95, octaves=3, lacunarity=3, gain=0.5`）+ 细粒 `fbm`（`amplitude=0.02`）；旧 `Crater` 类型保留给既有其他天体。
- **大尺度**：低频谱生成高地起伏与约 1/4 面积的低洼月海平原（平滑、微弱皱岭）；18 km 级（0.156 R 最大）到 13 km 的 40 个确定性大型坑按 `N(∝D^-2)` 分布，其中前 5 个为较大简单/复杂坑；简单→复杂按 16 km 过渡，深度比 `0.18 → 0.18·(16 km/D)^0.8`（夹 0.035–0.18），缘高比 `0.045 → 0.026`，并做 0.34 的视觉压缩以适配 2.6 km 地形预算。
- **复杂坑剖面**：平底（`FloorFrac` 0.28–0.52 随复杂度增大）、台阶状内壁（3–4 级滑塌阶地）、中央峰（概率 55%→92%，高 0.14–0.26 深度、半径 0.14–0.26 R）、隆起坑缘与向外衰减溅射毯。
- **中小尺度**：以 `Frequency × Lacunarity^band` 的对数间隔三维网格带放置简单坑（频率 32/96/288 → 直径约 13–18 km / 2.5–6 km / 0.8–2 km），每个带单元按 `N(>D) ∝ D^-2` 数量增长；随机新鲜度 0.42–1.0 控制坑深/缘高；月海内坑强度降至 24% 以保持暗色平原平滑；高带按 0.5 逐带衰减以减轻远景观感混叠。
- **颜色**：月面分支降低亮色阈值（缘/坡面 `Cliff` 0.010–0.110）并更新 Dustmoon `heightColors`（暗平原 −900..0 → 亮坑缘/高地 900–2600），保持“暗色平原、明亮坑缘/坡面”的识别度。
- **缓存与默认细节**：`regolith` profile 不再叠加旧的默认 `Crater` 细节层；Dustmoon 烘焙缓存因 profile 哈希变化自动失配并重新生成（`Dustmoon_hex19_v6.cosmplanet` 为 gitignore 的本地缓存，旧缓存首次启动会自动重建；重建后 133,572 顶点、5.7 MB、高度范围约 `[-1423..683] m`）。`Content/CosmPlanetAssets` 中其他天体未受哈希影响。
- **影响说明**：未修改 `FCosmLandingSite`/存档 schema；旧 Dustmoon 存档的地表高度会随新地形改变（旧验证文档中已注明需要独立地形版本才能同时保留旧算法，本轮未引入按存档选择旧生成的版本开关）。

## 3. 星球 PBR 材质（默认开启，`cosm.Planet.PbrMaterial=1`）

- **资产与管线**：`Tools/PlanetArt/BuildPlanetMaterials.py` + `PlanetTerrainPbr.hlsl` 生成 `/Game/Cosm/Materials/Planet/M_Cosm_Terrain_Blend`（四层 3D 值噪声细节：坡度/悬崖/湿地/积雪/月壤分支，输出 BaseColor；HLSL alpha 中计算了粗糙度但母材质目前仍用常量 Roughness 0.55/Metallic 0/Specular 0.38，alpha 尚未接入）、`M_Cosm_Ocean`（顶点色 + 常量 Roughness 0.12/Specular 0.65 的低粗糙度水面）与 `M_Cosm_Terrain_VertexColor`（单面 Unlit 顶点色回退）；`Config/DefaultGame.ini` 加入 `/Game/Cosm/Materials/Planet` cook。`CosmPlanetVisual::ResolveSurfaceMaterial(..., OutGeometryDetail)`、`ResolveOceanMaterial` 解析母材质；地形块/远景壳/海洋球传入 UV1=星体固定平面坐标、UV2=(Z,水域/月壤掩码)、UV3=(坡度,海拔)。
- **lit 地形纯红修复（per-pixel 大气透射率 + 地面 look）**：见 §1。修复前 `PbrMaterial=1` 的 Foundry-1 地表为 `[61, 0, 0]` 纯红（太阳全局透射率按世界 +Z 极点把直射光染红），关掉 `r.SkyAtmosphere 0` 后恢复正常，据此定位；启用 per-pixel 透射率并校准地面 look 后，Foundry-1 锚点截图地面均值约 `[126, 92, 35]`、海洋/陆地在 400 km 轨道视角正常，Dustmoon 地表/远景壳正常受光。
- **远景壳黑屏修复（HLSL footprint 防护）**：远景壳 UV 插值跨越数百 km，`ddx/ddy` 过大或非有限使 `smoothstep` 产生 NaN → 输出异常黑。`PlanetTerrainPbr.hlsl` 现在对 `!(footprint < 10.0)` 直接返回顶点色与常量粗糙度 0.8；Dustmoon 400 km 远景壳恢复显示（不再黑屏）。
- **远景壳/海洋球单面绕序**：UE 前向面为顺时针（叉积指向球心）；`CosmPlanetShellComponent`（hex 与 grid 两条路径）和 `CosmPlanetActor::BuildOceanSphere` 现在只输出朝外的顺时针三角形，移除了"额外反向绕序"双面 hack。效果：远景壳与海洋球只从外侧可见，不再从内侧遮住 SkyAtmosphere 天空，同时远景壳索引数减半。`M_Cosm_Terrain_Blend`/`M_Cosm_Ocean` 保持 `two_sided=false`。
- **回退路径**：`cosm.Planet.PbrMaterial=0` 使用项目单面 Unlit `M_Cosm_Terrain_VertexColor`（顶点色 → Emissive），不再用引擎双面 `VertexColorMaterial`；保留 `WeightMaterial`/`TerrainMaterial` 自定义覆盖优先级与缺失回退。`ResolveUnlitVertexColorMaterial` 仍优先引擎 `ColorOnly` 材质。
- **已知限制（后续）**：① 细节噪声所有八度周期整除 256 m，2 km 级垂直俯视可见重复网格（`G4_Dustmoon_2200m`），需做去平铺/域扭曲；② Ceria（60 km 大气 + 海洋）、Ember、Vesper 尚未做 PBR 截图验收；③ 地形/海洋/远景壳仍 `CastShadow(false)`，无山影/地形自阴影；④ PBR 地形块仍为单面材质复制反向三角形（`CosmBuildChunkMesh` 的 `bMaterialTwoSided=false` 安全兜底），索引数翻倍，留待性能阶段移除；⑤ PQS 远景/俯视下的块间接缝线（`G4_Dustmoon_2200m` 斜线）在 PBR0 时代已存在，不是 PBR 引入。

## 4. 自动化验证

最终构建：`Scripts/Build/Build.cmd` → `Result: Succeeded`（`Saved/Logs/Build-CosmFoundryEditor-Development-20261226-220323.log`）；材质由 `BuildPlanetMaterials.py` 重新生成（stdout：`PLANET MATERIAL SAVED: M_Cosm_Terrain_Blend / M_Cosm_Ocean / M_Cosm_Terrain_VertexColor`）。

| 检查 | 命令/filter | 结果 | 日志 |
|---|---|---|---|
| Editor 全量 | `RunTests.cmd` | **239/239 通过** | `Saved/Logs/Tests-20261226-221619.log` |
| 玩法基线全量 | `RunTests.cmd -Game -TestFilter CosmFoundry.Baseline` | **29/29 通过** | `Saved/Logs/GameplayTests-20261226-221707.log` |
| 渲染全量（默认 `PbrMaterial=1`） | `RunTests.cmd -RenderedGame -TestFilter CosmFoundry.Rendered` | **10/10 通过** | `Saved/Logs/RenderedGameplayTests-20261226-221259.log` |
| 飞行全量（含 Landing/LaunchPad 等） | `RunTests.cmd -Game -TestFilter CosmFoundry.Flight` | **66/66 通过**（重跑；首次全量中 `LaunchPadCoRotation` 接触计数偶发失败，单测与整组重跑均通过） | `Saved/Logs/GameplayTests-20261226-223318.log`（单测 `GameplayTests-20261226-223232.log`） |
| Lighting 纯函数 | `RunTests.cmd -TestFilter CosmFoundry.Lighting.AtmosphereLook` | **1/1 通过**（Editor 全量内亦通过） | `Saved/Logs/Tests-20261226-221113.log` |
| PBR 材质/月面形态 | `RunTests.cmd -TestFilter "CosmFoundry.Planetary.PbrMaterial"` / `"CosmFoundry.Planetary.LunarMorphology"` | **1/1 + 1/1 通过**（Editor 全量内亦通过） | `Saved/Logs/Tests-20261226-221021.log`、`Tests-20261226-221145.log` |
| VAB 光照 override + 稳态无周期重置 | `RunTests.cmd -Game -TestFilter "CosmFoundry.Flight.Lighting"` | **2/2 通过**（含方案 A 实时天光与太阳 per-pixel 透射率断言） | `Saved/Logs/GameplayTests-20261226-221229.log` |
| SurfaceAudit 默认 PBR=1 / 回退 PBR=0 | `RunTests.cmd -RenderedGame -TestFilter CosmFoundry.Rendered.SurfaceAudit`（及 `-Cvar "cosm.Planet.PbrMaterial 0"`） | **通过**；默认 PBR=1 地面暖色细节、Dustmoon 壳正常受光；PBR=0 回退单面顶点色且天空构图一致 | `Saved/Logs/RenderedGameplayTests-20261226-215740.log`（PBR=0）、`RenderedGameplayTests-20261226-221259.log`（全量内含默认 SurfaceAudit） |
| Dustmoon 烘焙重建 | `RunTests.cmd -RenderedGame -TestFilter CosmFoundry.Rendered.SurfaceAudit` | **通过**；日志 `Dustmoon saved baked planet asset`，新高度范围约 `[-1423..683] m` | `Saved/Logs/RenderedGameplayTests-20261226-184547.log` |

### 4.1 断言摘要

- `CosmFoundry.Lighting.AtmosphereLook`：无大气 look 使用 0.01 天光/ -0.95 曝光；地面→轨道 Rayleigh 增强（0.085→0.32）、天光基强度 0.35→0.01、曝光 -2.1→-0.95、Bloom/Saturation 单调；全高度 65 步扫描连续无跳变；夜间偏置仅作用于低层大气，高空关闭；共享晨昏/大气可见度 helper 正确。
- `CosmFoundry.Flight.LightingVabOverride`：额外断言 `SkyLight->bRealTimeCapture`（方案 A）与 `SunLight->bPerPixelAtmosphereTransmittance`；轨道稳态 bias=-0.950、sky=0.0100；VAB override 后 bias=0.000、sky=0.0050 且大气参数 apply 计数零增长；清除后恢复 -0.950/0.0100。
- `CosmFoundry.Planetary.LunarMorphology`：5 km 简单坑 / 40 km 复杂坑 / 90 km 大坑深度比递减；简单坑中心凹陷、碗形上升、缘高/坑深 15–35%、退化坑更浅更低；复杂坑平底、抬升坑缘与中央峰存在；1024 点月面场高度范围约 `[-1248..281] m`，低地/月海样本 203、高地样本 206，满足 Dustmoon 2.6 km 预算。
- `CosmFoundry.Planetary.PbrMaterial`：`cosm.Planet.PbrMaterial=1` 能加载 `M_Cosm_Terrain_Blend`/`M_Cosm_Ocean` 并请求 UV1–UV3；`WeightMaterial` 自定义/缺失回退与 cvar 0 回退到项目单面 `M_Cosm_Terrain_VertexColor` 均通过。
- 渲染 `SurfaceAudit`（默认 PBR=1）：Foundry-1 地面 `G4_Foundry-1_00` 均值约 `[74, 64, 41]`、地表区域 `[126, 92, 35]`（不再是纯红 `[61, 0, 0]`）；400 km 轨道 `[87, 124, 144]` 海洋/陆地正常；Dustmoon 锚点 `[81, 71, 70]`、400 km 远景壳 `[75, 66, 63]` 受光且可见暗月海/亮坑缘（不再黑屏）；PBR=0 回退 `G4_Foundry-1_00` 均值约 `[56, 59, 55]`、400 km `[91, 137, 161]`，构图与 PBR 一致。新 Dustmoon 坑形不再是陡直筒坑：可见暗色月海平原、月海边界、明亮坑缘与多尺度起伏；旧 Dustmoon 的 576 倍过频筒形坑消失。

## 5. 手工复核建议

1. 在 Dustmoon 200 km 轨道观察：暗色平原与明亮高地/坑缘分区，坑缘有简单碗形与较大复杂坑（平底/中央峰/阶地），不再满屏大小一致深坑。
2. 近地 2–30 km：观察不同尺度坑叠置、月海平滑区与高地带撞击密度差异；检查落地/着陆接触稳定。
3. 光照：在 Foundry-1 昼/晨昏/夜面与 Dustmoon 轨道/地表切换，确认天空/环境光连续无闪烁；进入 VAB 后固定曝光且天空光减半，退出恢复；检查 `LightingNoPeriodicReset` 类稳态无重复写入。
4. 星球 PBR（默认 `cosm.Planet.PbrMaterial 1`）：对照 `G4_Foundry-1_00`（地面暖色细节、无纯红）、`G4_Foundry-1_400000m`（海洋/陆地）、`G4_Dustmoon_00`（月壤明暗/坑缘细节）、`G4_Dustmoon_400000m`（远景壳受光非黑屏）；置 0 复核单面顶点色回退与相同天空构图；已知垂直俯视 ~2 km 的 256 m 细节平铺留待下一轮去平铺处理。
