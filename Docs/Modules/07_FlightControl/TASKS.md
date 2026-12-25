# 07 · Flight & Control — 开发任务

> 状态：TODO / DOING / DONE / BLOCKED

## 1. 已完成

| ID | 任务 | 优先级 | 状态 | 证据 |
|---|---|---|---|---|
| FLT-T01 | 油门/姿态/分级输入 | P0 | DONE | `AVessel` |
| FLT-T02 | SAS 12 模式 | P0 | DONE | `ECosmVesselSasMode`、`ApplySas` |
| FLT-T03 | 相机模式/地面 clamp | P0 | DONE | `UpdateCameraForAltitude`、`SetCameraWorldClamp` |
| FLT-T04 | NavBall | P1 | DONE | `SCosmNavBall` |
| FLT-T05 | 3D 地图/目标选择 | P0 | DONE | `ACosm3DMapPawn` |
| FLT-T06 | 节点/自动转移入口 | P0 | DONE | `ACosmPlayerController` |
| FLT-T07 | 虚拟控制面板 | P2 | DONE | `CreateVirtualControlPanel` |
| FLT-T08 | UI 指针抑制 | P0 | DONE | 鼠标捕获/`bLookMouseCaptured` |
| FLT-T09 | PQS-only 近地控制 | P0 | DONE | 默认 `bUseLocalTileSurface=false` |
| FLT-T18 | 按船恢复节点和自动转移 | P1 | DONE | FLT-A11 |
| FLT-T19 | 项目内飞行记录和可配仪表 | P1 | DONE | FLT-A12 |
| FLT-T20 | 地表测绘飞机巡航和接管 | P1 | DONE | FLT-A13 |
| FLT-T21 | 轨道操作和按船任务脚本 | P1 | DONE | FLT-A14、FLT-A15 |
| FLT-T22 | 按湿质心平衡 RCS 并执行平移 | P1 | DONE | FLT-A16 |
| FLT-T23 | 共用气动、地形采样与定点着陆控制 | P1 | DONE | FLT-A17 |
| FLT-T24 | 同一参考天体下的双船轨道交会 | P1 | DONE | FLT-A18 |
| FLT-T25 | 端口接近、物理对接、分离与读档 | P1 | DONE | FLT-A18 |
| FLT-T26 | 同母体行星转移时间窗和两端速度增量搜索 | P1 | DONE | FLT-A19 |
| FLT-T27 | 内容包定义 RCS 喷口与非轴向对接口 | P1 | DONE | FLT-A20 |
| FLT-T28 | RCS 操作方案：总开关、KSP 风格平移键、SAS 旁 HUD 控制面板与 Chaos 路径施力 | P1 | DONE | FLT-A37 |

## 2. 进行中 / 下一步

| ID | 任务 | 优先级 | 状态 | 依赖 | 验收 |
|---|---|---|---|---|---|
| FLT-T10 | 拆分 `ACosmPlayerController` | P1 | TODO | 无 | Input/Camera/Map/Transfer/Surface/HUD 分模块 |
| FLT-T11 | Enhanced Input 迁移 | P1 | TODO | FLT-T10 | 键位/轴/上下文可配置 |
| FLT-T12 | 控制权仲裁 | P1 | TODO | FLT-T10 | 玩家/自动/远程优先级明确 |
| FLT-T13 | 自动驾驶 API | P1 | TODO | 08 接口 | 外部设置油门/姿态/节点；可取消 |
| FLT-T14 | SAS 自动化测试 | P0 | TODO | 无 | 模式收敛/不振荡 |
| FLT-T15 | 地图状态恢复测试 | P1 | TODO | 无 | 关闭地图后姿态/时间/pawn 一致 |
| FLT-T16 | 地表 EVA 迁移 PQS | P1 | DONE | 02 PLAN-T17 | 角色生成、PQS 步行与登船回收 |
| FLT-T17 | 相机 PQS 采样优化 | P2 | TODO | 02 | 不穿山且采样成本可控 |

## 3. 拆分顺序

1. **FLT-T10**：先把输入路由和相机抽出，不改行为。
2. **FLT-T11**：Enhanced Input 映射替换 legacy axis/action。
3. **FLT-T12**：定义 `EControlOwner { Player, Autopilot, Remote, None }`。
4. **FLT-T13**：暴露 `ICosmFlightCommand`，供 08/自动转移使用。
5. **FLT-T16**：EVA 改用 PQS 碰撞/高度。

## 4. 风险

- 控制器拆分期间容易引入输入回归；先加手工清单/自动化再动。
- Enhanced Input 需要 Content 资产，不能只改 C++。
- 控制权仲裁若没有统一接口，自动转移/玩家输入会互相覆盖。
- PQS-only 后相机 clamp/地面高度必须用 PQS 采样，不能再依赖 local tile。
