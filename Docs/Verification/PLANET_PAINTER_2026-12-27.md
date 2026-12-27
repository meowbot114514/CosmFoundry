# Planet Painter 绘制器与种子拟合验证 · 2026-12-27

环境为 Win64、UE 5.8、CosmFoundryEditor Development；代码基于 `0642997`（PR #6 合并后的 main）。启动、操作和限制见 [Planet Painter 设计说明](../Design/PLANET_PAINTER.md)。

## 实现摘要

- 新增开发窗口 `-CosmPlanetPainter`（`Scripts/Test/RunPlanetPainter.cmd`），等距圆柱画布 360 × 180，可涂 Land/Ocean（Foundry-1）或 Maria/Highland（Dustmoon），支持笔刷半径、擦除、撤销/清空/重置、看图切换。
- 新增纯 C++ 拟合器 `CosmPlanetSeedFit`：
  - 地球型：按绘制样本占比确定 `OceanFraction`，使用与游戏一致的 16,384 点海平面分位和 `IsFoundationOcean` 快速海陆判断，按 LandSeed → CoastSeed → LandSeed 坐标搜索，分数为平衡准确率，输出前 8 个候选。
  - 月球型：基于 `MareField` 在 4096 个方向上按绘制月海占比取阈值并换算 `Maria`，搜索 `CoastSeed`，输出前 8 个候选。
  - 输出可直接应用的 v2 配方；保存复用 Planet Lab 预设格式。
- 拟合适配接口：
  - `UCosmPlanetGeography::Initialize/InitializeForPlanet` 增加默认参数 `bSkipClimate`；
  - 新增 `UCosmPlanetGeography::IsFoundationOcean`；
  - `FCosmPlanetRecipe::MareField` 抽为公开方法，`MareWeight` 复用，数学结果不变。
- 新增自动化测试 `CosmFoundry.PlanetLab.PainterFit`，覆盖画布跨经线、地球/月球拟合有效性、分数独立复核、预设读写往返、确定性。

## 实测记录

| 检查 | 结果 | 日志（`Saved/Logs/`） |
|---|---|---|
| 编辑器构建 | 成功 | `Build-CosmFoundryEditor-Development-20261227-152525.log` |
| Planet Lab/Planet Lab 定向测试 | **6/6 通过**，含 `PainterFit`：地球 129 候选/1024 采样，平衡分数 0.6507、原始准确率 0.7773、501 ms；月球 513 候选/1024 采样，平衡分数 0.5476、原始准确率 0.7012、24 ms | `Tests-20261227-152610.log` |
| 编辑器全量 | **262/262 通过** | `Tests-20261227-152658.log` |
| 玩法基线全量 | **32/32 通过** | `GameplayTests-20261227-152801.log` |
| 地球 Painter 冒烟（离屏） | 自动涂色、96 候选拟合（平衡分数 0.7141）、生成图、保存 `PainterSmoke.json`、截图，进程退出码 0 | `Launch-planetpainter-20261227-152609.log` |
| 月球 Painter 冒烟（离屏） | 自动涂色、96 候选拟合（平衡分数 0.5446）、保存预设、截图，进程退出码 0 | `Launch-planetpainter-20261227-153649.log` |
| 渲染全量 | 10/11；`SurfaceAudit` 在 `Stock ground uses the procedural material` 断言失败（`active M_SurfaceDetail sections 0 / 1158`），单独重跑仍失败。该检查只涉及地表材质，未涉及本次新增/修改的文件，属既有环境/材质状态问题，本次未处理 | `RenderedGameplayTests-20261227-153036.log`、`RenderedGameplayTests-20261227-153502.log` |

冒烟截图在 `Saved/Screenshots/PlanetLab/`：`Foundry-1-painter-smoke.png`、`Dustmoon-painter-smoke.png`；冒烟预设 `Saved/PlanetLab/Presets/PainterSmoke.json` 为测试产物。

## 复测命令

```powershell
./Scripts/Build/Build.cmd
./Scripts/Test/RunTests.cmd -TestFilter "CosmFoundry.PlanetLab"
./Scripts/Test/RunTests.cmd
./Scripts/Test/RunTests.cmd -Game -TestFilter CosmFoundry.Baseline
./Scripts/Test/RunGame.ps1 -Scenario planetpainter -Wait -ExtraArgs @("-RenderOffscreen", "-ForceRes", "-unattended", "-CosmPlanetPainterSmoke")
./Scripts/Test/RunGame.ps1 -Scenario planetpainter -Wait -ExtraArgs @("-RenderOffscreen", "-ForceRes", "-unattended", "-CosmPlanetPainterSmoke", "-CosmLabBody=Dustmoon")
```

## 已知限制

- 只做宏观低频目标的近似拟合，不保证逐格还原任意绘制。
- 当前只有海陆 / 月海两层画笔，山脉与陨石坑绘制尚未实现。
- 占比以已涂样本比例为全球比例假设；局部涂鸦会连带改变推导出的 OceanFraction / Maria。
- 未修改存档格式、缓存的 `CacheKey` 版本或 `Config/CosmSystem.json`；保存的仍是普通 v2 预设。
