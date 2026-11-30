# 手工验收清单

> 自动化测试无法覆盖的输入、视觉、LOD、长流程。每次里程碑至少跑一次相关项。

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
- [ ] 近地 local tile 与 PQS/球壳接管
- [ ] 行星背面/夜面不出空洞

## 地表/再入

- [ ] 地表火箭 100 km 发射交接
- [ ] 再入手递恢复水平速度
- [ ] EVA/飞行器 LOD 档位切换
- [ ] 着陆后 local tile 与飞船/角色高度一致
