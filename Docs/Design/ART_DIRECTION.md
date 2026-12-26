# CosmFoundry 美术方向与视觉 Token 规范（ART DIRECTION）

> 状态：v1.1（2026-12-24）。P0 + P1 第一批（数值 Transform / 对称组联动 / EStyle→Token 映射）已实现，剩余 P1 与 P2/P3 待实施。适用：VAB/机库、部件、飞行器、Rigid Body Lab、地表/行星、UI 语义色与后续殖民地。
> 关联：[VAB 建造与部件显示升级](../Refactor/VAB_BUILD_AND_VISUAL_UPGRADE.md)、[VAB 设计](../VAB_Design.md)、[星球/地表交接](../Refactor/PQS_SURFACE_HANDOFF_2026-12-22.md)、[04 Assembly System](../Modules/04_AssemblySystem/DESIGN.md)、[P0 验证](../Verification/VAB_P0_VISUAL_FEEDBACK_2026-12-24.md)。

## 1. 核心方向

**Grounded Industrial Aerospace / 工业航天纪实感**

- **可信制造**：部件像在真实航天厂房里制造和维护的硬件：陶瓷白舱体、拉丝银贮箱、深色发动机合金、安全色分离器环、模块化整流罩和太阳翼。
- **功能先于装饰**：每条细节都应能解释为结构、维护、热/电/推进或人机接口；不做随机堆砌的科幻花纹。
- **克制配色**：大面积低饱和结构色，小面积安全色/状态色承担语义；不让高饱和霓虹覆盖主体。
- **尺度分层**：部件看 0.5–10 m，机库看 10–100 m，行星看 km–100,000 km；同一世界观在不同尺度用不同的细节密度，但共享明度、饱和度、材质逻辑和曝光。
- **可读性优先**：VAB、轨道、地表、夜间基地四个场景中，指令舱/燃料/发动机/分离器/翼面/太阳翼都能一眼区分。
- **可维护的视觉系统**：颜色、材质和细节进入 Token 表与共享组合器，不允许每个部件私自调色。

## 2. 视觉语法

### 2.1 形状语言

- 主要体块：倒角圆柱、锥台、圆锥、薄板、环形箍；避免卡通式圆球/超厚边和随机尖刺。
- 制造细节：加强箍、端盖、安装裙、喷管扩张段、观察窗/舱门、分离器识别环、合模缝、太阳翼栅格、维护踏点。
- 同一类部件共享母题：
  - 贮箱：上下两道金属箍 + 端盖/接缝；
  - 发动机：深色主体 + 喷口热影响区 + 顶部安装环；
  - 指令舱：陶瓷白/浅灰舱体 + 深蓝窗 + 侧舱门 + 底部金属环；
  - 分离器：琥珀/深色识别环；
  - 整流罩：哑光白/瓷白 + 底部合模缝；
  - 太阳翼：深蓝电池面 + 金属脊/边框；
  - 翼面：薄板 + 前缘/翼尖暗色条带。

### 2.2 细节密度

| 层级 | 使用场景 | 规则 |
|---|---|---|
| Hero | VAB 近景、截图、部件目录缩略图 | 基础层 + 1–2 类功能细节层 + 贴花/面板缝；不改变物理轮廓 |
| Flight | 飞行中近/中景（<256 件） | 与 Hero 共用视觉组合器；细节子组件挂接；可减少贴花/微法线 |
| Batch | 大型/万件飞行器（≥256 件） | 只保留基础层 ISM 批处理；细节按类别合并/LOD |
| Orbit/Planet | 轨道、远景壳、地图 | 只保留大形、色块、地貌/气候分带和轮廓识别 |
| Surface | 地表 111–0.1 km | 地貌 PBR 混合材质 + 宏观/中观细节；碰撞仍按独立物理采样 |

## 3. 色板 Token 表

> 代码中统一使用线性颜色（`FLinearColor`）；表中同时给出 sRGB 参考色与线性近似值。`CosmVesselVisuals::GetArtColorToken(FName)` 是当前运行时可查询的 Token 注册表。

### 3.1 制造与部件色板（Manufactured）

