# 07 · Flight & Control — 测试用例

> 当前：0 项专属自动化；自动转移 smoke 覆盖部分入口

## 1. 自动化

| ID | 测试 | 覆盖 | 状态 |
|---|---|---|---|
| FLT-A01 | `CosmFoundry.Flight.SasModes` | 12 模式目标方向/收敛 | TODO |
| FLT-A02 | `CosmFoundry.Flight.InputSuppression` | 面板/地图/EVA 输入不穿透 | TODO |
| FLT-A03 | `CosmFoundry.Flight.CameraGroundClamp` | 地面相机不穿山 | TODO |
| FLT-A04 | `CosmFoundry.Flight.MapRestoreState` | 地图开关恢复 pawn/姿态/时间 | TODO |
| FLT-A05 | `CosmFoundry.Flight.ThrottleCut` | 油门轴/切断/虚拟输入 | TODO |
| FLT-A06 | `CosmFoundry.Flight.NodeEntry` | K/6/7/节点阶段入口 | TODO |
| FLT-A07 | `CosmFoundry.Flight.AutoTransferToDustmoon` / `BackgroundTransferAfterSwitch` | 月球任务等待实际点火窗口，换船后的窗口加速遵守后台飞船倍率限制 | CI |
| FLT-A08 | `CosmFoundry.Baseline.LandingAndEva` | 从第一人称出舱后恢复船体显示，初始相机朝向原船，其他飞船留在同一世界，PQS 步行、跳跃和回收 | PASS（2026-12-05，无渲染和离屏渲染） |
| FLT-A09 | `CosmFoundry.Baseline.PartMassAndThrust` | 三部件样船在真空关 SAS 后，偏置引擎耗油并产生预期力矩和转动 | PASS（2026-12-05，游戏无渲染） |
| FLT-A10 | `CosmFoundry.Performance.ManualScale` | 1/10/50 艘 manual 船：tick、积分、substeps、SAS、全局 rails/manual 计数 | PASS |

## 2. 多星球 QA（控制器入口）

```powershell
# 依次巡测 5 个天体
... -game -windowed -CosmInfiniteFuel -CosmPlanetTour

# 单天体
... -game -windowed -CosmInfiniteFuel -CosmStartBody=Vesper -CosmStartAlt=80
```

控制台：

```text
CosmOrbitBody <BodyName> <AltitudeKm>
```

用途：

- 验证 `UpdatePlanetLODArbiter` 在 SOI 切换时把 PQS 详细权交给正确天体。
- 验证 shell → PQS → 近地/着陆的显示切换。
- 复现并回归 Vesper/Ceria 错误仲裁、六边形 shell 等视觉问题。

## 3. 无渲染 smoke

`RunAutoTransferSmoke.ps1` 覆盖：

- 控制器 timer 启动自动转移。
- 目标选择/Dustmoon 路线。
- 节点/有限点火入口。
- `CosmSmoke: AutoTransfer PASS`。

## 4. 手工验收

| ID | 场景 | 步骤 | 期望 |
|---|---|---|---|
| FLT-M01 | 发射 | 全油门/姿态/分级 | 响应平滑；HUD 正确 |
| FLT-M02 | SAS | 循环 12 模式 | 目标方向正确；无明显振荡 |
| FLT-M03 | 相机 | 地面/低空/轨道切换 | 不穿山；模式切换平滑 |
| FLT-M04 | 地图 | M 打开/选择目标/关闭 | 飞行状态/时间/姿态恢复 |
| FLT-M05 | 节点 | K 创建/调整/执行 | 节点/预测/点火一致 |
| FLT-M06 | UI 抑制 | 指针在面板上拖动 | 相机不转；按钮正常 |
| FLT-M07 | 地表 EVA | 接地后用滚轮拉近到第一人称，按 `E`，用 `WASD` 移动、空格跳跃，再按 `F` | 初始镜头中可见原船，玩家和飞船共享同一地表，登船后恢复原船控制 |
| FLT-M08 | PQS 着陆 | 从 10 km 降落到地面 | 相机/接触稳定；无 tile 接管 |

## 5. 缺口

1. 输入/相机/SAS 没有自动化；主要靠手工。
2. 没有 Enhanced Input 上下文测试。
3. 没有控制权仲裁测试（功能未实现）。
4. 太空 EVA 的出舱速度与登船条件随功能实现加入回归。
