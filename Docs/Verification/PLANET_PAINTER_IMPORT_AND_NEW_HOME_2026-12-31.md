# 星球绘制器绘图导入与主星重新生成（2026-12-31）

## 1. 范围与结论

- **Planet Painter 支持绘图导入**：新增 `Import image...`、命令行 `-CosmPainterImport=<路径>` 和单元测试 `CosmFoundry.PlanetLab.PainterImport`；等距圆柱 PNG/JPG/BMP/TGA 按语义颜色分类为 360×180 画布，可直接参与现有种子拟合与预设保存。
- **用当前 v2 生成器重新生成主星 Foundry-1**：把一张外部绘制的等距圆柱目标图导入 Painter，以 1500 基础候选 + 750 起伏候选拟合出新的 Foundation/Coast/Ranges/Hills 种子与海洋占比，写入 `Config/CosmSystem.json`，并用当前生成器重新烘焙 `Foundry_1_hex64_v6.cosmplanet`。新主星海洋占比 66.99%，轨道/局部画面见 `Foundry1_Regenerated_Orbit_20261231.png`。

## 2. 绘图导入

### 2.1 实现

- `Source/CosmFoundry/Private/Lab/CosmPlanetSeedFit.h/.cpp`
  - `ClassifyPainterPixel(const FColor&, ECosmPainterKind)`：单像素分类。
  - `ImportPainterImagePixels(TArrayView64<const FColor>, W, H, Kind, OutTarget, OutError)`：等距圆柱重采样到 360×180（双线性 + Alpha 加权，透明/近黑为未涂色）。
  - `ImportPainterImageFile(Path, Kind, OutTarget, OutError)`：`ImageWrapper` 解码 PNG/JPG/BMP/TGA 并转入上面的导入函数。
- `Source/CosmFoundry/Private/Lab/CosmPlanetPainter.cpp`
  - 左侧新增 `Import image...` 按钮，经 `DesktopPlatform` 原生文件对话框选择图片；导入前压入 Undo，成功后清空旧拟合、刷新画布与统计并显示各类占比。
  - 支持 `-CosmPainterImport=<路径>` 启动即导入；支持 `-CosmPainterSmokeCandidates=<N>` 调整冒烟候选数（默认 96）。
- `Source/CosmFoundry/CosmFoundry.Build.cs`：新增 `ImageWrapper`、`ImageCore`；`DesktopPlatform` 仅在非 Shipping 配置链接。

### 2.2 颜色规则

- 透明（Alpha < 128）或 RGB 最大分量 ≤ 12 → 未涂色。
- Earth：蓝色主导 → Ocean；暖橙/棕或浅中性灰/白 → Mountain；其余不透明颜色 → Land。
- Moon：紫/红/橙 → Crater；深色低饱和或蓝色主导 → Maria；其余不透明颜色 → Highland。

### 2.3 验证

- 单元测试 `CosmFoundry.PlanetLab.PainterImport` 覆盖 Earth/Moon 图例分类、360×180 方向与透明区域、PNG 编解码往返、缺失文件与非法格式错误信息。日志 `Saved/Logs/Tests-painterimport-20261230-234938.log`（`PainterImport + PainterFit + Coverage + StockClimate` 4/4 通过）；最终全量 `Tests-planetary-all-20261231-003304.log` 30/30 通过。
- 渲染冒烟：`Launch-painter-import-20261230-235508.log` —— 导入 720×360 冒烟图（Land 23.7% / Ocean 71.2% / Mountain 2.9% / Unpainted 2.2%），自动拟合 96 候选 + 48 起伏（base 0.6100 / relief 0.6852），保存预设并截图。
- 截图：`Docs/Verification/PlanetPainter_Import_20261231.png`（§3 新主星目标图导入后、拟合 1501 候选时的窗口）：左侧可见 `Import image...` 与导入占比，右侧显示拟合出的 L/C/R/H 种子与候选列表。

## 3. 用当前生成器重新生成主星 Foundry-1

### 3.1 设计目标与拟合

- 新主星目标图：`Docs/Verification/Foundry1_New_Home_Target_20261231.png`（1440×720 等距圆柱；海洋蓝底、绿色大陆与岛屿、橙棕/灰白山脉与雪顶）。导入 Painter 统计：Land 28.1% / Ocean 67.0% / Mountain 4.9% / Unpainted 0.0%。
- 命令：
  ```powershell
  UnrealEditor-Cmd.exe CosmFoundry.uproject -game -windowed -ResX=1600 -ResY=900 -RenderOffscreen -ForceRes -nosplash -NoSound -CosmInfiniteFuel -CosmStream -CosmPlanetPainter -CosmPlanetPainterSmoke -CosmPainterImport=<...>/new-homeworld-target.png -CosmPainterSmokeCandidates=1500 -unattended -abslog=...
  ```