| Token | sRGB | 线性参考 (R,G,B) | 主要用途 | 约束 |
|---|---|---|---|---|
| `Hull.CeramicWhite` | `#D8D5CA` | `0.694, 0.665, 0.591` | 指令舱、整流罩、陶瓷外罩 | 不用作金属裸件 |
| `Hull.Silver` | `#A8B0B6` | `0.392, 0.434, 0.468` | 贮箱、结构筒段 | 默认贮箱本色 |
| `Hull.SteelBlue` | `#59646F` | `0.100, 0.127, 0.158` | 支架、次级结构、设备、太阳翼框 | 不能替代深蓝电池面 |
| `Metal.Gunmetal` | `#2E3238` | `0.027, 0.031, 0.040` | 发动机主体、机械连接 | 配合高光/粗糙度 |
| `Metal.ScorchedBronze` | `#6B5A45` | `0.145, 0.102, 0.060` | 喷口热影响区、涡轮泵 | 只作局部热色 |
| `Metal.DarkAlloy` | `#454A50` | `0.060, 0.070, 0.082` | 对接环、安装裙、工具 | — |
| `Shield.Carbon` | `#4A3F35` | `0.068, 0.050, 0.036` | 防热盾、烧蚀层、喷口内壁 | 高粗糙度 |
| `Foil.Gold` | `#C9A34E` | `0.584, 0.362, 0.076` | 隔热箔、局部探测器包覆 | 不做大面积外壳 |
| `Solar.DeepBlue` | `#1B3A66` | `0.011, 0.042, 0.133` | 太阳翼电池面 | 低粗糙度/轻微自发光 |
| `Solar.Frame` | `#8B949C` | `0.262, 0.302, 0.333` | 太阳翼边框、脊梁 | — |
| `Accent.Amber` | `#E0A126` | `0.745, 0.360, 0.021` | 分离器环、整流罩缝、安全标识 | 只作小面积/交互安全语义；不做普通外壳主色 |
| `Status.Green` | `#65C77A` | `0.130, 0.571, 0.196` | 电池状态条、OK 指示灯 | 不用于结构涂装 |
| `Signal.Cyan` | `#58C7D8` | `0.098, 0.571, 0.694` | 窗口玻璃、仪表读数、数据链路 | 不与安全琥珀混用 |
| `Rubber.Dark` | `#1B1D21` | `0.011, 0.012, 0.016` | 密封圈、脚垫、暗色结构 | — |
| `Glass.Window` | `#1D5A80` | `0.013, 0.102, 0.216` | 观察窗、传感器窗 | 可用自发光但保持低亮度 |

### 3.2 信号/交互色板（Signal）

> 这些颜色属于视觉反馈层，**不得用作普通部件涂装底色**；避免玩家把高亮误认成真实涂装。

| Token | sRGB | 线性参考 | 用途 |
|---|---|---|---|
| `Signal.Select` | `#FFD83D` | `1.00, 0.694, 0.042` | 选中高亮/选中描边 |
| `Signal.Hover` | `#60D2FF` | `0.117, 0.644, 1.00` | 悬停高亮 |
| `Signal.Symmetry` | `#3BE8A6` | `0.043, 0.807, 0.382` | 对称组联动/高亮 |
| `Signal.Node` | `#66FF80` | `0.133, 1.00, 0.216` | 空闲挂点/吸附节点标记 |
| `Signal.GhostAttach` | `#2CF285` | `0.019, 0.888, 0.234` | Ghost 可吸附节点状态 |
| `Signal.GhostFree` | `#FFB238` | `1.00, 0.445, 0.039` | Ghost 自由放置状态 |
| `Signal.GhostInvalid` | `#FF3B2E` | `1.00, 0.040, 0.028` | Ghost 无效/越界状态 |
| `Signal.Danger` | `#D14B2C` | `0.631, 0.070, 0.024` | 校验错误、断连/DETACHED |
| `Signal.Warning` | `#E0A126` | 同 `Accent.Amber` | 可放置但需注意/警告 |

### 3.3 自然/星球色板（World）

> 星球用自然色系，饱和度和明度受控；可与制造件同屏但不共享制造语义色。

