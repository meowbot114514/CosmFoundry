# 手工验收清单

> 自动化测试无法覆盖的输入、视觉、LOD、长流程。每次里程碑至少跑一次相关项。
>
> 快速启动：双击 `LaunchGame.cmd` 进入玩家主菜单，使用 `.\LaunchGame.cmd -Scenario menu` 选择开发场景，或用 `.\LaunchGame.cmd -Scenario fixed` 直接进入固定地形场景。

## 运行时架构调试器

- [ ] `F10` 打开/关闭
- [ ] OPERATIONS 选择行后右侧显示调用树
- [ ] CALL GRAPH 随选中操作变化
- [ ] STRUCTURE 列出全部 `/Script/Cosm*` 模块
- [ ] 光标在面板上：左键不旋转视角、不触发放置、不缩放地图
- [ ] 光标在面板外：左键拖动恢复视角
- [ ] `CosmArchDump` 生成 `Saved/CosmArchitecture.txt`
- [ ] 按 `7` 的追踪中不出现 `CosmTransferWarp -> SetUniverseTime`

## 自动转移

参见 `Docs/AutoTransferAndMapFixes.md`：

- [ ] `Scripts/Test/RunAutoTransferSmoke.cmd` 通过（启动路径 smoke）
- [ ] Foundry-1 → Ceria：出发、日心滑行、捕获椭圆、圆轨
- [ ] Ceria → Foundry-1 反向
- [ ] Cinder / Ember / Vesper 往返
- [ ] 所有点火为有限节点烧，无时间跳/状态写入
- [ ] 目标 SOI 进入时降到 1×，不跨 SOI

## 地图与行星

- [ ] 所有天体轨道在任意角度/缩放可见
- [ ] 双曲轨道 HUD 文本
- [ ] 多阶段节点地图点击选择
- [ ] 行星背面/夜面不出空洞

## PQS 无缝地形（当前主路径）

- [ ] 默认无 `-CosmPqsOnly` 也是纯 PQS：`CosmSeamless: handoff PQS -> local tile` 不出现
- [ ] 100 km → 地面全程无可见裂缝/暗缝
- [ ] 立方体面边界（赤道/经线切换）无高度跳变
- [ ] 跨面差 1 级边界（高山/海岸）无可见裂缝
- [ ] 低空 1–10 km 巡航，LOD 切换不闪烁
- [ ] 阈值高度悬停 60 s，chunk 数不持续震荡
- [ ] 着陆/低空飞行无整体抖动
- [ ] 视觉地形与碰撞地形在同一位置给出同一高度
- [ ] `-CosmTileSurface` 旧路径仍可启动，用于对比

## 共享世界地表 EVA

- [ ] 着陆后拉近到第一人称，再按 `E`。镜头朝向可见的原船，附近飞行器仍在同一个场景。
- [ ] 着陆后 PQS 高度与飞船/角色高度一致
- [ ] 在近表面按 `L` 辅助着陆并出舱，走到坡面再跳跃。船、角色和相机贴合原有 PQS 地形，按 `F` 后可继续操控原船。
- [ ] 在夜面用 `E` 出舱。检查角色灯光、地平线和近景流式加载，登船后确认舱外角色与灯光一并消失。

## 独立地表飞行兼容性

- [ ] 地表火箭 100 km 发射交接
- [ ] 再入手递恢复水平速度
- [ ] `V` 在地表火箭和测绘飞机之间切换。`R` 接管火箭。
- [ ] 着陆后火箭贴合局部地形，油门与姿态在地表存档恢复后仍可操控。
