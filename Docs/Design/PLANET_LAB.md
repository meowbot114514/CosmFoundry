# 星球生成 v2 与 Planet Lab

## 目标与边界

用可复现的地貌参数制作 Foundry-1 和 Dustmoon，控制开发量。支持一个独立开发窗口、同一份采样规则、可回退的草稿和正式配置。首版不做地质演化、流体侵蚀、在线分享或存档地形迁移。

相关工具：[Planet Painter（绘制器与种子拟合）](PLANET_PAINTER.md)。

## 已定设计

1. 先分区再塑形。海陆线只由大陆和海岸层决定，山脉及细节不得改变海陆分类。气候读取最终相对海拔。无海月面独立使用高地、月海和分尺度的坑。
2. 工具单独启动，英文界面沿用游戏风格。全局旋转缩放和选点切换局部预览共用采样器。固定照明下对比参考方案和当前参数，预览只做显示，不参与玩法。
3. 编辑隔离于游戏世界。按修改合并生成请求，撤销保存参数快照。正式应用限定为当前星球的创作字段，校验并保留原配置备份。

## 兼容与验证

未声明生成版本的配置沿用原路径。原版两颗星改用 v2，同种子与旧地形不同，旧存档的地点可能位于水下或陡坡，建议新建世界。存档格式、地块编号和基准球半径均不变。生成版本与参数进入缓存键。回滚可恢复旧配置并重新生成缓存。

使用仓库构建和测试脚本验证，另做实验室运行截图、固定种子重放、海陆与坡度抽样、预设和配置往返。

## 启动

在项目根目录运行一次 `./Scripts/Build/Build.cmd`，随后运行 `./Scripts/Test/RunPlanetLab.cmd`。默认 1600 × 900，使用 `-Width 1280 -Height 720` 可调整窗口。开发版通过 `-CosmPlanetLab` 进入独立模式，在创建星系、飞船和游戏 UI 前分流。Shipping 不提供此入口。可直接启动月面。

```powershell
./Scripts/Test/RunGame.ps1 -Scenario planetlab -ExtraArgs @("-CosmLabBody=Dustmoon")
```

## 一次制作流程

1. 在顶部选 **Foundry-1** 或 **Dustmoon**。左侧按类型显示有效参数，拖滑杆、拖数值框或直接键入。地形变化先用粗网格反馈，松开后自动细化。拖动时逐帧显示已完成的预览，只排队最新的一次请求。松手后丢弃拖动过程中尚未完成的粗网格结果。顶部标出采样等级和 CPU 生成耗时，不包含 GPU 呈现。
2. **Seeds** 中的主种子范围为 1 至 999999999，子种子填 0 时继承主种子。**L** 在重新随机主种子时保持该层的有效种子，**R** 主动重抽该层。整球 **Reroll** 使所有未锁定子种子重新继承主种子。更换大陆时山系仍要适应新板块。**Undo / Redo** 最多保留 40 步，一次拖动算一步。**Reset** 回到最近载入或正式应用的配置。
3. **Pin A** 固定当前参数，在同一视角和光线下点 **A / B** 切换参考和当前草稿。未固定时 A 取已载入配置。编辑和保存始终作用于 B。**Relight** 将模拟光源移向视点，**Unlit** 去掉预览光照。**Capture** 将含界面的截图保存到 `Saved/Screenshots/PlanetLab/`。
4. 整球视口左键拖转、滚轮缩放、单击选点，**F** 对准选中位置。也可以键入星球本地纬度与经度，单位为度。选 **24 km** 或 **2 km** 查看围绕选点的局部地形，拖动改变观察角度，再点选可重新定位。**Orbit** 回到整球。右侧 **ORBIT RELIEF** 可选 x1/x4/x8/x16 的整球垂直夸张（默认 x8，仅影响整球预览网格，不改变地形数据、分析读数或游戏内实际高度）；局部 24 km / 2 km 视口保持 1:1 真实比例。全局拾取使用基准球，局部拾取使用切平面，精查读数对选中的方向重新取样。
5. 底部切换自然外观、高程、坡度、板块或月海、温度/湿度、群系、降水（Rain）、水系（Rivers）和生物量（Biomass）。**Info** 收起或展开分析栏。只切换图层时保留完整分析结果。高程使用相对海平面的原始高度，保留海底深度。水面几何压平到海面。全局和探针坡度以相距中心 8 m 的四个点估算，殖民区坡度取整格拟合坡度。Earth 配方首次预览/加载时烘焙 `FCosmPlanetEcologyField`：降水图层显示风带/雨影，Rivers 显示汇流（灰）、河流（蓝）和湖泊（深蓝），Biomass 显示草地/森林/湿地/寒冷带；分析栏同时报告森林/湿地/河流占比。
6. 点击 **Full analysis** 重建高精度预览，按 32,768 个等面积样点估算全球占比和极值。**Steepest** 定位抽样中最陡的陆地点。**Launch site** 按实验室当前光照方向、VAB 地形条件和可建面积检查母星近赤道候选。它与实际开局历元、占用情况有差异。选点栏的可用面积已乘现有玩法的 0.6 预算系数。此项不能保证某一建筑可放置。
7. **Local preset** 输入名称后 **Save** 保存预设，右侧下拉浏览，或输入名字点 **Load**。仅接受同风格且版本一致的有效参数。**Ctrl+S / Ctrl+Z / Ctrl+Y** 在视口聚焦时可保存预设、撤销、重做。切换天体时未应用的修改另存为对应的 `<body>-last.json`。关闭窗口前请保存要保留的草稿。

