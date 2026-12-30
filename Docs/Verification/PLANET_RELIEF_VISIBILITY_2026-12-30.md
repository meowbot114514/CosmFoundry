# 星球生成器高低差可见性排查与修复（2026-12-30）

## 1. 现象与结论

生成器生成出来的星球在轨道视角下只看到地表颜色差异，几何轮廓和光照几乎没有高低起伏。排查确认**高度数据本身没有问题**：

- `UCosmPlanetGeography::GetElevationMeters` 对 Foundry-1 的全球高程范围为
  `-3212.2 .. +8505.2 m`，Dustmoon 为 `-3428.5 .. +2989.1 m`；
- 游戏内 PQS 网格、Planet Lab 的 24 km / 2 km 局部视口、`CosmFoundry.PlanetLab.Coverage`
  与 `CosmFoundry.Planetary.PqsShellAltitudeHandoff` 都使用同一份高度采样器。

真正让"只有颜色差"的原因有三处，分别位于轨道外壳、Planet Lab 整球预览和 Planet Painter 生成图：

### 1.1 轨道外壳把高度压平了（主要 bug）

`UCosmPlanetShellComponent::BuildShell` 原来对每个顶点分别计算：

```cpp
ShellRadiusM = RadiusM + HeightM - ShellInsetMeters;
if (bHasAtmosphere)
{
    ShellRadiusM = FMath::Max(ShellRadiusM, RadiusM + 50.0);
}
```

- 非母星 / 粗网格天体 `ShellInsetMeters = 30000 m`。对任何带大气的天体，所有地形高度
  都小于 30 km，减去 inset 后低于基准球，再被**逐顶点**钳到 `RadiusM + 50`，整个外壳
  变成半径完全相同的球，只有顶点颜色不同。
- 母星 Foundry-1 虽然把 inset 降到 1500 m，但海面高度为 1200 m，且大量低地陆面
  高于海面不到 350 m（绝对高度不足 1550 m），仍然全部被钳到 `RadiusM + 50`，
  海面和低地被压成同一个球面，山脉坡度信息也被破坏。
- 逐顶点钳制还会破坏法线：网格位置被压平后，从轨道看只有颜色/材质变化，
  没有真实的高低差与山体明暗。

**修复**：改为**统一径向偏移**，不再逐顶点钳制。

```cpp
double UCosmPlanetShellComponent::ComputeShellOffsetMeters(
    double MinRenderedHeightM, bool bHasAtmosphere, double InsetMeters)
{
    const double DesiredInset = -FMath::Max(InsetMeters, 0.0);
    if (!bHasAtmosphere || !FMath::IsFinite(MinRenderedHeightM))
        return DesiredInset;
    return FMath::Max(DesiredInset, 50.0 - MinRenderedHeightM);
}
```

- 顶点半径统一为 `RadiusM + HeightM + ShellOffset`，所有相对高度完整保留；
- 大气天体的最低顶点恰好落在 `RadiusM + 50 m`，不会掉进 SkyAtmosphere 地下；
- 例：Foundry-1 最低渲染高度 1200 m（海面），offset = -1150 m，海面位于
  `RadiusM + 50 m`，8000 m 山峰仍比海面高 8000 m；
- 粗网格大气天体（如 Ceria）offset 取 `+50 m`，不再整球被压平；
- 无大气天体保持均匀 `-ShellInsetMeters` 偏移，同样保留相对起伏；
- `PrepareScreenLods` 改用实际生效的 `AppliedInsetMeters` 重建 shader 用的真实天体坐标。

### 1.2 Planet Lab 整球预览的 1:1 比例让起伏只有 1–2 px

`FCosmPlanetPreview::Generate` 的整球网格原来使用：

```cpp
Vertices[I] = D * (1000.0 * (1.0 + TopM / Radius));
```

Foundry-1 半径 2,000,000 m，最大高差约 11.7 km，只占半径 0.58%；在半径 1000 的
预览球上只有约 6 个单位、屏幕上约 1–2 px，轮廓和局部 24 km 视角以外的整球
看起来就是"只有颜色"。

**修复**：

- `FCosmPlanetPreview` 新增 `ReliefExaggeration`，只作用于预览网格，所有分析、
  探针读数和实际数据保持 1:1；
- 有海洋天体保持海面基准不变，仅夸张海面以上陆地起伏；无海洋天体的基准偏移
  随高度同步缩放；
