# 07 · Flight & Control — 技术设计

> 状态：Beta  
> 关键代码：  
> `Plugins/CosmVessel/Source/CosmVessel/Private/CosmVesselActor.cpp`  
> `Source/CosmFoundry/Private/CosmPlayerController.cpp`  
> `Source/CosmFoundry/Private/CosmNavBallWidgetRender.cpp`  
> `Source/CosmFoundry/Private/Cosm3DMapPawn.cpp`

## 1. 输入到飞行器

```text
Player Input
  ├── AVessel::SetupPlayerInputComponent
  │     ├── Throttle axis / CutThrottle / Stage
  │     ├── Pitch/Yaw/Roll
  │     ├── SAS toggle/cycle
  │     └── Camera zoom
  └── ACosmPlayerController
        ├── 地图/VAB/自动转移/节点/地表
        ├── 虚拟控制面板
        └── 相机/输入抑制
```

`AVessel` 维护：

```text
Throttle / ThrottleRate
YawInput / PitchInput / RollInput
VirtualThrottleAxis / VirtualYaw/Pitch/Roll
```

`ApplyVirtualInputs` 把面板输入合并到轴值；`CutThrottle` 立即归零。

Manual 使用装配局部坐标计算湿质心，位置单位为米。同一级的剩余燃料按油箱容量比例分配，兼容现有分级燃料存档。部件惯量以包围盒近似并折算到湿质心。当前级发动机沿飞行器局部 +Z 施力，安装位置决定其对湿质心的力矩。燃料消耗与位置积分使用相同的模拟时段。

## 2. SAS

`ECosmVesselSasMode`：

```text
Off / Stability / Prograde / Retrograde / RadialOut / RadialIn
Normal / AntiNormal / Node / AntiNode / Target / AntiTarget
```

- `Stability`：保持当前姿态。
- `Prograde/Retrograde`：相对速度方向。
- `Radial/Normal`：轨道参考系。
- `Node/AntiNode`：当前节点燃烧方向。
- `Target/AntiTarget`：导航目标方向。

`ApplySas` 每帧计算目标旋转并施加角速度/姿态修正；模式切换由 `ToggleSas` / `CycleSasMode` / `SetSasMode`。

## 3. 相机

`ECosmCameraViewMode`：

```text
Auto / SurfaceFree / OrbitalNorthUp / Chase
```

- 高空：spring arm + 轨道视角。
- 近地：第三人称/追逐；`SetCameraGroundClearanceM` + `SetCameraWorldClamp` 防穿山。
- 鼠标滚轮缩放 `AddCameraZoom`；VAB/地图有独立相机。
- 输入抑制：指针在 Slate 面板上时 `bLookMouseCaptured` 不更新，避免转相机。

## 4. 地图

`ACosm3DMapPawn`：

- 缩放 1e-5 的场景，只读轨道子系统。
- 打开时暂停 origin rebase，避免 debug 线在 draw/render 之间跳变。
- 选择目标 → `NavigationTarget`；SAS Target 使用该方向。
- 关闭恢复原 pawn/控制旋转/时间倍率。

## 5. 节点/自动转移入口

`ACosmPlayerController`：

| 输入 | 功能 |
|---|---|
| `K` | 创建机动节点 |
| `U/I`、`O/P` | 节点顺行/法向 ± |
| `[` / `]` | 选择节点阶段 |
| `PgUp/PgDn` | 节点时间前后 |
| `\` | 执行有限点火 |
| `6` / `7` | 规划/自动转移 |
| `1/2/3` | 固定月球任务 |

状态机：`UpdateNodeBurn`、`UpdateMissionFlow`、`ActiveManeuverNode`、`ManeuverNodeChain`。

## 6. 地表载具/EVA

- `ACosmSurfaceRocket`：地面发射/再入交接；使用 local tile 或 PQS 高度。
- `ACosmSurfaceFlyer`：大气飞机。
- `ACosmEvaCharacter` 负责共享世界的 PQS 步行，控制器将键盘和面板移动输入都交给当前舱外角色。
- `L` 辅助着陆后出舱，正常接地后按 `E` 出舱。在共享世界 EVA 中按 `F` 或 `V` 登回原船。
- 舱外表示和控制交接见 [共享世界地表 EVA](../../EVA_Design.md)。

## 7. 失败模式

| 失败 | 现象 | 当前处理 | 后续 |
|---|---|---|---|
| 输入穿透 UI | 点面板时相机乱转 | 鼠标捕获/抑制 | 统一输入上下文 |
| 按键冲突 | 一个键触发两个动作 | 手动映射 | Enhanced Input + 优先级 |
| 相机穿山 | 地面视角进入地形 | 高度 clamp | 更精确的 PQS 采样 |
| SAS 抖动 | 目标方向附近振荡 | 角速度/阻尼 | 参数化/测试 |
| 地图/飞行状态互相破坏 | 关闭地图后姿态/时间错 | 保存/恢复 | 控制权状态机 |
| EVA 原船丢失 | 登船目标不可用 | 保留舱外 Pawn | 支持舱门和其他兼容的目标 |

## 8. 控制器拆分建议

当前 `ACosmPlayerController` 过大。目标拆分：

```text
ACosmPlayerController
  ├── UCosmInputRouter        // 上下文/优先级/抑制
  ├── UCosmCameraController   // 轨道/追逐/地表/地图
  ├── UCosmMapController      // 3D 地图/目标
  ├── UCosmTransferController // 节点/自动转移
  ├── UCosmSurfaceController  // 着陆/EVA/载具
  └── UCosmHudController      // NavBall/HUD/面板
```

每个 controller 只读/写明确接口，不直接互相调用。

## 9. 验证方式

- 手工：起飞/分级/SAS/节点/地图/着陆/EVA。
- 自动化建议：
  - `CosmFoundry.Flight.SasModes`
  - `CosmFoundry.Flight.InputSuppression`
  - `CosmFoundry.Flight.CameraGroundClamp`
  - `CosmFoundry.Flight.MapRestoreState`
- 日志：`CosmAuto`、`CosmTouchdown`、`CosmEVA`、`CosmVis`。