| Token | sRGB | 线性参考 | 用途 |
|---|---|---|---|
| `World.OceanDeep` | `#1C3A48` | `0.011, 0.042, 0.064` | 深海 |
| `World.OceanShelf` | `#3C7A88` | `0.045, 0.191, 0.242` | 浅海/陆架 |
| `World.SandWet` | `#9B8D70` | `0.327, 0.266, 0.162` | 湿沙/岸线沉积 |
| `World.SandDry` | `#B8A987` | `0.479, 0.397, 0.238` | 干沙/海滩 |
| `World.Rock` | `#6B6862` | `0.145, 0.141, 0.122` | 岩石/坡积 |
| `World.RockCliff` | `#45484B` | `0.060, 0.065, 0.070` | 陡崖/深色岩壁 |
| `World.Snow` | `#D9DEE2` | `0.701, 0.731, 0.761` | 雪线/雪顶 |
| `World.Ice` | `#AFC5D0` | `0.430, 0.552, 0.630` | 海冰/冰原 |
| `World.Regolith` | `#8E979E` | `0.270, 0.311, 0.345` | 月壤/冷色平原 |
| `World.CraterRim` | `#B2A69A` | `0.438, 0.379, 0.321` | 月面坑缘/裸露喷出物 |
| `World.Basalt` | `#35373A` | `0.036, 0.038, 0.042` | 火山玄武岩 |
| `World.Ash` | `#5B514A` | `0.102, 0.082, 0.068` | 火山灰/暗色土壤 |

## 4. 材质 Token 表

> 当前运行期仍可使用引擎内置 `BasicShapeMaterial` / `EmissiveMeshMaterial` + MID 回退；Content 中建立 `M_Cosm_*` Master Material 后，通过 `MaterialId` 替换底层资产，不改部件/调用方。**同一部件不创建独占 Master Material，只使用有限材质族 + Token 参数。**

| EStyle（当前代码） | Token（规范） | MaterialId（目标资产） | 当前回退模板 | Metallic / Roughness 建议 | 用途 |
|---|---|---|---|---|---:|---|
| `Painted` | `Cosm.Surface.Painted` | `M_Cosm_Painted` | `BasicShapeMaterial` + MID | 0.15–0.35 / 0.45–0.65 | 贮箱漆面、指令舱、整流罩、翼面 |
| `Metal` | `Cosm.Surface.BareMetal` | `M_Cosm_BareMetal` | `BasicShapeMaterial` + MID | 0.80–0.95 / 0.25–0.45 | 结构箍、支架、安装裙 |
| `EngineMetal` | `Cosm.Surface.EngineAlloy` | `M_Cosm_EngineAlloy` | `BasicShapeMaterial` + MID | 0.70–0.90 / 0.35–0.55 | 发动机壳体、安装环 |
| `HeatShield` | `Cosm.Surface.HeatShield` | `M_Cosm_HeatShield` | `BasicShapeMaterial` + MID | 0.0–0.15 / 0.70–0.90 | 防热盾、烧蚀层、喷口内壁 |
| `Foil` | `Cosm.Surface.Foil` | `M_Cosm_Foil` | `BasicShapeMaterial` + MID | 0.85–0.98 / 0.22–0.38 | 金色隔热箔、伞包带辅助 |
| `Glass` | `Cosm.Surface.Glass` | `M_Cosm_Glass` | `EmissiveMeshMaterial` + MID（单组件） | 0.0 / 0.05–0.15 + 低强度发光 | 观察窗、传感器窗口 |
| `Solar` | `Cosm.Surface.Solar` | `M_Cosm_Solar` | `EmissiveMeshMaterial` + MID（单组件） | 0.20–0.40 / 0.20–0.35 + 栅格 | 太阳翼电池面 |
| `Accent` | `Cosm.Surface.Accent` | `M_Cosm_Accent` | `BasicShapeMaterial` + MID | 0.10–0.30 / 0.40–0.60 | 分离器环、整流罩缝、安全标识 |
| `Emissive` | `Cosm.Signal.Emissive` | `M_Cosm_Emissive` | `EmissiveMeshMaterial` + MID（单组件） | 0.0 / 0.20 + HDR 发光 | 选中/悬停/节点/Ghost/状态指示灯 |

### 4.1 EStyle → 规范映射实现

`CosmVesselVisuals::GetStyleSpec(EStyle)` 返回 `FCosmStyleSpec { Token, MaterialId, MaterialFamily }`；`GetArtColorToken(FName)` 返回色板 Token 的线性颜色。当前 P0 代码已完成以下映射：

