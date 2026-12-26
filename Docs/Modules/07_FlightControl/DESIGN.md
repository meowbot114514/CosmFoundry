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

`ApplySas` 每帧计算目标旋转。当前实现直接写旋转（`SetActorRotation`/`RInterpConstantTo`，35°/s），与质量、惯量、RCS 无关；改成力矩驱动（目标姿态 → PD → 摆角/CMG/RCS → 刚体积分）的方案见 [整箭力矩操控](../05_PhysicsSimulation/ATTITUDE_CONTROL.md)。模式切换由 `ToggleSas` / `CycleSasMode` / `SetSasMode`。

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

玩家飞行助手的状态归属、坐标和任务交接见 [ADR 0005](../../adr/0005-flight-assistant.md)。

`ACosmPlayerController`：

| 输入 | 功能 |
|---|---|
| `Ctrl+K` | 创建机动节点 |
| `Ctrl+U/Ctrl+I`、`Ctrl+O/Ctrl+P` | 节点顺行/法向 ± |
| `[` / `]` | 选择节点阶段 |
| `PgUp/PgDn` | 节点时间前后 |
| `\` | 执行有限点火 |
| `6` / `7` | 规划/自动转移 |
| `1/2/3` | 固定月球任务 |
| `R` | RCS 总开关（等价于飞行 HUD 的 `RCS ON/OFF` 按钮） |
| `H/N`、`K/I`、`J/L` | 按住平移：前/后（+X/−X）、上/下（+Z/−Z）、左/右（−Y/+Y） |
| `G` | 当前星下点辅助着陆（原 `L` 键；`L` 现为 RCS 右平移） |

`R`、`G` 与原有上下文共用物理键：浮游/舱外时 `R` 仍用于登船，地图中 `R` 仍为重新取景，殖民地总览中 `R` 仍切换聚焦；进入 VAB/地图/地表或文本输入时飞行 RCS 键不生效。KSP 风格的 RCS 字母键与着陆键占用后，原节点/调试快捷键（`H/I/J/K/N/G/U/O/P`）移到 `Ctrl` 组合键；处理器同时检查修饰键，避免旧映射在松开修饰键时误触发。

状态机：`UpdateNodeBurn`、`UpdateMissionFlow`、`ActiveManeuverNode`、`ManeuverNodeChain`。

地图机动节点除六向 Δv 手柄外，中心圆环（屏幕固定 14 px，命中半径 18 px）可按住沿节点基础轨道拖动来调整所选的 T+/T-：`ACosm3DMapPawn::FindManeuverStageTimeAtScreen` 把指针映射到基础轨道最近点的时刻（`CosmMapOrbit::ClosestOrbitOccurrence` 跨周期接缝保持连续），`ACosmPlayerController::BeginManeuverTimeDrag/UpdateManeuverTimeDrag/EndManeuverTimeDrag` 只修改 `NodeTimeSec`、保留 P/N/R Δv 分量，并把后续阶段按同一时间差平移后重建整条链。可拖范围是 `[Now+5 s, Now+max(1.5×T, 60 s)]`（多阶段还需晚于前一节点 5 s）；松开提交，`Esc` 或关闭地图取消并恢复拖动前的整条节点链。HUD `T+`/`T-` 步进按钮与 `PgUp/PgDn` 逻辑保持不变。

按 `0` 打开控制面板。`MANEUVER NODE → ADD ORBIT MANEUVER` 提供在远点或近点圆化、设定另一拱点高度、调整相对参考平面的轨道倾角。游戏层在当前或队尾的预测轨道上规划，将结果追加到这艘船的节点队列。圆化和拱点调整在对应拱点发生，倾角调整选择下一个升交点或降交点。玩家从原有 `EXEC` 入口执行有限点火。规划失败保留整条队列。

`UCosmFlightControlSubsystem` 按船维护执行阶段。`FCosmFlightCheckpoint` 保存点火历元、开始速度、后续节点和路线等进度。世界读档先按天体名称和飞船 GUID 校验引用，再恢复物理状态、占有关系和制导指令。等待点火时恢复解析轨道，已点火时从原速度基准继续计量实际速度增量。[存档格式](../../SAVE_AND_CRAFT_FORMATS.md)

### 节点的完成条件

常用轨道操作、脚本节点和优化后的行星际任务按飞船真实主发动机加速度在惯性轴上积分，在点火历元记录基准，按计划方向投影判定完成。燃料耗尽时向任务返回失败原因。既有固定月球任务沿用原规划器的惯性速度基准。

### 任务脚本

飞行面板的 `MISSION SCRIPT` 支持每行一条指令。`RUN SCRIPT` 先编译整段并解析天体名称。指令可等待宇宙秒数、分级、启停录制、规划并执行轨道操作或转移到天体。每船保存源码、当前步骤、等待截止时间和执行阶段。已经开始的节点和转移由原飞控继续执行，完成后推进下一行。手动停止会解除脚本接管的点火。脚本编辑器中的提示列出指令和单位。

### RCS 平移

信号卫星配方采用与机库相同的安装变换约定。新造卫星的两组 RCS 安装在左右各 1 m 处，力臂和部件可视尺寸都取自实际装配。已有存档按其记录的安装变换恢复。

### RCS 平移与 SAS 指向（2026-12-25/26）

- 常见方案对比后采用 KSP 约定并保留本作上下文：`R` 切换 RCS 总开关，`H/N`、`K/I`、`J/L` 按住作六向平移，`WASD`/方向键继续负责姿态与油门。原生 HUD 在 SAS 面板右侧新增独立 `RCS` 窗口：`[R]` 标题、`RCS ON/OFF` 启动/关闭按钮、状态行（`READY`/`FIRING`/`OFF - PRESS R`/`NO POWER`/`NO RCS JETS`/`DOCKED`）以及六个按住开火的平移按钮（`FWD [H]`、`BACK [N]`、`LEFT [J]`、`RIGHT [L]`、`DOWN [I]`、`UP [K]`）。指针离开按钮、面板隐藏、失去链路或切换到地图/EVA 时立即清除按住输入。HUD 按钮与物理键都写入同一条船体局部轴持续平移指令；松开即停，不等同于定时脉冲。
- `PRO`/`RET` 不再使用固定径向滚转基准，而是把当前姿态的 +Z 轴按最短旋转对齐到速度/反速度方向并保留滚转；速度低于 1 m/s 时保持上一次非零速度方向，避免悬停/着陆末段目标翻转；近对跖切换保持确定旋转方向，不进入来回极限环。地图模式通过 `bRemoteControlActive` 让手动飞行的 `StepAttitudeControl` 与 legacy `ApplySas` 保持生效，不再在打开地图时丢失 SAS/远程姿态控制。
- 飞行 HUD 顶栏同时显示 `orbital`（天体相对惯性速度，含自转）与 `surface`（相对共转地表速度，0.1 m/s 精度）；`FLIGHT INSTRUMENTS` 与地图 HUD 同步显示两者。
- 2026-12-26 将 `cfp-000049` 游戏目录 `RcsThrustN` 由 220 N 调为 3000 N/喷口（模型铭牌仍为 4×220 N），使 38,112 kg 的 CF25R 着陆级横向 RCS 平移权限从约 0.008 m/s² 提升到 0.105 m/s²；验证见 [飞行控制修复验证](../../Verification/FLIGHT_SAS_RCS_MAP_HUD_2026-12-26.md)。

RCS 总开关默认开启，新装配的船体恢复开启；关闭时立即取消正在执行的脉冲与按住平移，`GetRcsAuthority` 返回 0，SAS 姿态权限不再计入 RCS 力矩，控制面板的脉冲按钮和自动对接会拒绝并提示先开启 RCS。总开关随飞控检查点保存，旧存档缺少该字段时默认开启。按住平移与脉冲均在解析手动积分和近地 Chaos 刚体两条路径中按同一 `CosmRcs::Allocate` 分配喷口，并把每个喷口的力施加在实际安装点以得到正确的平移与配平力矩；脉冲的剩余时间仍随船保存。

`RCS TRANSLATION` 控制面板的六个脉冲方向与 HUD 平移按钮对应飞船局部轴。一次操作发出 0.25 秒脉冲。打开平衡后，飞船按当前湿质心、安装方向、喷口上限和供料情况分配推力，以减小平移时的剩余力矩；HUD 按住平移固定按湿质心平衡。面板显示实际输出的力和剩余转矩。每个喷口按所属级的现有推进剂池和部件比冲结算，分离出去的喷口不再参与分配。主发动机关闭时仍可使用 RCS。脉冲的剩余时间随船保存。`cfp-000049` 的模型铭牌为 4×220 N，但游戏目录 `RcsThrustN` 自 2026-12-26 调为 3000 N/喷口：CF25R Pathfinder 着陆级湿 38,112 kg 时横向 RCS 平移权限约 0.105 m/s²（纵向约 0.26 m/s²），原先 220 N 时仅约 0.008-0.019 m/s²，实机操作几乎不可感知；模型资产与铭牌不改。

### 飞行记录和仪表

飞行面板的 `FLIGHT INSTRUMENTS` 默认折叠。`REC` 开始记录当前船，换船后原船继续记录。`STOP` 结束记录，左右箭头浏览历史，`LIVE` 返回实时值，`CSV` 导出到 `Saved/FlightRecorder/`。`FIELDS` 可选择基准面高度、轨道速度、垂直速度、远近点高度、级号和燃料、油门、可用推重比及动压。

`UCosmFlightRecorderSubsystem` 从飞船积分状态和同历元星历取样。录制期间每经过至少 1 宇宙秒记录一次实际状态，每船保留最近 4,096 条。时间加速经过的间隔保留实际时间戳。录制独立于面板可见性，关闭的面板停止实时仪表查询。仪表选择由 Slate 保存到本机 `GameUserSettings.ini`。

### 落点和指定地点降落

`LANDING GUIDANCE` 接受与 VAB 一致的北纬和东经。`CURRENT SITE` 取当前船下方的位置。`PREDICT COAST` 用当前质量与姿态预报滑行，读取飞船积分器使用的阻力、升力、大气密度和加速度上限。预测和接地都采样同一片地形，并使用同一艘船的着地间隙。预报显示时间、坐标和接地速度。发生变姿、分级或点火后可以重新预报。

`LAND AT SITE` 由当前有燃料的发动机执行。停泊轨道从目标地面轨迹前的制动窗口开始进近，已在下降的飞船直接进近。飞船用姿态、油门同时修正侧向偏差和下降速度。当前级地表推重比须高于 1.05。偏离轨道地面轨迹过远时，面板提示先调轨。接地容差为目标水平距离 15 m，垂直和水平速度各 1.5 m/s。飞船积分器在首次接触地形的物理子步送出接触位置及来速，随后施加摩擦和接触力。飞控用这组测量判定着陆结果，并关闭发动机。飞行面板的停止、手动操纵或切断推力可交还控制。

### 交会和对接

在地图把另一艘船设为目标，回到飞行面板打开 `RENDEZVOUS & DOCKING`。轨道交会在同一天体的两条轨道间选择出发和抵达时刻，再执行有限点火、速度匹配和相对接近。近距离操纵优先使用平衡 RCS，只有主发动机的飞船可用姿态和推力完成交会。两艘船的相对位置和速度取自同一历元。

`AUTO DOCK` 从 2 km 内开始。两船须装有同规格端口，主动船还需有燃料的 RCS。飞控先移动到目标端口外侧并对准端口法向，再低速接近。飞船模块检查两端口的位置、朝向与闭合速度，通过才建立两船间的刚性连接。主动船承载两艘船的湿质量和惯量，保留各自的部件、燃料和持久身份。连接期间从主动船操纵，分离后两船恢复独立飞行。`UNDOCK` 按两船质量分配分离冲量。

### 行星际转移窗口

有实际停泊轨道时，规划器在最优窗口附近再检查一圈停泊相位。它用飞船在该历元的位置、速度及要求的远场逃逸方向解出局部点火速度，排除近心点穿入大气或地表的解。预览中的逃逸代价采用该点火速度与实际停泊速度之差，执行器复用同一个轨道求解器。

同一母天体的两颗行星或卫星使用双端星历搜索。轨道层在有界的出发时刻和飞行时间网格上求解 Lambert 弧，再对最优网格单元细化。评分包含从停泊轨道逃逸和抵达后捕获的预计速度增量。游戏层将选中的弧、实际出发历元和到达历元用于地图预览及有限点火。自动排定的远期事件可跨越多圈停泊轨道。转入共同母天体的影响范围后，根据实际出发状态做中段修正。

## 6. 地表载具/EVA

- `AVessel` 使用同一状态完成地面发射、轨道飞行、再入和着陆。
- `ACosmSurfaceFlyer`：大气飞机。
- 共享世界的测绘飞机在 `SURVEY CRUISE` 中接受航向、离地高度和水平地速。航向以着陆区切平面的北向为 0°，顺时针增加。巡航沿现有运动入口逐帧转弯、加速、调节高度，并采样下方实际地形。面板的 `MANUAL`、移动输入和离开驾驶位都可解除巡航。控制台入口为 `CosmSurveyHold <航向度> <离地米> <地速米每秒>` 和 `CosmSurveyManual`。飞机使用项目现有的运动学模型。
- `ACosmEvaCharacter` 负责共享世界的 PQS 步行，控制器将键盘和面板移动输入都交给当前舱外角色。
- `G` 辅助着陆后出舱，正常接地后按 `E` 出舱。在共享世界 EVA 中按 `F` 或 `V` 登回原船。
- 舱外表示和控制交接见 [共享世界地表 EVA](../../EVA_Design.md)。

### 舱内声音与分级提示

`UCosmFlightFeedbackSubsystem` 只观察本地玩家驾驶的 `AVessel`。换船或读档以第一帧状态建立基准，避免重复播放历史事件。发动机实际推力产生的速度增量变化驱动持续轰鸣，油门决定振幅与音高。升到下一级时播放分离音，显示当前级及全船剩余推进剂。首次接触地形时使用飞控的速度判据区分软着陆和撞击。

音频按 24 kHz、单声道、16 位 PCM 分块合成，最多提前缓存 120 ms。停止推力并播完提示、失去控制或离开世界时回收声源。菜单音量统一作用于音频设备，`cosm.FlightSound 0` 可单独关闭舱内声音，`-NoSound` 下保留屏幕反馈。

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
