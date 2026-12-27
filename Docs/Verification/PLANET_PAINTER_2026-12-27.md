# Planet Painter 绘制器与种子拟合验证 · 2026-12-27

环境为 Win64、UE 5.8、CosmFoundryEditor Development；代码基于 `0642997`（PR #6 合并后的 main）继续开发。启动、操作和限制见 [Planet Painter 设计说明](../Design/PLANET_PAINTER.md)。

## 实现摘要

- 新增开发窗口 `-CosmPlanetPainter`（`Scripts/Test/RunPlanetPainter.cmd`），等距圆柱画布 360 × 180：
  - 基础画笔：Land/Ocean（Foundry-1）或 Maria/Highland（Dustmoon）；
  - 起伏画笔（可选）：Mountain（需涂在陆地内）或 Crater（需涂在高地内）；
  - 支持笔刷半径、擦除、撤销/清空/重置、Target / Generated 视图切换、候选列表、起伏候选列表、候选数量与 Search salt。
- 新增纯 C++ 拟合器 `CosmPlanetSeedFit`：
  - 基础地球型：按绘制样本占比确定 `OceanFraction`（Mountain 计入陆地），使用与游戏一致的 16,384 点海平面分位和 `IsFoundationOcean` 快速海陆判断，按 LandSeed → CoastSeed → LandSeed 坐标搜索，分数为平衡准确率，输出前 8 个候选。
  - 基础月球型：基于 `MareField` 在 4096 个方向上按绘制月海占比取阈值并换算 `Maria`（Crater 计入非月海样本），搜索 `CoastSeed`，输出前 8 个候选。
  - 起伏层 `FitPainterRelief`：在选定基础候选上，通过 `UCosmPlanetGeography::InitializeReliefFrom` 复用板块与海平面分位，只替换 Range/Hill/Detail 种子；地球型分离 Mountain（高处）与 Land，月球型分离 Crater（低处）与 Highland，扫描最优海拔阈值并取平衡准确率；地球型搜索 Range → Hill → Range，月球型搜索 Basin → Crater → Pit；输出前 8 个候选。
  - 界面中切换基础候选会为该基础重新拟合起伏种子；后台生成图任务使用配方修订号丢弃过期结果。
  - 输出可直接应用的 v2 配方；保存复用 Planet Lab 预设格式。
- 插件接口：
  - `UCosmPlanetGeography::Initialize/InitializeForPlanet` 增加默认参数 `bSkipClimate`；
  - 新增 `UCosmPlanetGeography::IsFoundationOcean` 与 `InitializeReliefFrom`；
  - `FCosmPlanetRecipe::MareField` 抽为公开方法，`MareWeight` 复用，数学结果不变。
- 自动化测试 `CosmFoundry.PlanetLab.PainterFit` 扩展为覆盖基础与起伏拟合：画布跨经线、地球/月球基础与起伏拟合、分数独立复核、预设往返、确定性、无起伏标记跳过。

## 实测记录

| 检查 | 结果 | 日志（`Saved/Logs/`） |
|---|---|---|
| 编辑器构建 | 成功 | `Build-CosmFoundryEditor-Development-20261227-175756.log` |
| 编辑器全量 | **262/262 通过**，含 `PainterFit`：基础地球 0.6507（129 候选/543 ms）、地球起伏 0.6909（65 候选/34 ms）；基础月球 0.5476（513 候选/25 ms）、月球起伏 0.6907（65 候选/17 ms） | `Tests-20261227-180147.log` |
| 玩法基线全量 | **32/32 通过** | `GameplayTests-20261227-180718.log` |
| 地球 Painter 冒烟（离屏） | 自动涂海陆 + 两处 Mountain，96 候选基础拟合 0.6442、64 候选起伏拟合 0.6333、生成图、保存预设、截图，退出码 0 | `Launch-planetpainter-20261227-180517.log` |
| 月球 Painter 冒烟（离屏） | 自动涂月海/高地 + 两处 Crater，96 候选基础拟合 0.5297、64 候选起伏拟合 0.6118、保存预设、截图，退出码 0 | `Launch-planetpainter-20261227-180638.log` |
| 渲染全量（上一版本记录，本轮未重跑） | 10/11；`SurfaceAudit` 在 `Stock ground uses the procedural material` 断言失败（`active M_SurfaceDetail sections 0 / 1158`），与本次改动无关 | `RenderedGameplayTests-20261227-153036.log`、`RenderedGameplayTests-20261227-153502.log` |

冒烟截图在 `Saved/Screenshots/PlanetLab/`：`Foundry-1-painter-smoke.png`、`Dustmoon-painter-smoke.png`；冒烟预设 `Saved/PlanetLab/Presets/PainterSmoke.json` 为测试产物（当前为最后一次月球冒烟结果，含起伏种子）。

## 复测命令

```powershell
./Scripts/Build/Build.cmd
./Scripts/Test/RunTests.cmd
./Scripts/Test/RunTests.cmd -Game -TestFilter CosmFoundry.Baseline
./Scripts/Test/RunGame.ps1 -Scenario planetpainter -Wait -ExtraArgs @("-RenderOffscreen", "-ForceRes", "-unattended", "-CosmPlanetPainterSmoke")
./Scripts/Test/RunGame.ps1 -Scenario planetpainter -Wait -ExtraArgs @("-RenderOffscreen", "-ForceRes", "-unattended", "-CosmPlanetPainterSmoke", "-CosmLabBody=Dustmoon")
```

## 已知限制

- 只做区域级目标的近似拟合，不保证逐格还原任意绘制；精确山峰/陨石坑位置只能尽量接近。
- 起伏拟合按涂色样本的“海拔分离度”打分，并不指定绝对海拔；未同时涂出两类样本（Land 与 Mountain，或 Highland 与 Crater）时会跳过起伏拟合并提示。
- 占比以已涂样本比例为全球比例假设；局部涂鸦会连带改变推导出的 OceanFraction / Maria。
- 未修改存档格式、缓存的 `CacheKey` 版本或 `Config/CosmSystem.json`；保存的仍是普通 v2 预设。