- `EStyle` 枚举保留原有 9 个值，避免破坏现有调用/测试；每个值映射到 `Cosm.Surface.*` 或 `Cosm.Signal.Emissive` 的稳定 Token/MaterialId。
- 部件角色色（`ResolveBaseColor`）改为读取 `Hull.* / Metal.* / Shield.* / Foil.* / Solar.* / Accent.*` Token，`Visual.Tint` 显式非默认时仍优先。
- VAB 选中/悬停/对称/节点/Ghost 状态色改为读取 `Signal.*` Token；这些颜色不进入普通部件涂装。
- 引擎 `EmissiveMeshMaterial` 不具备 `InstancedStaticMeshes` 使用标记：在 ISM 批次中由 `GetStyleTemplate(Style, true)` 回退到 lit `BasicShapeMaterial`，单组件高亮/Ghost/飞行细节保持 emissive 模板；后续用正式 `M_Cosm_*` uint 资产替换此底层实现。
- 列出的 `Metal / EngineMetal / HeatShield / Foil / Glass / Solar` 在 Content 资产落地前仍通过 `Color` 参数与少量明暗 Shade 近似；PBR 数值是目标资产约束，不改变当前自动化测试的无资产回退路径。

## 5. 光照、曝光与环境

### 5.1 机库/VAB 摄影棚

- **主光**：5200–5600K 中性偏暖，负责轮廓与基础色还原。
- **辅光**：6500K 偏冷，补侧面与底部，保证深色发动机不死黑。
- **轮廓光**：从后上/顶部勾出筒体边界。
- **曝光**：VAB 模式固定/锁定，不受 Entry 世界昼夜/太阳角度影响；禁用无关的红色障碍灯点亮室内（已移出到屋顶 `z≈201.6 m`）。
- **背景**：冷蓝灰/深灰机库，地面使用 `M_Cosm_Concrete` 类灰蓝混凝土，琥珀色安全线只作小面积标识。
- **当前状态**：P0 已在 VAB 建造台附近新增 3 盏中性主/补光，修复障碍灯位置；完整三灯棚 + 曝光锁定属于 P1。

### 5.2 飞行/星球

- 保留真实恒星方向、昼夜/日食、大气和天空光；与部件共用色彩管理而非同一套灯。
- 星球 LookDev 使用固定太阳高度、相机焦距与曝光，按 `SurfaceHandoff` 同高度上下行和 `SurfaceAudit` 检查近远景连续。
- 夜间基地灯光采用暖色泛光 + 少量冷色轮廓，与 VAB 摄影棚共享色温体系，不把基地灯变成紫色/霓虹。

## 6. 星球材质扩展（与部件系统的边界）

- 星球使用多尺度材质：轨道/壳大形 → 区域 PQS 混合 → 近地三平面细节 → 独立海洋/大气层。
- 四权重通道语义：`R=Biome/Soil`、`G=Rock/Cliff`、`B=Snow/Ice`、`A=Water/Liquid`；每颗星球用材质实例解释自己的四层贴图/参数（Foundry-1 earthlike、Dustmoon regolith、Ember volcanic、Ceria/Vesper frozen）。
- 预留 `UPlanetDefinition::TerrainMaterial / WeightMaterial / TerrainRoughness / TerrainMetallic / TerrainNormalStrength / TerrainNormalTexture / TerrainDetailTiling` 与 `FCosmTerrainSurfaceParams`；正式资产命名为 `M_Cosm_Terrain_Blend` / `M_Cosm_Ocean` / `M_Cosm_Atmosphere`，未加载资产时保留当前顶点色回退和 `G3Missing` 警告。
- 材质参数与 Token 只在 `M_Cosm_*` 内解释；CPU 端 `ResolveSurfaceColor` 继续作为设计/回退/远景缓存源，后续材质参数必须由同一套 `World.*` Token 派生，避免远近色相漂移。

## 7. 资源与命名

```text
/Game/Cosm/Materials/Parts/M_Cosm_Painted, M_Cosm_BareMetal, M_Cosm_EngineAlloy, ...
/Game/Cosm/Materials/Signals/M_Cosm_Emissive
/Game/Cosm/Materials/Planet/M_Cosm_Terrain_Blend, M_Cosm_Ocean, M_Cosm_Atmosphere
/Game/Cosm/Materials/Hangar/M_Cosm_Concrete, M_Cosm_Steel
/Game/Cosm/Meshes/Parts/<Category>/SM_<Part>_<Detail>
/Game/Cosm/Textures/Trim/T_Cosm_Trim_Aerospace_* (hazard, arrows, serials, seams)
/Game/Cosm/Textures/Planet/T_Cosm_<Body>_<Layer>_<Albedo|Normal|ORM>
```

