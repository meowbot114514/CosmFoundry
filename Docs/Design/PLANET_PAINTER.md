# Planet Painter（星球绘制器与种子拟合）

## 目标与边界

Planet Painter 是开发版工具，用来在等距圆柱画布上涂出目标海陆（地球型）或月海（月球型）布局，然后搜索最接近该布局的 v2 生成种子，输出可直接在 Planet Lab 加载的普通预设。

- 不修改运行时、存档格式或 `Config/CosmSystem.json`；产物写入 `Saved/PlanetLab/Presets/<name>.json`。
- 只做“绘制 → 种子拟合”：搜索目标是对绘制目标的高频掩码做近似匹配，不保证逐格还原。
- 当前支持地球型 Land/Ocean、月球型 Maria/Highland 两层粗粒度目标；山脉/陨石坑目标画笔尚未实现。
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
2. 左侧选画笔（Foundry-1：`Land` / `Ocean`；Dustmoon：`Maria` / `Highland`），可调笔刷半径（角度，1–90°），`Erase` 擦回未涂色；左键在画布上拖动绘制。
3. 右侧设置 `Candidates`（候选种子数，64–5000，默认 1500）与 `Search salt`（0 表示由画布内容派生确定性搜索种子；填其它值可重开一批候选）。
4. 点击顶部 `Fit seed`。搜索在后台线程运行，状态栏显示进度与耗时。
5. 在右侧 `CANDIDATES` 中点选候选，`Generated` 可查看该种子生成的等距圆柱预览图（含地形、海陆、雪线、月海与调色结果）；`Target` 切回画布继续修改。
6. 满意后填 `LOCAL PRESET` 名称并点 `Save`（或顶部 `Save preset`），生成 `Saved/PlanetLab/Presets/<name>.json`，在 Planet Lab 的 `Load` 里载入即可。

快捷键：画布聚焦时 `Ctrl+Z` 撤销上一笔，`Ctrl+S` 保存预设；`Undo` 最多保留 24 步。

## 拟合规则

### 地球型（Foundry-1）

- 画布 360 × 180 等距圆柱网格：`0` 未涂色、`1` Land、`2` Ocean。
- 用 4096 个 Fibonacci 等面积方向对画布取样，只对已涂色样本计分；未涂色区域忽略。
- 绘制中的 Ocean 样本占比四舍五入到 1% 后设为 `OceanFraction`（钳制 5%–95%）。
- 使用与游戏完全相同的 16,384 点海平面分位构建 `UCosmPlanetGeography`，通过 `IsFoundationOcean` 快速判断海陆（跳过气候网格，不影响结果）。
- 候选搜索为坐标搜索：先固定 Coast 扫 `LandSeed`（约 40% 候选），再固定 Land 扫 `CoastSeed`（约 35%），最后用最佳 Coast 再精炼 `LandSeed`（剩余约 25%）；基线候选（当前有效种子）也参与比较。
- 分数为平衡准确率：`0.5 × (陆地命中率 + 海洋命中率)`；同时记录原始准确率。
- 其它参数（板块数、大陆比例、山脉、丘陵等）沿用当前草稿/配置，不在本轮搜索范围内。
- 同画布 + 相同 `Candidates` / `Search salt` 结果完全确定；候选按平衡分数、原始准确率排序去重，保留前 8 个。

### 月球型（Dustmoon）

- 画布标签 `1 = Maria`、`2 = Highland`，未涂色忽略。
- 对每个 `CoastSeed` 候选，用 `FCosmPlanetRecipe::MareField` 在 4096 个方向计算月海原始低频场（即 `MareWeight` 平滑阈值带之前的值）。
- 按已涂样本中的 Maria 占比取该场分位数作为阈值 `T`，换算并四舍五入到 0.01：`Maria = clamp((1.18 - T) / 2.36, 0, 1)`；随后以该 `Maria` 对应的阈值按 `Field >= 1.18 - 2.36 × Maria` 判月海，计算平衡准确率。
- 只搜索 `CoastSeed`，同时得到匹配的 `Maria` 参数；`LandSeed`/`RangeSeed`/`HillSeed`/`DetailSeed` 沿用当前草稿。基线候选也参与比较，取前 8 个。

### 应用候选

`ApplyPainterCandidate` 在草稿副本上只改拟合字段：

- 地球型：`Kind = Earth`、`LandSeed`、`CoastSeed`、`OceanFraction`。
- 月球型：`Kind = Moon`、`CoastSeed`、`Maria`。

保存预设复用 `FCosmPlanetLabDocument::SavePreset`，格式与 Planet Lab 完全一致。

## 代码与接口

- `Source/CosmFoundry/Private/Lab/CosmPlanetSeedFit.h/.cpp`：纯拟合逻辑与目标画布数据结构，无 UI 依赖，可后台线程调用（工作用 `UCosmPlanetGeography` 由调用方在游戏线程预创建）。
- `Source/CosmFoundry/Private/Lab/CosmPlanetPainter.h/.cpp`：Slate 绘制窗口、纹理画布、后台搜索任务、生成图、预设保存与冒烟模式。
- `Plugins/CosmPlanetary/.../CosmPlanetGeography.h/.cpp`：`Initialize` / `InitializeForPlanet` 新增默认参数 `bSkipClimate`；新增 `IsFoundationOcean` 快速海陆判断，不改变原有调用行为。
- `Plugins/CosmPlanetary/.../CosmPlanetRecipe.h/.cpp`：抽出公开的 `MareField`，`MareWeight` 改为复用它，结果不变。
- `CosmFoundryGameMode.cpp`：新增 `-CosmPlanetPainter` 分流，与 `-CosmPlanetLab` 相同，不创建游戏世界和 HUD。
- `Scripts/Test/RunPlanetPainter.cmd`、`Scripts/Test/RunGame.ps1`：新增 `planetpainter` 场景。
- `Source/CosmFoundry/Private/Tests/CosmPlanetPainterTests.cpp`：自动化测试 `CosmFoundry.PlanetLab.PainterFit`（画布跨经线、拟合有效性、分数复核、预设往返、确定性）。

## 已知限制

- 纯种子搜索只能近似宏观低频布局：小块精确轮廓、单个小岛、精确山峰或陨石坑位置无法保证命中；分数会如实反映匹配度。
- 地球型目前固定其它生成参数，只搜索 Foundation/Coast 种子与海洋占比；需要“多山”等风格时先在草稿里调参数或后续扩展画笔层。
- 月球型 `MareField` 是低频分形，任意小范围月海涂鸦的匹配度有限；涂大区域或按全球比例绘制效果更好。
- 已涂样本占比被当作全球占比使用；只涂局部且样本比例偏离全球比例时，得到的海洋占比/月海占比会随之偏移。
- 生成预览使用完整地理和气候（非快速网格）及 360×180 等距圆柱采样，仅作外观参考；最终外观以 Planet Lab/游戏内实际球壳和地形为准。
- 画布纹理更新走 `BulkData + UpdateResource()`；在每帧有修改时刷新一次纹理。
