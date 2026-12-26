# 星球光照系统诊断（Lighting Audit）

> 状态：诊断 + 建议，未改代码
> 日期：2026-12-12
> **历史文档（已过时）：** 文中"不自转/固定太阳/调试材质"等结论已被后续实现取代。当前光照环境（方案 A、统一 look、per-pixel 大气透射率、PBR 默认启用与回退）以 [光照与月面验证](Verification/LIGHTING_AND_LUNAR_MORPHOLOGY_2026-12-26.md) 和 [核心框架状态](Modules/01_CoreFramework/STATUS.md) 为准。
> 关联：[行星地形设计](Modules/02_PlanetTerrain/DESIGN.md) · [世界尺度](WorldScale.md)
> 结论：**星球不自转；PQS 地块有光照但不投阴影、用的是调试材质；大气与光照只在一个固定太阳方向上对齐，换星球/换场景就错。**

## 1. 三个问题的直接答案

| 问题 | 答案 |
|---|---|
| 星球是否存在自转？ | **不存在。** `RotationPeriodSec` / `AxialTiltDeg` 只被解析，没有任何代码使用；行星 Actor 的 Tick 被关闭，位置每帧更新、朝向永远是单位四元数。 |
| PQS 地块的光照如何设置？ | 每个 chunk 是一个渲染用 `ProceduralMeshComponent`，挂引擎的**顶点色调试材质**，接收一盏全局平行光 + 星球 SkyLight + SkyAtmosphere 的大气透视；**`SetCastShadow(false)`，地块不投任何阴影**。 |
| 大气和光照如何配合？ | 每个有大气的星球挂一个 `SkyAtmosphere`（`PlanetCenterAtComponentTransform`），唯一那盏平行光被标记为 AtmosphereSunLight；SkyLight 放在**受光面** `DayDir·(R+30 km)` 做实时捕获。但太阳方向是**开局算一次**，之后不再更新。 |

## 2. 星球自转：字段存在，逻辑缺失

```text
CosmPlanetTypes.h:330   RotationPeriodSec = 86400
CosmPlanetTypes.h:333   AxialTiltDeg = 23.4
CosmSystemLoader.cpp:117-118   读取 rotationPeriod / axialTilt
ACosmPlanetActor.cpp:18        PrimaryActorTick.bCanEverTick = false
ACosmPlanetActor.cpp:284       SetUniversePosMeters() 只写坐标
```

全仓库没有任何 `SetActorRotation` 作用在行星上（只有飞船、VAB、地表火箭在用）。后果：

1. **没有昼夜循环**：固定在地表的一点，太阳高度角永远不变。所谓"白天/黑夜"只来自飞船绕行位置变化。
2. **昼夜周期退化成公转周期**：行星朝向固定 → 星球相对恒星的方向一年转一圈，某个基地要 259 天才有一次"日落"。
3. **`AxialTiltDeg` 无效**：没有季节、没有极昼极夜。
4. VAB 选址里有一段"把恒星方向转到行星本地系"的代码（`CosmVabSubsystem.cpp:1129-1141`），因为行星四元数是单位阵，它实际在用宇宙轴当代替，只是当前太阳方向恰好合适才没暴露。
5. 行星的轨道位置每帧更新、朝向不更新，所以恒星光源（见 §4）和星球视觉位置会**逐渐脱节**。

## 3. PQS 地块的光照

### 3.1 管线

```text
UCosmTerrainLODComponent
  ├── 每 chunk: UProceduralMeshComponent（渲染专用，无碰撞）
  │     ├── SetCastShadow(false)               ← CosmTerrainLODComponent.cpp:915
  │     ├── Material = Planet.TerrainMaterial
  │     │      ?? Planet.WeightMaterial
  │     │      ?? /Engine/EngineDebugMaterials/VertexColorMaterial   ← 兜底
  │     └── 顶点色 = 高度/生物群系调色板；法线由高度网格算
  ├── 远景壳层 FarShell: 同样材质，SetCastShadow(false)   ← CosmPlanetShellComponent.cpp:17
  └── 海洋球 OceanSphere: 同样材质，SetCastShadow(false)  ← CosmPlanetActor.cpp:34
```

