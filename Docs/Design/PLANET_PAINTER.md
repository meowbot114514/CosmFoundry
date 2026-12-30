# Planet Painter（星球绘制器与种子拟合）

## 目标与边界

Planet Painter 是开发版工具，用来在等距圆柱画布上涂出目标海陆/月海布局，并可选涂出山脉/陨石坑目标，然后搜索最接近该布局的 v2 生成种子，输出可直接在 Planet Lab 加载的普通预设。

- 不修改运行时、存档格式或 `Config/CosmSystem.json`；产物写入 `Saved/PlanetLab/Presets/<name>.json`。
- 只做“绘制 → 种子拟合”：搜索目标是对绘制目标做近似匹配，不保证逐格还原。
- 支持两层画笔：
  - 基础层：地球型 Land/Ocean、月球型 Maria/Highland；
  - 起伏层（可选）：地球型 Mountain（陆地内高起伏）、月球型 Crater（高地内的撞击洼地）。
- 支持从外部等距圆柱绘图导入（PNG/JPG/BMP/TGA）并按语义颜色分类为目标画布。
- 仅开发版通过 `-CosmPlanetPainter` 进入，Shipping 不提供入口。

## 启动

在项目根目录先构建一次：

```powershell
./Scripts/Build/Build.cmd
./Scripts/Test/RunPlanetPainter.cmd
```

常用变体：

```powershell
# 直接打开 Dustmoon
./Scripts/Test/RunGame.ps1 -Scenario planetpainter -ExtraArgs @("-CosmLabBody=Dustmoon")

# 离屏冒烟（自动涂色、拟合、保存预设、截图并退出）
./Scripts/Test/RunGame.ps1 -Scenario planetpainter -Wait -ExtraArgs @("-RenderOffscreen", "-ForceRes", "-unattended", "-CosmPlanetPainterSmoke")
```

## 操作

1. 顶部选择 `Foundry-1` 或 `Dustmoon`。
2. 左侧选画笔（Foundry-1：`Land` / `Ocean` / 可选 `Mountain`；Dustmoon：`Maria` / `Highland` / 可选 `Crater`），可调笔刷半径（角度，1–90°），`Erase` 擦回未涂色；左键在画布上拖动绘制。画 Mountain/Crater 时请在对应的陆地/高地区域内涂，并保留一圈未标成该类的 Land/Highland。
3. 右侧设置 `Candidates`（候选种子数，64–5000，默认 1500）与 `Search salt`（0 表示由画布内容派生确定性搜索种子；填其它值可重开一批候选）。起伏拟合使用该数量的一半作为候选数（下限 64）。
4. 点击顶部 `Fit seed`。搜索在后台线程运行，状态栏显示基础拟合、起伏拟合的进度与耗时。若画了 Mountain/Crater 且两类样本足够，会自动在基础候选选定后继续拟合起伏种子。
5. 在右侧 `CANDIDATES` 点选基础候选，`RELIEF CANDIDATES` 点选起伏候选，`Generated` 可查看当前组合生成的等距圆柱预览图（含地形、海陆、雪线、月海与调色结果，叠加 `FCosmPlanetEcologyField` 驱动的植被/河岸色与按地形法线的方向性山体阴影，显示山脉/环形山高低起伏与植被分布）；`Target` 切回画布继续修改。调整基础候选会为该基础重新拟合起伏种子。
6. 满意后填 `LOCAL PRESET` 名称并点 `Save`（或顶部 `Save preset`），生成 `Saved/PlanetLab/Presets/<name>.json`，在 Planet Lab 的 `Load` 里载入即可。

快捷键：画布聚焦时 `Ctrl+Z` 撤销上一笔，`Ctrl+S` 保存预设；`Undo` 最多保留 24 步。

## 绘图导入

点击左侧 `Import image...` 选择一张 2:1 等距圆柱图（左 = -180°、右 = +180°，上 = +90°、下 = -90°；任意分辨率，程序双线性缩放并做 Alpha 加权到 360×180 画布）。也可用命令行 `-CosmPainterImport=<路径>` 启动时直接载入；`-CosmPainterSmokeCandidates=<N>` 可调大冒烟测试的候选种子数（默认 96）。

分类规则（先按 Alpha 加权；`Alpha < 128` 或 RGB 最大分量 ≤ 12 视为未涂色，透明/黑色可留白）：

- **Foundry-1（Earth）**：
  - 蓝色主导（`B > R`、`B > G` 且 `B - max(R,G) >= 24`）→ `Ocean`（2）；
  - 暖橙/棕（`R*4 >= G*5` 且 `R - B >= 60`）或浅中性灰/白（`max-min <= 28` 且 `max >= 140`）→ `Mountain`（3）；
  - 其他不透明颜色（绿、黄、tan 等）→ `Land`（1）。