- 新部件必须指定 `StyleId` / 视觉层；未指定时按 `EPartCategory` 回退到角色 Token。
- 禁止：每部件独立 Master Material、未登记 RGB、将 `Signal.*` 用作基础涂装、把细节网格当碰撞体。
- 贴图/网格必须进入 LOD/内存预算；10k 部件继续走基础层 ISM 批处理。

## 8. 验收与检查表

1. **Token 测试**：`CosmFoundry.Part.VisualComposer` 覆盖 9 个 `EStyle` 的 Token/MaterialId 映射、色板查询、角色色、自定义 `Visual.Tint`、pivot、细节层数及 ISM 回退。
2. **VAB 自动/目视**：`CosmFoundry.Vab.LargeCraftPreview`、`CosmFoundry.Rendered.VabEditor` 检查 Ghost 三态颜色、高亮、细节批、10k 批处理；固定棚灯/相机截图存 `Saved/Screenshots` 并给出文档副本。
3. **平面/星球**：沿用 `SurfaceHandoff`、`SurfaceAudit`、`SurfaceChannels` 和 `Lighting.*`；后续 PBR 资产加入后用固定光照海/岸/雪/坑缘样区对照。
4. **手工检查**：VAB 中同时放置指令舱/贮箱/发动机/分离器/太阳翼/翼面：在完整灯光下是否无需标签即可辨认；选中高亮/警告色是否与涂装区分；10k 批处理是否无逐件组件爆炸。

## 9. 落地阶段

| 阶段 | 内容 | 验收 |
|---|---|---|
| P0（已完成） | 定义方向/Token；`CosmVesselVisuals` 程序化组合层 + EStyle/Token 映射；VAB 高亮/节点/Ghost 三态；机库障碍灯与 3 盏近台补光；10k 批处理与截图 | Editor 224/224、VAB/渲染/全量回归 PASS；见 [P0 验证](../Verification/VAB_P0_VISUAL_FEEDBACK_2026-12-24.md) |
| P1 第一批（已完成） | VAB 数值 Transform 面板（X/Y/Z cm、Pitch/Yaw/Roll deg、Link 开关）；`ECosmVabTransformField` getter/setter、精确值/范围/NaN 校验与单事务 Undo；对称组联动移动/旋转/分级/删除与 gizmo move/yaw（MirrorX/MirrorY/Radial 映射，`sym_mode` 可选存档）；`CosmVesselVisuals::GetStyleSpec/GetArtColorToken` 落地并替换 VAB 信号色与部件色板 | `CosmFoundry.Vab.TransformPanel` PASS；Editor 225/225、VAB/渲染/全量回归 PASS；见 [P1 验证](../Verification/VAB_P1_TRANSFORM_ART_2026-12-24.md) |
| P1 后续 | 多选/框选、子树/整级选择、直接拖动鼠标拖拽的对称联动；分级卡 3D 聚焦/释放构型预览；目录缩略图与 Δ 质量/Δv/TWR；VAB 固定摄影棚曝光与完整三灯；UI Token 化 | 对应自动化/截图回归 |
| P2 | Content 落地 `M_Cosm_*` PBR Master/MaterialInstance；英雄级部件网格、trim/decal、目录缩略图；LOD/贴图预算 | 视觉回归图集；无资产回退仍 PASS；10k/批处理性能不回退 |
| P3 | 星球 `M_Cosm_Terrain_Blend/Ocean/Atmosphere`、`World.*` 色板、固定太阳 LookDev 与性能测试；全场景光照统一 | G3/G4 连续性与固定光照截图；`SurfaceChannels` 缺失回退 PASS（2026-12-26：PBR 母材质/UV1–UV3 管线默认启用并由 `cosm.Planet.PbrMaterial` 控制，0 回退单面 `M_Cosm_Terrain_VertexColor`；太阳改 per-pixel 大气透射率并校准地面大气 look；仍缺按星球昼夜矩阵与性能预算） |