- 拟合结果（`Launch-painter-newhome-20261231-002422.log`）：1500 基础候选 + 750 起伏候选；Base match 68.5%，Relief match 68.1%；保存预设 `Saved/PlanetLab/Presets/PainterSmoke.json`：
  - `landSeed = 555030721`
  - `coastSeed = 934563649`
  - `oceanFraction = 0.67`
  - `rangeSeed = 176303505`
  - `hillSeed = 487766625`
  - 其余参数保持 Foundry-1 原配方（`noiseSeed=20261125`、24 板块、大陆比例 0.44、`detailSeed=0` 继承主种子等）。

### 3.2 写入配置与重新烘焙

- `Config/CosmSystem.json` Foundry-1：`oceanFraction` 0.70 → 0.67；`generation` 增加 `landSeed/coastSeed/rangeSeed/hillSeed`。
- 使用当前 v2 生成器重新烘焙：`CosmHexMap: Foundry-1 saved baked planet asset Foundry_1_hex64_v6.cosmplanet (58.4 MB, 40962 cells, 1390716 verts, 160 ms)`（`Tests-vabres-20261231-002513.log`）。
- 新资产头：magic `0x434F534D`、version 6、bake hash `0xD3E59477`（旧 `0x88AE5D08`）、freq 64、`Foundry-1`、40962 cells、1,390,716 verts、1,950,012 tris、61,190,012 字节。已覆盖 `Content/CosmPlanetAssets/Foundry_1_hex64_v6.cosmplanet`，旧资产备份在 `Saved/PlanetLab/Backups/Foundry_1_hex64_v6.pre-newhome.cosmplanet`。
- 新生态场缓存（CacheKey `413e7472`：`Ecology_413e7472_256x128.ecofield`、`_500x250`、`_192x96`）已写入 `Saved/CosmPlanetAssets/`。

### 3.3 验证结果

| 检查 | 结果 | 日志 |
| --- | --- | --- |
| PainterImport + PainterFit + Coverage + StockClimate + EcologyField + ScreenLod + HabitatSeeds | 7/7 通过 | `Tests-newhome2-20261231-002612.log` |
| `CosmFoundry.Planetary.* + CosmFoundry.PlanetLab.*` | 30/30 通过 | `Tests-planetary-all-20261231-003304.log` |
| `CosmFoundry.Baseline` 游戏基线 | 32/32 通过 | `GameplayTests-newhome2-20261231-002714.log` |
| `-CosmPlanetLabSmoke`（PBR 渲染） | 通过，7 张截图更新 | `Launch-planetlab-20261231-002859.log` |
| `CosmFoundry.Rendered.VegetationLod`（新主星） | 通过：28 m 可见 1683、700 m 1308、2400 m 289，批次 18 | `RenderedVegLod-newhome-20261231-003017.log` |

- Coverage：新 Foundry-1 海洋 `66.986%`（与 `oceanFraction=0.67` 相差 <1%），海拔 `-3236.6..8461.5 m`，最大坡度 `20.5°`，`Launch candidates 100`。
- Planet Lab 新主星截图：`Docs/Verification/Foundry1_Regenerated_Orbit_20261231.png`（Ocean 66.99%，Relief -3237..+8461 m，Forest 23.7%，Wetland 9.0%）。
- `Config/CosmSystem.json` 新主星的 `sunlit equator` 基地：`0.0000 N -174.0001 E`，高度 1267 m（海平面 1200 m），位于可建造的 38 km 分区内；`VabLaunchPartsReservation` 与整个 Baseline 均通过。
- 备注：迭代中曾出现一条布局（ocean 0.69）的向阳赤道基地落在不可建造分区，测试回退到固定 `Equator` 站点时暴露了 VAB 内切换站点后 `VabSiteBodyFixedM/Rot` 未刷新的旧问题（`FinishLaunch` 仍按进入 VAB 时的站点解析分区）。最终主星布局让向阳赤道基地可直接建造，未修改并行会话正在改动的 VAB 代码；该站点切换问题建议由 VAB 负责方单独修复。
- 备注：C: 镜像原先的 `CosmPqsChunkPlacementTest.cpp` 落后于 E:，同步 E: 当前文件后 `ChunkPlacementWhilePlanetMoves` 通过（见全量 30/30 日志）。

## 4. 后续

- 导入目前只做语义颜色分类；后续可增加“灰度 = 地形高度/山脉强度”的灰度高度图模式，以及导入预设/导出模板图。
- 新主星可按需在 Planet Lab 中继续微调可选 Climate/Hydrology 参数（风强、蒸发、雨影、湿地、河流、湖泊）后另存预设。
- 旧存档中的母星地表位置会随新主星布局变化，与 Planet Lab `Apply to game` 的既有提示一致；如需保留旧存档地表，可在读档时沿用旧种子。