- **Dustmoon（Moon）**：
  - 紫/红/橙（`R >= G + 20` 且 `B >= G + 8` 或 `R >= B + 20`）→ `Crater`（3）；
  - 深色低饱和或蓝色主导（`max <= 96` 且 `max-min <= 40`，或 `B > G` 且 `B > R`）→ `Maria`（1）；
  - 其他不透明颜色 → `Highland`（2）。

导入会替换当前画布（先压入 Undo，可回退到导入前）并清空旧拟合结果；随后和手绘一样点 `Fit seed`、选择候选并保存预设。状态栏显示导入后的各类占比。

## 拟合规则

### 地球型（Foundry-1）

- 画布 360 × 180 等距圆柱网格：`0` 未涂色、`1` Land、`2` Ocean、`3` Mountain（同时视为陆地）。
- 用 4096 个 Fibonacci 等面积方向对画布取样，只对已涂色样本计分；未涂色区域忽略。
- 绘制中的 Ocean 样本占比（Mountain 计入陆地）四舍五入到 1% 后设为 `OceanFraction`（钳制 5%–95%）。
- 使用与游戏完全相同的 16,384 点海平面分位构建 `UCosmPlanetGeography`，通过 `IsFoundationOcean` 快速判断海陆（跳过气候网格，不影响结果）；陆地评分样本包含 Land 和 Mountain。
- 候选搜索为坐标搜索：先固定 Coast 扫 `LandSeed`（约 40% 候选），再固定 Land 扫 `CoastSeed`（约 35%），最后用最佳 Coast 再精炼 `LandSeed`（剩余约 25%）；基线候选（当前有效种子）也参与比较。
- 分数为平衡准确率：`0.5 × (陆地命中率 + 海洋命中率)`；同时记录原始准确率。
- 其它参数（板块数、大陆比例、山脉、丘陵等）沿用当前草稿/配置，不在基础层搜索范围内。
- 同画布 + 相同 `Candidates` / `Search salt` 结果完全确定；候选按平衡分数、原始准确率排序去重，保留前 8 个。

### 月球型（Dustmoon）

- 画布标签 `1 = Maria`、`2 = Highland`、`3 = Crater`（归入非月海样本），未涂色忽略。
- 对每个 `CoastSeed` 候选，用 `FCosmPlanetRecipe::MareField` 在 4096 个方向计算月海原始低频场（即 `MareWeight` 平滑阈值带之前的值）。
- 按已涂样本中的 Maria 占比（Maria / 全部已涂样本）取该场分位数作为阈值 `T`，换算并四舍五入到 0.01：`Maria = clamp((1.18 - T) / 2.36, 0, 1)`；随后以该 `Maria` 对应的阈值按 `Field >= 1.18 - 2.36 × Maria` 判月海，计算平衡准确率。
- 只搜索 `CoastSeed`，同时得到匹配的 `Maria` 参数；`LandSeed` 沿用当前草稿。基线候选也参与比较，取前 8 个。

### 起伏层（Mountain / Crater）

- 在选定的基础候选（`LandSeed`+`CoastSeed`+`OceanFraction` 或 `CoastSeed`+`Maria`）上运行 `FitPainterRelief`，候选数为 `max(64, Candidates / 2)`。
- 样本与评分：
  - 地球型：正样本 `3 = Mountain`，负样本 `1 = Land`，按生成海拔从高到低扫描阈值，使正样本更高；忽略 Ocean。
  - 月球型：正样本 `3 = Crater`，负样本 `2 = Highland`，按生成海拔从低到高扫描阈值，使正样本更低；忽略 Maria。
  - 按“选定最优海拔阈值后的平衡准确率”打分并同时记录原始准确率；两类样本都至少需要 16 个，否则跳过/提示。
- 种子搜索：复用基础阶段的 `Plates` 与 16,384 点海平面分位（`UCosmPlanetGeography::InitializeReliefFrom`），不重建板块与海平面；先算基线，再按坐标搜索：
  - 地球型：`RangeSeed`（50%）→ `HillSeed`（30%）→ 用最佳 Hill 再精炼 `RangeSeed`（20%）；`DetailSeed` 保持不变。
  - 月球型：`RangeSeed` 盆地（50%）→ `HillSeed` 中型坑（30%）→ `DetailSeed` 小坑（20%）。
