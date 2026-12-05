# 07 · Flight & Control — 需求

> 模块：Flight & Control  
> 文档版本：2026-12-01  
> 状态：Beta  
> 关联：`AVessel`、`ACosmPlayerController`、`SCosmNavBall`、`ACosm3DMapPawn`

## 1. 目标

提供从发射、飞行、轨道操作到着陆/地表载具的统一控制体验：

- 油门、姿态、分级、SAS。
- 相机模式与地面/轨道视角。
- NavBall/HUD、轨道/节点信息。
- 3D 系统地图与目标选择。
- 自动转移/节点执行的用户入口。
- 地表火箭/飞机/EVA 的控制切换。
- 输入冲突可预测（UI 面板、地图、VAB、EVA）。

## 2. 非目标

- 本阶段不做完整键位重绑定 UI。
- 不做手柄/触屏全量适配（虚拟面板是临时方案）。
- 不做座舱内部交互/VR。
- 不做飞行教员/自动驾驶 API 的正式版本（08 模块负责）。

## 3. 功能需求

| ID | 需求 | 优先级 | 验收标准 |
|---|---|---|---|
| FLT-01 | 油门轴/切断/推力响应 | P0 | 油门平滑；切断立即归零；HUD 显示 |
| FLT-02 | 姿态输入 roll/pitch/yaw | P0 | 键盘/鼠标/虚拟面板可用；不互相覆盖 |
| FLT-03 | 分级 | P0 | Space 触发；HUD 显示当前级/燃料 |
| FLT-04 | SAS 模式 | P0 | Off/Stability/Prograde/Retrograde/Radial/Normal/Node/Target 可用 |
| FLT-05 | 相机模式 | P0 | Auto/地表自由/北向轨道/追逐；地面不穿山 |
| FLT-06 | NavBall | P1 | 姿态/速度/目标/节点标记正确 |
| FLT-07 | 3D 地图 | P0 | M 打开/关闭；轨道/目标可选；不破坏飞行状态 |
| FLT-08 | 节点/自动转移入口 | P0 | K/6/7/\/[/] 等可用；状态可读 |
| FLT-09 | 地表火箭/飞机/EVA 切换 | P1 | V/F/L/E 行为明确；不丢飞行状态 |
| FLT-10 | UI 输入抑制 | P0 | 指针在面板上时不转相机；输入不穿透 |
| FLT-11 | 时间加速控制 | P0 | 加速/减速/锁定提示；近地自动限速 |
| FLT-12 | Enhanced Input | P1 | 迁移后键位/轴/上下文可配置 |
| FLT-13 | 控制权仲裁 | P1 | 玩家/自动驾驶/远程控制有明确优先级 |
| FLT-14 | 自动驾驶 API | P1 | 外部可设置油门/姿态/节点目标；可取消 |

## 4. 非功能需求

- **可预测**：同一输入在不同模式下行为一致；不出现“按键冲突导致双动作”。
- **可观测**：HUD 显示模式、SAS、油门、级数、目标、节点。
- **性能**：输入/相机每帧开销可忽略；HUD 不每帧重建大量文本。
- **可维护**：控制器按职责拆分，不继续膨胀。
- **可测试**：SAS 收敛、输入抑制、相机 clamp 可无渲染/自动化测试。

## 5. 依赖与边界

- 上游：`CosmCore`、`CosmVessel`、`CosmOrbital`、`CosmPlanetary`。
- 下游：Game 层 UI/输入/地图/地表。
- 禁止：控制逻辑直接写轨道/资源最终状态；必须通过飞船/节点接口。

## 6. 当前实现范围

- `AVessel`：油门、姿态、SAS、分级、相机、手动/rails 切换、地面接触。
- `ACosmPlayerController`：输入映射、相机、地图、VAB、自动转移、节点、地表、HUD、虚拟面板。
- `SCosmNavBall`：Slate 姿态球。
- `ACosm3DMapPawn`：缩放 1e-5 的 3D 系统地图。
- `ACosmSystemMapHUD`：2D 轨道/信息覆盖。
- `ACosmSurfaceRocket` / `ACosmSurfaceFlyer`：独立地表飞行。`ACosmEvaCharacter`：共享世界 EVA。
- 默认 PQS-only 后，近地飞行/着陆由 PQS 高度场接触。

## 7. 变更记录

| 日期 | 变更 |
|---|---|
| 2026-12-01 | 建立模块文档；确认控制器拆分/Enhanced Input/控制权仲裁缺口 |