## 存储边界

| 入口 | 产物 | 对正式游戏的影响 |
|---|---|---|
| Save | `Saved/PlanetLab/Presets/<name>.json` | 仅创作参数，同名覆盖，未包含轨道、锁定状态和游戏存档 |
| Export system | `Saved/PlanetLab/Exports/<body>-System.json` | 导出可由正常加载器读取的整套星系，不自动注册 Mod |
| Apply to game | `Config/CosmSystem.json` 和 `Saved/PlanetLab/Backups/` 中的原文件副本 | 须对当前草稿执行完整分析并在 8 秒内再次点击，重启游戏生效 |

导出和应用从打开时的原始 JSON 合并当前星球的已改字段，保留其他天体、旧噪声定义和未知键。通过正常加载器校验临时文件并比对生效参数。重新序列化会改变 JSON 排版。原文件被其他程序改动时拒绝写入，先存预设再重开。恢复时将备份复制回 `Config/CosmSystem.json`，重新启动游戏。实验室不读取飞行存档，也不写入球壳烘焙缓存。

## 生成与数据流

- `CosmSystemLoader` 识别行星对象内的 `"generation": { "version": 2 }`。只支持启用地表配置的 earthlike 海洋世界和 regolith。原有 `noiseSeed`、`seaLevel`、`oceanFraction`、`tectonicPlates`、`continentalFraction`、`snowLine`、`baseTemperature` 保留原位置，新增参数位于 `generation`。完整字段、默认值和范围见 `FCosmPlanetRecipe::Parameters` 和结构体声明。未写出的参数采用版本默认值，超范围或未知版本拒绝加载。旧的 `surfaceProfile.noise` 在 v2 不再决定高度，保留其色带和风格。
- `UCosmPlanetGeography` 基于带扰动的球面板块混合地壳，叠加海岸扭曲和成组岛屿。独立的 16,384 点分位数决定海陆分界。分界之后通过离岸、高地和板块边界权重控制山脉、平原、海沟和海岭。山地与细节种子无法改变水陆分类。海洋覆盖率为抽样目标，完整分析偏差超过一个百分点会标记。
- `FCosmPlanetRecipe::LunarElevationM` 分别叠加高地、盆地、月海、中小型撞击坑和细节，采用三档球面尺度。每档格距只缩放一次，候选概率与中心偏移使用不同的哈希。坑深按直径计算，衰减坑缘并在大盆地内添加中央峰。调大直径仍会改变实际覆盖率。旧配置的陨石坑路径保持原行为。
- `CreateNoiseTerrainSamplerForPlanet` 在 v2 只加一次物理海平面，跳过旧的二次细节叠加。气候网格使用同一最终地形生成水汽输送和降雨。预览和正式游戏共用 `CosmPlanetVisual::ResolveSurfaceColor`。调色复用已有采样，快速预览降低气候网格分辨率、简化法线，松手后恢复完整计算。
- 实验室使用独立的全局经纬网格和局部切平面网格、模拟定向光和固定曝光。地图投影与局部网格不替代游戏的球壳、PQS、碰撞或大气。低精度预览未必能辨认小型陨石坑。进入游戏后仍需验证实际着陆、切换与殖民地。

## 气候与地表