- 每个基础候选独立拟合起伏；在界面中切换基础候选会为该基础重新拟合，`Search salt` 同样控制搜索序列。

### 应用候选

`ApplyPainterCandidate` / `ApplyPainterRelief` 在草稿副本上只改拟合字段：

- 基础地球型：`Kind = Earth`、`LandSeed`、`CoastSeed`、`OceanFraction`。
- 基础月球型：`Kind = Moon`、`CoastSeed`、`Maria`。
- 起伏地球型：`RangeSeed`、`HillSeed`。
- 起伏月球型：`RangeSeed`、`HillSeed`、`DetailSeed`。

保存预设复用 `FCosmPlanetLabDocument::SavePreset`，格式与 Planet Lab 完全一致。

## 代码与接口

- `Source/CosmFoundry/Private/Lab/CosmPlanetSeedFit.h/.cpp`：纯拟合逻辑、目标画布数据结构与绘图导入（`FitPainterSeeds` 基础层、`FitPainterRelief` 起伏层；`ClassifyPainterPixel` 像素分类、`ImportPainterImagePixels` 等距圆柱重采样、`ImportPainterImageFile` 用 ImageWrapper 解码 PNG/JPG/BMP/TGA），无 UI 依赖，可后台线程调用（`UCosmPlanetGeography` 与 `Foundation` 由调用方在游戏线程预创建）。
- `Source/CosmFoundry/Private/Lab/CosmPlanetPainter.h/.cpp`：Slate 绘制窗口、纹理画布、`Import image...` 文件对话框（DesktopPlatform）、`-CosmPainterImport=` 启动导入、基础/起伏后台搜索任务、生成图、预设保存与冒烟模式。
- `Source/CosmFoundry/CosmFoundry.Build.cs`：新增 `ImageWrapper`、`ImageCore` 依赖；`DesktopPlatform` 仅在非 Shipping 配置链接（Painter 源码本身在 `!UE_BUILD_SHIPPING` 下）。
- `Plugins/CosmPlanetary/.../CosmPlanetGeography.h/.cpp`：`Initialize` / `InitializeForPlanet` 新增默认参数 `bSkipClimate`；新增 `IsFoundationOcean` 快速海陆判断与 `InitializeReliefFrom`（复用板块/海平面分位只替换起伏种子），不改变原有调用行为。
- `Plugins/CosmPlanetary/.../CosmPlanetRecipe.h/.cpp`：抽出公开的 `MareField`，`MareWeight` 改为复用它，结果不变。
- `CosmFoundryGameMode.cpp`：新增 `-CosmPlanetPainter` 分流，与 `-CosmPlanetLab` 相同，不创建游戏世界和 HUD。
- `Scripts/Test/RunPlanetPainter.cmd`、`Scripts/Test/RunGame.ps1`：新增 `planetpainter` 场景。
- `Source/CosmFoundry/Private/Tests/CosmPlanetPainterTests.cpp`：自动化测试 `CosmFoundry.PlanetLab.PainterFit`（画布跨经线、基础与起伏拟合有效性、分数复核、预设往返、确定性、无起伏标记时跳过）。

## 已知限制

- 纯种子搜索只能近似宏观/区域布局：小块精确轮廓、单个小岛、精确山峰或陨石坑位置无法保证命中；分数会如实反映匹配度。
- 地球型固定其它生成参数，只搜索 Foundation/Coast 种子、海洋占比以及 Range/Hill 种子；需要“多山”等整体风格时先在草稿里调参数。
- 起伏拟合是按涂色区域海拔分离度（平衡准确率）择优；没有涂出陆地和 Mountain 两种样本，或 Highland 和 Crater 两种样本时会跳过并给出提示。
- 月球型 `MareField` 是低频分形，任意小范围月海涂鸦的匹配度有限；涂大区域或按全球比例绘制效果更好。
- 已涂样本占比被当作全球占比使用；只涂局部且样本比例偏离全球比例时，得到的海洋占比/月海占比会随之偏移。
- 生成预览使用完整地理和气候（非快速网格）及 360×180 等距圆柱采样，仅作外观参考；最终外观以 Planet Lab/游戏内实际球壳和地形为准。
- 画布纹理更新走 `BulkData + UpdateResource()`；在每帧有修改时刷新一次纹理。
- 绘图导入只做语义颜色分类（海/陆/山/坑），不会把灰度直接当作高程；细线、小岛和渐变边缘会被 360×180 目标网格与 Alpha 阈值简化。
- 绘图导入的分辨率不限于 360×180（如 1440×720），但最终仍以 360×180 画布参与拟合；非 2:1 图片会被拉伸到等距圆柱坐标。