- `SCosmPlanetLab` 右侧新增 **ORBIT RELIEF**：`x1 / x4 / x8 / x16`，默认 `x8`，
  仅影响 Orbit 整球；24 km / 2 km 局部视口保持 1:1 真实比例；
- 复用预览缓存（调色板修改走 recolor）时会检查 `ReliefExaggeration` 是否变化，
  避免切换夸张倍率后错误复用旧顶点。

### 1.3 Planet Painter 的 Generated 预览没有山体阴影

`FGeneratedMapJob::Generate` 只用高度决定地表颜色（HeightColors / 群系），
虽然计算了坡度，但没有方向性明暗，山系/环形山的高低差在等距圆柱图上只表现为
色带变化。

**修复**：在 Generated 预览中按 `CosmPlanetVisual::TerrainNormal` 与固定方向光源
叠加方向性山体阴影（水域保持平坦），陆地颜色乘以 `0.55..1.32` 的温和明暗，
让起伏种子和高度差在生成图里直接可见；不改变任何拟合评分或保存数据。

## 2. 修改文件

- `Plugins/CosmPlanetary/Source/CosmPlanetary/Public/CosmPlanetShellComponent.h`
- `Plugins/CosmPlanetary/Source/CosmPlanetary/Private/CosmPlanetShellComponent.cpp`
- `Source/CosmFoundry/Private/Lab/CosmPlanetPreview.h`
- `Source/CosmFoundry/Private/Lab/CosmPlanetPreview.cpp`
- `Source/CosmFoundry/Private/Lab/CosmPlanetLab.cpp`
- `Source/CosmFoundry/Private/Lab/CosmPlanetPainter.cpp`
- `Plugins/CosmPlanetary/Source/CosmPlanetary/Private/Tests/CosmPqsShellTransitionTest.cpp`
- `Source/CosmFoundry/Private/Tests/CosmPlanetLabTests.cpp`
- `Docs/Design/PLANET_LAB.md`
- `Docs/Design/PLANET_PAINTER.md`

## 3. 验证

构建在 C: 镜像 `C:\Users\meowb\AppData\Local\Temp\opencode\cf` 完成：

- `CosmFoundryEditor Win64 Development` 构建成功：
  `Saved/Logs/Build-planetgen-20261230-190156.log`。

### 自动化测试

| 测试 | 结果 | 日志 |
|---|---|---|
| `CosmFoundry.Planetary.ShellReliefPreserved`（新增） | 通过：Foundry-1 offset=-1150、海面=datum+50、8000 m 起伏保持；粗网格大气 offset=+50；无大气保持 -30000 | `Saved/Logs/Tests-planetgen-20261230-190532.log` |
| `CosmFoundry.Planetary.PqsShellAltitudeHandoff`、`ScreenLod` | 2/2 通过 | 同上 |
| `CosmFoundry.PlanetLab.Coverage` | 通过（新增断言：整球 x8 夸张重建网格且垂直跨度 >4x 原始预览；调色板仍复用网格；Foundry-1 高程 -3212.2..8505.2 m、Dustmoon -3428.5..2989.1 m） | 同上 |
| `CosmFoundry.PlanetLab.Document`、`PainterFit`、`LayerIsolation`、`ImpactRelief` | 4/4 通过 | `Saved/Logs/Tests-planetlab2-20261230-190844.log` |
| `CosmFoundry.Rendered.SurfaceHandoff` | 通过（渲染世界初始化与 PQS/shell 交接） | `Saved/Logs/RenderedGameplayTests-planetgen-20261230-190712.log` |

`CosmFoundry.Rendered.SurfaceAudit` 在当前镜像中报告 `Complete 7x7 footprint` 为 33/49
（14 s 等待窗口内部分 PQS 邻块与碰撞尚未就绪），连续复跑结果相同；该测试只读取 PQS
四叉树与解析地形，不读取轨道外壳或 Planet Lab 预览，与本次外壳/预览高度修复没有数据
通路，记录为当前镜像的待跟进项。

### 实机冒烟截图

- Planet Lab：`-CosmPlanetLabSmoke` 通过，重新生成
  `Saved/Screenshots/PlanetLab/Foundry-1-orbit.png`（默认 x8 整球可见地形起伏与轮廓）
  和 `Dustmoon-orbit.png`（明显环形山几何起伏）；
- Planet Painter：`-CosmPlanetPainterSmoke` 通过，重新生成
  `Foundry-1-painter-smoke.png`（Generated 预览带地形阴影）。