- 库存星球都没有配 `TerrainMaterial`，所以走的是**引擎调试顶点色材质**：只有 `BaseColor`，没有 roughness/metallic/normal，光照响应很"平"。
- 地块是动态流送的，没有 lightmap，只有动态光。
- `-CosmUnlitTerrain` 会切到纯 unlit 材质（`CosmTerrainLODComponent.cpp:187-192`），说明默认材质本来是"有光照"的，只是很简陋。

### 3.2 关键缺口

1. **地块不投阴影**：山不会给山谷投影，飞船的影子也不会投到山体背面；更严重的是**没有日食**——飞船躲到行星背光面时仍然被照亮，因为行星不遮挡平行光。
2. **没有自阴影/环境光遮蔽**：只有几何法线做 N·L，接触阴影、AO 全无，低太阳角时地形会显得很平。
3. **材质是调试材质**：山体、雪线、岩石只有颜色差异，没有粗糙度/法线/细节贴图；`WeightMaterial` 字段留了接口但没用上。
4. **空间 PQS 与地表 chunk 不一致**：地表世界的高精度 chunk 没有关闭投影（`CosmLocalMapActor.cpp:642-652` 只对远景环关了），空间 PQS 却全关。同一个山坡，在轨道和落地两种视角下阴影不同。

## 4. 大气与光照的配合

### 4.1 空间场景（`CosmFoundryGameMode.cpp:714-791`）

```text
SunDir = PlanetUniPosM.GetSafeNormal()          // 开局时：恒星 → 行星
太阳   : 强度 6·clamp(√L,0.4,2.5)，AtmosphereSunLight(0)
补光   : 反方向 -SunDir，0.35，蓝色，不投影
每颗有大气的星球: SkyAtmosphere + SkyLight(实时捕获, 0.5)
SkyLight 位置: DayDir·(R + 30 km)               // 固定在受光面
```

- 大气参数按高度分层在 `CosmPlayerController.cpp:1823-1895` 里插值（Rayleigh/Mie/地面反照率/sky luminance），这一段是做得比较完整的。
- **太阳方向只在开局算一次**：行星沿轨道移动后不再更新（`SunDir` 没有任何运行时刷新点），所以几个月后"受光面"和恒星的视觉位置对不上。
- **全局只有一盏平行光**：所有星球共用同一个方向。靠近 Ceria 时，Ceria 的明暗界线仍按主星开局方向画，是错的。
- **SkyLight 固定在受光面**：夜面着陆/低轨时，环境光采的是白天半球的天空，夜里地形会被"白天的环境光"照亮。
- **飞船在行星背光面不欠光**：没有行星遮挡，平行光照样照到飞船（没有日食）。

### 4.2 地表场景（`CosmFoundryGameMode.cpp:1339-1433`）

```text
太阳   : 固定旋转 (-48°, 35°, 0°)              ← 硬编码
大气   : SkyAtmosphere, PlanetTopAtComponentTransform, 底部半径 = 行星半径
SkyLight: 局部原点上方 5 m，实时捕获，1.2
雾     : ExponentialHeightFog，density 0.0025，start 2 km，仅大气星球
曝光   : 固定 -1.6，无昼夜偏置
```

后果：**任何经纬度、任何时刻落地，天空都是同一个"上午十点"**。极地、赤道、夜面没有区别；和轨道视角看到的同一地点天空对不上；夜面落地仍是白天，雾的颜色也不随太阳高度变化。

### 4.3 现有的昼夜处理（只影响曝光和星空，不影响光照）

- `CosmPlayerController.cpp:1900-1932`：按"相机位置相对行星中心的上方向"与"行星→恒星"夹角算 `NightBias`，最多压 2 档曝光。
- `CosmSpaceSky.cpp:556-648`：同样的几何判断决定银河穹顶是否显示、大气内是否露出星空。
- 这两处用的是**真实星历方向**，所以在轨飞行时昼夜变化是对的；但平行光方向不跟着变，于是"曝光觉得是夜里、光却是白天方向"。

## 5. 影响清单（按优先级）