气候网格与地形共用行星本地单位向量。海拔以物理海平面为零，海底为负。温度使用赤道基准、纬度降温、气候扰动和每千米 6.5 °C 的陆地降温。年均降水是 0 到 1 的无量纲指标，不对应毫米数。水汽分别沿纬圈东西输送，根据纬度带混合盛行风方向。每一格先按路程和迎风抬升扣除降水，再由海面蒸发或陆面再循环补水。先累计整圈线性递推系数，再由周期边界条件求出起始水汽。高纬收敛到单值，采样时经度环绕。气候网格只在初始化构建，飞行和地表查询使用插值结果。风带不提供飞船侧风。

母星使用 `Config/CosmSystem.json` 的有序气温、可用水分和海拔窗口。地块在中心方向用平均海拔，测绘显示实时位置，实验室探针采用点海拔。跨海岸、山脊或群系边界时，点值可以和地块摘要不同。湿地指湿润的低洼地，仅作为地表类别。海冰按 −2 至 −14 °C 连续覆盖，−8 °C 分界。Ceria 单独使用冻海、冰川、积雪和霜岩。现有地块 ID、地形、建筑及已记录矿藏数量沿用旧存档，重新计算的气候可能改变宜居度、风和水资源潜力。测绘保留历史落点坐标，HUD 在当前位置重新采样。

自然色按同一组气候窗口在边界混合，在此之上叠加坡面、裸岩、雪线与海岸。改变调色种子不会修改地形或气候。球壳通过 `SurfaceShadingVersion` 和窗口参数使旧烘焙缓存失效。母星默认近地材质 `/Game/CosmTerrain/M_SurfaceDetail` 为双面材质，叠加 512 m 到 1.5625 cm 的连续三维噪声、土壤、草簇和沙纹。三个尺度的砾石使用带随机形变的椭球切面，模拟岩屑和边缘明暗。块中心按 8192 m 取余后加上块内顶点偏移，得到连续的体固米制坐标。三个分量各分成高低位写入 UV1、UV2 和 UV3，避免随相机或原点抖动。各频率与该周期对齐，像素足迹增大时逐层淡出。细节仅影响外观，不改变碰撞。实验室在统一底色之上使用固定光源预览，需到正式游戏检查近地材质。要对照旧顶点色材质可传 `-CosmNoSurfaceDetail`，自定义材质仍优先。此版本不创建植被实例。

材质资产受 Git LFS 管理，游戏运行和打包都无需 Python。修改材质源后可在项目根目录明确运行以下命令重新生成同名资产。仅本次调用启用 UE Python 插件。请先指定 `UE_5_8_ROOT`。

```powershell
$editor = Join-Path $env:UE_5_8_ROOT 'Engine/Binaries/Win64/UnrealEditor-Cmd.exe'
& $editor (Resolve-Path CosmFoundry.uproject).Path -EnablePlugins=PythonScriptPlugin -run=pythonscript "-script=$((Resolve-Path Scripts/Build/GenerateTerrainDetail.py).Path)" -nop4 -nosound -unattended -nullrhi
```

## 复测

[本轮实测记录](../Verification/PLANET_LAB_2026-12-26.md) 包含抽样方法、回归结果和日志索引。

```powershell
./Scripts/Build/Build.cmd
./Scripts/Test/RunTests.cmd
./Scripts/Test/RunTests.cmd -Game -TestFilter "CosmFoundry.Baseline+CosmFoundry.Flight.LaunchPadCoRotation+CosmFoundry.Flight.VabSitePinAndLaunch+CosmFoundry.Flight.VabFarEntryAndLaunch"
./Scripts/Test/RunTests.cmd -Game -TestFilter CosmFoundry.Flight.Landing
./Scripts/Test/RunTests.cmd -Game -TestFilter "CosmFoundry.Flight.AscentPlanner+CosmFoundry.Flight.PadToDustmoon"
./Scripts/Test/RunTests.cmd -RenderedGame -TestFilter "CosmFoundry.Rendered.Surface+CosmFoundry.Rendered.RotatingTerrain+CosmFoundry.Rendered.ObserverAnchor"
./Scripts/Test/RunGame.ps1 -Scenario planetlab -Wait -ExtraArgs @("-RenderOffscreen", "-ForceRes", "-unattended", "-CosmPlanetLabSmoke")
```

最后一条命令自动切换整球、海洋目标、局部与月面并退出。它在同一次滑杆拖动中检查 55% 粗预览、49% 松手细化和一次撤销。核对 `Saved/Logs/Launch-planetlab-*.log` 中的 `PlanetLab: smoke finished` 和 7 张截图，包括母星的群系视图和 2 km 局部视图。手动对比时固定视点与光照，分别重抽山脉、降低雪线、切换高程和自然外观，确认 A/B 与撤销不会移动视点。
