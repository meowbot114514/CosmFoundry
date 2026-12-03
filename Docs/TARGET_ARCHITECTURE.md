# CosmFoundry 目标架构图

> 本图描述重构目标，以 `v0.2.0` 为起点。实现迁移时复跑 [阶段 0 游戏行为基线](../Tests/Stage0Baseline.md)。当前模块概况见 [架构总览](ARCHITECTURE.md)。

## 当前实现与目标

| 路径 | `v0.2.0` 的做法 | 目标与收益 |
| --- | --- | --- |
| 玩家操作与飞控 | `ACosmPlayerController` 同时编排相机、地图、点火和自动转移。 | 玩家层处理输入、视图和占有，飞控按飞船保存任务和执行状态。换视图时仍能追踪任务属于哪艘船。 |
| 轨道与地形 | 轨道子系统参与行星 Actor 更新，殖民建造依赖轨道模块取得行星环境。 | 轨道发布星历，由游戏层同步场景和传递地表采样。轨道计算与建筑放置可分别用固定输入验证。 |
| 内容与存档 | 星系配置、零件目录和建筑定义分别进入自己的加载流程。 | 建立同一会话内容目录。装配和读档按同一套稳定 ID 解析内容，本地 Mod 与创意工坊共用注册流程。 |

## 模块职责与编译依赖

箭头从使用方指向依赖方。游戏模块负责世界组装与流程编排，各插件负责自己的状态和规则。

```mermaid
flowchart TD
  G[CosmFoundry<br/>世界组装、玩家交互、飞控编排、内容与持久化]
  C[CosmCore<br/>宇宙时间、坐标、浮动原点]
  O[CosmOrbital<br/>天体星历、引力范围、轨道求解]
  P[CosmPlanetary<br/>地表采样、大气、PQS 与碰撞]
  V[CosmVessel<br/>装配、燃料、分级与飞行模拟]
  B[CosmColony<br/>放置、施工与资源产耗]
  G --> C
  G --> O
  G --> P
  G --> V
  G --> B
  V --> O
  V --> C
  O --> C
  P --> C
  B --> C
```

游戏层将星历应用到行星 Actor，并把地表采样传给飞船与建筑流程。这样轨道求解可以独立验证，殖民模块也能用固定的坡度和地表样本验证放置规则。

轨道注册接收天体质量参数、母体轨道根数及物理环境值。星历用宇宙惯性系的米、米每秒与宇宙秒描述同一个时刻。常规查询读取当前快照，跨 SOI 时在交接时刻采样新旧天体，先得到绝对速度再计算新天体相对速度。游戏层在星历更新时同步行星 Actor，随后更新浮动原点；同一次 UE 原点移动使用前后绝对原点之差更新坐标映射。

## 一次游戏更新的运行时数据流

```mermaid
flowchart LR
  Input[玩家输入、地图、任务] --> Flight[按目标飞船结算指令]
  Flight --> Vessel[飞船推进并更新物理状态]
  Clock[宇宙时钟与有效倍率] --> Orbit[带时刻的天体状态]
  Orbit --> Vessel
  Terrain[带天体和参考系的地表采样] --> Vessel
  Terrain --> Build[殖民放置与施工]
  Orbit --> Origin[浮动原点与场景同步]
  Origin --> View[地图、相机、HUD]
  Vessel --> Snapshot[世界与飞船快照]
  Build --> Snapshot
  Snapshot --> View
  Snapshot --> Save[会话交接与磁盘存档]
```

- `PlayerController` 负责 UE 输入、Pawn 占有和视图入口。飞控为每艘船结算指令，`AVessel` 更新油门、燃料、姿态和位置。
- 时钟、星历和飞船输出携带模拟时刻。跨 SOI 比较宇宙速度，跨浮动原点比较同一地点的物理结果。
- 再入、出舱和返航使用会话交接数据。磁盘读档解析、校验内容引用和实例，再提交世界状态。

## 内容与创意工坊预留

```mermaid
flowchart LR
  Builtin[内置定义] --> Registry[包清单、依赖、版本与稳定 ID]
  Local[本地 Mods 目录] --> Registry
  Workshop[未来的 Steam Workshop 安装目录] -.-> Registry
  Registry --> System[星系与世界启动]
  Registry --> Craft[零件、配方与 VAB]
  Registry --> Colony[建筑与资源规则]
  Registry --> Data[存档依赖校验]
```

工坊预留的验证是同一个本地内容包能在 Win64 成品中注册零件、装配、发射和跨重启恢复。运行实体的持久 ID 与内容定义 ID 分开记录，内容来源可以更换，引用仍可解析。

定义字段与版本约定见 [Mod 接口清单](MOD_INTERFACES.md)。