| # | 问题 | 现象 | 优先级 |
|---|---|---|---|
| 1 | 太阳方向不随星历更新 | 时间加速/换星球后明暗界线错误 | **P0** |
| 2 | 星球不自转 | 地表没有昼夜、没有季节 | **P0** |
| 3 | 地表太阳硬编码 | 落地天空与轨道视角不一致、夜面也亮 | **P0** |
| 4 | PQS 不投阴影 | 无山影、无日食、飞船在夜面仍亮 | P1 |
| 5 | 库存星球用调试材质 | 地形光照太平、无 PBR | P1 |
| 6 | SkyLight 固定在受光面 | 夜面环境光是白天值 | P1 |
| 7 | 空间/地表两套大气参数 | 落地瞬间天空跳变 | P2 |

## 6. 建议方案

### P0：把"太阳"变成每帧的真值（不改美术）

1. **行星朝向**：在行星更新位置的地方（`UCosmPlanetSceneSubsystem` 同步星历处）同时算朝向：

```text
Q_spin = Quat(本地 +Z, 2π · UniverseTime / RotationPeriod)
Q_tilt = Quat(本地 +X, AxialTilt)
Q_planet = Q_tilt * Q_spin
Actor->SetActorRotation(Q_planet)
```

2. **每帧更新太阳**（约 10 Hz 足够）：

```text
Planet = 当前 SOI 行星（或相机最近行星）
ToStar = normalize(StarUniM - PlanetUniM)
SunLight->SetActorRotation(MakeFromX(ToStar))        // 光沿 -X 传播
FillLight->SetActorRotation(MakeFromX(-ToStar))
SkyLight->SetActorRelativeLocation(ToStar · (R + 30 km))
```

3. **地表太阳按站点算**：着陆记录里带 `Site.Lat/Lon` 和落地时刻，用行星朝向求出本地太阳方向：

```text
SunLocal = Q_planet^-1 · ToStar
Elevation = asin(dot(SiteUp, SunLocal))
Azimuth   = atan2(dot(SunLocal, East), dot(SunLocal, North))
SunTransform = 由 Elevation/Azimuth 构造
```

这样极地、夜面、任意时刻落地，天空都不一样；轨道和地表看到的是同一个太阳。

### P1：让地形参与遮光和材质

1. 空间 PQS **近处 chunk 打开 `CastShadow`**（远处保持关闭），或给行星加一张便宜的 SDF/距离场做地形投影。
2. 用 `WeightMaterial` 做一版真正的岩石/雪/草混合材质（roughness + 细节法线），调试材质只留作 fallback 和 QA。
3. SkyLight 改为**跟随相机**（或每个 SOI 星球在相机位置附近放一盏），避免夜面采到白天天空。

### P2：大气与昼夜的细化

1. 日食：行星在飞船与恒星之间时，按几何遮挡把太阳强度压到 0（或做半影渐变）。
2. 地表大气参数与空间大气共用同一套（同一个星球同一时刻的 Rayleigh/Mie/地面反照率），落地不跳变。
3. 雾的 inscattering 颜色跟随太阳高度（黄昏偏暖、夜晚偏蓝黑）。
4. 夜晚只在有大气时给一点点月光/星光补光，无大气星球靠星空穹顶。

## 7. 验收

| 测试 | 断言 |
|---|---|
| `Lighting.SunFollowsOrbit` | 时间推进 1/4 公转后，太阳方向与 `StarUniM - PlanetUniM` 夹角 < 1° |
| `Lighting.PlanetSpin` | 推进 `RotationPeriod` 后行星朝向转满 360°，纬度 45° 处太阳高度角变化 ≥ 40° |
| `Lighting.SurfaceSolarTime` | 同一站点在 0h/6h/12h/18h 落地，太阳高度角分别为负/0/正/0 附近 |
| `Lighting.SceneContinuity` | 轨道视角与地表视角的太阳方向夹角 < 3°（同一时刻同一地点） |
| `Lighting.Eclipse` | 飞船进入行星本影，太阳光强 < 5% |
| `Lighting.PqsShadow` | 近处 chunk `CastShadow == true`，远山在背光坡有阴影 |

手工：在赤道基地等一个完整自转周期，看日影移动；夜面落地确认是黑夜；飞到行星背光面确认进入地影。